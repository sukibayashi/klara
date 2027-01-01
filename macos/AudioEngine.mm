#include "dsp_engine.h"
#include "klara_apo_dsp.h"
#import "AudioEngine.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>

BOOL audioError(NSError **error, NSString *message, OSStatus code) {
    if (error) {
        NSString *detail = [NSString stringWithFormat:@"%@（%d）", message, (int)code];
        *error = [NSError errorWithDomain:@"local.klara.audio" code:code
                                 userInfo:@{NSLocalizedDescriptionKey: detail}];
    }
    return NO;
}

AudioStreamBasicDescription klaraFormat(UInt32 channels) {
    AudioStreamBasicDescription f{};
    f.mSampleRate = 48000;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagsNativeFloatPacked;
    f.mBitsPerChannel = 32;
    f.mChannelsPerFrame = channels;
    f.mFramesPerPacket = 1;
    f.mBytesPerFrame = f.mBytesPerPacket = channels * sizeof(float);
    return f;
}

OSStatus openWave(NSURL *url, ExtAudioFileRef *result) {
    auto client = klaraFormat(2);
    auto file = client;
    file.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    file.mBitsPerChannel = 16;
    file.mBytesPerPacket = file.mBytesPerFrame = 4;
    OSStatus status = ExtAudioFileCreateWithURL((__bridge CFURLRef)url, kAudioFileWAVEType,
                                                &file, nullptr, 0, result);
    if (status) return status;
    return ExtAudioFileSetProperty(*result, kExtAudioFileProperty_ClientDataFormat, sizeof(client), &client);
}

OSStatus writeWave(ExtAudioFileRef file, float *stereo, UInt32 frames, bool async) {
    AudioBufferList bytes{1, {{2, UInt32(frames * 2 * sizeof(float)), stereo}}};
    return async ? ExtAudioFileWriteAsync(file, frames, &bytes) : ExtAudioFileWrite(file, frames, &bytes);
}

namespace {
struct File {
    ExtAudioFileRef handle = nullptr;
    OSStatus close() {
        OSStatus result = handle ? ExtAudioFileDispose(handle) : noErr;
        handle = nullptr;
        return result;
    }
    ~File() { close(); }
};
}

@implementation KLFilter
@end

// The graph and the audio path share Klara's original parser and biquad design.
@implementation KLAnalysis
- (instancetype)initWithText:(NSString *)text {
    if (!(self = [super init])) return nil;
    klara_apo::ParsedEqConfig config;
    klara_apo::KlaraEqDsp::parseEqText(text.UTF8String, config);
    NSArray *types = @[@"PK", @"LS", @"HS", @"LP", @"HP", @"NO", @"BP", @"AP"];
    NSMutableArray *bands = [NSMutableArray array];
    _preamp = config.bypass ? 0 : config.preampDb;
    for (int i = 0; !config.bypass && i < config.filterCount; ++i) {
        const auto& def = config.filters[i];
        KLFilter *filter = [KLFilter new];
        filter.kind = types[static_cast<int>(def.type)];
        filter.frequency = def.freqHz;
        filter.gain = def.gainDb;
        filter.quality = def.q;
        [bands addObject:filter];
    }
    _filters = bands;
    klara_apo::BiquadBank bank;
    klara_apo::KlaraEqDsp::computeBank(config, 48000, bank);
    NSMutableArray *curve = [NSMutableArray array];
    for (int i = 0; i <= 600; ++i) {
        double hz = 20 * std::pow(1000., i / 600.);
        auto z = std::polar(1., -2 * M_PI * hz / 48000.);
        double db = 0;
        for (int j = 0; j < bank.filterCount; ++j) {
            const auto& f = bank.stages[j];
            auto amplitude = (f.b0 + f.b1*z + f.b2*z*z) / (1. + f.a1*z + f.a2*z*z);
            db += 20 * std::log10(std::max(1e-8, std::abs(amplitude)));
        }
        [curve addObject:@(db)];
    }
    _response = curve;
    return self;
}
@end

@implementation KLProcessor {
    std::unique_ptr<klara::DspEngine> _dsp;
    klara_apo::KlaraEqDsp _eq;
    int _mode;
    int _latency;
    std::atomic<bool> _muted, _cancelled;
    std::atomic<float> _inputPeak, _outputPeak;
    std::atomic<int64_t> _frames;
    std::atomic<double> _progress;
}

- (BOOL)prepare:(KLSettings)s profile:(NSString *)profile error:(NSError **)error {
    _mode = s.mode;
    if (profile.length && (!_eq.loadFromText(profile.UTF8String) || _eq.isBypassed())) {
        return audioError(error, @"均衡器文件中没有可用的滤波器或增益", -1);
    }
    _eq.configureFormat(48000, 2);
    _dsp = std::make_unique<klara::DspEngine>();
    auto& p = _dsp->params();
    p.aiDenoiseEnabled = _mode < 2;
    p.aiEngine = _mode;
    [self apply:s];
    _dsp->warmupEngine();
    if (_mode == 0 && !_dsp->telemetry().deepFilterActive) {
        return audioError(error, @"DeepFilterNet3 初始化失败，请选择 RNNoise", -2);
    }
    // DFN3 has two lookahead hops plus one synthesis hop. RNNoise buffers two hops.
    const bool delayedDF = _mode == 0 && 100.f * std::pow(s.strength, 1.55f) >= 0.01f;
    _latency = delayedDF ? 1440 : (_mode == 1 ? 960 : 0);
    if (_mode != 3 && s.room > 0.01f) _latency += klara::DspEngine::kDrFftSize;
    return YES;
}

- (bool)stereoOnly { return _mode == 3; }

- (void)updateProfile:(NSString *)profile {
    _eq.loadFromText(profile.length ? profile.UTF8String : "Bypass: ON");
}

- (void)apply:(KLSettings)s {
    auto& p = _dsp->params();
    p.aiDenoiseStrength = s.strength;
    p.vadGateThreshold = s.gate;
    p.dereverbAmount = s.room;
    p.inputGainDb = s.gain;
    p.voiceFxEnabled = s.voice;
    p.headsetMicMode = s.headset;
    p.colorX = s.color;
    p.colorY = s.space;
    p.warmthAmount = s.warmth;
    p.deEsserAmount = s.deEsser;
    p.compAmount = s.compression;
    p.funVoiceMode = s.effect;
    p.funVoiceAmount = s.amount;
    p.screamThreshDb = s.scream;
    _muted = s.muted;
}

- (void)calibrate:(int)action {
    auto& p = _dsp->params();
    if (action == 1) p.calibStartRequested = true;
    else if (action == 2) p.calibFinishVoiceRequested = true;
    else p.calibCancelRequested = true;
}

- (KLStats)stats {
    const auto& t = _dsp->telemetry();
    KLStats s{};
    s.input = _inputPeak;
    s.output = _outputPeak;
    s.speech = t.vadProb;
    s.gateOpen = t.gateOpen;
    s.deep = t.deepFilterActive;
    s.sleeping = t.silenceSleeping;
    s.phase = t.calibPhase;
    s.keysLeft = t.calibKeyFramesLeft;
    s.spokenSeconds = t.calibVoiceSec;
    s.gain = t.calibRecommendedGainDb;
    s.strength = t.calibRecommendedAi;
    s.gate = t.calibRecommendedVad;
    s.room = t.calibRecommendedDereverb;
    s.frames = _frames;
    s.progress = _progress;
    return s;
}

- (bool)process:(const float *)input output:(float *)out {
    float peakIn = 0, peakOut = 0;
    if (_mode == 3) {
        for (size_t i = 0; i < blockFrames * 2; ++i) peakIn = std::max(peakIn, std::abs(input[i]));
        _eq.process(input, out, blockFrames);
    } else {
        _dsp->processBlock(input, out, blockFrames);
        const auto& t = _dsp->telemetry();
        if (_mode == 0 && !t.deepFilterActive) return false;
        peakIn = t.inputPeak;
        _eq.process(out, out, blockFrames);
    }
    bool muted = _muted;
    for (size_t i = 0; i < blockFrames * 2; ++i) {
        if (!std::isfinite(out[i])) return false;
        out[i] = muted ? 0.f : std::clamp(out[i], -1.f, 1.f);
        peakOut = std::max(peakOut, std::abs(out[i]));
    }
    _inputPeak = std::max(peakIn, _inputPeak.load() * 0.85f);
    _outputPeak = muted ? 0.f : std::max(peakOut, _outputPeak.load() * 0.85f);
    _frames += blockFrames;
    return true;
}

- (void)cancel { _cancelled = true; }

- (BOOL)render:(NSURL *)source to:(NSURL *)destination error:(NSError **)error {
    File input, output;
    OSStatus rc = ExtAudioFileOpenURL((__bridge CFURLRef)source, &input.handle);
    if (rc) return audioError(error, @"无法读取音频文件", rc);
    AudioStreamBasicDescription src{};
    UInt32 size = sizeof(src);
    rc = ExtAudioFileGetProperty(input.handle, kExtAudioFileProperty_FileDataFormat, &size, &src);
    if (rc || !src.mChannelsPerFrame || src.mChannelsPerFrame > 2 || !src.mSampleRate)
        return audioError(error, @"请选择单声道或双声道音频", rc ?: -3);
    SInt64 length = 0;
    size = sizeof(length);
    ExtAudioFileGetProperty(input.handle, kExtAudioFileProperty_FileLengthFrames, &size, &length);
    auto format = klaraFormat(src.mChannelsPerFrame);
    rc = ExtAudioFileSetProperty(input.handle, kExtAudioFileProperty_ClientDataFormat, sizeof(format), &format);
    if (rc) return audioError(error, @"无法转换至 48 kHz", rc);
    rc = openWave(destination, &output.handle);
    if (rc) return audioError(error, @"无法创建 WAV 文件", rc);

    // Delay compensation drains the final, possibly partial, frame without changing duration.
    int64_t consumed = 0, written = 0;
    int skip = _latency;
    bool eof = false;
    while (!eof || written < consumed) {
        if (_cancelled) return audioError(error, @"已取消导出", NSUserCancelledError);
        float read[blockFrames * 2]{};
        UInt32 n = 0;
        while (!eof && n < blockFrames) {
            UInt32 count = blockFrames - n;
            AudioBufferList data{1, {{format.mChannelsPerFrame, count * format.mBytesPerFrame,
                                       read + n * format.mChannelsPerFrame}}};
            rc = ExtAudioFileRead(input.handle, &count, &data);
            if (rc) return audioError(error, @"解码音频失败", rc);
            eof = !count;
            n += count;
        }
        consumed += n;
        if (written == consumed && eof) break;
        float samples[blockFrames * 2]{};
        const auto channels = format.mChannelsPerFrame;
        for (UInt32 i = 0; i < n; ++i) {
            float left = read[i * channels], right = read[i * channels + channels - 1];
            if (!std::isfinite(left) || !std::isfinite(right)) return audioError(error, @"音频数据无效", -4);
            if (_mode == 3) {
                samples[i * 2] = left;
                samples[i * 2 + 1] = right;
            } else {
                samples[i] = (left + right) * 0.5f;
            }
        }
        float stereo[blockFrames * 2];
        if (![self process:samples output:stereo]) return audioError(error, @"处理音频失败", -5);
        int offset = std::min<int>(skip, blockFrames);
        skip -= offset;
        UInt32 count = UInt32(std::min<int64_t>(blockFrames - offset, consumed - written));
        if (count) {
            rc = writeWave(output.handle, stereo + 2 * offset, count, false);
            if (rc) return audioError(error, @"写入 WAV 失败", rc);
            written += count;
        }
        if (length > 0) _progress = std::min(1., written * src.mSampleRate / 48000. / length);
    }
    if (written == 0) return audioError(error, @"音频内容为空", -6);
    rc = output.close();
    if (rc) return audioError(error, @"保存 WAV 失败", rc);
    _progress = 1;
    return YES;
}
@end
