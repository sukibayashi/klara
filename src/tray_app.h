#pragma once

#include "app_config.h"
#include "eapo_manager.h"
#include "eq_profile.h"
#include "klara_apo_installer.h"
#include "process_monitor.h"
#include "wasapi_router.h"

#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;
struct ID3D11RenderTargetView;

namespace audiohub {

enum class NavTab : int {
    EqStudio = 0,
    MicStudio = 1,
    GameAutoSwitch = 2,
    EngineSettings = 3
};

class TrayApp {
public:
    explicit TrayApp(HINSTANCE hInstance);
    ~TrayApp();

    bool init(bool startMinimized);
    int runMessageLoop();

    static constexpr const wchar_t* kWindowClassName = L"KlaraMainWindow";

private:
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    // DirectX 11 (4x MSAA) + ImGui lifecycle
    bool createDeviceD3D();
    void cleanupDeviceD3D();
    void createRenderTarget();
    void cleanupRenderTarget();
    void applyImGuiTheme();
    void applyWindowTitlebarTheme();
    void renderFrame();

    // DPI pixel helper
    float S(float px) const { return px * uiScale_; }

    // 4-Page Modern Sidebar Layout
    void drawSidebar(float width, float height);
    void drawEqStudioPage(float width, float height);
    void drawMicStudioPage(float width, float height);
    void drawGameAutoSwitchPage(float width, float height);
    void drawEngineSettingsPage(float width, float height);

    // Embedded Modals
    void drawCalibWizardModal();
    void drawWindowPickerModal();
    void drawSaveAsEqModal();

    // EQ editor & APO helpers
    void loadProfileIntoEditor(const std::wstring& fileName);
    void livePreviewEditorEq();
    void saveEditorEq(const std::wstring& targetName);
    void deleteEditorEq();
    void refreshApoStatus();
    void runApoAction(bool isInstall, const std::wstring& targetGuid);

    // Core app logic
    void refreshEqProfiles();
    void refreshAudioDevices();
    void pushDspParams();
    void evaluateEqState(bool forceApply = false);
    void toggleMicEngine(bool enable);
    void applyVoicePreset(float x, float y, float warmth, float deEsser, float comp);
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

    // Tray
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    HICON currentIcon_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;

    // Navigation & Theme
    NavTab activeTab_ = NavTab::EqStudio;
    bool themeDirty_ = false;

    // Core subsystems
    AppConfig config_;
    EapoManager eapo_;
    WasapiRouter router_;

    // Live state
    bool isEqBypassed_ = false;
    bool isGameModeActive_ = false;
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

    // APO live status & endpoints
    KlaraApoLiveStatus apoStatus_{};
    std::vector<RenderEndpointInfo> apoEndpoints_;

    // Modal popup states
    bool openCalibModal_ = false;
    bool calibTempCapture_ = false;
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

    bool autoRunEnabled_ = false;
};

} // namespace audiohub
