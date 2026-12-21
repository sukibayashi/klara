#include "tray_app.h"
#include "klara_apo_installer.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    // Handle elevated APO install/uninstall verbs BEFORE single-instance mutex!
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        std::wstring arg1 = argv[1];
        if (arg1 == L"--install-apo" || arg1 == L"--uninstall-apo") {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            std::wstring target = (argc >= 3) ? argv[2] : L"";
            std::wstring log;
            bool ok = false;
            if (arg1 == L"--install-apo") {
                ok = audiohub::KlaraApoInstaller::performInstallElevated(target, log);
            } else {
                ok = audiohub::KlaraApoInstaller::performUninstallElevated(target.empty() ? L"all" : target, log);
            }
            CoUninitialize();
            LocalFree(argv);
            return ok ? 0 : 1;
        }
    }
    if (argv) LocalFree(argv);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\Klara_SingleInstance_Mutex");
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

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    bool startMinimized = false;
    if (lpCmdLine && std::wstring(lpCmdLine).find(L"--minimized") != std::wstring::npos) {
        startMinimized = true;
    }

    int exitCode = 0;
    {
        audiohub::TrayApp app(hInstance);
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
