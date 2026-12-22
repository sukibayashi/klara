#pragma once

#include <string>
#include <vector>

namespace audiohub {

enum class EqFilterType : int {
    PK = 0, // Peaking
    LS = 1, // Low-Shelf
    HS = 2, // High-Shelf
    LP = 3, // Low-Pass
    HP = 4  // High-Pass
};

struct EqBand {
    bool enabled = true;
    EqFilterType type = EqFilterType::PK;
    float freqHz = 1000.0f; // 20 .. 20000 Hz
    float gainDb = 0.0f;    // -15 .. +15 dB
    float q = 1.0f;         // 0.2 .. 10.0
};

struct EqProfile {
    std::wstring fileName;
    float preampDb = 0.0f;
    std::vector<EqBand> bands;

    static EqProfile makeDefaultFlat(const std::wstring& name = L"new_eq.txt");
    static bool loadFromFile(const std::wstring& fullPath, EqProfile& outProfile);
    bool saveToFile(const std::wstring& fullPath) const;

    // Exact Audio EQ Cookbook biquad frequency response magnitude (dB) at freqHz (@ 48 kHz)
    static float bandMagnitudeDb(const EqBand& band, float freqHz);
    float totalMagnitudeDb(float freqHz, bool includePreamp = false) const;
    // Maximum response across 20..20000 Hz including Preamp (matches Equalizer APO's Peak gain!)
    float peakGainDb() const;

    static const char* filterTypeCode(EqFilterType t);
    static EqFilterType parseFilterType(const std::string& token);
};

} // namespace audiohub
