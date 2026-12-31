#pragma once

#include <windows.h>

#include <atomic>
#include <string>

namespace klara {

struct UpdateReleaseInfo {
    bool hasUpdate = false;
    std::string latestVersion;   // e.g. "1.4.0"
    std::string tagName;         // e.g. "v1.4.0"
    std::string releaseUrl;      // GitHub HTML release page
    std::string exeDownloadUrl;  // Direct Klara.exe asset URL (may be empty if no asset uploaded)
    std::string releaseNotes;    // Release body summary (UTF-8)
};

class AppUpdater {
public:
    static constexpr const char* kCurrentVersion = "1.4.6";
    static constexpr const wchar_t* kGithubRepoUrl = L"https://github.com/sukibayashi/klara";
    static constexpr const wchar_t* kKofiUrl = L"https://ko-fi.com/panpanda318";
    static constexpr const wchar_t* kAfdianUrl = L"https://ifdian.net/a/panpanda318";

    // Compares semantic version "1.4.0" vs "1.3.9" -> returns >0 if a > b
    static int compareVersions(const std::string& a, const std::string& b);

    // Blocking HTTPS GET via Windows WinHTTP (call from background thread!)
    static bool httpGetToString(const std::wstring& url, std::string& outBody, DWORD timeoutMs = 8000);

    // Checks GitHub Latest Release against currentVersion
    static bool checkLatestRelease(const std::string& currentVersion, UpdateReleaseInfo& outInfo);

    // Streams HTTPS file download to disk with live progress [0..1] and validates PE 'MZ' header
    static bool downloadExeWithProgress(const std::wstring& url,
                                        const std::wstring& destPath,
                                        std::atomic<float>& progress01,
                                        std::atomic<bool>& cancelFlag,
                                        std::wstring& outErr);

    // Spawns hidden helper process that waits for currentPid to exit, replaces Klara.exe, and restarts!
    static bool launchRestartAndApplyUpdate(const std::wstring& downloadedExePath, DWORD currentPid);
};

} // namespace klara
