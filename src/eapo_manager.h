#pragma once

#include <string>
#include <vector>

namespace audiohub {

class EapoManager {
public:
    EapoManager(std::wstring localProfilesDir = {},
                std::wstring eapoConfigDir = L"C:\\Program Files\\EqualizerAPO\\config");

    void setDirectories(const std::wstring& localProfilesDir, const std::wstring& eapoConfigDir);
    const std::wstring& localProfilesDir() const { return localProfilesDir_; }
    const std::wstring& eapoConfigDir() const { return eapoConfigDir_; }

    bool isEapoAvailable() const;

    // Scans ONLY our local eq_profiles folder
    std::vector<std::wstring> listLocalProfileFiles() const;

    // Writes the selected local EQ file contents into Equalizer APO's config.txt
    bool applyLocalProfile(const std::wstring& localFileName, bool isEnglish, std::wstring& outError, bool forceWrite = false);

    // Live-applies unsaved EQ text content directly to Equalizer APO for real-time auditioning
    bool applyLiveContent(const std::wstring& labelName, const std::string& contentUtf8, bool isEnglish, std::wstring& outError);

    // Clears Equalizer APO's config.txt to pure comment -> 100% raw headphone sound (Bypass)
    bool applyBypass(bool isEnglish, std::wstring& outError);

    const std::wstring& lastAppliedProfile() const { return lastApplied_; }

private:
    void ensureBackupOnce() const;

    std::wstring localProfilesDir_;
    std::wstring eapoConfigDir_;
    std::wstring lastApplied_;
};

} // namespace audiohub
