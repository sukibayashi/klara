#include "tray_app.h"

#include <windows.h>
#include <objbase.h>

#include <string>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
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
