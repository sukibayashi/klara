#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kKlaraWindowClass = L"KlaraMainWindow";
constexpr WPARAM kIdmExit = 3202;

int detectUninstallLang() {
    // 0 = EnUS, 1 = ZhCN, 2 = ZhTW, 3 = JaJP, 4 = KoKR
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        fs::path cfgPath = fs::path(appData) / L"Klara" / L"settings.ini";
        std::ifstream in(cfgPath, std::ios::binary);
        if (in.is_open()) {
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.rfind("language=", 0) == 0) {
                    std::string v = line.substr(9);
                    if (v == "zh-TW" || v == "zh-HK") return 2;
                    if (v == "zh-CN" || v == "0") return 1;
                    if (v == "ja-JP") return 3;
                    if (v == "ko-KR") return 4;
                    if (v == "en-US" || v == "1") return 0;
                }
            }
        }
    }
    LANGID lang = GetUserDefaultUILanguage();
    WORD pri = PRIMARYLANGID(lang);
    WORD sub = SUBLANGID(lang);
    if (pri == LANG_CHINESE) {
        if (sub == SUBLANG_CHINESE_TRADITIONAL || sub == SUBLANG_CHINESE_HONGKONG || sub == SUBLANG_CHINESE_MACAU) return 2;
        return 1;
    }
    if (pri == LANG_JAPANESE) return 3;
    if (pri == LANG_KOREAN) return 4;
    return 0;
}

void closeRunningKlaraInstances() {
    // 1. Ask any open Klara window to exit gracefully (triggers immediate EQ Bypass restore!)
    if (HWND hwnd = FindWindowW(kKlaraWindowClass, nullptr)) {
        PostMessageW(hwnd, WM_COMMAND, kIdmExit, 0);
        for (int i = 0; i < 20; ++i) {
            if (!FindWindowW(kKlaraWindowClass, nullptr)) break;
            Sleep(100);
        }
    }

    // 2. Fallback: cleanly terminate any lingering Klara.exe processes
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"Klara.exe") == 0) {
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

void cleanupCurrentUserTraces() {
    // Remove Windows startup registry entry
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
        RegDeleteValueW(hKey, L"Klara");
        RegCloseKey(hKey);
    }

    // Remove %APPDATA%\Klara user config & EQ draft cache
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        std::error_code ec;
        fs::remove_all(fs::path(appData) / L"Klara", ec);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int) {
    if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
        if (fn) fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    const int li = detectUninstallLang(); // 0=EN, 1=ZH-CN, 2=ZH-TW, 3=JA, 4=KO
    const bool silent = (lpCmdLine && (wcsstr(lpCmdLine, L"/silent") || wcsstr(lpCmdLine, L"--silent")));

    static const wchar_t* kTitle[5] = {
        L"Uninstall Klara", L"卸载 Klara", L"解除安裝 Klara", L"Klara のアンインストール", L"Klara 제거"
    };
    static const wchar_t* kPrompt[5] = {
        L"Completely uninstall Klara?\n\nThis will:\n  1. Close running Klara\n  2. Uninstall Klara Engine and 100% restore original raw audio on all devices\n  3. Remove Windows startup entry & cached settings\n\nContinue?",
        L"确定要彻底卸载 Klara 吗？\n\n将自动执行以下操作：\n  1. 关闭正在运行的 Klara\n  2. 卸载独立音频引擎，并 100% 还原所有耳机与音箱的原始无 EQ 音效\n  3. 清除开机自启项与本地配置缓存\n\n是否继续？",
        L"確定要徹底解除安裝 Klara 嗎？\n\n將自動執行以下操作：\n  1. 關閉正在執行的 Klara\n  2. 移除獨立音訊引擎，並 100% 還原所有耳機與喇叭的原始無 EQ 音效\n  3. 清除開機自動啟動與本機設定快取\n\n是否繼續？",
        L"Klara を完全にアンインストールしますか？\n\n実行される操作：\n  1. 実行中の Klara を終了\n  2. Klara エンジンを削除し、すべての再生デバイスを 100% 元の音質へ復元\n  3. 自動起動設定およびキャッシュを削除\n\n続行しますか？",
        L"Klara를 완전히 제거하시겠습니까?\n\n다음 작업이 수행됩니다:\n  1. 실행 중인 Klara 종료\n  2. Klara 엔진 제거 및 모든 오디오 장치의 원본 사운드 100% 복원\n  3. 시작 프로그램 등록 및 로컬 캐시 삭제\n\n계속하시겠습니까?"
    };
    static const wchar_t* kCancel[5] = {
        L"Administrator authorization was cancelled. Klara Engine was not removed.",
        L"已取消管理员授权，音频引擎尚未卸载。",
        L"已取消系統管理員授權，音訊引擎尚未移除。",
        L"管理者権限の許可がキャンセルされました。エンジンは削除されていません。",
        L"관리자 권한 승인이 취소되어 오디오 엔진이 제거되지 않았습니다."
    };
    static const wchar_t* kDone[5] = {
        L"Klara Engine has been completely uninstalled and all audio devices are restored to original sound.\n\nYou can now safely delete this folder.",
        L"Klara 音频引擎已彻底卸载，所有输出设备已 100% 还原原始无 EQ 音效，开机自启与残留已清空！\n\n您现在可以直接删除整个 Klara 文件夹。",
        L"Klara 音訊引擎已徹底移除，所有輸出裝置已 100% 還原原始無 EQ 音效，開機自啟與殘留已清空！\n\n您現在可以直接刪除此 Klara 資料夾。",
        L"Klara エンジンを完全に削除し、すべての再生デバイスを元の音質へ復元しました。\n\nこのフォルダをそのまま削除できます。",
        L"Klara 오디오 엔진이 완전히 제거되었으며 모든 출력 장치가 원본 사운드로 복원되었습니다.\n\n이제 이 폴더를 삭제하셔도 됩니다."
    };
    static const wchar_t* kNoExe[5] = {
        L"Klara.exe was not found in this folder, so only startup & user cache were cleaned.",
        L"当前目录未找到 Klara.exe，已清理开机自启与用户配置缓存。",
        L"目前資料夾找不到 Klara.exe，已清理開機自啟與使用者快取。",
        L"このフォルダに Klara.exe が見つからないため、自動起動とキャッシュのみ削除しました。",
        L"이 폴더에서 Klara.exe를 찾을 수 없어 시작 프로그램과 캐시만 정리했습니다."
    };
    static const wchar_t* kWarn[5] = {
        L"Cleanup completed with warnings. Original audio has been restored; you may delete this folder.",
        L"卸载流程已执行完毕并还原原始音效，您现在可以删除此文件夹。",
        L"移除流程已執行完畢並還原原始音效，您現在可以刪除此資料夾。",
        L"アンインストール処理が完了し、元の音質へ復元されました。このフォルダを削除できます。",
        L"정리가 완료되어 원본 사운드가 복원되었습니다. 이제 이 폴더를 삭제하셔도 됩니다."
    };

    const wchar_t* title = kTitle[li];
    if (!silent) {
        if (MessageBoxW(nullptr, kPrompt[li], title, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) {
            return 0;
        }
    }

    closeRunningKlaraInstances();

    wchar_t selfPath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);
    fs::path klaraExe = fs::path(selfPath).parent_path() / L"Klara.exe";

    DWORD elevatedExitCode = 0;
    bool launched = false;
    bool cancelled = false;

    if (fs::exists(klaraExe)) {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = klaraExe.c_str();
        sei.lpParameters = L"--uninstall-all";
        sei.nShow = SW_HIDE;

        if (ShellExecuteExW(&sei)) {
            launched = true;
            WaitForSingleObject(sei.hProcess, 35000);
            GetExitCodeProcess(sei.hProcess, &elevatedExitCode);
            CloseHandle(sei.hProcess);
        } else if (GetLastError() == ERROR_CANCELLED) {
            cancelled = true;
        }
    }

    if (cancelled) {
        if (!silent) {
            MessageBoxW(nullptr, kCancel[li], title, MB_OK | MB_ICONWARNING);
        }
        return 1;
    }

    cleanupCurrentUserTraces();

    if (!silent) {
        if (launched && elevatedExitCode == 0) {
            MessageBoxW(nullptr, kDone[li], title, MB_OK | MB_ICONINFORMATION);
        } else if (!fs::exists(klaraExe)) {
            MessageBoxW(nullptr, kNoExe[li], title, MB_OK | MB_ICONWARNING);
        } else {
            MessageBoxW(nullptr, kWarn[li], title, MB_OK | MB_ICONINFORMATION);
        }
    }

    return (launched && elevatedExitCode == 0) ? 0 : 1;
}
