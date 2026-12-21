#pragma once

#include "app_config.h"
#include "eapo_manager.h"
#include "i18n.h"
#include "process_monitor.h"
#include "wasapi_router.h"

#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

namespace audiohub {

class TrayApp {
public:
    explicit TrayApp(HINSTANCE hInstance);
    ~TrayApp();

    bool init(bool startMinimized);
    int runMessageLoop();

    static constexpr const wchar_t* kWindowClassName = L"KlaraMainWindow";
    static constexpr const wchar_t* kColorPadClassName = L"KlaraVoiceColorPad";

private:
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK colorPadWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    int s(int px) const;

    void createControls();
    void applyLanguage();
    void fitButtonToText(HWND ctrl, int maxLogicalWidth);
    void populateEqProfiles();
    void populateAudioDevices();
    void populateGameList();
    void syncControlsFromConfig();
    void pushDspParams();
    void updateColorPadFromPoint(int px, int py);
    void applyVoicePreset(float x, float y, float warmth, float deEsser, float comp);
    void hideToTray();

    void evaluateEqState(bool forceApply = false);
    void toggleMicEngine(bool enable);
    void openEqProfilesFolder();
    void openTwoStepCalibWizard();
    void openRunningWindowPicker();
    void browseExeFile();
    void removeSelectedGame();
    void addGameProcess(const std::wstring& exeName);
    void saveConfig();

    void addOrUpdateTrayIcon();
    void removeTrayIcon();
    void showTrayContextMenu();
    HICON buildStatusIcon(EqSwitchMode activeEqVisual, bool isMicRunning);
    void updateStatusBanner();
    void updateTelemetryUi();
    void updatePadCoordsLabel();

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    HFONT uiFont_ = nullptr;
    HFONT boldFont_ = nullptr;
    HFONT smallFont_ = nullptr;
    HFONT poemFont_ = nullptr;
    UINT dpi_ = 96;

    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    HICON currentIcon_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;

    AppConfig config_;
    EapoManager eapo_;
    WasapiRouter router_;

    bool isEqBypassed_ = false;
    bool isGameModeActive_ = false;
    std::wstring activeGameName_;
    std::wstring lastErrorText_;

    std::vector<std::wstring> eqProfiles_;
    std::vector<AudioDeviceInfo> captureDevices_;
    std::vector<AudioDeviceInfo> renderDevices_;
    std::vector<AudioDeviceInfo> virtualRenderDevices_;

    // Static captions
    HWND lblStatus_ = nullptr;
    HWND grpEq_ = nullptr;
    HWND lblNormalEq_ = nullptr;
    HWND lblGameEq_ = nullptr;
    HWND lblSwitchPolicy_ = nullptr;
    HWND lblGameList_ = nullptr;

    HWND grpMic_ = nullptr;
    HWND lblInputMic_ = nullptr;
    HWND lblChannel_ = nullptr;
    HWND lblVirtualOut_ = nullptr;
    HWND lblAiEngineCap_ = nullptr;
    HWND lblAiStrengthCap_ = nullptr;
    HWND lblVadGateCap_ = nullptr;
    HWND lblInputGainCap_ = nullptr;
    HWND lblDereverbCap_ = nullptr;
    HWND lblDereverbTip_ = nullptr;
    HWND lblWarmthCap_ = nullptr;
    HWND lblDeEsserCap_ = nullptr;
    HWND lblCompCap_ = nullptr;
    HWND lblPresetsCap_ = nullptr;
    HWND lblPadCoords_ = nullptr;
    HWND lblFunVoiceCap_ = nullptr;
    HWND lblFunAmountCap_ = nullptr;
    HWND lblLanguage_ = nullptr;

    // EQ Controls
    HWND cmbNormalEq_ = nullptr;
    HWND cmbGameEq_ = nullptr;
    HWND btnRefreshEq_ = nullptr;
    HWND btnOpenEqDir_ = nullptr;
    HWND radOff_ = nullptr;
    HWND radAuto_ = nullptr;
    HWND radForceNormal_ = nullptr;
    HWND radForceGame_ = nullptr;
    HWND lstGames_ = nullptr;
    HWND btnAddFromRunning_ = nullptr;
    HWND btnAddBrowse_ = nullptr;
    HWND btnRemoveGame_ = nullptr;

    // Mic DSP Controls
    HWND cmbInputDev_ = nullptr;
    HWND cmbChannelMode_ = nullptr;
    HWND cmbOutputDev_ = nullptr;
    HWND btnRefreshAudio_ = nullptr;
    HWND btnSoundCpl_ = nullptr;
    HWND chkMonitor_ = nullptr;
    HWND cmbMonitorDev_ = nullptr;
    HWND btnToggleMic_ = nullptr;
    HWND prgLevel_ = nullptr;
    HWND lblVad_ = nullptr;
    HWND lblMicRoute_ = nullptr;

    // AI Denoise + Room De-Reverb Controls
    HWND chkAiDenoise_ = nullptr;
    HWND cmbAiEngine_ = nullptr;
    HWND btnCalibWizard_ = nullptr;
    HWND sldAiStrength_ = nullptr;
    HWND lblAiStrength_ = nullptr;
    HWND sldVadGate_ = nullptr;
    HWND lblVadGate_ = nullptr;
    HWND sldInputGain_ = nullptr;
    HWND lblInputGain_ = nullptr;
    HWND sldDereverb_ = nullptr;
    HWND lblDereverb_ = nullptr;

    // Studio Voice Color 2D Pad + Warmth + De-Esser + Comp + 5 Presets
    HWND colorPad_ = nullptr;
    bool padDragging_ = false;
    HWND chkVoiceFx_ = nullptr;
    HWND sldWarmth_ = nullptr;
    HWND lblWarmth_ = nullptr;
    HWND sldDeEsser_ = nullptr;
    HWND lblDeEsser_ = nullptr;
    HWND sldComp_ = nullptr;
    HWND lblComp_ = nullptr;
    HWND btnPresetFlat_ = nullptr;
    HWND btnPresetRadio_ = nullptr;
    HWND btnPresetSinger_ = nullptr;
    HWND btnPresetComms_ = nullptr;
    HWND btnPresetSoft_ = nullptr;

    // Fun Voice Effects
    HWND cmbFunVoice_ = nullptr;
    HWND sldFunAmount_ = nullptr;
    HWND lblFunAmount_ = nullptr;

    // Footer
    HWND chkAutoRun_ = nullptr;
    HWND cmbLanguage_ = nullptr;
    HWND btnHideToTray_ = nullptr;

    bool suppressEvents_ = false;
};

} // namespace audiohub
