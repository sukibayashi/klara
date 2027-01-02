#pragma once

#include "app_config.h"

#include <string>
#include <vector>

namespace klara {

enum class EqBackendKind {
    None = 0,
    KlaraApo = 1,       // Standalone KlaraAPO.dll (C:\ProgramData\Klara\live_eq.txt)
    EqualizerApo = 2    // Legacy fallback if KlaraAPO is not yet installed
};

class EqEngine {
public:
    EqEngine(std::wstring localProfilesDir = {},
             std::wstring eapoConfigDir = L"C:\\Program Files\\EqualizerAPO\\config");

    void setDirectories(const std::wstring& localProfilesDir, const std::wstring& eapoConfigDir);
    const std::wstring& localProfilesDir() const { return localProfilesDir_; }
    const std::wstring& eapoConfigDir() const { return eapoConfigDir_; }

    // Detect active backend: prefers standalone KlaraAPO.dll, falls back to Equalizer APO if present
    EqBackendKind activeBackend() const;
    bool isKlaraApoReady() const;
    bool isEapoAvailable() const;

    // Scans ONLY our local eq_profiles folder
    std::vector<std::wstring> listLocalProfileFiles() const;

    // Writes the selected local EQ file contents to active backend (KlaraAPO live_eq.txt or EAPO config.txt)
    bool applyLocalProfile(const std::wstring& localFileName, AppLang lang, std::wstring& outError, bool forceWrite = false);

    // Live-applies unsaved EQ text content directly for real-time auditioning
    bool applyLiveContent(const std::wstring& labelName, const std::string& contentUtf8, AppLang lang, std::wstring& outError);

    // Bypasses EQ -> 100% bit-transparent raw headphone/speaker sound
    bool applyBypass(AppLang lang, std::wstring& outError, bool forceWrite = false);

    const std::wstring& lastAppliedProfile() const { return lastApplied_; }
    void clearCache() { lastApplied_.clear(); }

private:
    bool writeTargetPayload(const std::string& payloadUtf8, AppLang lang, std::wstring& outError) const;
    void ensureEapoBackupOnce() const;

    std::wstring localProfilesDir_;
    std::wstring eapoConfigDir_;
    std::wstring lastApplied_;
};

} // namespace klara
