#pragma once

#include "eq_profile.h"

#include <array>
#include <atomic>
#include <string>
#include <thread>

namespace klara {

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

    bool startSession(std::string& outErr);
    void stopSession();
    void resetSession();

    void submitResponse(bool heard);
    void replayTone();
    void jumpToBand(int idx);

    bool isRunning() const { return running_.load(std::memory_order_relaxed); }
    bool isFinished() const { return finished_.load(std::memory_order_relaxed); }
    int currentBandIndex() const { return bandIdx_; }
    float currentFreqHz() const { return kBandFreqs[(bandIdx_ >= 0 && bandIdx_ < kNumBands) ? bandIdx_ : 0]; }
    float currentLevelDb() const { return curLevelDb_.load(std::memory_order_relaxed); }
    float progress01() const;

    const std::array<float, kNumBands>& measuredThresholdsDb() const { return thresholdsDb_; }
    bool isMeasurementReliable() const;
    int flooredBandCount() const;

    // Synthesizes a smooth, ear-safe personalized EqProfile (Peak <= -0.2 dB)
    EqProfile buildPersonalizedEq(const std::wstring& fileName) const;

private:
    void audioThreadProc();
    void advanceToNextBand();
    float computeNextBandStartDb(int nextIdx) const;

    std::atomic<bool> running_{false};
    std::atomic<bool> finished_{false};
    std::atomic<float> curFreqHz_{1000.0f};
    std::atomic<float> curLevelDb_{-32.0f};
    std::atomic<int> pulseTrigger_{0};
    std::thread audioThread_;

    int bandIdx_ = 0;
    int bandTrials_ = 0;
    int confirmStage_ = 0; // 0 = descending/first recovery, 1 = +/-2dB precision lock
    bool hadMiss_ = false;
    bool hadHit_ = false;
    float lowestHeardDb_ = -32.0f;
    std::array<float, kNumBands> thresholdsDb_{-56.0f, -60.0f, -64.0f, -66.0f, -64.0f, -56.0f};
    std::array<bool, kNumBands> bandFloored_{};
    std::array<bool, kNumBands> bandHadReversal_{};
};

} // namespace klara
