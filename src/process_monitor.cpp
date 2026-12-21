#include "process_monitor.h"
#include "app_config.h"

#include <windows.h>
#include <tlhelp32.h>
#include <dwmapi.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace audiohub {

namespace {

std::unordered_map<DWORD, std::wstring> buildPidToExeMap() {
    std::unordered_map<DWORD, std::wstring> map;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return map;
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            map.emplace(pe.th32ProcessID, ConfigStore::toLower(pe.szExeFile));
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return map;
}

bool isWindowCloaked(HWND hwnd) {
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
        return cloaked != FALSE;
    }
    return false;
}

} // namespace

std::wstring ProcessMonitor::findRunningGame(const std::vector<std::wstring>& watchedGames) {
    if (watchedGames.empty()) {
        return {};
    }

    std::unordered_set<std::wstring> watched;
    watched.reserve(watchedGames.size());
    for (const auto& g : watchedGames) {
        watched.insert(ConfigStore::toLower(g));
    }

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return {};
    }

    std::wstring matched;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            std::wstring exe = ConfigStore::toLower(pe.szExeFile);
            if (watched.count(exe)) {
                matched = std::move(exe);
                break;
            }
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return matched;
}

std::vector<RunningWindowEntry> ProcessMonitor::listVisibleWindows() {
    struct EnumCtx {
        std::unordered_map<DWORD, std::wstring> pidMap;
        DWORD selfPid;
        std::vector<RunningWindowEntry> results;
        std::unordered_set<std::wstring> seenExe;
    };

    EnumCtx ctx{buildPidToExeMap(), GetCurrentProcessId(), {}, {}};

    EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* c = reinterpret_cast<EnumCtx*>(lParam);
        if (!IsWindowVisible(hwnd)) return TRUE;
        if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
        if (isWindowCloaked(hwnd)) return TRUE;

        LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (exStyle & WS_EX_TOOLWINDOW) return TRUE;

        int titleLen = GetWindowTextLengthW(hwnd);
        if (titleLen <= 0) return TRUE;

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0 || pid == c->selfPid) return TRUE;

        auto it = c->pidMap.find(pid);
        if (it == c->pidMap.end()) return TRUE;

        const std::wstring& exe = it->second;
        // Skip Windows shell / system host processes
        if (exe == L"explorer.exe" || exe == L"applicationframehost.exe" ||
            exe == L"textinputhost.exe" || exe == L"shellexperiencehost.exe" ||
            exe == L"searchhost.exe" || exe == L"startmenuexperiencehost.exe") {
            return TRUE;
        }

        std::wstring title(static_cast<size_t>(titleLen), L'\0');
        GetWindowTextW(hwnd, title.data(), titleLen + 1);

        // Deduplicate by exe name so each running app appears cleanly once
        if (c->seenExe.insert(exe).second) {
            c->results.push_back(RunningWindowEntry{std::move(title), exe, pid, reinterpret_cast<void*>(hwnd)});
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    std::sort(ctx.results.begin(), ctx.results.end(), [](const RunningWindowEntry& a, const RunningWindowEntry& b) {
        return a.processName < b.processName;
    });
    return ctx.results;
}

} // namespace audiohub
