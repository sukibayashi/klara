#include "eapo_manager.h"
#include "app_config.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace audiohub {

namespace fs = std::filesystem;

namespace {
constexpr const wchar_t* kBypassSentinel = L"__BYPASS__";
}

EapoManager::EapoManager(std::wstring localProfilesDir, std::wstring eapoConfigDir)
    : localProfilesDir_(std::move(localProfilesDir)),
      eapoConfigDir_(std::move(eapoConfigDir)) {}

void EapoManager::setDirectories(const std::wstring& localProfilesDir, const std::wstring& eapoConfigDir) {
    localProfilesDir_ = localProfilesDir;
    eapoConfigDir_ = eapoConfigDir;
    lastApplied_.clear();
}

bool EapoManager::isEapoAvailable() const {
    std::error_code ec;
    return fs::is_directory(fs::path(eapoConfigDir_), ec);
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

void EapoManager::ensureBackupOnce() const {
    fs::path cfgPath = fs::path(eapoConfigDir_) / L"config.txt";
    fs::path bakPath = fs::path(eapoConfigDir_) / L"config.txt.audiohub_backup";
    std::error_code ec;
    if (fs::exists(cfgPath, ec) && !fs::exists(bakPath, ec)) {
        fs::copy_file(cfgPath, bakPath, fs::copy_options::none, ec);
    }
}

bool EapoManager::applyBypass(bool isEnglish, std::wstring& outError) {
    if (lastApplied_ == kBypassSentinel) {
        return true;
    }
    if (!isEapoAvailable()) {
        outError = isEnglish
            ? (L"Equalizer APO folder not found: " + eapoConfigDir_)
            : (L"找不到 Equalizer APO 配置目录: " + eapoConfigDir_);
        return false;
    }

    ensureBackupOnce();

    fs::path cfgPath = fs::path(eapoConfigDir_) / L"config.txt";
    std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = isEnglish
            ? L"Failed to write Equalizer APO config.txt (check permissions)."
            : L"无法写入 Equalizer APO config.txt（请检查权限）。";
        return false;
    }

    out << "# Managed by Klara (EQ Bypassed - Raw Headphone Audio)\r\n";
    out.flush();
    if (!out.good()) {
        outError = isEnglish
            ? L"Write error on Equalizer APO config.txt."
            : L"写入 Equalizer APO config.txt 失败。";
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
    ss << in.rdbuf();
    std::string eqContent = ss.str();

    if (!isEapoAvailable()) {
        outError = isEnglish
            ? (L"Equalizer APO folder not found: " + eapoConfigDir_)
            : (L"找不到 Equalizer APO 配置目录: " + eapoConfigDir_);
        return false;
    }

    ensureBackupOnce();

    fs::path cfgPath = fs::path(eapoConfigDir_) / L"config.txt";
    std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = isEnglish
            ? L"Failed to write Equalizer APO config.txt (check permissions)."
            : L"无法写入 Equalizer APO config.txt（请检查权限）。";
        return false;
    }

    out << "# Managed by Klara (Local EQ: " << ConfigStore::wideToUtf8(localFileName) << ")\r\n";
    out << eqContent;
    if (!eqContent.empty() && eqContent.back() != '\n') {
        out << "\r\n";
    }
    out.flush();

    if (!out.good()) {
        outError = isEnglish
            ? L"Write error on Equalizer APO config.txt."
            : L"写入 Equalizer APO config.txt 失败。";
        return false;
    }

    lastApplied_ = localFileName;
    return true;
}

bool EapoManager::applyLiveContent(const std::wstring& labelName, const std::string& contentUtf8, bool isEnglish, std::wstring& outError) {
    if (!isEapoAvailable()) {
        outError = isEnglish
            ? (L"Equalizer APO folder not found: " + eapoConfigDir_)
            : (L"找不到 Equalizer APO 配置目录: " + eapoConfigDir_);
        return false;
    }

    ensureBackupOnce();

    fs::path cfgPath = fs::path(eapoConfigDir_) / L"config.txt";
    std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = isEnglish
            ? L"Failed to write Equalizer APO config.txt."
            : L"无法写入 Equalizer APO config.txt。";
        return false;
    }

    out << "# Managed by Klara (Live Preview: " << ConfigStore::wideToUtf8(labelName) << ")\r\n";
    out << contentUtf8;
    if (!contentUtf8.empty() && contentUtf8.back() != '\n') {
        out << "\r\n";
    }
    out.flush();

    if (!out.good()) {
        outError = isEnglish ? L"Write error on Equalizer APO config.txt." : L"写入 Equalizer APO 失败。";
        return false;
    }

    lastApplied_ = L"__LIVE__";
    return true;
}

} // namespace audiohub
