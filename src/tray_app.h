#pragma once

#include "app_config.h"
#include "autoeq_db.h"
#include "eq_engine.h"
#include "eq_profile.h"
#include "hearing_tuner.h"
#include "klara_apo_installer.h"
#include "process_monitor.h"
#include "quick_flyout.h"
#include "updater.h"
#include "wasapi_router.h"

#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <condition_variable>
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
struct ImFontAtlas;
struct IMMDeviceEnumerator;
struct IMMNotificationClient;
struct IAudioEndpointVolume;

namespace klara {

class TrayApp {
public:
    explicit TrayApp(HINSTANCE hInstance);
    ~TrayApp();

    bool init(bool startMinimized, bool shotExportMode = false);
    int runMessageLoop();
    bool exportLocalizedScreenshots(const std::wstring& outDir);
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
    void drawHotkeysModal();
    void drawCalibWizardModal();
    void drawWindowPickerModal();
    void drawSaveAsEqModal();
    void drawSaveAsVoiceModal();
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
        std::wstring activeVoiceProfile;
        float voiceMasterIntensity = 0.72f;
        float colorX = -0.15f;
        float colorY = 0.22f;
        float warmthAmount = 0.35f;
        float deEsserAmount = 0.50f;
        float compAmount = 0.35f;
        FunVoiceMode funVoiceMode = FunVoiceMode::Off;
        float funVoiceAmount = 0.60f;
        std::array<float, 7> funVoiceAmounts{0.70f, 0.70f, 0.70f, 0.65f, 0.65f, 0.60f, 0.60f};
        float screamThreshDb = -16.0f;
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
    void applyLiveAbCandidateEq(const EqProfile& prof);
    EqProfile buildMusicAbCandidate(int roundIdx, bool isSideB) const;
    EqProfile buildMusicAbFinalEq(const std::wstring& fileName, float scale,
                                  int previewRound = -1, float previewSign = 0.0f) const;
    static float computePerceivedLoudnessDb(const EqProfile& eq);
    void startDeviceWatcher();
    void stopDeviceWatcher();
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
    void refreshVoiceProfiles();
    bool loadVoiceProfile(const std::wstring& fileName);
    bool saveVoiceProfile(const std::wstring& targetName);
    void deleteActiveVoiceProfile();
    void refreshAudioDevices();
    void pushDspParams();
    void evaluateEqState(bool forceApply = false);
    std::wstring resolveActiveGameEqFile() const;
    void toggleMicEngine(bool enable);
    void applyVoicePreset(int idx, float x, float y, float warmth, float deEsser, float comp);
    void addGameProcess(const std::wstring& exeName);
    void browseExeFile();
    void saveConfig();
    void hideToTray();
    void showFromTray();
    void startMainWindowFadeIn();
    void finishMainWindowFadeIn();
    void ensureSharedFontAtlas();
    QuickFlyoutSnapshot buildFlyoutSnapshot() const;
    void initVolumePopWav();
    void shutdownVolumePopWorker();
    void playVolumePop();
    void playCueSound(bool highTone);
    void registerGlobalHotkeys();
    void unregisterGlobalHotkeys();
    void handleGlobalHotkey(int slotIdx);
    void ensureCachedEndpointVolume();
    void releaseCachedEndpointVolume();
    void syncSystemVolume();
    void setSystemVolume(int pct, bool playTick);
    void toggleSystemMute();
    void ensureCachedMicEndpointVolume();
    void releaseCachedMicEndpointVolume();
    void syncMicMuteState();
    void toggleMicMute();

    // System tray
    void addOrUpdateTrayIcon();
    void removeTrayIcon();
    void showTrayContextMenu();
    HICON buildStatusIcon(EqSwitchMode activeEqVisual, bool isMicMuted, int iconSize = 32);

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    QuickFlyout quickFlyout_;
    UINT dpi_ = 96;
    float uiScale_ = 1.0f;
    bool shotExportMode_ = false;
    bool shotCloseModals_ = false;
    UINT resizeWidth_ = 0;
    UINT resizeHeight_ = 0;
    bool quitRequested_ = false;

    // DirectX 11
    ID3D11Device* d3dDevice_ = nullptr;
    ID3D11DeviceContext* d3dContext_ = nullptr;
    IDXGISwapChain* swapChain_ = nullptr;
    ID3D11RenderTargetView* mainRtv_ = nullptr;
    bool imguiReady_ = false;
    ImFontAtlas* sharedFontAtlas_ = nullptr;
    float sharedFontScale_ = 0.0f;
    AppLang sharedFontLang_ = AppLang::EnUS;
    ImFont* fontRegular_ = nullptr;
    ImFont* fontBold_ = nullptr;
    ImFont* fontSmall_ = nullptr;
    float eqModeAnimPos_ = 1.0f;

    // Tray
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    HICON currentIcon_ = nullptr;
    HICON currentBigIcon_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;

    bool themeDirty_ = false;
    bool dpiDirty_ = false;
    bool langChangePending_ = false;
    AppLang pendingLanguage_ = AppLang::EnUS;
    bool hideToTrayPending_ = false;
    bool minimizePending_ = false;
    bool inRenderFrame_ = false;
    bool releaseUiPending_ = false;
    float titleBrandRightX_ = 140.0f;
    bool mainFadeActive_ = false;
    ULONGLONG mainFadeStartTick_ = 0;
    ULONGLONG lastTrayUpTick_ = 0;
    ULONGLONG lastTrayDblClkTick_ = 0;
    ULONGLONG lastSelfOutputSwitchTick_ = 0;
    std::wstring targetOutputFullId_;

    // System Master Volume & Capture Mic Mute (cached IAudioEndpointVolume -> 0.03ms, 0 COM leaks!)
    IAudioEndpointVolume* cachedEpVol_ = nullptr;
    IAudioEndpointVolume* cachedMicEpVol_ = nullptr;
    int sysVolPct_ = 50;
    bool sysVolMuted_ = false;
    bool sysMicMuted_ = false;
    ULONGLONG lastVolSyncTick_ = 0;
    ULONGLONG lastVolPopTick_ = 0;
    int lastVolPopPct_ = -1;
    std::vector<float> volPopPcm_;
    std::vector<float> cueHighPcm_;
    std::vector<float> cueLowPcm_;
    std::mutex volPopMutex_;
    std::condition_variable volPopCv_;
    uint64_t volPopSeq_ = 0;
    int volPopTone_ = 0; // 0 = volume tick, 1 = cue high (ON/unmute), 2 = cue low (OFF/mute)
    bool volPopStop_ = false;
    std::thread volPopThread_;

    int micBootRetryCount_ = 0;
    HWINEVENTHOOK fgEventHook_ = nullptr;
    static TrayApp* sInstance_;
    std::string versionOverride_;

    // Core subsystems
    AppConfig config_;
    EqEngine eqEngine_;
    WasapiRouter router_;

    // Live state
    bool isEqBypassed_ = false;
    bool isGameModeActive_ = false;
    bool isAnyGameRunning_ = false;
    std::wstring activeGameName_;
    std::wstring lastErrorText_;

    // Cached device & profile lists
    std::vector<std::wstring> eqProfiles_;
    std::vector<std::wstring> voiceProfiles_;
    bool voiceDirty_ = false;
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
    float langMenuAnchorX_ = 0.0f;
    float langMenuAnchorY_ = 0.0f;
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
    bool showPopularGamesPicker_ = false;

    bool openHotkeysModal_ = false;
    int hotkeyCaptureSlot_ = -1; // -1 = idle, 0..4 = recording binding
    std::string hotkeyErrMsg_;
    FunVoiceMode lastActiveFunMode_ = FunVoiceMode::ScreamDuck;
    EqSwitchMode lastActiveEqMode_ = EqSwitchMode::Auto;

    bool openCalibModal_ = false;
    bool calibTempCapture_ = false;
    bool calibKeyReadyWait_ = false;

    // 1st-Level Inline AI Denoise A/B Audition + 4s Ambient Noise Learner state
    bool auditionTempRouter_ = false;
    bool auditionForcedMonitor_ = false;
    float auditionAbAnimPos_ = 1.0f; // 0.0 = Raw Bypass, 1.0 = Klara Processed
    NoiseProfileInfo lastLearnedNoise_{};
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
    std::wstring pendingSaveEqOverwrite_;

    bool openSaveAsVoiceModal_ = false;
    bool saveAsVoiceIsNew_ = false;
    char saveAsVoiceNameBuf_[128] = {};
    std::wstring pendingSaveVoiceOverwrite_;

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

    // AutoEq 5,000+ Headphone Database + 3-Mode Hearing Tune dual-tab modal state
    bool openAutoEqModal_ = false;
    int autoEqModalTab_ = 0; // 0 = AutoEq Library, 1 = Hearing Tune
    float autoEqTabAnimPos_ = 0.0f;
    bool autoEqAlsoGenGame_ = false;
    int hearingMethod_ = 0;  // 0 = Pure-Tone, 1 = Equal-Loudness (Pink Noise), 2 = Live Music A/B Blind
    float hearingMethodAnimPos_ = 0.0f;
    HearingTuner hearingTuner_;
    bool hearingBypassActive_ = false;
    bool hearingResultReady_ = false;
    EqProfile hearingResultEq_;
    char hearingNameBuf_[96] = "My_Hearing";
    bool hearingAlsoGenGame_ = false;
    std::wstring pendingHearingNormOverwrite_;
    std::wstring pendingHearingGameOverwrite_;
    float hearingBarSpringPos_ = 0.0f;
    float hearingBarSpringVel_ = 0.0f;
    float hearingStepPulse_ = 0.0f;
    int hearingLastBandIdx_ = 0;
    std::string hearingStepHint_;
    int hearingStepHintKind_ = 0; // 0=neutral, 1=down(blue), 2=up(orange), 3=locked(green)
    int hearingPendingKeyAction_ = 0; // IME-proof Win32 hotkey codes (1..8)
    HIMC savedHearingHimc_ = nullptr;
    bool hearingImeSuppressed_ = false;

    // Live Music A/B Blind Preference Tuner state (5 rounds via live KlaraAPO 6ms crossfade!)
    bool musicAbRunning_ = false;
    bool musicAbUseCurrentBase_ = false; // Optional: refine on top of current EQ vs start from flat raw sound
    int musicAbRound_ = 0;               // 0..4
    int musicAbAuditionSide_ = 0;        // 0 = A, 1 = B
    bool musicAbFlip_[5] = {};           // Blind random polarity per round
    float musicAbWeights_[4] = {};       // Learned weights for Bass, Vocal, Detail, Air (-1..+1)
    float musicAbScale_ = 1.0f;
    EqProfile musicAbBaseEq_;            // Snapshot of base EQ when refining on top of current EQ

    // Real-time Windows IMMNotificationClient default playback device watcher (<10ms auto EQ switch!)
    IMMDeviceEnumerator* devEnumerator_ = nullptr;
    IMMNotificationClient* devNotifyClient_ = nullptr;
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

} // namespace klara
