#include "tray_app.h"

#include <commctrl.h>
#include <commdlg.h>
#include <imm.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace audiohub {

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT_PTR TIMER_GAME_POLL = 1001;
constexpr UINT_PTR TIMER_TELEMETRY = 1002;
constexpr UINT_PTR TIMER_CALIB_DLG = 1003;

enum ControlId : int {
    ID_CMB_NORMAL_EQ = 2001,
    ID_CMB_GAME_EQ,
    ID_BTN_REFRESH_EQ,
    ID_BTN_OPEN_EQ_DIR,
    ID_RAD_OFF,
    ID_RAD_AUTO,
    ID_RAD_FORCE_NORMAL,
    ID_RAD_FORCE_GAME,
    ID_LST_GAMES,
    ID_BTN_ADD_RUNNING,
    ID_BTN_ADD_BROWSE,
    ID_BTN_REMOVE_GAME,

    ID_CMB_INPUT_DEV,
    ID_CMB_CH_MODE,
    ID_CMB_OUTPUT_DEV,
    ID_BTN_REFRESH_AUDIO,
    ID_BTN_SOUND_CPL,
    ID_CHK_MONITOR,
    ID_CMB_MONITOR_DEV,
    ID_BTN_TOGGLE_MIC,

    ID_CHK_AI_DENOISE,
    ID_CMB_AI_ENGINE,
    ID_BTN_CALIB_WIZARD,
    ID_SLD_AI_STRENGTH,
    ID_SLD_VAD_GATE,
    ID_SLD_INPUT_GAIN,
    ID_SLD_DEREVERB,

    ID_CHK_VOICE_FX,
    ID_SLD_WARMTH,
    ID_SLD_DEESSER,
    ID_SLD_COMP,
    ID_BTN_PRESET_FLAT,
    ID_BTN_PRESET_RADIO,
    ID_BTN_PRESET_SINGER,
    ID_BTN_PRESET_COMMS,
    ID_BTN_PRESET_SOFT,
    ID_CMB_FUN_VOICE,
    ID_SLD_FUN_AMOUNT,

    ID_CHK_AUTORUN,
    ID_CMB_LANGUAGE,
    ID_BTN_HIDE_TRAY,

    // Tray Menu IDs
    IDM_OPEN_WINDOW = 3001,
    IDM_MODE_OFF,
    IDM_MODE_AUTO,
    IDM_MODE_NORMAL,
    IDM_MODE_GAME,
    IDM_TOGGLE_MIC,
    IDM_TOGGLE_MONITOR,
    IDM_TOGGLE_AI,
    IDM_TOGGLE_FX,
    IDM_FUN_BASE = 3100, // 3100..3107 for FunVoiceMode 0..7
    IDM_SWITCH_LANG = 3200,
    IDM_EXIT
};

// ================= Running Window Picker Modal Dialog =================
struct PickerState {
    HWND owner = nullptr;
    HWND hwnd = nullptr;
    HWND list = nullptr;
    HFONT font = nullptr;
    UINT dpi = 96;
    AppLang lang = AppLang::ZhCN;
    std::vector<RunningWindowEntry> entries;
    std::wstring chosenExe;
    bool done = false;

    int s(int px) const { return MulDiv(px, static_cast<int>(dpi), 96); }

    void closeSafely() {
        if (done) return;
        done = true;
        // Re-enable & focus owner BEFORE destroying modal dialog so main window NEVER drops behind!
        if (owner) {
            EnableWindow(owner, TRUE);
            SetForegroundWindow(owner);
        }
        DestroyWindow(hwnd);
    }

    void refresh() {
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        entries = ProcessMonitor::listVisibleWindows();
        for (const auto& e : entries) {
            std::wstring label = e.windowTitle + L"    [" + e.processName + L"]";
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        }
    }

    void acceptSelection() {
        LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0);
        if (sel >= 0 && static_cast<size_t>(sel) < entries.size()) {
            chosenExe = entries[static_cast<size_t>(sel)].processName;
            closeSafely();
        }
    }
};

LRESULT CALLBACK pickerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<PickerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<PickerState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->hwnd = hwnd;
        return TRUE;
    }
    if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_CREATE: {
            const auto& t = tr(st->lang);
            HWND lbl = CreateWindowExW(0, L"STATIC", t.pickerPrompt,
                WS_CHILD | WS_VISIBLE,
                st->s(14), st->s(12), st->s(490), st->s(22), hwnd, nullptr, nullptr, nullptr);
            SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                st->s(14), st->s(38), st->s(492), st->s(265), hwnd,
                reinterpret_cast<HMENU>(101), nullptr, nullptr);
            SendMessageW(st->list, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            HWND btnRefresh = CreateWindowExW(0, L"BUTTON", t.pickerRefresh,
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                st->s(14), st->s(314), st->s(100), st->s(30), hwnd,
                reinterpret_cast<HMENU>(102), nullptr, nullptr);
            SendMessageW(btnRefresh, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            HWND btnOk = CreateWindowExW(0, L"BUTTON", t.pickerAdd,
                WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                st->s(286), st->s(314), st->s(120), st->s(30), hwnd,
                reinterpret_cast<HMENU>(103), nullptr, nullptr);
            SendMessageW(btnOk, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            HWND btnCancel = CreateWindowExW(0, L"BUTTON", t.pickerCancel,
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                st->s(416), st->s(314), st->s(90), st->s(30), hwnd,
                reinterpret_cast<HMENU>(104), nullptr, nullptr);
            SendMessageW(btnCancel, WM_SETFONT, reinterpret_cast<WPARAM>(st->font), TRUE);

            st->refresh();
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == 102) st->refresh();
            else if (id == 103 || (id == 101 && code == LBN_DBLCLK)) st->acceptSelection();
            else if (id == 104) st->closeSafely();
            return 0;
        }
        case WM_CLOSE:
            st->closeSafely();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

std::wstring showRunningWindowPickerDialog(HINSTANCE hInst, HWND owner, HFONT font, UINT dpi, AppLang lang) {
    static bool registered = false;
    constexpr const wchar_t* kPickerClass = L"KlaraWindowPickerDlg";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = pickerWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kPickerClass;
        RegisterClassExW(&wc);
        registered = true;
    }

    PickerState st;
    st.owner = owner;
    st.font = font;
    st.dpi = dpi;
    st.lang = lang;

    RECT rcOwner{};
    GetWindowRect(owner, &rcOwner);
    int w = st.s(536);
    int h = st.s(395);
    int x = rcOwner.left + ((rcOwner.right - rcOwner.left) - w) / 2;
    int y = rcOwner.top + ((rcOwner.bottom - rcOwner.top) - h) / 2;

    EnableWindow(owner, FALSE);
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, kPickerClass, tr(lang).pickerTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h, owner, nullptr, hInst, &st);

    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_CLOSE, 0, 0);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    return st.chosenExe;
}

// ================= User-Paced 2-Step Guided Calibration Modal Dialog =================
struct CalibResult {
    bool applied = false;
    float gainDb = 0.0f;
    float aiStrength = 0.88f;
    float vadGate = 0.50f;
    float dereverb = 0.30f;
};

struct CalibWizardState {
    HWND owner = nullptr;
    HWND hwnd = nullptr;
    HWND lblHeadline = nullptr;
    HWND lblBody = nullptr;
    HWND prgBar = nullptr;
    HWND lblLive = nullptr;
    HWND btnPrimary = nullptr;
    HWND btnCancel = nullptr;

    HFONT uiFont = nullptr;
    HFONT boldFont = nullptr;
    HFONT poemFont = nullptr;
    UINT dpi = 96;
    AppLang lang = AppLang::ZhCN;
    DspEngine* dsp = nullptr;

    CalibPhase uiPhase = CalibPhase::KeyboardStep;
    int keyHits = 0;
    bool closed = false;
    bool cancelled = false;
    CalibResult result{};

    int s(int px) const { return MulDiv(px, static_cast<int>(dpi), 96); }

    void closeSafely(bool isCancel) {
        if (closed) return;
        closed = true;
        if (isCancel) {
            cancelled = true;
            if (dsp) dsp->params().calibCancelRequested.store(true, std::memory_order_relaxed);
        }
        // CRITICAL: Re-enable & focus owner BEFORE destroying dialog so Klara stays right in front!
        if (owner) {
            EnableWindow(owner, TRUE);
            SetForegroundWindow(owner);
        }
        DestroyWindow(hwnd);
    }

    void enterVoiceStepUi() {
        const auto& t = tr(lang);
        uiPhase = CalibPhase::VoiceStep;
        SetWindowTextW(lblHeadline, t.calibStep2Title);
        SendMessageW(lblBody, WM_SETFONT, reinterpret_cast<WPARAM>(poemFont), TRUE);
        SetWindowTextW(lblBody, t.calibStep2Poem);
        SendMessageW(prgBar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        SendMessageW(prgBar, PBM_SETPOS, 0, 0);
        SetWindowTextW(btnPrimary, t.calibBtnFinishRead);
        ShowWindow(btnPrimary, SW_SHOW);
        InvalidateRect(hwnd, nullptr, TRUE);
    }

    void enterDoneUi() {
        const auto& t = tr(lang);
        const auto& tel = dsp->telemetry();
        uiPhase = CalibPhase::Done;

        result.applied = true;
        result.gainDb = tel.calibRecommendedGainDb.load(std::memory_order_relaxed);
        result.aiStrength = tel.calibRecommendedAi.load(std::memory_order_relaxed);
        result.vadGate = tel.calibRecommendedVad.load(std::memory_order_relaxed);
        result.dereverb = tel.calibRecommendedDereverb.load(std::memory_order_relaxed);

        SetWindowTextW(lblHeadline, t.calibDoneTitle);
        SendMessageW(lblBody, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont), TRUE);
        SetWindowTextW(lblBody, t.calibDoneSub);
        SendMessageW(prgBar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        SendMessageW(prgBar, PBM_SETPOS, 100, 0);

        wchar_t detail[256];
        swprintf_s(detail, t.calibDoneDetailFmt,
                   static_cast<int>(std::round(result.gainDb)),
                   static_cast<int>(std::round(result.aiStrength * 100.0f)),
                   static_cast<int>(std::round(result.vadGate * 100.0f)),
                   static_cast<int>(std::round(result.dereverb * 100.0f)));
        SetWindowTextW(lblLive, detail);

        ShowWindow(btnCancel, SW_HIDE);
        SetWindowTextW(btnPrimary, t.calibBtnDone);
        ShowWindow(btnPrimary, SW_SHOW);
        KillTimer(hwnd, TIMER_CALIB_DLG);
        InvalidateRect(hwnd, nullptr, TRUE);
    }

    void tryFinishVoiceStep() {
        if (!dsp || uiPhase != CalibPhase::VoiceStep) return;
        float voiceSec = dsp->telemetry().calibVoiceSec.load(std::memory_order_relaxed);
        if (voiceSec < 0.15f) {
            SetWindowTextW(lblLive, tr(lang).calibStep2NeedMore);
            return;
        }
        dsp->params().calibFinishVoiceRequested.store(true, std::memory_order_relaxed);
    }
};

LRESULT CALLBACK calibWizardWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<CalibWizardState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<CalibWizardState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->hwnd = hwnd;
        return TRUE;
    }
    if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_CREATE: {
            // Completely disable Windows IME inside calibration wizard!
            ImmAssociateContext(hwnd, nullptr);

            const auto& t = tr(st->lang);
            st->lblHeadline = CreateWindowExW(0, L"STATIC", t.calibStep1Title,
                WS_CHILD | WS_VISIBLE | SS_CENTER,
                st->s(16), st->s(16), st->s(512), st->s(24), hwnd, nullptr, nullptr, nullptr);
            SendMessageW(st->lblHeadline, WM_SETFONT, reinterpret_cast<WPARAM>(st->boldFont), TRUE);

            st->lblBody = CreateWindowExW(0, L"STATIC", t.calibStep1Sub,
                WS_CHILD | WS_VISIBLE | SS_CENTER | SS_CENTERIMAGE,
                st->s(18), st->s(46), st->s(508), st->s(46), hwnd, nullptr, nullptr, nullptr);
            SendMessageW(st->lblBody, WM_SETFONT, reinterpret_cast<WPARAM>(st->uiFont), TRUE);

            st->prgBar = CreateWindowExW(0, PROGRESS_CLASSW, L"",
                WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                st->s(26), st->s(100), st->s(492), st->s(20), hwnd, nullptr, nullptr, nullptr);
            SendMessageW(st->prgBar, PBM_SETRANGE, 0, MAKELPARAM(0, 400));
            SendMessageW(st->prgBar, PBM_SETPOS, 0, 0);

            st->lblLive = CreateWindowExW(0, L"STATIC", L"",
                WS_CHILD | WS_VISIBLE | SS_CENTER,
                st->s(16), st->s(130), st->s(512), st->s(24), hwnd, nullptr, nullptr, nullptr);
            SendMessageW(st->lblLive, WM_SETFONT, reinterpret_cast<WPARAM>(st->uiFont), TRUE);

            st->btnPrimary = CreateWindowExW(0, L"BUTTON", t.calibBtnFinishRead,
                WS_CHILD | BS_DEFPUSHBUTTON,
                st->s(176), st->s(166), st->s(154), st->s(32), hwnd,
                reinterpret_cast<HMENU>(201), nullptr, nullptr);
            SendMessageW(st->btnPrimary, WM_SETFONT, reinterpret_cast<WPARAM>(st->boldFont), TRUE);
            ImmAssociateContext(st->btnPrimary, nullptr);

            st->btnCancel = CreateWindowExW(0, L"BUTTON", t.calibBtnCancel,
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                st->s(344), st->s(166), st->s(96), st->s(32), hwnd,
                reinterpret_cast<HMENU>(202), nullptr, nullptr);
            SendMessageW(st->btnCancel, WM_SETFONT, reinterpret_cast<WPARAM>(st->uiFont), TRUE);
            ImmAssociateContext(st->btnCancel, nullptr);

            SetTimer(hwnd, TIMER_CALIB_DLG, 50, nullptr);
            return 0;
        }
        case WM_TIMER:
            if (wParam == TIMER_CALIB_DLG && st->dsp) {
                const auto& t = tr(st->lang);
                const auto& tel = st->dsp->telemetry();
                auto phase = static_cast<CalibPhase>(tel.calibPhase.load(std::memory_order_acquire));

                if (phase == CalibPhase::KeyboardStep) {
                    int left = tel.calibKeyFramesLeft.load(std::memory_order_relaxed);
                    int done = std::clamp(400 - left, 0, 400);
                    SendMessageW(st->prgBar, PBM_SETPOS, done, 0);
                    float secLeft = std::max(0.0f, static_cast<float>(left) * 0.01f);
                    int vadPct = static_cast<int>(std::round(tel.vadProb.load(std::memory_order_relaxed) * 100.0f));
                    wchar_t buf[160];
                    swprintf_s(buf, t.calibStep1StatusFmt, secLeft, st->keyHits, vadPct);
                    SetWindowTextW(st->lblLive, buf);
                } else if (phase == CalibPhase::VoiceStep) {
                    if (st->uiPhase != CalibPhase::VoiceStep) {
                        st->enterVoiceStepUi();
                    }
                    float peak = tel.calibVoiceLevel.load(std::memory_order_relaxed);
                    int barVal = 0;
                    if (peak > 1e-4f) {
                        float db = 20.0f * std::log10(peak);
                        barVal = std::clamp(static_cast<int>((db + 60.0f) * (100.0f / 60.0f)), 0, 100);
                    }
                    SendMessageW(st->prgBar, PBM_SETPOS, barVal, 0);

                    float sec = tel.calibVoiceSec.load(std::memory_order_relaxed);
                    if (sec >= 0.05f || GetWindowTextLengthW(st->lblLive) == 0) {
                        wchar_t buf[180];
                        swprintf_s(buf, t.calibStep2StatusFmt, sec);
                        SetWindowTextW(st->lblLive, buf);
                    }
                } else if (phase == CalibPhase::Done && st->uiPhase != CalibPhase::Done) {
                    st->enterDoneUi();
                }
            }
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == 201) {
                if (st->uiPhase == CalibPhase::VoiceStep) st->tryFinishVoiceStep();
                else if (st->uiPhase == CalibPhase::Done) st->closeSafely(false);
            } else if (id == 202) {
                st->closeSafely(true);
            }
            return 0;
        }

        case WM_CLOSE:
            st->closeSafely(st->uiPhase != CalibPhase::Done);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_CALIB_DLG);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

CalibResult showTwoStepCalibModal(HINSTANCE hInst, HWND owner, HFONT uiFont, HFONT boldFont, HFONT poemFont,
                                  UINT dpi, AppLang lang, DspEngine& dsp) {
    static bool registered = false;
    constexpr const wchar_t* kCalibClass = L"KlaraTwoStepCalibDlg";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = calibWizardWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kCalibClass;
        RegisterClassExW(&wc);
        registered = true;
    }

    CalibWizardState st;
    st.owner = owner;
    st.uiFont = uiFont;
    st.boldFont = boldFont;
    st.poemFont = poemFont;
    st.dpi = dpi;
    st.lang = lang;
    st.dsp = &dsp;

    RECT rcOwner{};
    GetWindowRect(owner, &rcOwner);
    int w = st.s(560);
    int h = st.s(248);
    int x = rcOwner.left + ((rcOwner.right - rcOwner.left) - w) / 2;
    int y = rcOwner.top + ((rcOwner.bottom - rcOwner.top) - h) / 2;

    dsp.params().calibStartRequested.store(true, std::memory_order_relaxed);

    EnableWindow(owner, FALSE);
    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME, kCalibClass, tr(lang).calibDlgTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h, owner, nullptr, hInst, &st);
    SetFocus(dlg);

    MSG msg{};
    while (!st.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (st.uiPhase == CalibPhase::KeyboardStep) {
            // Swallow ALL keyboard events during Step 1: zero IME popup, zero error ding!
            if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN ||
                msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP ||
                msg.message == WM_CHAR || msg.message == WM_SYSCHAR) {
                if (msg.message == WM_KEYDOWN && !(msg.lParam & (1 << 30))) {
                    ++st.keyHits;
                }
                continue;
            }
        } else if (st.uiPhase == CalibPhase::VoiceStep) {
            // Step 2: Enter finishes reading, Escape cancels, other keys stay silent
            if (msg.message == WM_KEYDOWN) {
                if (msg.wParam == VK_RETURN) {
                    st.tryFinishVoiceStep();
                    continue;
                }
                if (msg.wParam == VK_ESCAPE) {
                    st.closeSafely(true);
                    continue;
                }
            }
            if (msg.message == WM_CHAR || msg.message == WM_SYSCHAR) {
                continue;
            }
        } else if (st.uiPhase == CalibPhase::Done) {
            if (msg.message == WM_KEYDOWN && (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)) {
                st.closeSafely(false);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Guarantee owner window is enabled & cleanly in foreground
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    return st.result;
}

} // namespace

TrayApp::TrayApp(HINSTANCE hInstance)
    : hInstance_(hInstance) {}

TrayApp::~TrayApp() {
    router_.stop();
    removeTrayIcon();
    if (currentIcon_) DestroyIcon(currentIcon_);
    if (uiFont_) DeleteObject(uiFont_);
    if (boldFont_) DeleteObject(boldFont_);
    if (smallFont_) DeleteObject(smallFont_);
    if (poemFont_) DeleteObject(poemFont_);
}

int TrayApp::s(int px) const {
    return MulDiv(px, static_cast<int>(dpi_), 96);
}

void TrayApp::hideToTray() {
    ShowWindow(hwnd_, SW_HIDE);
    // Trim idle working-set pages immediately when tucked into the system tray
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

bool TrayApp::init(bool startMinimized) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);

    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    ConfigStore::load(config_);
    eapo_.setDirectories(ConfigStore::getLocalEqProfilesDir(), config_.eapoConfigDir);

    if (config_.aiEngine == AiDenoiseEngine::DeepFilterNet3 && !DeepFilterLoader::isDllAvailable()) {
        config_.aiEngine = AiDenoiseEngine::Rnnoise;
    }

    auto profiles = eapo_.listLocalProfileFiles();
    auto existsInLocal = [&](const std::wstring& name) {
        std::wstring ln = ConfigStore::toLower(name);
        for (const auto& p : profiles) {
            if (ConfigStore::toLower(p) == ln) return true;
        }
        return false;
    };

    if (!existsInLocal(config_.normalEqFile)) {
        config_.normalEqFile.clear();
        for (const auto& p : profiles) {
            if (ConfigStore::toLower(p).find(L"normal") != std::wstring::npos) {
                config_.normalEqFile = p;
                break;
            }
        }
        if (config_.normalEqFile.empty() && !profiles.empty()) config_.normalEqFile = profiles.front();
    }
    if (!existsInLocal(config_.gameEqFile)) {
        config_.gameEqFile.clear();
        for (const auto& p : profiles) {
            std::wstring lp = ConfigStore::toLower(p);
            if (lp.find(L"e9") != std::wstring::npos || lp.find(L"game") != std::wstring::npos) {
                config_.gameEqFile = p;
                break;
            }
        }
        if (config_.gameEqFile.empty() && !profiles.empty()) config_.gameEqFile = profiles.back();
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TrayApp::staticWndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kWindowClassName;
    wc.hIcon = buildStatusIcon(EqSwitchMode::ForceNormal, false);
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc)) return false;

    WNDCLASSEXW padWc{};
    padWc.cbSize = sizeof(padWc);
    padWc.style = CS_DBLCLKS;
    padWc.lpfnWndProc = TrayApp::colorPadWndProc;
    padWc.hInstance = hInstance_;
    padWc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    padWc.hbrBackground = nullptr;
    padWc.lpszClassName = kColorPadClassName;
    RegisterClassExW(&padWc);

    HDC screenDc = GetDC(nullptr);
    dpi_ = static_cast<UINT>(GetDeviceCaps(screenDc, LOGPIXELSX));
    ReleaseDC(nullptr, screenDc);

    uiFont_ = CreateFontW(-MulDiv(9, static_cast<int>(dpi_), 72), 0, 0, 0, FW_NORMAL,
                          FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                          L"Microsoft YaHei UI");
    boldFont_ = CreateFontW(-MulDiv(9, static_cast<int>(dpi_), 72), 0, 0, 0, FW_BOLD,
                            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                            L"Microsoft YaHei UI");
    smallFont_ = CreateFontW(-MulDiv(8, static_cast<int>(dpi_), 72), 0, 0, 0, FW_NORMAL,
                             FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                             L"Microsoft YaHei UI");
    poemFont_ = CreateFontW(-MulDiv(11, static_cast<int>(dpi_), 72), 0, 0, 0, FW_BOLD,
                            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
                            L"Microsoft YaHei UI");

    int winW = s(700);
    int winH = s(878);
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);

    hwnd_ = CreateWindowExW(
        0, kWindowClassName, tr(config_.language).windowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        (screenW - winW) / 2, (screenH - winH) / 2, winW, winH,
        nullptr, nullptr, hInstance_, this);

    if (!hwnd_) return false;

    createControls();
    applyLanguage();
    populateEqProfiles();
    populateAudioDevices();
    populateGameList();
    syncControlsFromConfig();
    pushDspParams();

    addOrUpdateTrayIcon();
    evaluateEqState(true);

    if (config_.micAutoStart && !config_.captureDeviceId.empty() && !config_.renderDeviceId.empty()) {
        toggleMicEngine(true);
    } else {
        config_.monitorEnabled = false;
        syncControlsFromConfig();
        updateStatusBanner();
    }

    SetTimer(hwnd_, TIMER_GAME_POLL, 1500, nullptr);
    SetTimer(hwnd_, TIMER_TELEMETRY, 80, nullptr);

    if (!startMinimized && !config_.startMinimized) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    } else {
        hideToTray();
    }
    return true;
}

int TrayApp::runMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK TrayApp::staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TrayApp* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        app = reinterpret_cast<TrayApp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->hwnd_ = hwnd;
    } else {
        app = reinterpret_cast<TrayApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->wndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK TrayApp::colorPadWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<TrayApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        app = reinterpret_cast<TrayApp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        return TRUE;
    }
    if (!app) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_LBUTTONDOWN:
            SetCapture(hwnd);
            app->padDragging_ = true;
            app->updateColorPadFromPoint(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_MOUSEMOVE:
            if (app->padDragging_ && (wParam & MK_LBUTTON)) {
                app->updateColorPadFromPoint(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            }
            return 0;
        case WM_LBUTTONUP:
            if (app->padDragging_) {
                app->padDragging_ = false;
                ReleaseCapture();
                app->saveConfig();
            }
            return 0;
        case WM_LBUTTONDBLCLK:
            app->config_.colorX = 0.0f;
            app->config_.colorY = 0.0f;
            app->pushDspParams();
            app->saveConfig();
            app->updatePadCoordsLabel();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;

            HDC memDc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ oldBmp = SelectObject(memDc, bmp);

            const bool enabled = app->config_.voiceFxEnabled;
            HBRUSH bgBrush = CreateSolidBrush(enabled ? RGB(27, 36, 46) : RGB(52, 56, 62));
            FillRect(memDc, &rc, bgBrush);
            DeleteObject(bgBrush);

            HPEN borderPen = CreatePen(PS_SOLID, 1, RGB(70, 92, 112));
            HGDIOBJ oldPen = SelectObject(memDc, borderPen);
            HGDIOBJ oldBrush = SelectObject(memDc, GetStockObject(NULL_BRUSH));
            Rectangle(memDc, 0, 0, w, h);

            HPEN gridPen = CreatePen(PS_SOLID, 1, RGB(54, 72, 90));
            SelectObject(memDc, gridPen);
            MoveToEx(memDc, w / 2, 18, nullptr);
            LineTo(memDc, w / 2, h - 18);
            MoveToEx(memDc, 14, h / 2, nullptr);
            LineTo(memDc, w - 14, h / 2);

            const auto& t = tr(app->config_.language);
            SetBkMode(memDc, TRANSPARENT);
            SetTextColor(memDc, enabled ? RGB(150, 178, 204) : RGB(140, 145, 150));
            HGDIOBJ oldFont = SelectObject(memDc, app->smallFont_);

            RECT rTop{0, 3, w, 20};
            DrawTextW(memDc, t.padTopLabel, -1, &rTop, DT_CENTER | DT_SINGLELINE);
            RECT rLeft{6, h - 19, w / 2, h - 2};
            DrawTextW(memDc, t.padLeftLabel, -1, &rLeft, DT_LEFT | DT_SINGLELINE);
            RECT rRight{w / 2, h - 19, w - 6, h - 2};
            DrawTextW(memDc, t.padRightLabel, -1, &rRight, DT_RIGHT | DT_SINGLELINE);

            const int margin = app->s(14);
            float normX = (app->config_.colorX + 1.0f) * 0.5f;
            float normY = (1.0f - app->config_.colorY) * 0.5f;
            int dotX = margin + static_cast<int>(normX * static_cast<float>(w - margin * 2));
            int dotY = margin + static_cast<int>(normY * static_cast<float>(h - margin * 2));
            int rad = app->s(7);

            HBRUSH dotBrush = CreateSolidBrush(enabled ? RGB(240, 92, 62) : RGB(140, 140, 140));
            HPEN dotPen = CreatePen(PS_SOLID, 1, enabled ? RGB(255, 190, 170) : RGB(190, 190, 190));
            SelectObject(memDc, dotBrush);
            SelectObject(memDc, dotPen);
            RoundRect(memDc, dotX - rad, dotY - rad, dotX + rad, dotY + rad, app->s(4), app->s(4));

            BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);

            SelectObject(memDc, oldFont);
            SelectObject(memDc, oldPen);
            SelectObject(memDc, oldBrush);
            SelectObject(memDc, oldBmp);
            DeleteObject(dotBrush);
            DeleteObject(dotPen);
            DeleteObject(gridPen);
            DeleteObject(borderPen);
            DeleteObject(bmp);
            DeleteDC(memDc);
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void TrayApp::updateColorPadFromPoint(int px, int py) {
    RECT rc{};
    GetClientRect(colorPad_, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int margin = s(14);
    float nx = std::clamp(static_cast<float>(px - margin) / static_cast<float>(std::max(1, w - margin * 2)), 0.0f, 1.0f);
    float ny = std::clamp(static_cast<float>(py - margin) / static_cast<float>(std::max(1, h - margin * 2)), 0.0f, 1.0f);

    config_.colorX = nx * 2.0f - 1.0f;
    config_.colorY = 1.0f - ny * 2.0f;
    pushDspParams();
    updatePadCoordsLabel();
    InvalidateRect(colorPad_, nullptr, FALSE);
}

void TrayApp::applyVoicePreset(float x, float y, float warmth, float deEsser, float comp) {
    config_.voiceFxEnabled = true;
    config_.colorX = x;
    config_.colorY = y;
    config_.warmthAmount = warmth;
    config_.deEsserAmount = deEsser;
    config_.compAmount = comp;
    syncControlsFromConfig();
    pushDspParams();
    saveConfig();
    InvalidateRect(colorPad_, nullptr, FALSE);
}

void TrayApp::updatePadCoordsLabel() {
    wchar_t buf[64];
    swprintf_s(buf, tr(config_.language).padHint, config_.colorX, config_.colorY);
    SetWindowTextW(lblPadCoords_, buf);
}

void TrayApp::fitButtonToText(HWND ctrl, int maxLogicalWidth) {
    if (!ctrl) return;
    int len = GetWindowTextLengthW(ctrl);
    if (len <= 0) return;
    std::wstring text(static_cast<size_t>(len), L'\0');
    GetWindowTextW(ctrl, text.data(), len + 1);

    HDC hdc = GetDC(ctrl);
    HGDIOBJ oldFont = SelectObject(hdc, uiFont_);
    SIZE sz{};
    GetTextExtentPoint32W(hdc, text.c_str(), len, &sz);
    SelectObject(hdc, oldFont);
    ReleaseDC(ctrl, hdc);

    int desiredW = std::min(s(maxLogicalWidth), static_cast<int>(sz.cx) + s(26));
    RECT rc{};
    GetWindowRect(ctrl, &rc);
    SetWindowPos(ctrl, nullptr, 0, 0, desiredW, rc.bottom - rc.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void TrayApp::createControls() {
    auto mk = [&](const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle,
                  int x, int y, int w, int h, int id = 0) -> HWND {
        HWND ctrl = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                                    s(x), s(y), s(w), s(h), hwnd_,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInstance_, nullptr);
        SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(uiFont_), TRUE);
        return ctrl;
    };

    lblStatus_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, WS_EX_STATICEDGE,
                    14, 10, 656, 28);
    SendMessageW(lblStatus_, WM_SETFONT, reinterpret_cast<WPARAM>(boldFont_), TRUE);

    // ================= Group 1: Headphone Auto-EQ =================
    grpEq_ = mk(L"BUTTON", L"", BS_GROUPBOX, 0, 14, 46, 656, 232);

    lblNormalEq_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 26, 70, 56, 24);
    cmbNormalEq_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 84, 70, 198, 220, ID_CMB_NORMAL_EQ);

    lblGameEq_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 290, 70, 56, 24);
    cmbGameEq_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 348, 70, 198, 220, ID_CMB_GAME_EQ);

    btnRefreshEq_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 552, 69, 52, 25, ID_BTN_REFRESH_EQ);
    btnOpenEqDir_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 608, 69, 52, 25, ID_BTN_OPEN_EQ_DIR);

    lblSwitchPolicy_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 26, 102, 46, 22);
    radOff_ = mk(L"BUTTON", L"", BS_AUTORADIOBUTTON | WS_GROUP, 0, 76, 102, 154, 22, ID_RAD_OFF);
    radAuto_ = mk(L"BUTTON", L"", BS_AUTORADIOBUTTON, 0, 236, 102, 146, 22, ID_RAD_AUTO);
    radForceNormal_ = mk(L"BUTTON", L"", BS_AUTORADIOBUTTON, 0, 388, 102, 134, 22, ID_RAD_FORCE_NORMAL);
    radForceGame_ = mk(L"BUTTON", L"", BS_AUTORADIOBUTTON, 0, 526, 102, 134, 22, ID_RAD_FORCE_GAME);

    lblGameList_ = mk(L"STATIC", L"", SS_LEFT, 0, 26, 132, 450, 20);
    lstGames_ = mk(L"LISTBOX", L"", WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, WS_EX_CLIENTEDGE,
                   26, 154, 434, 112, ID_LST_GAMES);

    btnAddFromRunning_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 472, 154, 188, 32, ID_BTN_ADD_RUNNING);
    btnAddBrowse_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 472, 194, 188, 32, ID_BTN_ADD_BROWSE);
    btnRemoveGame_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 472, 234, 188, 32, ID_BTN_REMOVE_GAME);

    // ================= Group 2: Pro Mic Engine =================
    grpMic_ = mk(L"BUTTON", L"", BS_GROUPBOX, 0, 14, 288, 656, 498);

    lblInputMic_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 26, 314, 82, 24);
    cmbInputDev_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 110, 314, 336, 220, ID_CMB_INPUT_DEV);

    lblChannel_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 454, 314, 46, 24);
    cmbChannelMode_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, 0, 502, 314, 158, 140, ID_CMB_CH_MODE);

    lblVirtualOut_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 26, 346, 82, 24);
    cmbOutputDev_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 110, 346, 406, 220, ID_CMB_OUTPUT_DEV);
    btnRefreshAudio_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 522, 345, 56, 25, ID_BTN_REFRESH_AUDIO);
    btnSoundCpl_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 582, 345, 78, 25, ID_BTN_SOUND_CPL);

    chkMonitor_ = mk(L"BUTTON", L"", BS_AUTOCHECKBOX, 0, 26, 378, 174, 24, ID_CHK_MONITOR);
    cmbMonitorDev_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 204, 378, 456, 220, ID_CMB_MONITOR_DEV);

    btnToggleMic_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 26, 410, 152, 30, ID_BTN_TOGGLE_MIC);
    SendMessageW(btnToggleMic_, WM_SETFONT, reinterpret_cast<WPARAM>(boldFont_), TRUE);

    prgLevel_ = mk(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, 188, 416, 204, 18);
    SendMessageW(prgLevel_, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    lblVad_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 402, 413, 258, 24);

    lblMicRoute_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, WS_EX_STATICEDGE, 26, 446, 634, 24);
    SendMessageW(lblMicRoute_, WM_SETFONT, reinterpret_cast<WPARAM>(boldFont_), TRUE);

    // --- AI Denoise Engine + 2-Step Guided Wizard ---
    chkAiDenoise_ = mk(L"BUTTON", L"", BS_AUTOCHECKBOX, 0, 26, 480, 130, 22, ID_CHK_AI_DENOISE);
    lblAiEngineCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 166, 479, 44, 24);
    cmbAiEngine_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, 0, 212, 479, 246, 120, ID_CMB_AI_ENGINE);
    btnCalibWizard_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 470, 477, 190, 26, ID_BTN_CALIB_WIZARD);

    lblAiStrengthCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 26, 512, 66, 22);
    sldAiStrength_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 94, 512, 120, 22, ID_SLD_AI_STRENGTH);
    SendMessageW(sldAiStrength_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    lblAiStrength_ = mk(L"STATIC", L"88%", SS_LEFT | SS_CENTERIMAGE, 0, 218, 512, 38, 22);

    lblVadGateCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 262, 512, 68, 22);
    sldVadGate_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 332, 512, 118, 22, ID_SLD_VAD_GATE);
    SendMessageW(sldVadGate_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 95));
    lblVadGate_ = mk(L"STATIC", L"50%", SS_LEFT | SS_CENTERIMAGE, 0, 452, 512, 38, 22);

    lblInputGainCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 496, 512, 46, 22);
    sldInputGain_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 542, 512, 82, 22, ID_SLD_INPUT_GAIN);
    SendMessageW(sldInputGain_, TBM_SETRANGE, TRUE, MAKELPARAM(-12, 24));
    lblInputGain_ = mk(L"STATIC", L"+0dB", SS_LEFT | SS_CENTERIMAGE, 0, 626, 512, 40, 22);

    // --- Room Echo Removal (De-Reverb) ---
    lblDereverbCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 26, 540, 94, 22);
    sldDereverb_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 122, 540, 210, 22, ID_SLD_DEREVERB);
    SendMessageW(sldDereverb_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    lblDereverb_ = mk(L"STATIC", L"30%", SS_LEFT | SS_CENTERIMAGE, 0, 336, 540, 42, 22);
    lblDereverbTip_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 382, 540, 276, 22);

    // --- Studio Vocal Beautifier: 2D Color Pad + Warmth + De-Esser + Comp + 5 Presets ---
    chkVoiceFx_ = mk(L"BUTTON", L"", BS_AUTOCHECKBOX, 0, 26, 570, 520, 22, ID_CHK_VOICE_FX);

    colorPad_ = CreateWindowExW(0, kColorPadClassName, L"", WS_CHILD | WS_VISIBLE,
                                s(26), s(598), s(204), s(138), hwnd_, nullptr, hInstance_, this);

    lblWarmthCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 244, 600, 70, 22);
    sldWarmth_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 316, 600, 118, 22, ID_SLD_WARMTH);
    SendMessageW(sldWarmth_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    lblWarmth_ = mk(L"STATIC", L"35%", SS_LEFT | SS_CENTERIMAGE, 0, 436, 600, 36, 22);

    lblDeEsserCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 476, 600, 68, 22);
    sldDeEsser_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 544, 600, 78, 22, ID_SLD_DEESSER);
    SendMessageW(sldDeEsser_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    lblDeEsser_ = mk(L"STATIC", L"45%", SS_LEFT | SS_CENTERIMAGE, 0, 624, 600, 38, 22);

    lblCompCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 244, 632, 70, 22);
    sldComp_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 316, 632, 298, 22, ID_SLD_COMP);
    SendMessageW(sldComp_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    lblComp_ = mk(L"STATIC", L"40%", SS_LEFT | SS_CENTERIMAGE, 0, 618, 632, 42, 22);

    lblPresetsCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 244, 668, 66, 24);
    btnPresetFlat_   = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 312, 666, 56, 28, ID_BTN_PRESET_FLAT);
    btnPresetRadio_  = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 372, 666, 68, 28, ID_BTN_PRESET_RADIO);
    btnPresetSinger_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 444, 666, 68, 28, ID_BTN_PRESET_SINGER);
    btnPresetComms_  = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 516, 666, 68, 28, ID_BTN_PRESET_COMMS);
    btnPresetSoft_   = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 588, 666, 68, 28, ID_BTN_PRESET_SOFT);

    lblPadCoords_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 244, 708, 410, 22);

    // --- Fun Voice Effects (compact single row, <100KB RAM, 0% CPU when Off) ---
    lblFunVoiceCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 26, 748, 72, 24);
    cmbFunVoice_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 0, 100, 748, 232, 220, ID_CMB_FUN_VOICE);
    lblFunAmountCap_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 344, 748, 46, 24);
    sldFunAmount_ = mk(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 0, 392, 749, 220, 22, ID_SLD_FUN_AMOUNT);
    SendMessageW(sldFunAmount_, TBM_SETRANGE, TRUE, MAKELPARAM(10, 100));
    lblFunAmount_ = mk(L"STATIC", L"70%", SS_LEFT | SS_CENTERIMAGE, 0, 618, 748, 42, 24);

    // ================= Footer =================
    chkAutoRun_ = mk(L"BUTTON", L"", BS_AUTOCHECKBOX, 0, 16, 796, 260, 24, ID_CHK_AUTORUN);
    lblLanguage_ = mk(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, 0, 290, 796, 72, 24);
    cmbLanguage_ = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST, 0, 364, 796, 124, 100, ID_CMB_LANGUAGE);
    SendMessageW(cmbLanguage_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"简体中文"));
    SendMessageW(cmbLanguage_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"English"));

    btnHideToTray_ = mk(L"BUTTON", L"", BS_PUSHBUTTON, 0, 510, 793, 160, 30, ID_BTN_HIDE_TRAY);
}

void TrayApp::applyLanguage() {
    suppressEvents_ = true;
    const auto& t = tr(config_.language);

    SetWindowTextW(hwnd_, t.windowTitle);
    SetWindowTextW(grpEq_, t.grpEq);
    SetWindowTextW(lblNormalEq_, t.lblNormalEq);
    SetWindowTextW(lblGameEq_, t.lblGameEq);
    SetWindowTextW(btnRefreshEq_, t.btnRefreshEq);
    SetWindowTextW(btnOpenEqDir_, t.btnOpenEqDir);
    SetWindowTextW(lblSwitchPolicy_, t.lblSwitchPolicy);
    SetWindowTextW(radOff_, t.radOff);
    SetWindowTextW(radAuto_, t.radAuto);
    SetWindowTextW(radForceNormal_, t.radForceNormal);
    SetWindowTextW(radForceGame_, t.radForceGame);
    SetWindowTextW(lblGameList_, t.lblGameList);
    SetWindowTextW(btnAddFromRunning_, t.btnAddRunning);
    SetWindowTextW(btnAddBrowse_, t.btnAddBrowse);
    SetWindowTextW(btnRemoveGame_, t.btnRemoveGame);

    SetWindowTextW(grpMic_, t.grpMic);
    SetWindowTextW(lblInputMic_, t.lblInputMic);
    SetWindowTextW(lblChannel_, t.lblChannel);
    SetWindowTextW(lblVirtualOut_, t.lblVirtualOut);
    SetWindowTextW(btnRefreshAudio_, t.btnRefreshAudio);
    SetWindowTextW(btnSoundCpl_, t.btnSoundCpl);
    SetWindowTextW(chkMonitor_, t.chkMonitor);
    SetWindowTextW(btnToggleMic_, router_.isRunning() ? t.btnStopMic : t.btnStartMic);
    if (!router_.isRunning()) {
        SetWindowTextW(lblVad_, t.vadIdle);
    }

    SetWindowTextW(chkAiDenoise_, t.chkAiDenoise);
    SetWindowTextW(lblAiEngineCap_, t.lblAiEngine);
    SetWindowTextW(btnCalibWizard_, t.btnCalibWizard);
    SetWindowTextW(lblAiStrengthCap_, t.lblAiStrength);
    SetWindowTextW(lblVadGateCap_, t.lblVadGate);
    SetWindowTextW(lblInputGainCap_, t.lblInputGain);
    SetWindowTextW(lblDereverbCap_, t.lblDereverb);
    SetWindowTextW(lblDereverbTip_, t.lblDereverbTip);

    SetWindowTextW(chkVoiceFx_, t.chkVoiceFx);
    SetWindowTextW(lblWarmthCap_, t.lblWarmth);
    SetWindowTextW(lblDeEsserCap_, t.lblDeEsser);
    SetWindowTextW(lblCompCap_, t.lblComp);
    SetWindowTextW(lblPresetsCap_, t.lblPresets);
    SetWindowTextW(btnPresetFlat_, t.presetFlat);
    SetWindowTextW(btnPresetRadio_, t.presetRadio);
    SetWindowTextW(btnPresetSinger_, t.presetSinger);
    SetWindowTextW(btnPresetComms_, t.presetComms);
    SetWindowTextW(btnPresetSoft_, t.presetSoft);

    SetWindowTextW(lblFunVoiceCap_, t.lblFunVoice);
    SetWindowTextW(lblFunAmountCap_, t.lblFunAmount);
    SendMessageW(cmbFunVoice_, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < 8; ++i) {
        SendMessageW(cmbFunVoice_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.funModes[i]));
    }
    SendMessageW(cmbFunVoice_, CB_SETCURSEL, static_cast<int>(config_.funVoiceMode), 0);

    SetWindowTextW(chkAutoRun_, t.chkAutoRun);
    SetWindowTextW(lblLanguage_, t.lblLanguage);
    SetWindowTextW(btnHideToTray_, t.btnHideTray);

    SendMessageW(cmbChannelMode_, CB_RESETCONTENT, 0, 0);
    SendMessageW(cmbChannelMode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.chAutoMix));
    SendMessageW(cmbChannelMode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.chLeftOnly));
    SendMessageW(cmbChannelMode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.chRightOnly));
    SendMessageW(cmbChannelMode_, CB_SETCURSEL, static_cast<int>(config_.inputChannelMode), 0);

    SendMessageW(cmbAiEngine_, CB_RESETCONTENT, 0, 0);
    SendMessageW(cmbAiEngine_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(
        DeepFilterLoader::isDllAvailable() ? t.engineDf3Ready : t.engineDf3Missing));
    SendMessageW(cmbAiEngine_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.engineRnnoise));
    SendMessageW(cmbAiEngine_, CB_SETCURSEL, static_cast<int>(config_.aiEngine), 0);

    if (SendMessageW(cmbOutputDev_, CB_GETCOUNT, 0, 0) > 0) {
        LRESULT curSel = SendMessageW(cmbOutputDev_, CB_GETCURSEL, 0, 0);
        SendMessageW(cmbOutputDev_, CB_DELETESTRING, 0, 0);
        SendMessageW(cmbOutputDev_, CB_INSERTSTRING, 0, reinterpret_cast<LPARAM>(t.virtualOutNone));
        SendMessageW(cmbOutputDev_, CB_SETCURSEL, curSel >= 0 ? curSel : 0, 0);
    }

    SendMessageW(cmbLanguage_, CB_SETCURSEL, config_.language == AppLang::EnUS ? 1 : 0, 0);

    // Fit every checkbox/radio hit-box tightly to its text
    fitButtonToText(radOff_, 154);
    fitButtonToText(radAuto_, 146);
    fitButtonToText(radForceNormal_, 134);
    fitButtonToText(radForceGame_, 134);
    fitButtonToText(chkMonitor_, 174);
    fitButtonToText(chkAiDenoise_, 134);
    fitButtonToText(chkVoiceFx_, 620);
    fitButtonToText(chkAutoRun_, 260);

    suppressEvents_ = false;
    updatePadCoordsLabel();
    updateStatusBanner();
    addOrUpdateTrayIcon();
    InvalidateRect(colorPad_, nullptr, FALSE);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void TrayApp::populateEqProfiles() {
    suppressEvents_ = true;
    eqProfiles_ = eapo_.listLocalProfileFiles();

    SendMessageW(cmbNormalEq_, CB_RESETCONTENT, 0, 0);
    SendMessageW(cmbGameEq_, CB_RESETCONTENT, 0, 0);

    int normalIdx = 0;
    int gameIdx = 0;
    for (size_t i = 0; i < eqProfiles_.size(); ++i) {
        SendMessageW(cmbNormalEq_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(eqProfiles_[i].c_str()));
        SendMessageW(cmbGameEq_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(eqProfiles_[i].c_str()));
        if (ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(config_.normalEqFile)) normalIdx = static_cast<int>(i);
        if (ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(config_.gameEqFile)) gameIdx = static_cast<int>(i);
    }

    if (!eqProfiles_.empty()) {
        SendMessageW(cmbNormalEq_, CB_SETCURSEL, normalIdx, 0);
        SendMessageW(cmbGameEq_, CB_SETCURSEL, gameIdx, 0);
        config_.normalEqFile = eqProfiles_[static_cast<size_t>(normalIdx)];
        config_.gameEqFile = eqProfiles_[static_cast<size_t>(gameIdx)];
    }
    suppressEvents_ = false;
}

void TrayApp::populateAudioDevices() {
    suppressEvents_ = true;
    const auto& t = tr(config_.language);
    captureDevices_ = WasapiRouter::enumerateDevices(true);
    renderDevices_ = WasapiRouter::enumerateDevices(false);

    virtualRenderDevices_.clear();
    for (const auto& d : renderDevices_) {
        if (d.isVirtual) virtualRenderDevices_.push_back(d);
    }

    SendMessageW(cmbInputDev_, CB_RESETCONTENT, 0, 0);
    SendMessageW(cmbOutputDev_, CB_RESETCONTENT, 0, 0);
    SendMessageW(cmbMonitorDev_, CB_RESETCONTENT, 0, 0);

    int inSel = -1;
    for (size_t i = 0; i < captureDevices_.size(); ++i) {
        SendMessageW(cmbInputDev_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(captureDevices_[i].name.c_str()));
        if (!config_.captureDeviceId.empty() && captureDevices_[i].id == config_.captureDeviceId) inSel = static_cast<int>(i);
    }
    if (inSel < 0 && !captureDevices_.empty()) {
        inSel = 0;
        for (size_t i = 0; i < captureDevices_.size(); ++i) {
            std::wstring ln = ConfigStore::toLower(captureDevices_[i].name);
            if (ln.find(L"focusrite") != std::wstring::npos || ln.find(L"analogue") != std::wstring::npos) {
                inSel = static_cast<int>(i);
                break;
            }
        }
    }
    if (inSel >= 0) {
        SendMessageW(cmbInputDev_, CB_SETCURSEL, inSel, 0);
        config_.captureDeviceId = captureDevices_[static_cast<size_t>(inSel)].id;
    }

    SendMessageW(cmbOutputDev_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.virtualOutNone));
    int outSel = 0;
    for (size_t i = 0; i < virtualRenderDevices_.size(); ++i) {
        SendMessageW(cmbOutputDev_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(virtualRenderDevices_[i].name.c_str()));
        if (!config_.renderDeviceId.empty() && virtualRenderDevices_[i].id == config_.renderDeviceId) outSel = static_cast<int>(i + 1);
    }
    if (outSel == 0 && !virtualRenderDevices_.empty()) {
        for (size_t i = 0; i < virtualRenderDevices_.size(); ++i) {
            std::wstring ln = ConfigStore::toLower(virtualRenderDevices_[i].name);
            if (ln.find(L"cable input") != std::wstring::npos || ln.find(L"voicemeeter input") != std::wstring::npos) {
                outSel = static_cast<int>(i + 1);
                break;
            }
        }
    }
    SendMessageW(cmbOutputDev_, CB_SETCURSEL, outSel, 0);
    config_.renderDeviceId = (outSel > 0) ? virtualRenderDevices_[static_cast<size_t>(outSel - 1)].id : L"";

    int monSel = -1;
    for (size_t i = 0; i < renderDevices_.size(); ++i) {
        SendMessageW(cmbMonitorDev_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(renderDevices_[i].name.c_str()));
        if (!config_.monitorDeviceId.empty() && renderDevices_[i].id == config_.monitorDeviceId) monSel = static_cast<int>(i);
    }
    if (monSel < 0 && !renderDevices_.empty()) {
        monSel = 0;
        for (size_t i = 0; i < renderDevices_.size(); ++i) {
            if (!renderDevices_[i].isVirtual) {
                monSel = static_cast<int>(i);
                break;
            }
        }
    }
    if (monSel >= 0) {
        SendMessageW(cmbMonitorDev_, CB_SETCURSEL, monSel, 0);
        config_.monitorDeviceId = renderDevices_[static_cast<size_t>(monSel)].id;
    }

    suppressEvents_ = false;
}

void TrayApp::populateGameList() {
    SendMessageW(lstGames_, LB_RESETCONTENT, 0, 0);
    for (const auto& g : config_.gameProcesses) {
        SendMessageW(lstGames_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(g.c_str()));
    }
}

void TrayApp::syncControlsFromConfig() {
    suppressEvents_ = true;

    SendMessageW(radOff_, BM_SETCHECK, config_.eqMode == EqSwitchMode::Off ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(radAuto_, BM_SETCHECK, config_.eqMode == EqSwitchMode::Auto ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(radForceNormal_, BM_SETCHECK, config_.eqMode == EqSwitchMode::ForceNormal ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(radForceGame_, BM_SETCHECK, config_.eqMode == EqSwitchMode::ForceGame ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(cmbChannelMode_, CB_SETCURSEL, static_cast<int>(config_.inputChannelMode), 0);
    SendMessageW(chkMonitor_, BM_SETCHECK, config_.monitorEnabled ? BST_CHECKED : BST_UNCHECKED, 0);

    SendMessageW(chkAiDenoise_, BM_SETCHECK, config_.aiDenoiseEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(cmbAiEngine_, CB_SETCURSEL, static_cast<int>(config_.aiEngine), 0);

    int aiPct = static_cast<int>(std::round(config_.aiDenoiseStrength * 100.0f));
    SendMessageW(sldAiStrength_, TBM_SETPOS, TRUE, aiPct);
    SetWindowTextW(lblAiStrength_, (std::to_wstring(aiPct) + L"%").c_str());

    int vadPct = static_cast<int>(std::round(config_.vadGateThreshold * 100.0f));
    SendMessageW(sldVadGate_, TBM_SETPOS, TRUE, vadPct);
    SetWindowTextW(lblVadGate_, (std::to_wstring(vadPct) + L"%").c_str());

    int gainDb = static_cast<int>(std::round(config_.inputGainDb));
    SendMessageW(sldInputGain_, TBM_SETPOS, TRUE, gainDb);
    SetWindowTextW(lblInputGain_, ((gainDb >= 0 ? L"+" : L"") + std::to_wstring(gainDb) + L"dB").c_str());

    int drPct = static_cast<int>(std::round(config_.dereverbAmount * 100.0f));
    SendMessageW(sldDereverb_, TBM_SETPOS, TRUE, drPct);
    SetWindowTextW(lblDereverb_, (std::to_wstring(drPct) + L"%").c_str());

    SendMessageW(chkVoiceFx_, BM_SETCHECK, config_.voiceFxEnabled ? BST_CHECKED : BST_UNCHECKED, 0);

    int wPct = static_cast<int>(std::round(config_.warmthAmount * 100.0f));
    SendMessageW(sldWarmth_, TBM_SETPOS, TRUE, wPct);
    SetWindowTextW(lblWarmth_, (std::to_wstring(wPct) + L"%").c_str());

    int dePct = static_cast<int>(std::round(config_.deEsserAmount * 100.0f));
    SendMessageW(sldDeEsser_, TBM_SETPOS, TRUE, dePct);
    SetWindowTextW(lblDeEsser_, (std::to_wstring(dePct) + L"%").c_str());

    int compPct = static_cast<int>(std::round(config_.compAmount * 100.0f));
    SendMessageW(sldComp_, TBM_SETPOS, TRUE, compPct);
    SetWindowTextW(lblComp_, (std::to_wstring(compPct) + L"%").c_str());

    SendMessageW(cmbFunVoice_, CB_SETCURSEL, static_cast<int>(config_.funVoiceMode), 0);
    int funPct = static_cast<int>(std::round(config_.funVoiceAmount * 100.0f));
    SendMessageW(sldFunAmount_, TBM_SETPOS, TRUE, funPct);
    SetWindowTextW(lblFunAmount_, (std::to_wstring(funPct) + L"%").c_str());

    SendMessageW(chkAutoRun_, BM_SETCHECK, ConfigStore::isAutoRunEnabled() ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(cmbLanguage_, CB_SETCURSEL, config_.language == AppLang::EnUS ? 1 : 0, 0);

    suppressEvents_ = false;
    updatePadCoordsLabel();
    InvalidateRect(colorPad_, nullptr, FALSE);
}

void TrayApp::pushDspParams() {
    auto& p = router_.dsp().params();
    p.aiDenoiseEnabled.store(config_.aiDenoiseEnabled, std::memory_order_relaxed);
    p.aiEngine.store(static_cast<int>(config_.aiEngine), std::memory_order_relaxed);
    p.aiDenoiseStrength.store(config_.aiDenoiseStrength, std::memory_order_relaxed);
    p.vadGateThreshold.store(config_.vadGateThreshold, std::memory_order_relaxed);
    p.dereverbAmount.store(config_.dereverbAmount, std::memory_order_relaxed);
    p.inputGainDb.store(config_.inputGainDb, std::memory_order_relaxed);

    p.voiceFxEnabled.store(config_.voiceFxEnabled, std::memory_order_relaxed);
    p.colorX.store(config_.colorX, std::memory_order_relaxed);
    p.colorY.store(config_.colorY, std::memory_order_relaxed);
    p.warmthAmount.store(config_.warmthAmount, std::memory_order_relaxed);
    p.deEsserAmount.store(config_.deEsserAmount, std::memory_order_relaxed);
    p.compAmount.store(config_.compAmount, std::memory_order_relaxed);
    p.funVoiceMode.store(static_cast<int>(config_.funVoiceMode), std::memory_order_relaxed);
    p.funVoiceAmount.store(config_.funVoiceAmount, std::memory_order_relaxed);

    router_.setChannelMode(config_.inputChannelMode);
}

void TrayApp::evaluateEqState(bool forceApply) {
    const bool isEn = (config_.language == AppLang::EnUS);

    if (config_.eqMode == EqSwitchMode::Off) {
        const bool changed = !isEqBypassed_;
        isEqBypassed_ = true;
        isGameModeActive_ = false;
        activeGameName_.clear();
        if (forceApply || changed) {
            std::wstring err;
            if (!eapo_.applyBypass(isEn, err)) lastErrorText_ = err;
            else lastErrorText_.clear();
            addOrUpdateTrayIcon();
            updateStatusBanner();
        }
        return;
    }

    bool wantGame = false;
    std::wstring matchedGame;
    if (config_.eqMode == EqSwitchMode::ForceGame) wantGame = true;
    else if (config_.eqMode == EqSwitchMode::ForceNormal) wantGame = false;
    else {
        matchedGame = ProcessMonitor::findRunningGame(config_.gameProcesses);
        wantGame = !matchedGame.empty();
    }

    const bool stateChanged = isEqBypassed_ || (wantGame != isGameModeActive_) || (matchedGame != activeGameName_);
    isEqBypassed_ = false;
    isGameModeActive_ = wantGame;
    activeGameName_ = matchedGame;

    const std::wstring& targetFile = wantGame ? config_.gameEqFile : config_.normalEqFile;
    if (forceApply || stateChanged || ConfigStore::toLower(targetFile) != ConfigStore::toLower(eapo_.lastAppliedProfile())) {
        std::wstring err;
        if (!targetFile.empty()) {
            if (!eapo_.applyLocalProfile(targetFile, isEn, err)) lastErrorText_ = err;
            else lastErrorText_.clear();
        }
        addOrUpdateTrayIcon();
        updateStatusBanner();
    }
}

void TrayApp::toggleMicEngine(bool enable) {
    const auto& t = tr(config_.language);
    if (enable) {
        std::wstring err;
        if (router_.start(config_.captureDeviceId, config_.renderDeviceId,
                          config_.monitorEnabled, config_.monitorDeviceId,
                          config_.inputChannelMode, config_.language == AppLang::EnUS, err)) {
            config_.micAutoStart = !config_.renderDeviceId.empty();
            SetWindowTextW(btnToggleMic_, t.btnStopMic);
            lastErrorText_.clear();
        } else {
            config_.micAutoStart = false;
            SetWindowTextW(btnToggleMic_, t.btnStartMic);
            MessageBoxW(hwnd_, err.c_str(), L"Klara", MB_ICONINFORMATION | MB_OK);
        }
    } else {
        router_.stop();
        config_.micAutoStart = false;
        config_.monitorEnabled = false;
        syncControlsFromConfig();
        SetWindowTextW(btnToggleMic_, t.btnStartMic);
        SendMessageW(prgLevel_, PBM_SETPOS, 0, 0);
        SetWindowTextW(lblVad_, t.vadIdle);
    }
    saveConfig();
    addOrUpdateTrayIcon();
    updateStatusBanner();
}

void TrayApp::openTwoStepCalibWizard() {
    const bool wasRunning = router_.isRunning();
    bool startedTempCapture = false;

    if (!wasRunning) {
        std::wstring err;
        if (!router_.start(config_.captureDeviceId, L"", false, L"",
                           config_.inputChannelMode, config_.language == AppLang::EnUS, err, true)) {
            MessageBoxW(hwnd_, err.c_str(), L"Klara", MB_ICONWARNING | MB_OK);
            return;
        }
        startedTempCapture = true;
    }

    CalibResult res = showTwoStepCalibModal(hInstance_, hwnd_, uiFont_, boldFont_, poemFont_,
                                            dpi_, config_.language, router_.dsp());

    if (startedTempCapture) {
        router_.stop();
    }

    if (res.applied) {
        config_.aiDenoiseEnabled = true;
        config_.inputGainDb = res.gainDb;
        config_.aiDenoiseStrength = res.aiStrength;
        config_.vadGateThreshold = res.vadGate;
        config_.dereverbAmount = res.dereverb;
        syncControlsFromConfig();
        pushDspParams();
        saveConfig();
    }
}

void TrayApp::openEqProfilesFolder() {
    ShellExecuteW(hwnd_, L"open", eapo_.localProfilesDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void TrayApp::openRunningWindowPicker() {
    std::wstring chosen = showRunningWindowPickerDialog(hInstance_, hwnd_, uiFont_, dpi_, config_.language);
    if (!chosen.empty()) addGameProcess(chosen);
}

void TrayApp::browseExeFile() {
    const auto& t = tr(config_.language);
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = t.browseExeFilter;
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = t.browseExeTitle;
    if (GetOpenFileNameW(&ofn)) {
        addGameProcess(std::filesystem::path(fileBuf).filename().wstring());
    }
}

void TrayApp::addGameProcess(const std::wstring& exeName) {
    std::wstring lower = ConfigStore::toLower(exeName);
    if (lower.empty()) return;
    if (std::find(config_.gameProcesses.begin(), config_.gameProcesses.end(), lower) == config_.gameProcesses.end()) {
        config_.gameProcesses.push_back(lower);
        std::sort(config_.gameProcesses.begin(), config_.gameProcesses.end());
        populateGameList();
        saveConfig();
        evaluateEqState(true);
    }
}

void TrayApp::removeSelectedGame() {
    LRESULT sel = SendMessageW(lstGames_, LB_GETCURSEL, 0, 0);
    if (sel >= 0 && static_cast<size_t>(sel) < config_.gameProcesses.size()) {
        config_.gameProcesses.erase(config_.gameProcesses.begin() + sel);
        populateGameList();
        saveConfig();
        evaluateEqState(true);
    }
}

void TrayApp::saveConfig() {
    ConfigStore::save(config_);
}

HICON TrayApp::buildStatusIcon(EqSwitchMode activeEqVisual, bool isMicRunning) {
    const int size = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC screenDc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP colorBmp = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, nullptr);

    if (bits) {
        auto* px = reinterpret_cast<uint32_t*>(bits);
        uint32_t bg = 0xFF1F8A9Eu;
        if (activeEqVisual == EqSwitchMode::Off) bg = 0xFF6B7280u;
        else if (activeEqVisual == EqSwitchMode::ForceGame) bg = 0xFFE8532Au;

        const uint32_t fg = 0xFFFFFFFFu;
        const uint32_t micDot = 0xFF34E067u;
        const float cx = 15.5f, cy = 15.5f;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                float dx = static_cast<float>(x) - cx;
                float dy = static_cast<float>(y) - cy;
                float r = std::sqrt(dx * dx + dy * dy);
                uint32_t col = 0x00000000u;

                if (r <= 14.5f) {
                    col = bg;
                    bool isBand = (y <= 17 && r >= 6.8f && r <= 9.6f);
                    bool isLeftCup = (x >= 6 && x <= 10 && y >= 15 && y <= 23);
                    bool isRightCup = (x >= 21 && x <= 25 && y >= 15 && y <= 23);
                    if (isBand || isLeftCup || isRightCup) col = fg;
                }
                if (isMicRunning) {
                    float mdx = static_cast<float>(x) - 25.0f;
                    float mdy = static_cast<float>(y) - 25.0f;
                    float mr = std::sqrt(mdx * mdx + mdy * mdy);
                    if (mr <= 5.2f) col = (mr <= 3.8f) ? micDot : 0xFF102018u;
                }
                px[y * size + x] = col;
            }
        }
    }

    ReleaseDC(nullptr, screenDc);
    ICONINFO ii{TRUE, 0, 0, maskBmp, colorBmp};
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return icon;
}

void TrayApp::addOrUpdateTrayIcon() {
    const auto& t = tr(config_.language);
    EqSwitchMode vis = isEqBypassed_ ? EqSwitchMode::Off
                                     : (isGameModeActive_ ? EqSwitchMode::ForceGame : EqSwitchMode::ForceNormal);
    HICON newIcon = buildStatusIcon(vis, router_.isRunning());
    if (currentIcon_) DestroyIcon(currentIcon_);
    currentIcon_ = newIcon;

    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(currentIcon_));
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(currentIcon_));

    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = currentIcon_;

    std::wstring eqPart = isEqBypassed_
        ? std::wstring(t.tipOffEq)
        : (std::wstring(isGameModeActive_ ? t.tipGameEq : t.tipNormalEq) + L" (" +
           (isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile) + L")");
    std::wstring tip = L"Klara | " + eqPart + L" | Mic:" +
                       (router_.isRunning() ? t.tipMicOn : t.tipMicOff);
    if (tip.size() >= 127) tip.resize(127);
    wcscpy_s(nid_.szTip, tip.c_str());

    if (!trayAdded_) trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    else Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayApp::removeTrayIcon() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayAdded_ = false;
    }
}

void TrayApp::updateStatusBanner() {
    const auto& t = tr(config_.language);
    std::wstring text;
    if (!lastErrorText_.empty()) {
        text = std::wstring(t.statusNotice) + lastErrorText_;
    } else if (isEqBypassed_) {
        text = std::wstring(t.statusEqPrefix) + t.modeOff + t.statusMicPrefix +
               (router_.isRunning() ? t.statusRunning : t.statusStopped);
        if (router_.isRunning() && config_.monitorEnabled) text += t.statusMonitorOn;
        if (config_.funVoiceMode != FunVoiceMode::Off) {
            text += L"  [FX: ";
            text += t.funModes[static_cast<int>(config_.funVoiceMode)];
            text += L"]";
        }
    } else {
        std::wstring modeStr = isGameModeActive_ ? t.modeGame : t.modeNormal;
        std::wstring activeEq = isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile;
        text = std::wstring(t.statusEqPrefix) + modeStr + L" (" + activeEq + L")";
        if (isGameModeActive_ && !activeGameName_.empty()) text += L" [" + activeGameName_ + L"]";
        text += t.statusMicPrefix;
        text += router_.isRunning() ? t.statusRunning : t.statusStopped;
        if (router_.isRunning() && config_.monitorEnabled) text += t.statusMonitorOn;
        if (config_.funVoiceMode != FunVoiceMode::Off) {
            text += L"  [FX: ";
            text += t.funModes[static_cast<int>(config_.funVoiceMode)];
            text += L"]";
        }
    }
    SetWindowTextW(lblStatus_, text.c_str());

    if (lblMicRoute_) {
        std::wstring routeText;
        if (!router_.isRunning()) {
            routeText = L" " + std::wstring(t.micRouteStopped);
        } else if (config_.renderDeviceId.empty()) {
            routeText = L" " + std::wstring(t.micRouteMonitorOnly);
        } else {
            std::wstring outName = L"Virtual Output";
            for (const auto& d : virtualRenderDevices_) {
                if (d.id == config_.renderDeviceId) {
                    outName = d.name;
                    break;
                }
            }
            routeText = L" " + std::wstring(t.micRouteVirtualPrefix) + outName +
                        (config_.monitorEnabled ? t.micRouteVirtualMonOn : t.micRouteVirtualMonOff);
        }
        SetWindowTextW(lblMicRoute_, routeText.c_str());
    }
}

void TrayApp::updateTelemetryUi() {
    if (!IsWindowVisible(hwnd_) || !router_.isRunning()) return;

    const auto& trs = tr(config_.language);
    const auto& t = router_.dsp().telemetry();
    float peak = t.outputPeak.load(std::memory_order_relaxed);
    int barVal = 0;
    if (peak > 1e-4f) {
        float db = 20.0f * std::log10(peak);
        barVal = std::clamp(static_cast<int>((db + 60.0f) * (100.0f / 60.0f)), 0, 100);
    }
    SendMessageW(prgLevel_, PBM_SETPOS, barVal, 0);

    int vadPct = static_cast<int>(std::round(t.vadProb.load(std::memory_order_relaxed) * 100.0f));
    bool gateOpen = t.gateOpen.load(std::memory_order_relaxed);
    const wchar_t* gateWord = (config_.language == AppLang::EnUS)
        ? (gateOpen ? L"Open" : L"Muted")
        : (gateOpen ? L"收音" : L"屏蔽噪音");

    wchar_t buf[64];
    swprintf_s(buf, trs.vadFormat, vadPct, gateWord);
    SetWindowTextW(lblVad_, buf);
}

void TrayApp::showTrayContextMenu() {
    const auto& t = tr(config_.language);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_OPEN_WINDOW, t.menuOpenWindow);
    SetMenuDefaultItem(menu, IDM_OPEN_WINDOW, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::Off ? MF_CHECKED : 0),
                IDM_MODE_OFF, t.menuModeOff);
    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::Auto ? MF_CHECKED : 0),
                IDM_MODE_AUTO, t.menuModeAuto);
    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::ForceNormal ? MF_CHECKED : 0),
                IDM_MODE_NORMAL, t.menuModeNormal);
    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::ForceGame ? MF_CHECKED : 0),
                IDM_MODE_GAME, t.menuModeGame);

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (router_.isRunning() ? MF_CHECKED : 0),
                IDM_TOGGLE_MIC, t.menuToggleMic);
    AppendMenuW(menu, MF_STRING | (config_.monitorEnabled ? MF_CHECKED : 0),
                IDM_TOGGLE_MONITOR, t.menuToggleMonitor);
    AppendMenuW(menu, MF_STRING | (config_.aiDenoiseEnabled ? MF_CHECKED : 0),
                IDM_TOGGLE_AI, t.menuToggleAi);
    AppendMenuW(menu, MF_STRING | (config_.voiceFxEnabled ? MF_CHECKED : 0),
                IDM_TOGGLE_FX, t.menuToggleFx);

    // Quick Fun Voice Effects submenu right in system tray
    HMENU funSub = CreatePopupMenu();
    for (int i = 0; i < 8; ++i) {
        AppendMenuW(funSub, MF_STRING | (static_cast<int>(config_.funVoiceMode) == i ? MF_CHECKED : 0),
                    IDM_FUN_BASE + i, t.funModes[i]);
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(funSub), t.menuFunVoiceSub);

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_SWITCH_LANG, t.menuSwitchLang);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, t.menuExit);

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT TrayApp::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        trayAdded_ = false;
        addOrUpdateTrayIcon();
        return 0;
    }

    switch (msg) {
        case WM_TRAYICON:
            if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
                ShowWindow(hwnd_, SW_SHOW);
                ShowWindow(hwnd_, SW_RESTORE);
                SetForegroundWindow(hwnd_);
            } else if (lParam == WM_RBUTTONUP) {
                showTrayContextMenu();
            }
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_GAME_POLL) evaluateEqState(false);
            else if (wParam == TIMER_TELEMETRY) updateTelemetryUi();
            return 0;

        case WM_HSCROLL: {
            if (suppressEvents_) return 0;
            HWND src = reinterpret_cast<HWND>(lParam);
            if (src == sldAiStrength_) {
                int v = static_cast<int>(SendMessageW(sldAiStrength_, TBM_GETPOS, 0, 0));
                config_.aiDenoiseStrength = static_cast<float>(v) / 100.0f;
                SetWindowTextW(lblAiStrength_, (std::to_wstring(v) + L"%").c_str());
                pushDspParams();
                saveConfig();
            } else if (src == sldVadGate_) {
                int v = static_cast<int>(SendMessageW(sldVadGate_, TBM_GETPOS, 0, 0));
                config_.vadGateThreshold = static_cast<float>(v) / 100.0f;
                SetWindowTextW(lblVadGate_, (std::to_wstring(v) + L"%").c_str());
                pushDspParams();
                saveConfig();
            } else if (src == sldInputGain_) {
                int v = static_cast<int>(SendMessageW(sldInputGain_, TBM_GETPOS, 0, 0));
                config_.inputGainDb = static_cast<float>(v);
                SetWindowTextW(lblInputGain_, ((v >= 0 ? L"+" : L"") + std::to_wstring(v) + L"dB").c_str());
                pushDspParams();
                saveConfig();
            } else if (src == sldDereverb_) {
                int v = static_cast<int>(SendMessageW(sldDereverb_, TBM_GETPOS, 0, 0));
                config_.dereverbAmount = static_cast<float>(v) / 100.0f;
                SetWindowTextW(lblDereverb_, (std::to_wstring(v) + L"%").c_str());
                pushDspParams();
                saveConfig();
            } else if (src == sldWarmth_) {
                int v = static_cast<int>(SendMessageW(sldWarmth_, TBM_GETPOS, 0, 0));
                config_.warmthAmount = static_cast<float>(v) / 100.0f;
                SetWindowTextW(lblWarmth_, (std::to_wstring(v) + L"%").c_str());
                pushDspParams();
                saveConfig();
            } else if (src == sldDeEsser_) {
                int v = static_cast<int>(SendMessageW(sldDeEsser_, TBM_GETPOS, 0, 0));
                config_.deEsserAmount = static_cast<float>(v) / 100.0f;
                SetWindowTextW(lblDeEsser_, (std::to_wstring(v) + L"%").c_str());
                pushDspParams();
                saveConfig();
            } else if (src == sldComp_) {
                int v = static_cast<int>(SendMessageW(sldComp_, TBM_GETPOS, 0, 0));
                config_.compAmount = static_cast<float>(v) / 100.0f;
                SetWindowTextW(lblComp_, (std::to_wstring(v) + L"%").c_str());
                pushDspParams();
                saveConfig();
            } else if (src == sldFunAmount_) {
                int v = static_cast<int>(SendMessageW(sldFunAmount_, TBM_GETPOS, 0, 0));
                config_.funVoiceAmount = static_cast<float>(v) / 100.0f;
                SetWindowTextW(lblFunAmount_, (std::to_wstring(v) + L"%").c_str());
                pushDspParams();
                saveConfig();
            }
            return 0;
        }

        case WM_COMMAND: {
            if (suppressEvents_) return 0;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);

            switch (id) {
                case ID_CMB_NORMAL_EQ:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbNormalEq_, CB_GETCURSEL, 0, 0);
                        if (idx >= 0 && static_cast<size_t>(idx) < eqProfiles_.size()) {
                            config_.normalEqFile = eqProfiles_[static_cast<size_t>(idx)];
                            saveConfig();
                            evaluateEqState(true);
                        }
                    }
                    break;
                case ID_CMB_GAME_EQ:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbGameEq_, CB_GETCURSEL, 0, 0);
                        if (idx >= 0 && static_cast<size_t>(idx) < eqProfiles_.size()) {
                            config_.gameEqFile = eqProfiles_[static_cast<size_t>(idx)];
                            saveConfig();
                            evaluateEqState(true);
                        }
                    }
                    break;
                case ID_BTN_REFRESH_EQ:
                    populateEqProfiles();
                    evaluateEqState(true);
                    break;
                case ID_BTN_OPEN_EQ_DIR:
                    openEqProfilesFolder();
                    break;

                case ID_RAD_OFF:
                case IDM_MODE_OFF:
                    config_.eqMode = EqSwitchMode::Off;
                    syncControlsFromConfig();
                    saveConfig();
                    evaluateEqState(true);
                    break;
                case ID_RAD_AUTO:
                case IDM_MODE_AUTO:
                    config_.eqMode = EqSwitchMode::Auto;
                    syncControlsFromConfig();
                    saveConfig();
                    evaluateEqState(true);
                    break;
                case ID_RAD_FORCE_NORMAL:
                case IDM_MODE_NORMAL:
                    config_.eqMode = EqSwitchMode::ForceNormal;
                    syncControlsFromConfig();
                    saveConfig();
                    evaluateEqState(true);
                    break;
                case ID_RAD_FORCE_GAME:
                case IDM_MODE_GAME:
                    config_.eqMode = EqSwitchMode::ForceGame;
                    syncControlsFromConfig();
                    saveConfig();
                    evaluateEqState(true);
                    break;

                case ID_BTN_ADD_RUNNING: openRunningWindowPicker(); break;
                case ID_BTN_ADD_BROWSE:  browseExeFile(); break;
                case ID_BTN_REMOVE_GAME: removeSelectedGame(); break;

                case ID_CMB_INPUT_DEV:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbInputDev_, CB_GETCURSEL, 0, 0);
                        if (idx >= 0 && static_cast<size_t>(idx) < captureDevices_.size()) {
                            config_.captureDeviceId = captureDevices_[static_cast<size_t>(idx)].id;
                            saveConfig();
                            if (router_.isRunning()) toggleMicEngine(true);
                        }
                    }
                    break;
                case ID_CMB_OUTPUT_DEV:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbOutputDev_, CB_GETCURSEL, 0, 0);
                        if (idx == 0) config_.renderDeviceId.clear();
                        else if (idx > 0 && static_cast<size_t>(idx - 1) < virtualRenderDevices_.size()) {
                            config_.renderDeviceId = virtualRenderDevices_[static_cast<size_t>(idx - 1)].id;
                        }
                        saveConfig();
                        if (router_.isRunning()) {
                            if (config_.renderDeviceId.empty() && !config_.monitorEnabled) toggleMicEngine(false);
                            else toggleMicEngine(true);
                        }
                    }
                    break;
                case ID_CMB_MONITOR_DEV:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbMonitorDev_, CB_GETCURSEL, 0, 0);
                        if (idx >= 0 && static_cast<size_t>(idx) < renderDevices_.size()) {
                            config_.monitorDeviceId = renderDevices_[static_cast<size_t>(idx)].id;
                            saveConfig();
                            if (router_.isRunning() && config_.monitorEnabled) {
                                router_.updateMonitor(true, config_.monitorDeviceId);
                            }
                        }
                    }
                    break;
                case ID_CHK_MONITOR:
                    config_.monitorEnabled = (SendMessageW(chkMonitor_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    saveConfig();
                    if (config_.monitorEnabled) {
                        if (!router_.isRunning()) toggleMicEngine(true);
                        else { router_.updateMonitor(true, config_.monitorDeviceId); updateStatusBanner(); }
                    } else if (router_.isRunning()) {
                        if (config_.renderDeviceId.empty()) toggleMicEngine(false);
                        else { router_.updateMonitor(false, config_.monitorDeviceId); updateStatusBanner(); }
                    }
                    break;
                case IDM_TOGGLE_MONITOR:
                    config_.monitorEnabled = !config_.monitorEnabled;
                    syncControlsFromConfig();
                    saveConfig();
                    if (config_.monitorEnabled) {
                        if (!router_.isRunning()) toggleMicEngine(true);
                        else { router_.updateMonitor(true, config_.monitorDeviceId); updateStatusBanner(); }
                    } else if (router_.isRunning()) {
                        if (config_.renderDeviceId.empty()) toggleMicEngine(false);
                        else { router_.updateMonitor(false, config_.monitorDeviceId); updateStatusBanner(); }
                    }
                    break;

                case ID_CMB_CH_MODE:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbChannelMode_, CB_GETCURSEL, 0, 0);
                        if (idx >= 0 && idx <= 2) {
                            config_.inputChannelMode = static_cast<InputChannelMode>(idx);
                            pushDspParams();
                            saveConfig();
                        }
                    }
                    break;
                case ID_BTN_REFRESH_AUDIO:
                    populateAudioDevices();
                    updateStatusBanner();
                    break;
                case ID_BTN_SOUND_CPL:
                    ShellExecuteW(hwnd_, L"open", L"control.exe", L"mmsys.cpl sounds", nullptr, SW_SHOWNORMAL);
                    break;

                case ID_BTN_TOGGLE_MIC:
                case IDM_TOGGLE_MIC:
                    toggleMicEngine(!router_.isRunning());
                    break;

                case ID_CHK_AI_DENOISE:
                    config_.aiDenoiseEnabled = (SendMessageW(chkAiDenoise_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    pushDspParams();
                    saveConfig();
                    break;
                case IDM_TOGGLE_AI:
                    config_.aiDenoiseEnabled = !config_.aiDenoiseEnabled;
                    syncControlsFromConfig();
                    pushDspParams();
                    saveConfig();
                    break;
                case ID_CMB_AI_ENGINE:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbAiEngine_, CB_GETCURSEL, 0, 0);
                        config_.aiEngine = (idx == 0) ? AiDenoiseEngine::DeepFilterNet3 : AiDenoiseEngine::Rnnoise;
                        pushDspParams();
                        saveConfig();
                    }
                    break;
                case ID_BTN_CALIB_WIZARD:
                    openTwoStepCalibWizard();
                    break;

                case ID_CHK_VOICE_FX:
                    config_.voiceFxEnabled = (SendMessageW(chkVoiceFx_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    pushDspParams();
                    saveConfig();
                    InvalidateRect(colorPad_, nullptr, FALSE);
                    break;
                case IDM_TOGGLE_FX:
                    config_.voiceFxEnabled = !config_.voiceFxEnabled;
                    syncControlsFromConfig();
                    pushDspParams();
                    saveConfig();
                    InvalidateRect(colorPad_, nullptr, FALSE);
                    break;

                // 5 Curated Studio Presets (x, y, warmth, deEsser, comp)
                case ID_BTN_PRESET_FLAT:   applyVoicePreset( 0.00f, -0.50f, 0.00f, 0.00f, 0.00f); break;
                case ID_BTN_PRESET_RADIO:  applyVoicePreset(-0.45f, -0.35f, 0.55f, 0.45f, 0.50f); break;
                case ID_BTN_PRESET_SINGER: applyVoicePreset(-0.10f,  0.55f, 0.35f, 0.55f, 0.55f); break;
                case ID_BTN_PRESET_COMMS:  applyVoicePreset( 0.35f, -0.50f, 0.15f, 0.40f, 0.45f); break;
                case ID_BTN_PRESET_SOFT:   applyVoicePreset(-0.25f,  0.18f, 0.45f, 0.50f, 0.35f); break;

                case ID_CMB_FUN_VOICE:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbFunVoice_, CB_GETCURSEL, 0, 0);
                        if (idx >= 0 && idx <= 7) {
                            config_.funVoiceMode = static_cast<FunVoiceMode>(idx);
                            pushDspParams();
                            saveConfig();
                            updateStatusBanner();
                        }
                    }
                    break;
                case IDM_FUN_BASE + 0:
                case IDM_FUN_BASE + 1:
                case IDM_FUN_BASE + 2:
                case IDM_FUN_BASE + 3:
                case IDM_FUN_BASE + 4:
                case IDM_FUN_BASE + 5:
                case IDM_FUN_BASE + 6:
                case IDM_FUN_BASE + 7:
                    config_.funVoiceMode = static_cast<FunVoiceMode>(id - IDM_FUN_BASE);
                    syncControlsFromConfig();
                    pushDspParams();
                    saveConfig();
                    updateStatusBanner();
                    break;

                case ID_CHK_AUTORUN: {
                    bool en = (SendMessageW(chkAutoRun_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    ConfigStore::setAutoRunEnabled(en);
                    config_.startMinimized = en;
                    saveConfig();
                    break;
                }
                case ID_CMB_LANGUAGE:
                    if (code == CBN_SELCHANGE) {
                        LRESULT idx = SendMessageW(cmbLanguage_, CB_GETCURSEL, 0, 0);
                        config_.language = (idx == 1) ? AppLang::EnUS : AppLang::ZhCN;
                        saveConfig();
                        applyLanguage();
                    }
                    break;
                case IDM_SWITCH_LANG:
                    config_.language = (config_.language == AppLang::ZhCN) ? AppLang::EnUS : AppLang::ZhCN;
                    saveConfig();
                    applyLanguage();
                    break;

                case ID_BTN_HIDE_TRAY:
                    hideToTray();
                    break;

                case IDM_OPEN_WINDOW:
                    ShowWindow(hwnd_, SW_SHOW);
                    ShowWindow(hwnd_, SW_RESTORE);
                    SetForegroundWindow(hwnd_);
                    break;
                case IDM_EXIT:
                    KillTimer(hwnd_, TIMER_GAME_POLL);
                    KillTimer(hwnd_, TIMER_TELEMETRY);
                    router_.stop();
                    removeTrayIcon();
                    DestroyWindow(hwnd_);
                    break;
            }
            return 0;
        }

        case WM_CHAR:
        case WM_SYSCHAR:
            return 0;

        case WM_CLOSE:
            hideToTray();
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace audiohub
