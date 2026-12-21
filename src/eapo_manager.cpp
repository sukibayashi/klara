#include "eapo_manager.h"
#include "app_config.h"
#include "../apo/klara_apo_common.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace audiohub {

namespace fs = std::filesystem;

namespace {

constexpr const wchar_t* kBypassSentinel = L"__BYPASS__";

bool atomicWriteFile(const fs::path& targetPath, const std::string& content) {
    fs::path tmpPath = targetPath;
    tmpPath += L".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out.good()) return false;
    }
    if (MoveFileExW(tmpPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    // Fallback direct write if atomic rename denied
    std::error_code ec;
    fs::remove(tmpPath, ec);
    std::ofstream direct(targetPath, std::ios::binary | std::ios::trunc);
    if (!direct.is_open()) return false;
    direct.write(content.data(), static_cast<std::streamsize>(content.size()));
    direct.flush();
    return direct.good();
}

} // namespace

EapoManager::EapoManager(std::wstring localProfilesDir, std::wstring eapoConfigDir)
    : localProfilesDir_(std::move(localProfilesDir)),
      eapoConfigDir_(std::move(eapoConfigDir)) {}

void EapoManager::setDirectories(const std::wstring& localProfilesDir, const std::wstring& eapoConfigDir) {
    localProfilesDir_ = localProfilesDir;
    eapoConfigDir_ = eapoConfigDir;
    lastApplied_.clear();
}

bool EapoManager::isKlaraApoReady() const {
    std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kClsidStr + L"\\InprocServer32";
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, clsidKey.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    RegCloseKey(hKey);
    std::error_code ec;
    return fs::exists(klara_apo::kInstalledDllPath, ec) && fs::is_directory(klara_apo::kProgramDataDir, ec);
}

bool EapoManager::isEapoAvailable() const {
    std::error_code ec;
    return fs::is_directory(fs::path(eapoConfigDir_), ec);
}

EqBackendKind EapoManager::activeBackend() const {
    if (isKlaraApoReady()) return EqBackendKind::KlaraApo;
    if (isEapoAvailable()) return EqBackendKind::EqualizerApo;
    return EqBackendKind::None;
}

std::vector<std::wstring> EapoManager::listLocalProfileFiles() const {
    std::vector<std::wstring> profiles;
    std::error_code ec;
    if (localProfilesDir_.empty() || !fs::is_directory(fs::path(localProfilesDir_), ec)) {
        return profiles;
    }

    for (const auto& entry : fs::directory_iterator(fs::path(localProfilesDir_), ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::wstring ext = ConfigStore::toLower(entry.path().extension().wstring());
        if (ext == L".txt") {
            profiles.push_back(entry.path().filename().wstring());
        }
    }

    std::sort(profiles.begin(), profiles.end(), [](const std::wstring& a, const std::wstring& b) {
        return ConfigStore::toLower(a) < ConfigStore::toLower(b);
    });
    return profiles;
}

void EapoManager::ensureEapoBackupOnce() const {
    fs::path cfgPath = fs::path(eapoConfigDir_) / L"config.txt";
    fs::path bakPath = fs::path(eapoConfigDir_) / L"config.txt.audiohub_backup";
    std::error_code ec;
    if (fs::exists(cfgPath, ec) && !fs::exists(bakPath, ec)) {
        fs::copy_file(cfgPath, bakPath, fs::copy_options::none, ec);
    }
}

bool EapoManager::writeTargetPayload(const std::string& payloadUtf8, bool isEnglish, std::wstring& outError) const {
    const EqBackendKind backend = activeBackend();
    if (backend == EqBackendKind::KlaraApo) {
        if (!atomicWriteFile(klara_apo::kLiveEqPath, payloadUtf8)) {
            outError = isEnglish
                ? L"Failed to write KlaraAPO live_eq.txt (reinstall KlaraAPO to repair permissions)."
                : L"无法写入 KlaraAPO 实时配置 live_eq.txt（请重新安装 KlaraAPO 修复目录权限）。";
            return false;
        }
        return true;
    }

    if (backend == EqBackendKind::EqualizerApo) {
        ensureEapoBackupOnce();
        fs::path cfgPath = fs::path(eapoConfigDir_) / L"config.txt";
        std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            outError = isEnglish
                ? L"Failed to write Equalizer APO config.txt (check permissions)."
                : L"无法写入 Equalizer APO config.txt（请检查权限）。";
            return false;
        }
        out.write(payloadUtf8.data(), static_cast<std::streamsize>(payloadUtf8.size()));
        out.flush();
        if (!out.good()) {
            outError = isEnglish
                ? L"Write error on Equalizer APO config.txt."
                : L"写入 Equalizer APO config.txt 失败。";
            return false;
        }
        return true;
    }

    outError = isEnglish
        ? L"KlaraAPO not installed yet. Click 'KlaraAPO Engine' to install on your headphones."
        : L"尚未安装 KlaraAPO 独立引擎，请点击「KlaraAPO 引擎」一键安装到耳机。";
    return false;
}

bool EapoManager::applyBypass(bool isEnglish, std::wstring& outError) {
    if (lastApplied_ == kBypassSentinel) {
        return true;
    }
    const std::string payload = "# Managed by Klara (EQ Bypassed - Raw Headphone Audio)\r\nBypass: ON\r\n";
    if (!writeTargetPayload(payload, isEnglish, outError)) {
        return false;
    }
    lastApplied_ = kBypassSentinel;
    return true;
}

bool EapoManager::applyLocalProfile(const std::wstring& localFileName, bool isEnglish, std::wstring& outError, bool forceWrite) {
    if (localFileName.empty()) {
        outError = isEnglish ? L"No EQ profile selected." : L"尚未选择 EQ 配置文件。";
        return false;
    }

    if (!forceWrite && ConfigStore::toLower(localFileName) == ConfigStore::toLower(lastApplied_)) {
        return true;
    }

    fs::path srcPath = fs::path(localProfilesDir_) / localFileName;
    std::ifstream in(srcPath, std::ios::binary);
    if (!in.is_open()) {
        outError = isEnglish
            ? (L"Cannot read local EQ file: " + localFileName)
            : (L"无法读取本地 EQ 文件: " + localFileName);
        return false;
    }
    std::ostringstream ss;
    ss << "# Managed by Klara (Local EQ: " << ConfigStore::wideToUtf8(localFileName) << ")\r\n";
    ss << in.rdbuf();
    std::string payload = ss.str();
    if (!payload.empty() && payload.back() != '\n') payload += "\r\n";

    if (!writeTargetPayload(payload, isEnglish, outError)) {
        return false;
    }
    lastApplied_ = localFileName;
    return true;
}

bool EapoManager::applyLiveContent(const std::wstring& labelName, const std::string& contentUtf8, bool isEnglish, std::wstring& outError) {
    std::ostringstream ss;
    ss << "# Managed by Klara (Live Preview: " << ConfigStore::wideToUtf8(labelName) << ")\r\n";
    ss << contentUtf8;
    std::string payload = ss.str();
    if (!payload.empty() && payload.back() != '\n') payload += "\r\n";

    if (!writeTargetPayload(payload, isEnglish, outError)) {
        return false;
    }
    lastApplied_ = L"__LIVE__";
    return true;
}

} // namespace audiohub
