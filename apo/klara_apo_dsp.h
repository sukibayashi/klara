#pragma once

#include "klara_apo_common.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace klara_apo {

enum class FilterType : int {
    PK = 0, // Peaking
    LS,     // Low-Shelf
    HS,     // High-Shelf
    LP,     // Low-Pass
    HP,     // High-Pass
    NO,     // Notch
    BP,     // Band-Pass
    AP      // All-Pass
};

struct RawFilterDef {
    bool enabled = true;
    FilterType type = FilterType::PK;
    double freqHz = 1000.0;
    double gainDb = 0.0;
    double q = 1.0;
};

struct ParsedEqConfig {
    bool bypass = false;
    double preampDb = 0.0;
    int filterCount = 0;
    RawFilterDef filters[kMaxFilters]{};
};

struct BiquadCoeffs {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

struct BiquadBank {
    bool bypass = true;
    double preampLin = 1.0;
    double preampDb = 0.0;
    int filterCount = 0;
    BiquadCoeffs stages[kMaxFilters]{};
};

struct BiquadState {
    double z1 = 0.0;
    double z2 = 0.0;
};

class KlaraEqDsp {
public:
    KlaraEqDsp();

    // Called from LockForProcess / non-RT setup
    void configureFormat(double sampleRate, int channels);

    // Called from background file watcher or LockForProcess (non-RT)
#ifdef _WIN32
    bool loadFromFile(const wchar_t* filePath);
#endif
    bool loadFromUtf8File(const std::string& utf8Path);
    bool loadFromText(const std::string& text);

    // Called from APOProcess (REAL-TIME SAFE: zero locks, zero heap allocs, zero syscalls)
    void process(const float* inBuf, float* outBuf, uint32_t frameCount);
    void resetState();

    // Diagnostics for status heartbeat (non-RT)
    int activeFilterCount() const { return publishedFilterCount_.load(std::memory_order_relaxed); }
    double activePreampDb() const { return publishedPreampDb_.load(std::memory_order_relaxed); }
    bool isBypassed() const { return publishedBypass_.load(std::memory_order_relaxed); }

    static bool parseEqText(const std::string& text, ParsedEqConfig& outCfg);
    static void computeBank(const ParsedEqConfig& cfg, double sampleRate, BiquadBank& outBank);

private:
    static void processBankFrame(const BiquadBank& bank,
                                 BiquadState (&states)[kMaxChannels][kMaxFilters],
                                 const float* inFrame,
                                 float* outFrame,
                                 int channels);

    // Format parameters (set while unlocked)
    double sampleRate_ = 48000.0;
    int channels_ = 2;

    // Parsed config cache (watcher thread / LockForProcess only, guarded by simple spin/lock)
    ParsedEqConfig lastParsed_{};

    // Lock-free triple-buffered handoff from watcher thread -> RT thread
    BiquadBank stagingBanks_[3]{};
    std::atomic<int> stagingWriteIdx_{0};
    std::atomic<int> publishedSlot_{0};
    std::atomic<uint64_t> publishedSeq_{0};

    // RT thread private state (never touched outside APOProcess / LockForProcess / Reset)
    uint64_t rtSeq_ = 0;
    BiquadBank currBank_{};
    BiquadBank prevBank_{};
    BiquadState currState_[kMaxChannels][kMaxFilters]{};
    BiquadState prevState_[kMaxChannels][kMaxFilters]{};
    int xfadeTotal_ = 0;
    int xfadePos_ = 0;

    std::atomic<int> publishedFilterCount_{0};
    std::atomic<double> publishedPreampDb_{0.0};
    std::atomic<bool> publishedBypass_{true};
};

} // namespace klara_apo
