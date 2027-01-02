#pragma once

#include "dsp_engine.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace klara {

enum class AppLang : int;

struct AudioDeviceInfo {
    std::wstring id;
    std::wstring name;
    bool isVirtual = false;
};

enum class InputChannelMode : int {
    AutoMix = 0,   // (L + R) * 0.5 (or mono)
    LeftOnly = 1,  // Ch 1 only (recommended for mono XLR audio interfaces on Input 1)
    RightOnly = 2  // Ch 2 only
};

enum class AuditionMode : int {
    Idle = 0,
    RecordingVoice = 1, // Up to 10s RAM-only raw mic capture for A/B audition
    PlayingLoop = 2,    // Seamless loop playback to speakers ONLY (never leaks to virtual mic!)
    RecordingNoise = 3  // 4s ambient noise capture -> FFT spectral fingerprint learning
};

class WasapiRouter {
public:
    WasapiRouter();
    ~WasapiRouter();

    static std::vector<AudioDeviceInfo> enumerateDevices(bool capture);
    static bool isVirtualAudioDeviceName(const std::wstring& name);

    bool start(const std::wstring& captureDeviceId,
               const std::wstring& renderDeviceId,
               bool monitorEnabled,
               const std::wstring& monitorDeviceId,
               InputChannelMode channelMode,
               AppLang lang,
               std::wstring& outError,
               bool captureOnly = false);
    void stop();

    void updateMonitor(bool enable, const std::wstring& monitorDeviceId);

    bool isRunning() const { return running_.load(std::memory_order_acquire); }
    bool isMonitorActive() const { return monitorActive_.load(std::memory_order_acquire); }
    void setChannelMode(InputChannelMode mode) { channelMode_.store(static_cast<int>(mode), std::memory_order_relaxed); }

    // RAM-only A/B Audition (<=10s) & 4s Ambient Noise Spectral Sampler (zero disk writes, never leaks to virtual mic)
    void startAuditionRecord(int maxSeconds = 10);
    void stopAuditionRecord();
    void startAuditionPlayback(bool bypassDsp);
    void setAuditionBypass(bool bypassDsp);
    void stopAuditionPlayback();
    void clearAuditionClip();
    void startNoiseSampleRecord(int seconds = 4);
    void cancelNoiseSampleRecord();

    AuditionMode auditionMode() const { return static_cast<AuditionMode>(auditionMode_.load(std::memory_order_acquire)); }
    bool auditionBypass() const { return auditionBypass_.load(std::memory_order_relaxed); }
    bool hasAuditionClip() const { return auditionClipSamples_.load(std::memory_order_acquire) >= 4800; }
    float auditionDurationSec() const { return static_cast<float>(auditionClipSamples_.load(std::memory_order_acquire)) / 48000.0f; }
    float auditionProgressSec() const { return static_cast<float>(auditionCursor_.load(std::memory_order_relaxed)) / 48000.0f; }
    float noiseSampleProgress01() const;
    bool consumeNoiseSampleReady(NoiseProfileInfo& outInfo);

    DspEngine& dsp() { return dsp_; }
    const DspEngine& dsp() const { return dsp_; }

private:
    // Lock-free SPSC stereo ring buffer (each frame = 2 floats: L, R)
    struct StereoRingBuffer {
        static constexpr size_t kFrames = 16384; // ~341ms @ 48kHz
        static constexpr size_t kMask = kFrames - 1;
        std::vector<float> data; // size = kFrames * 2
        std::atomic<size_t> writePos{0};
        std::atomic<size_t> readPos{0};

        StereoRingBuffer() : data(kFrames * 2, 0.0f) {}
        void clear() {
            std::fill(data.begin(), data.end(), 0.0f);
            writePos.store(0, std::memory_order_relaxed);
            readPos.store(0, std::memory_order_relaxed);
        }
        void push(const float* interleavedStereo, size_t frameCount) {
            size_t w = writePos.load(std::memory_order_relaxed);
            size_t r = readPos.load(std::memory_order_acquire);
            size_t freeSpace = (kFrames - 1) - ((w - r) & kMask);
            size_t toWrite = (frameCount < freeSpace) ? frameCount : freeSpace;
            for (size_t i = 0; i < toWrite; ++i) {
                size_t idx = ((w + i) & kMask) * 2;
                data[idx] = interleavedStereo[i * 2];
                data[idx + 1] = interleavedStereo[i * 2 + 1];
            }
            writePos.store((w + toWrite) & kMask, std::memory_order_release);
        }
    };

    void captureThreadFunc(std::wstring deviceId);
    void renderLoop(std::wstring deviceId, StereoRingBuffer& ring, std::atomic<bool>& stopFlag);

    void startMonitorThreadLocked(const std::wstring& monitorDeviceId);
    void stopMonitorThreadLocked();

    StereoRingBuffer primaryRing_;
    StereoRingBuffer monitorRing_;

    DspEngine dsp_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> primaryActive_{false};
    std::atomic<bool> monitorStopRequested_{false};
    std::atomic<bool> monitorActive_{false};
    std::atomic<int> channelMode_{static_cast<int>(InputChannelMode::LeftOnly)};

    std::wstring currentPrimaryRenderId_;
    std::mutex monitorMutex_;

    std::thread captureThread_;
    std::thread primaryRenderThread_;
    std::thread monitorRenderThread_;

    // RAM-only A/B Audition & 4s Environmental Noise Sampler state
    std::mutex auditionMutex_;
    std::vector<float> auditionPcm_;
    std::vector<float> noisePcm_;
    std::array<float, 4096> auditionDryDelayBuf_{};
    size_t auditionDryDelayPos_ = 0;
    float auditionBypassMix_ = 0.0f; // 0.0 = processed, 1.0 = delay-aligned dry (6ms click-free crossfade)
    std::atomic<bool> auditionResetDelay_{false};
    std::atomic<int> auditionMode_{static_cast<int>(AuditionMode::Idle)};
    std::atomic<bool> auditionBypass_{false};
    std::atomic<size_t> auditionMaxSamples_{480000};
    std::atomic<size_t> auditionClipSamples_{0};
    std::atomic<size_t> auditionCursor_{0};
    std::atomic<size_t> noiseTargetSamples_{192000};
    std::atomic<size_t> noiseRecordedSamples_{0};
    std::atomic<bool> noiseSampleReady_{false};
};

} // namespace klara
