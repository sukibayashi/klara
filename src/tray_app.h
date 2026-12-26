#pragma once

#include "app_config.h"
#include "autoeq_db.h"
#include "eapo_manager.h"
#include "eq_profile.h"
#include "hearing_tuner.h"
#include "klara_apo_installer.h"
#include "process_monitor.h"
#include "updater.h"
#include "wasapi_router.h"

#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;
struct ID3D11RenderTargetView;
struct ID3D11ShaderResourceView;
struct ImFont;

namespace audiohub {

class TrayApp {
public:
    explicit TrayApp(HINSTANCE hInstance);
    ~TrayApp();

    bool init(bool startMinimized);
    int runMessageLoop();
    void setVersionOverride(const std::string& ver) { versionOverride_ = ver; }

    static constexpr const wchar_t* kWindowClassName = L"KlaraMainWindow";

private:
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static void CALLBACK winEventProc(HWINEVENTHOOK hHook, DWORD event, HWND hwnd,
                                      LONG idObject, LONG idChild, DWORD dwEventThread, DWORD dwmsEventTime);
    LRESULT wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    // DirectX 11 (4x MSAA) + ImGui lifecycle (lazy-initialized on show, fully destroyed on hide to tray -> 0 GPU / 0 driver threads!)
    bool ensureUiInitialized();
    void releaseUiResources();
    bool createDeviceD3D();
    void cleanupDeviceD3D();
    void createRenderTarget();
    void cleanupRenderTarget();
    void applyImGuiTheme();
    void applyWindowTitlebarTheme();
    void renderFrame();

    float S(float px) const { return px * uiScale_; }

    // Single-Screen Horizontal Dual-Pane Layout (Borderless Titlebar + Status Bar + Left EQ + Right Mic)
    void drawCustomTitlebar(float width);
    void drawTopHeader(float width);
    void drawLeftEqPane(float width, float height);
    void drawRightMicPane(float width, float height);

    // Clean Modals
    void drawApoEngineModal();
    void drawGameManagerModal();
    void drawCalibWizardModal();
    void drawWindowPickerModal();
    void drawSaveAsEqModal();
    void drawAboutModal();
    void drawUpdateModal();
    void drawHeadphoneMatchModal();
    void drawOnboardingBackdrop(void* rootDrawList);
    void drawOnboardingCard();

    // Background async helpers (Update check/download + AutoEq 5000+ DB + Config export/import)
    std::string effectiveVersion() const { return versionOverride_.empty() ? AppUpdater::kCurrentVersion : versionOverride_; }
    void startUpdateCheckAsync(bool userTriggered = false);
    void startUpdateDownloadAsync();
    void startAutoEqLoadAsync(bool forceOnline = false);
    void applyAutoEqSelection(const AutoEqEntry& entry);
    void exportFullConfig();
    void importFullConfig();
    void markVoiceCustom();

    // Global Undo/Redo snapshot covering BOTH Left EQ & Right Mic Studio (including Two-Step Calibration!)
    struct GlobalUndoSnapshot {
        EqProfile eq;
        bool hasUnsavedDraft = false;
        std::wstring draftName;
        bool aiDenoiseEnabled = true;
        AiDenoiseEngine aiEngine = AiDenoiseEngine::DeepFilterNet3;
        bool gameLightweightMic = true;
        float aiDenoiseStrength = 0.40f;
        float vadGateThreshold = 0.60f;
        float dereverbAmount = 0.15f;
        float inputGainDb = 1.0f;
        bool voiceFxEnabled = true;
        int voicePresetIdx = 4;
        float voiceMasterIntensity = 0.72f;
        float colorX = -0.15f;
        float colorY = 0.22f;
        float warmthAmount = 0.35f;
        float deEsserAmount = 0.50f;
        float compAmount = 0.35f;
        FunVoiceMode funVoiceMode = FunVoiceMode::Off;
        float funVoiceAmount = 0.60f;
    };

    GlobalUndoSnapshot captureGlobalSnapshot() const;
    void restoreGlobalSnapshot(const GlobalUndoSnapshot& snap);

    // EQ & Global editor helpers
    void loadProfileIntoEditor(const std::wstring& fileName);
    void livePreviewEditorEq();
    void saveEditorEq(const std::wstring& targetName);
    void deleteEditorEq();
    void pushEqUndoSnapshot();
    bool undoEqEdit();
    bool redoEqEdit();
    void sortEqBandsKeepSelection();
    void refreshClipboardEqAvailability();
    bool tryPasteEqFromClipboard(bool showErrorNotice);
    void saveEqDraftCache();
    void loadEqDraftCacheIfAny();
    void clearEqDraftCache();
    void resetEditorToSavedFile();
    void setHearingImeSuppressed(bool suppress);
    void refreshApoStatus();
    void runApoAction(bool isInstall, const std::wstring& targetGuid);
    void syncActiveOutputDevice(bool loadSavedBinding);
    void persistCurrentDeviceEqBinding();

    // Game icon texture cache (anti-cheat safe: WM_GETICON / SHGetFileInfoW / passive registry)
    ID3D11ShaderResourceView* getOrLoadGameIcon(const std::wstring& exeLower);
    void cacheIconFromHicon(const std::wstring& exeLower, HICON hIcon);
    void cacheIconFromExePath(const std::wstring& exeLower, const std::wstring& fullExePath);
    void clearGameIconCache();

    // Core app logic
    void refreshEqProfiles();
    void refreshAudioDevices();
    void pushDspParams();
    void evaluateEqState(bool forceApply = false);
    void toggleMicEngine(bool enable);
    void applyVoicePreset(int idx, float x, float y, float warmth, float deEsser, float comp);
    void addGameProcess(const std::wstring& exeName);
    void browseExeFile();
    void saveConfig();
    void hideToTray();
    void showFromTray();

    // System tray
    void addOrUpdateTrayIcon();
    void removeTrayIcon();
    void showTrayContextMenu();
    HICON buildStatusIcon(EqSwitchMode activeEqVisual, bool isMicRunning);

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    float uiScale_ = 1.0f;
    UINT resizeWidth_ = 0;
    UINT resizeHeight_ = 0;
    bool quitRequested_ = false;

    // DirectX 11
    ID3D11Device* d3dDevice_ = nullptr;
    ID3D11DeviceContext* d3dContext_ = nullptr;
    IDXGISwapChain* swapChain_ = nullptr;
    ID3D11RenderTargetView* mainRtv_ = nullptr;
    bool imguiReady_ = false;
    ImFont* fontRegular_ = nullptr;
    ImFont* fontBold_ = nullptr;
    ImFont* fontSmall_ = nullptr;
    float eqModeAnimPos_ = 1.0f;

    // Tray
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    HICON currentIcon_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;

    bool themeDirty_ = false;
    bool dpiDirty_ = false;
    bool hideToTrayPending_ = false;
    int micBootRetryCount_ = 0;
    HWINEVENTHOOK fgEventHook_ = nullptr;
    static TrayApp* sInstance_;
    std::string versionOverride_;

    // Core subsystems
    AppConfig config_;
    EapoManager eapo_;
    WasapiRouter router_;

    // Live state
    bool isEqBypassed_ = false;
    bool isGameModeActive_ = false;
    bool isAnyGameRunning_ = false;
    std::wstring activeGameName_;
    std::wstring lastErrorText_;

    // Cached device & profile lists
    std::vector<std::wstring> eqProfiles_;
    std::vector<AudioDeviceInfo> captureDevices_;
    std::vector<AudioDeviceInfo> renderDevices_;
    std::vector<AudioDeviceInfo> virtualRenderDevices_;

    // Parametric EQ Editor state
    EqProfile editorEq_;
    int selectedBandIdx_ = 0;
    bool editorDirty_ = false;
    bool editorPreviewPending_ = false;
    ULONGLONG lastLiveApplyTick_ = 0;
    int draggingGraphBand_ = -1;
    float draggingStartMouseY_ = 0.0f;
    float draggingStartGainDb_ = 0.0f;

    // Inline click-to-type editor directly on EQ faders (col -1 = Preamp, >=0 = band; field 0 = dB, 1 = Hz, 2 = Q)
    int inlineEditCol_ = -99;
    int inlineEditField_ = 0;
    float inlineEditVal_ = 0.0f;
    char inlineEditBuf_[32] = {};
    bool inlineEditFocus_ = false;
    bool hasUnsavedPasteDraft_ = false;
    std::wstring pasteDraftSuggestedName_;
    DWORD lastClipboardSeq_ = 0xFFFFFFFFu;
    bool clipboardHasValidEq_ = false;
    std::vector<GlobalUndoSnapshot> undoStack_;
    std::vector<GlobalUndoSnapshot> redoStack_;
    ULONGLONG lastWheelUndoTick_ = 0;
    int lastWheelUndoCol_ = -99;
    bool micDragUndoPending_ = false;
    float cfgMenuAnchorX_ = 0.0f;
    float cfgMenuAnchorY_ = 0.0f;
    float voiceMasterIntensity_ = 0.72f;

    // Interactive 4-Step Spotlight Onboarding Guide state & live UI anchor rectangles
    bool onboardingActive_ = false;
    int onboardingStep_ = 0;
    float rectApo_[4] = {};
    float rectLeftEq_[4] = {};
    float rectMicTop_[4] = {};
    float rectMicBot_[4] = {};

    // APO live status & endpoints
    KlaraApoLiveStatus apoStatus_{};
    std::vector<RenderEndpointInfo> apoEndpoints_;

    // Modal popup states
    bool openApoModal_ = false;
    bool openGameModal_ = false;

    bool openCalibModal_ = false;
    bool calibTempCapture_ = false;
    bool calibKeyReadyWait_ = false;
    bool calibVoiceWaitEnterRelease_ = false;
    ULONGLONG calibVoiceStepEnteredTick_ = 0;
    CalibPhase calibUiPhase_ = CalibPhase::Idle;
    int calibKeyHits_ = 0;
    bool calibNeedMoreVoice_ = false;

    bool openPickerModal_ = false;
    std::vector<RunningWindowEntry> runningWindows_;
    char pickerFilter_[128] = {};

    bool openSaveAsModal_ = false;
    bool saveAsIsNew_ = false;
    char saveAsNameBuf_[128] = {};

    std::string noticePopupText_;
    bool openNoticeModal_ = false;

    // About Klara + GitHub Auto-Updater state
    bool openAboutModal_ = false;
    bool openUpdateModal_ = false;
    bool updateCheckedOnce_ = false;
    std::mutex updateMutex_;
    UpdateReleaseInfo updateInfo_;
    std::atomic<bool> updateCheckRunning_{false};
    std::atomic<bool> updateCheckUserTriggered_{false};
    std::atomic<bool> updateCheckDoneNotify_{false};
    std::atomic<bool> updateDownloading_{false};
    std::atomic<bool> updateDownloadCancel_{false};
    std::atomic<float> updateDownloadProgress_{0.0f};
    std::string updateDownloadErr_;
    std::thread updateThread_;
    std::thread updateDlThread_;

    // AutoEq 5,000+ Headphone Database + Hearing Tune dual-tab modal state
    bool openAutoEqModal_ = false;
    int autoEqModalTab_ = 0; // 0 = AutoEq Library, 1 = Hearing Tune
    float autoEqTabAnimPos_ = 0.0f;
    HearingTuner hearingTuner_;
    bool hearingBypassActive_ = false;
    bool hearingResultReady_ = false;
    EqProfile hearingResultEq_;
    char hearingNameBuf_[96] = "My_Hearing";
    bool hearingAlsoGenGame_ = true;
    float hearingBarSpringPos_ = 0.0f;
    float hearingBarSpringVel_ = 0.0f;
    float hearingStepPulse_ = 0.0f;
    int hearingLastBandIdx_ = 0;
    std::string hearingStepHint_;
    int hearingStepHintKind_ = 0; // 0=neutral, 1=down(blue), 2=up(orange), 3=locked(green)
    int hearingPendingKeyAction_ = 0; // 1=Yes, 2=No, 3=Replay (captured directly from WM_KEYDOWN -> IME-proof!)
    HIMC savedHearingHimc_ = nullptr;
    bool hearingImeSuppressed_ = false;
    std::wstring activeOutputGuid_;
    std::mutex autoEqMutex_;
    std::vector<AutoEqEntry> autoEqEntries_;
    std::wstring detectedPlaybackDevName_;
    int detectedAutoEqIdx_ = -1;
    std::atomic<bool> autoEqLoading_{false};
    bool autoEqOnlineLoaded_ = false;
    char autoEqSearch_[128] = {};
    std::string autoEqStatusMsg_;
    std::thread autoEqThread_;

    std::unordered_map<std::wstring, ID3D11ShaderResourceView*> gameIconCache_;
    bool autoRunEnabled_ = false;
};

} // namespace audiohub
