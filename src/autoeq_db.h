#pragma once

#include "eq_profile.h"

#include <string>
#include <vector>

namespace audiohub {

struct AutoEqEntry {
    std::string displayName;   // e.g. "Sennheiser HD 600"
    std::string source;        // e.g. "oratory1990"
    std::string relPath;       // URL-encoded path under AutoEq/results/, e.g. "oratory1990/over-ear/Sennheiser%20HD%20600"
    std::string offlineEqText; // Non-empty for built-in offline popular presets
    int priority = 50;
};

class AutoEqDb {
public:
    // Built-in popular gaming & HiFi headphones (works 100% offline!)
    static std::vector<AutoEqEntry> getBuiltinFallbackEntries();

    // Loads cached INDEX.md or fetches 5,000+ AutoEq index (via jsDelivr China-friendly CDN -> GitHub fallback)
    static bool loadOrFetchIndex(std::vector<AutoEqEntry>& outEntries, bool forceOnlineRefresh = false);

    // Reads active Windows default audio playback device name (e.g. "HyperX Cloud II Wireless")
    static std::wstring getDefaultPlaybackDeviceName();

    // Matches a Windows playback device name against AutoEq entries (returns index or -1 if analog/DAC/no match)
    static int detectMatchingHeadphone(const std::wstring& deviceFriendlyName, const std::vector<AutoEqEntry>& entries);

    // Downloads (or uses offline text) ParametricEQ.txt and parses into EqProfile
    static bool fetchProfile(const AutoEqEntry& entry, EqProfile& outNormalEq, std::string& outErr);

    // Auto-derives a Klara FPS Game EQ from ANY headphone's neutral/normal EQ (tightens bass, lifts footsteps 2.5k-4.2k,
    // softens harsh 6.8k gunfire, auto-sets Preamp so Peak gain = -0.1 dB with ZERO clipping!)
    static EqProfile deriveGameEqFromNormal(const EqProfile& normalEq, const std::wstring& gameFileName);

    // Builds clean filesystem-safe profile stem from headphone name (e.g. "HyperX_Cloud_II")
    static std::wstring makeSafeFileStem(const std::string& displayName);
};

} // namespace audiohub
