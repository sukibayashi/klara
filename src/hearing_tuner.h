#pragma once

#include "eq_profile.h"

#include <array>
#include <atomic>
#include <string>
#include <thread>

namespace audiohub {

// Pure-tone WASAPI personalized hearing tuner (Modified Hughson-Westlake staircase + ISO 226 baseline + Half-Gain smoothing).
// Zero external audio files, zero idle RAM (WASAPI stream opens ONLY while testing and closes immediately on stop!).
class HearingTuner {
public:
    static constexpr int kNumBands = 6;
    static constexpr float kBandFreqs[kNumBands] = {125.0f, 250.0f, 1000.0f, 2500.0f, 5000.0f, 10000.0f};

    HearingTuner();
    ~HearingTuner();

    HearingTuner(const HearingTuner&) = delete;
    HearingTuner& operator=(const HearingTuner&) = delete;

    // Start a fresh 6-band adaptive pure-tone session on the default playback device
    bool startSession(std::string& outErr);
    void stopSession();
    void resetSession();

    // User answers "Heard (Y)" or "Not Heard (N)" for the current tone level
    void submitResponse(bool heard);
    void replayTone();

    bool isRunning() const { return running_.load(std::memory_order_relaxed); }
    bool isFinished() const { return finished_.load(std::memory_order_relaxed); }
    int currentBandIndex() const { return bandIdx_; }
    float currentFreqHz() const { return kBandFreqs[(bandIdx_ >= 0 && bandIdx_ < kNumBands) ? bandIdx_ : 0]; }
    float currentLevelDb() const { return curLevelDb_.load(std::memory_order_relaxed); }
    float progress01() const;

    const std::array<float, kNumBands>& measuredThresholdsDb() const { return thresholdsDb_; }

    // Synthesizes a smooth, ear-safe personalized EqProfile from measured hearing thresholds (Peak <= -0.1 dB)
    EqProfile buildPersonalizedEq(const std::wstring& fileName) const;

private:
    void audioThreadProc();
    void advanceToNextBand();

    std::atomic<bool> running_{false};
    std::atomic<bool> finished_{false};
    std::atomic<float> curFreqHz_{1000.0f};
    std::atomic<float> curLevelDb_{-26.0f};
    std::atomic<int> pulseTrigger_{0};
    std::thread audioThread_;

    // Adaptive staircase state (UI thread only)
    int bandIdx_ = 0;
    int bandTrials_ = 0;
    bool hadMiss_ = false;
    bool hadHit_ = false;
    float lowestHeardDb_ = -26.0f;
    std::array<float, kNumBands> thresholdsDb_{-38.0f, -42.0f, -44.0f, -44.0f, -42.0f, -38.0f};
};

} // namespace audiohub
