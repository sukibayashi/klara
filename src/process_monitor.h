#pragma once

#include <string>
#include <vector>

namespace audiohub {

struct RunningWindowEntry {
    std::wstring windowTitle;
    std::wstring processName; // lowercase .exe filename
    unsigned long pid = 0;
    void* windowHandle = nullptr; // HWND for anti-cheat-safe WM_GETICON icon lookup
};

class ProcessMonitor {
public:
    // Anti-cheat-safe check (uses CreateToolhelp32Snapshot only; never calls OpenProcess on games).
    // Returns the first matching game process name (lowercase), or empty string if none running.
    static std::wstring findRunningGame(const std::vector<std::wstring>& watchedGames);

    // Lists currently visible user windows along with their .exe process name for 1-click adding.
    static std::vector<RunningWindowEntry> listVisibleWindows();
};

} // namespace audiohub
