#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

namespace klara_apo {

#ifdef _WIN32
// Post-Mix / EFX EQ Processing APO CLSID
// {A7C4E912-3D6B-4F81-9E2A-7B15D8C34E01}
inline constexpr CLSID CLSID_KlaraAPO = {
    0xA7C4E912, 0x3D6B, 0x4F81, {0x9E, 0x2A, 0x7B, 0x15, 0xD8, 0xC3, 0x4E, 0x01}
};

// Pre-Mix (LFX) Bit-Transparent Pass-Through Companion CLSID
// Paired with CLSID_KlaraAPO (,2) on USB/WDM audio endpoints so Windows Audio Engine
// activates the LFX+GFX pair reliably across all audio drivers.
// {A7C4E912-3D6B-4F81-9E2A-7B15D8C34E02}
inline constexpr CLSID CLSID_KlaraAPO_PreMix = {
    0xA7C4E912, 0x3D6B, 0x4F81, {0x9E, 0x2A, 0x7B, 0x15, 0xD8, 0xC3, 0x4E, 0x02}
};

inline constexpr const wchar_t* kClsidStr       = L"{A7C4E912-3D6B-4F81-9E2A-7B15D8C34E01}";
inline constexpr const wchar_t* kPreMixClsidStr = L"{A7C4E912-3D6B-4F81-9E2A-7B15D8C34E02}";
inline constexpr const wchar_t* kFriendlyName       = L"Klara Audio Engine";
inline constexpr const wchar_t* kPreMixFriendlyName = L"Klara Pre-Mix Engine";
inline constexpr const wchar_t* kCopyright          = L"Copyright (C) 2026 Klara Audio";

// CRITICAL: DLL MUST live in trusted read-only Program Files directory
// so Windows 10/11 audiodg.exe accepts and loads it!
inline constexpr const wchar_t* kInstallDir             = L"C:\\Program Files\\Klara";
inline constexpr const wchar_t* kInstalledDllPath       = L"C:\\Program Files\\Klara\\KlaraEngine.dll";
inline constexpr const wchar_t* kLegacyInstalledDllPath = L"C:\\Program Files\\Klara\\KlaraAPO.dll";

// Non-executable runtime config / heartbeat / backups live in ProgramData\Klara (writable by Users + LOCAL SERVICE)
inline constexpr const wchar_t* kProgramDataDir = L"C:\\ProgramData\\Klara";
inline constexpr const wchar_t* kLiveEqPath     = L"C:\\ProgramData\\Klara\\live_eq.txt";
inline constexpr const wchar_t* kStatusPath     = L"C:\\ProgramData\\Klara\\apo_status.txt";
inline constexpr const wchar_t* kDebugLogPath   = L"C:\\ProgramData\\Klara\\apo_debug.log";
inline constexpr const wchar_t* kBackupDir      = L"C:\\ProgramData\\Klara\\backups";

// AUDIO_SIGNALPROCESSINGMODE_DEFAULT
inline constexpr const wchar_t* kModeDefaultGuid = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}";

// Known third-party APO CLSIDs for safe coexistence detection
inline constexpr const wchar_t* kEapoPreMixClsid  = L"{EACD2258-FCAC-4FF4-B36D-419E924A6D79}";
inline constexpr const wchar_t* kEapoPostMixClsid = L"{EC1CC9CE-FAED-4822-828A-82A81A6F018F}";

#endif

inline constexpr int kMaxFilters = 32;
inline constexpr int kMaxChannels = 16;

} // namespace klara_apo
