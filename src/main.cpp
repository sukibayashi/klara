#include "tray_app.h"
#include "klara_apo_installer.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include <filesystem>
#include <string>

namespace {

void closeOtherKlaraInstances() {
    if (HWND existing = FindWindowW(klara::TrayApp::kWindowClassName, nullptr)) {
        PostMessageW(existing, WM_COMMAND, 3202, 0); // IDM_EXIT (forces clean Bypass restore)
        for (int i = 0; i < 20; ++i) {
            if (!FindWindowW(klara::TrayApp::kWindowClassName, nullptr)) break;
            Sleep(100);
        }
    }
    const DWORD selfPid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID != selfPid && _wcsicmp(pe.szExeFile, L"Klara.exe") == 0) {
                HANDLE hProc = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (hProc) {
                    TerminateProcess(hProc, 0);
                    WaitForSingleObject(hProc, 1500);
                    CloseHandle(hProc);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

void cleanupUserStartupAndConfig() {
    klara::ConfigStore::setAutoRunEnabled(false);
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(appData) / L"Klara", ec);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    // Enable Per-Monitor DPI Awareness V2 for razor-sharp automatic scaling across 1080p / 2K / 4K displays!
    if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
        if (fn) fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    // Handle elevated engine install/uninstall verbs & optional test-version flag
    std::string testVersionOverride;
    std::wstring exportShotsDir;
    bool bypassMutex = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if (arg == L"--uninstall-all") {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                closeOtherKlaraInstances();
                std::wstring log;
                bool ok = klara::KlaraApoInstaller::performUninstallElevated(L"all", log, true);
                cleanupUserStartupAndConfig();
                CoUninitialize();
                LocalFree(argv);
                return ok ? 0 : 1;
            }
            if (arg == L"--install-engine" || arg == L"--uninstall-engine" ||
                arg == L"--install-apo" || arg == L"--uninstall-apo") {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                std::wstring target = (i + 1 < argc) ? argv[i + 1] : L"";
                std::wstring log;
                const bool isInstall = (arg == L"--install-engine" || arg == L"--install-apo");
                bool ok = isInstall
                    ? klara::KlaraApoInstaller::performInstallElevated(target, log)
                    : klara::KlaraApoInstaller::performUninstallElevated(target.empty() ? L"all" : target, log, false);
                CoUninitialize();
                LocalFree(argv);
                return ok ? 0 : 1;
            }
            if (arg.rfind(L"--test-version=", 0) == 0) {
                testVersionOverride = klara::ConfigStore::wideToUtf8(arg.substr(15));
                bypassMutex = true;
            }
            if (arg.rfind(L"--export-shots=", 0) == 0) {
                exportShotsDir = arg.substr(15);
                bypassMutex = true;
            }
        }
        LocalFree(argv);
    }

    HANDLE mutex = nullptr;
    if (!bypassMutex) {
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\Klara_SingleInstance_Mutex");
        if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND existing = FindWindowW(klara::TrayApp::kWindowClassName, nullptr);
            if (existing) {
                // Invoke TrayApp's flicker-free showFromTray() via IDM_OPEN_WINDOW instead of raw ShowWindow!
                PostMessageW(existing, WM_COMMAND, 3001, 0);
            }
            CloseHandle(mutex);
            return 0;
        }
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    bool startMinimized = false;
    if (lpCmdLine && std::wstring(lpCmdLine).find(L"--minimized") != std::wstring::npos) {
        startMinimized = true;
    }

    int exitCode = 0;
    {
        klara::TrayApp app(hInstance);
        if (!testVersionOverride.empty()) app.setVersionOverride(testVersionOverride);
        if (!exportShotsDir.empty()) {
            if (app.init(true, true)) {
                exitCode = app.exportLocalizedScreenshots(exportShotsDir) ? 0 : 1;
            } else {
                exitCode = 1;
            }
        } else if (app.init(startMinimized)) {
            exitCode = app.runMessageLoop();
        }
    }

    CoUninitialize();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return exitCode;
}
