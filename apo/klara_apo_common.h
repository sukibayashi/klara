#pragma once

#include <windows.h>

namespace klara_apo {

// Unique COM CLSID for Klara Parametric EQ Endpoint APO (EFX)
// {A7C4E912-3D6B-4F81-9E2A-7B15D8C34E01}
inline constexpr CLSID CLSID_KlaraAPO = {
    0xA7C4E912, 0x3D6B, 0x4F81, {0x9E, 0x2A, 0x7B, 0x15, 0xD8, 0xC3, 0x4E, 0x01}
};

inline constexpr const wchar_t* kClsidStr = L"{A7C4E912-3D6B-4F81-9E2A-7B15D8C34E01}";
inline constexpr const wchar_t* kFriendlyName = L"Klara Parametric EQ APO";
inline constexpr const wchar_t* kCopyright = L"Copyright (C) 2026 Klara Audio";

inline constexpr const wchar_t* kProgramDataDir = L"C:\\ProgramData\\Klara";
inline constexpr const wchar_t* kInstalledDllPath = L"C:\\ProgramData\\Klara\\KlaraAPO.dll";
inline constexpr const wchar_t* kLiveEqPath = L"C:\\ProgramData\\Klara\\live_eq.txt";
inline constexpr const wchar_t* kStatusPath = L"C:\\ProgramData\\Klara\\apo_status.txt";
inline constexpr const wchar_t* kBackupDir = L"C:\\ProgramData\\Klara\\backups";

// AUDIO_SIGNALPROCESSINGMODE_DEFAULT
inline constexpr const wchar_t* kModeDefaultGuid = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}";

// Known Equalizer APO CLSIDs (so installer cleanly replaces them without conflicting legacy LFX/GFX)
inline constexpr const wchar_t* kEapoPreMixClsid  = L"{EACD2258-FCAC-4FF4-B36D-419E924A6D79}";
inline constexpr const wchar_t* kEapoPostMixClsid = L"{EC1CC9CE-FAED-4822-828A-82A81A6F018F}";

inline constexpr int kMaxFilters = 32;
inline constexpr int kMaxChannels = 16;

} // namespace klara_apo
