#include "eq_engine.h"
#include "app_config.h"
#include "../apo/klara_apo_common.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace klara {

namespace fs = std::filesystem;

namespace {

constexpr const wchar_t* kBypassSentinel = L"__BYPASS__";

bool atomicWriteFile(const fs::path& targetPath, const std::string& content) {
    fs::path tmpPath = targetPath;
    tmpPath += L".tmp";
    {
        HANDLE hTmp = CreateFileW(
            tmpPath.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hTmp == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        BOOL ok = WriteFile(hTmp, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
        FlushFileBuffers(hTmp);
        CloseHandle(hTmp);
        if (!ok || written != content.size()) return false;
    }
    // Retry atomic MoveFileExW up to 8 times (handles brief audiodg.exe / AV file touch without EVER truncating!)
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (MoveFileExW(tmpPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        Sleep(10);
    }
    // Fallback direct write with full sharing flags + single WriteFile call
    std::error_code ec;
    fs::remove(tmpPath, ec);
    HANDLE hDst = CreateFileW(
        targetPath.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hDst == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(hDst, content.data(), static_cast<DWORD>(content.size()), &written, nullptr);
    FlushFileBuffers(hDst);
    CloseHandle(hDst);
    return (ok != FALSE) && (written == content.size());
}

} // namespace

EqEngine::EqEngine(std::wstring localProfilesDir, std::wstring eapoConfigDir)
    : localProfilesDir_(std::move(localProfilesDir)),
      eapoConfigDir_(std::move(eapoConfigDir)) {}

void EqEngine::setDirectories(const std::wstring& localProfilesDir, const std::wstring& eapoConfigDir) {
    localProfilesDir_ = localProfilesDir;
    eapoConfigDir_ = eapoConfigDir;
    lastApplied_.clear();
}

bool EqEngine::isKlaraApoReady() const {
    std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kClsidStr + L"\\InprocServer32";
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, clsidKey.c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    RegCloseKey(hKey);
    std::error_code ec;
    const bool dllPresent = fs::exists(klara_apo::kInstalledDllPath, ec) ||
                            fs::exists(klara_apo::kLegacyInstalledDllPath, ec);
    return dllPresent && fs::is_directory(klara_apo::kProgramDataDir, ec);
}

bool EqEngine::isEapoAvailable() const {
    std::error_code ec;
    return fs::is_directory(fs::path(eapoConfigDir_), ec);
}

EqBackendKind EqEngine::activeBackend() const {
    if (isKlaraApoReady()) return EqBackendKind::KlaraApo;
    if (isEapoAvailable()) return EqBackendKind::EqualizerApo;
    return EqBackendKind::None;
}

std::vector<std::wstring> EqEngine::listLocalProfileFiles() const {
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

    auto canonicalRank = [](const std::wstring& fname) -> int {
        const std::wstring low = ConfigStore::toLower(fname);
        if (low == L"klara_normal.txt")         return 0;
        if (low == L"klara_normal_beat.txt")    return 1;
        if (low == L"klara_game_balanced.txt")  return 2;
        if (low == L"klara_game_footstep.txt")  return 3;
        if (low == L"klara_game_apex.txt")      return 4;
        if (low == L"klara_game_overwatch.txt") return 5;
        return 100;
    };
    std::sort(profiles.begin(), profiles.end(), [&](const std::wstring& a, const std::wstring& b) {
        int ra = canonicalRank(a), rb = canonicalRank(b);
        if (ra != rb) return ra < rb;
        return ConfigStore::toLower(a) < ConfigStore::toLower(b);
    });
    return profiles;
}

void EqEngine::ensureEapoBackupOnce() const {
    fs::path cfgPath = fs::path(eapoConfigDir_) / L"config.txt";
    fs::path bakPath = fs::path(eapoConfigDir_) / L"config.txt.klara_backup";
    std::error_code ec;
    if (fs::exists(cfgPath, ec) && !fs::exists(bakPath, ec)) {
        fs::copy_file(cfgPath, bakPath, fs::copy_options::none, ec);
    }
}

bool EqEngine::writeTargetPayload(const std::string& payloadUtf8, bool isEnglish, std::wstring& outError) const {
    const EqBackendKind backend = activeBackend();
    if (backend == EqBackendKind::KlaraApo) {
        if (!atomicWriteFile(klara_apo::kLiveEqPath, payloadUtf8)) {
            outError = isEnglish
                ? L"Failed to write Klara Engine live_eq.txt (reinstall Klara Engine to repair permissions)."
                : L"无法写入 Klara 音频引擎实时配置 live_eq.txt（请重装 Klara 音频引擎修复权限）。";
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
        ? L"Klara Engine is not installed yet. Click 'Install Klara Engine' to enable system EQ."
        : L"尚未安装 Klara 音频引擎，请点击左上角「安装 Klara 引擎」一键启用。";
    return false;
}

bool EqEngine::applyBypass(bool isEnglish, std::wstring& outError, bool forceWrite) {
    if (!forceWrite && lastApplied_ == kBypassSentinel) {
        return true;
    }
    const std::string payload = "# Managed by Klara (EQ Bypassed - Raw Audio)\r\nBypass: ON\r\n";
    if (!writeTargetPayload(payload, isEnglish, outError)) {
        return false;
    }
    lastApplied_ = kBypassSentinel;
    return true;
}

bool EqEngine::applyLocalProfile(const std::wstring& localFileName, bool isEnglish, std::wstring& outError, bool forceWrite) {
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

bool EqEngine::applyLiveContent(const std::wstring& labelName, const std::string& contentUtf8, bool isEnglish, std::wstring& outError) {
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

} // namespace klara
