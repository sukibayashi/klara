#import "AudioEngine.h"
#import <CoreAudio/CoreAudio.h>
#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>
#include <unistd.h>

namespace {
constexpr auto systemObject = kAudioObjectSystemObject;
NSString *const micUID = @"local.klara.audio.microphone";

AudioObjectPropertyAddress property(AudioObjectPropertySelector selector,
                                    AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    return {selector, scope, kAudioObjectPropertyElementMain};
}

NSString *stringValue(AudioObjectID id, AudioObjectPropertySelector selector) {
    auto address = property(selector);
    CFStringRef result = nullptr;
    UInt32 size = sizeof(result);
    if (AudioObjectGetPropertyData(id, &address, 0, nullptr, &size, &result)) return @"";
    return CFBridgingRelease(result) ?: @"";
}

bool hasStreams(AudioDeviceID device, bool input) {
    auto addr = property(kAudioDevicePropertyStreams, input ? kAudioDevicePropertyScopeInput
                                                           : kAudioDevicePropertyScopeOutput);
    UInt32 size = 0;
    return AudioObjectGetPropertyDataSize(device, &addr, 0, nullptr, &size) == noErr && size > 0;
}

OSStatus selectDevice(AudioQueueRef queue, NSString *uid) {
    CFStringRef name = (__bridge CFStringRef)uid;
    return AudioQueueSetProperty(queue, kAudioQueueProperty_CurrentDevice, &name, sizeof(name));
}

// A public tap contains this app's processed playback only. A private tap for EQ
// excludes this process so the output can never feed back into the same tap.
struct Tap {
    AudioObjectID tap = 0;
    AudioDeviceID device = 0;
    AudioDeviceIOProcID meter = nullptr;
    std::atomic<float> peak{0};

    static OSStatus readLevel(AudioDeviceID, const AudioTimeStamp *, const AudioBufferList *input,
                              const AudioTimeStamp *, AudioBufferList *, const AudioTimeStamp *, void *ctx) {
        auto& self = *static_cast<Tap *>(ctx);
        float value = self.peak.load() * 0.90f;
        for (UInt32 i = 0; i < input->mNumberBuffers; ++i) {
            const AudioBuffer& b = input->mBuffers[i];
            const float *data = static_cast<const float *>(b.mData);
            if (!data) continue;
            for (size_t j = 0; j < b.mDataByteSize / sizeof(float); ++j)
                value = std::max(value, std::abs(data[j]));
        }
        self.peak.store(value);
        return noErr;
    }

    OSStatus create(bool microphone) {
        pid_t pid = getpid();
        auto addr = property(kAudioHardwarePropertyTranslatePIDToProcessObject);
        AudioObjectID process = 0;
        UInt32 size = sizeof(process);
        OSStatus rc = AudioObjectGetPropertyData(systemObject, &addr, sizeof(pid), &pid, &size, &process);
        if (rc || !process) return rc ?: -10;
        CATapDescription *description = microphone
            ? [[CATapDescription alloc] initMonoMixdownOfProcesses:@[@(process)]]
            : [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:@[@(process)]];
        description.name = microphone ? @"Klara Microphone" : @"Klara EQ";
        description.privateTap = !microphone;
        description.muteBehavior = microphone ? CATapMuted : CATapMutedWhenTapped;
        rc = AudioHardwareCreateProcessTap(description, &tap);
        if (rc) return rc;
        NSString *tapUID = stringValue(tap, kAudioTapPropertyUID);
        if (!tapUID.length) return -11;
        NSString *uid = microphone ? micUID : NSUUID.UUID.UUIDString;
        NSDictionary *config = @{
            @kAudioAggregateDeviceNameKey: description.name,
            @kAudioAggregateDeviceUIDKey: uid,
            @kAudioAggregateDeviceIsPrivateKey: @(!microphone),
            @kAudioAggregateDeviceTapListKey: @[@{@kAudioSubTapUIDKey: tapUID,
                                                 @kAudioSubTapDriftCompensationKey: @YES}]
        };
        rc = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)config, &device);
        if (rc) return rc;
        for (int i = 0; i < 40 && !hasStreams(device, true); ++i) usleep(10000);
        if (!hasStreams(device, true)) return -12;
        if (!microphone) return noErr;
        rc = AudioDeviceCreateIOProcID(device, readLevel, this, &meter);
        return rc ?: AudioDeviceStart(device, meter);
    }

    void stop() {
        if (meter) {
            AudioDeviceStop(device, meter);
            AudioDeviceDestroyIOProcID(device, meter);
            meter = nullptr;
        }
        if (device) AudioHardwareDestroyAggregateDevice(device);
        if (tap) AudioHardwareDestroyProcessTap(tap);
        device = tap = 0;
    }
};
}

@implementation KLStream {
    KLProcessor *_processor;
    dispatch_queue_t _worker;
    AudioQueueRef _capture, _playback;
    ExtAudioFileRef _recording;
    Tap _tap;
    std::atomic<int> _failure, _overruns;
    // Both AudioQueue callbacks run on the same serial queue. Keep the queue bounded
    // when the microphone and speaker clocks run at slightly different rates.
    bool _active;
    std::array<float, blockFrames * 2> _pending;
    UInt32 _filled, _channels;
    std::array<std::array<float, blockFrames * 2>, 6> _ring;
    size_t _head, _count;
}

+ (NSString *)defaultDevice:(BOOL)input {
    auto addr = property(input ? kAudioHardwarePropertyDefaultInputDevice : kAudioHardwarePropertyDefaultOutputDevice);
    AudioDeviceID device = 0;
    UInt32 size = sizeof(device);
    if (AudioObjectGetPropertyData(systemObject, &addr, 0, nullptr, &size, &device)) return @"";
    return stringValue(device, kAudioDevicePropertyDeviceUID);
}

+ (NSDictionary<NSString *, NSString *> *)devices:(BOOL)inputs {
    auto addr = property(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(systemObject, &addr, 0, nullptr, &size)) return @{};
    std::vector<AudioDeviceID> ids(size / sizeof(AudioDeviceID));
    if (AudioObjectGetPropertyData(systemObject, &addr, 0, nullptr, &size, ids.data())) return @{};
    NSMutableDictionary *result = [NSMutableDictionary dictionary];
    for (auto device : ids) {
        if (!hasStreams(device, inputs)) continue;
        NSString *uid = stringValue(device, kAudioDevicePropertyDeviceUID);
        if (uid.length && ![uid isEqualToString:micUID]) result[uid] = stringValue(device, kAudioObjectPropertyName);
    }
    return result;
}

- (int)failure { return _failure.load(); }
- (int)overruns { return _overruns.load(); }
- (float)monitorPeak { return _tap.peak.load(); }

- (void)consume:(AudioQueueBufferRef)buffer {
    if (!_active || _failure) return;
    auto data = static_cast<const float *>(buffer->mAudioData);
    UInt32 frames = buffer->mAudioDataByteSize / (sizeof(float) * _channels);
    while (frames > 0) {
        UInt32 take = std::min(blockFrames - _filled, frames);
        std::copy_n(data, take * _channels, _pending.data() + _filled * _channels);
        data += take * _channels;
        frames -= take;
        _filled += take;
        if (_filled != blockFrames) continue;
        _filled = 0;
        if (_count == _ring.size()) {
            _head = (_head + 1) % _ring.size();
            --_count;
            ++_overruns;
        }
        auto& stereo = _ring[(_head + _count) % _ring.size()];
        if (_inputChannel) {
            for (UInt32 i = 0; i < blockFrames; ++i)
                _pending[i] = _pending[2 * i + _inputChannel - 1];
        }
        if (![_processor process:_pending.data() output:stereo.data()]) {
            _failure = -5;
            return;
        }
        if (_recording) {
            OSStatus rc = writeWave(_recording, stereo.data(), blockFrames, true);
            if (rc) { _failure = rc; return; }
        }
        if (_playback) ++_count;
    }
    OSStatus rc = AudioQueueEnqueueBuffer(_capture, buffer, 0, nullptr);
    if (rc) _failure = rc;
}

- (void)play:(AudioQueueBufferRef)buffer {
    if (!_active || _failure) return;
    const UInt32 bytes = blockFrames * 2 * sizeof(float);
    if (_count) {
        memcpy(buffer->mAudioData, _ring[_head].data(), bytes);
        _head = (_head + 1) % _ring.size();
        --_count;
    } else {
        memset(buffer->mAudioData, 0, bytes);
    }
    buffer->mAudioDataByteSize = bytes;
    OSStatus rc = AudioQueueEnqueueBuffer(_playback, buffer, 0, nullptr);
    if (rc) _failure = rc;
}

- (BOOL)start:(KLProcessor *)processor input:(NSString *)input output:(NSString *)output
    recording:(NSURL *)recording error:(NSError **)error {
    _processor = processor;
    _worker = dispatch_queue_create("local.klara.audio.stream",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    __weak KLStream *weakSelf = self;
    BOOL virtualMic = [output isEqualToString:@"@mic"];
    BOOL systemEQ = processor.stereoOnly;
    if (systemEQ || _inputChannel < 0 || _inputChannel > 2) _inputChannel = 0;
    _channels = systemEQ || _inputChannel ? 2 : 1;
    OSStatus rc = noErr;
    if (output.length) {
        auto f = klaraFormat(2);
        rc = AudioQueueNewOutputWithDispatchQueue(&_playback, &f, 0, _worker,
            ^(AudioQueueRef, AudioQueueBufferRef b) { [weakSelf play:b]; });
        if (!rc && !virtualMic) rc = selectDevice(_playback, output);
        if (rc) return audioError(error, @"无法打开播放设备", rc);
        for (int i = 0; i < 3; ++i) {
            AudioQueueBufferRef b;
            rc = AudioQueueAllocateBuffer(_playback, blockFrames * f.mBytesPerFrame, &b);
            if (rc) return audioError(error, @"无法分配播放缓冲", rc);
            b->mAudioDataByteSize = b->mAudioDataBytesCapacity;
            memset(b->mAudioData, 0, b->mAudioDataByteSize);
            rc = AudioQueueEnqueueBuffer(_playback, b, 0, nullptr);
            if (rc) return audioError(error, @"无法准备播放", rc);
        }
    }
    if (virtualMic || systemEQ) {
        rc = _tap.create(virtualMic);
        if (rc) return audioError(error, @"无法建立音频路由，请检查系统音频录制权限", rc);
        if (systemEQ) input = stringValue(_tap.device, kAudioDevicePropertyDeviceUID);
    }
    if (recording) {
        rc = openWave(recording, &_recording);
        if (!rc) rc = ExtAudioFileWriteAsync(_recording, 0, nullptr);
        if (rc) return audioError(error, @"无法创建录音", rc);
    }
    auto f = klaraFormat(_channels);
    rc = AudioQueueNewInputWithDispatchQueue(&_capture, &f, 0, _worker,
        ^(AudioQueueRef, AudioQueueBufferRef b, const AudioTimeStamp *, UInt32, const AudioStreamPacketDescription *) {
            [weakSelf consume:b];
        });
    if (!rc) rc = selectDevice(_capture, input);
    if (rc) return audioError(error, @"无法打开音频输入", rc);
    for (int i = 0; i < 5; ++i) {
        AudioQueueBufferRef b;
        rc = AudioQueueAllocateBuffer(_capture, blockFrames * f.mBytesPerFrame, &b);
        if (!rc) rc = AudioQueueEnqueueBuffer(_capture, b, 0, nullptr);
        if (rc) return audioError(error, @"无法准备音频输入", rc);
    }
    dispatch_sync(_worker, ^{ self->_active = true; });
    if (_playback) rc = AudioQueueStart(_playback, nullptr);
    if (!rc) rc = AudioQueueStart(_capture, nullptr);
    if (rc) return audioError(error, @"无法启动，请检查设备与录制权限", rc);
    return YES;
}

- (int)stop {
    if (_worker) {
        // Drain callbacks first. Never block the callback queue in AudioQueueDispose.
        bool *active = &_active;
        dispatch_sync(_worker, ^{ *active = false; });
        _worker = nil;
    }
    if (_capture) AudioQueueDispose(_capture, true);
    if (_playback) AudioQueueDispose(_playback, true);
    _capture = _playback = nullptr;
    _tap.stop();
    OSStatus status = _recording ? ExtAudioFileDispose(_recording) : noErr;
    _recording = nullptr;
    return status;
}
@end
