#include "tray_app.h"
#include "klara_apo_installer.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    // Enable Per-Monitor DPI Awareness V2 for razor-sharp automatic scaling across 1080p / 2K / 4K displays!
    if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
        if (fn) fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    // Handle elevated APO install/uninstall verbs & optional test-version flag
    std::string testVersionOverride;
    bool bypassMutex = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = argv[i];
            if (arg == L"--install-apo" || arg == L"--uninstall-apo") {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                std::wstring target = (i + 1 < argc) ? argv[i + 1] : L"";
                std::wstring log;
                bool ok = (arg == L"--install-apo")
                    ? audiohub::KlaraApoInstaller::performInstallElevated(target, log)
                    : audiohub::KlaraApoInstaller::performUninstallElevated(target.empty() ? L"all" : target, log);
                CoUninitialize();
                LocalFree(argv);
                return ok ? 0 : 1;
            }
            if (arg.rfind(L"--test-version=", 0) == 0) {
                testVersionOverride = audiohub::ConfigStore::wideToUtf8(arg.substr(15));
                bypassMutex = true;
            }
        }
        LocalFree(argv);
    }

    HANDLE mutex = nullptr;
    if (!bypassMutex) {
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\Klara_SingleInstance_Mutex");
        if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            HWND existing = FindWindowW(audiohub::TrayApp::kWindowClassName, nullptr);
            if (existing) {
                ShowWindow(existing, SW_SHOW);
                ShowWindow(existing, SW_RESTORE);
                SetForegroundWindow(existing);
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
        audiohub::TrayApp app(hInstance);
        if (!testVersionOverride.empty()) app.setVersionOverride(testVersionOverride);
        if (app.init(startMinimized)) {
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
