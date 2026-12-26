#pragma once

#include "dsp_engine.h"
#include "wasapi_router.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace audiohub {

struct DeviceEqBinding {
    std::wstring normalEq;
    std::wstring gameEq;
};

enum class AppLang : int {
    ZhCN = 0,
    EnUS = 1
};

enum class EqSwitchMode : int {
    Off = 0,         // Bypass EQ completely (raw headphone audio) — FIRST option
    Auto = 1,        // Mode A: Switch to Game EQ whenever a listed game .exe is running
    ForceNormal = 2, // Manual override: Normal EQ
    ForceGame = 3    // Manual override: Game EQ
};

struct AppConfig {
    AppLang language = AppLang::ZhCN;
    bool darkTheme = false; // Light theme by default (persists user's last choice in settings.ini)

    // Equalizer APO target config.txt path
    std::wstring eapoConfigDir = L"C:\\Program Files\\EqualizerAPO\\config";
    std::wstring normalEqFile = L"Klara_normal.txt";
    std::wstring gameEqFile = L"Klara_game.txt";
    std::unordered_map<std::wstring, DeviceEqBinding> deviceEqBindings; // keyed by lowercase playback endpoint GUID
    EqSwitchMode eqMode = EqSwitchMode::Auto;
    std::vector<std::wstring> gameProcesses;

    // Mic DSP Routing
    bool micAutoStart = false;
    std::wstring captureDeviceId;
    std::wstring renderDeviceId;    // Virtual sound card output ONLY
    bool monitorEnabled = false;
    std::wstring monitorDeviceId;
    InputChannelMode inputChannelMode = InputChannelMode::LeftOnly;

    // AI Denoise + Hysteresis Keyboard Gate + Room De-Reverb
    bool aiDenoiseEnabled = true;
    AiDenoiseEngine aiEngine = AiDenoiseEngine::DeepFilterNet3;
    bool gameLightweightMic = true; // Auto-switch to ultra-light RNNoise while a listed game is running (Plan A)
    float aiDenoiseStrength = 0.88f;
    float vadGateThreshold = 0.50f;
    float dereverbAmount = 0.30f;
    float inputGainDb = 0.0f;

    // Studio Voice Color & FX
    bool voiceFxEnabled = true;
    int voicePresetIdx = 4;      // 0..4 built-in presets, 5 = Custom
    float colorX = -0.15f;       // -1 (Lo/Warm) .. +1 (Hi/Bright)
    float colorY =  0.22f;       // -1 (Dry) .. +1 (Studio Plate Reverb)
    float warmthAmount = 0.35f;  // Tube even-harmonic vocal warmth
    float deEsserAmount = 0.50f; // Dynamic 5.5-9.5kHz sibilance softener
    float compAmount = 0.35f;    // Studio vocal compressor

    // Saved User Custom Voice Studio slot (restored when clicking "自定义 / Custom")
    float customColorX = 0.0f;
    float customColorY = -0.25f;
    float customWarmth = 0.30f;
    float customDeEsser = 0.45f;
    float customComp = 0.40f;

    // Fun Voice Effects
    FunVoiceMode funVoiceMode = FunVoiceMode::Off;
    float funVoiceAmount = 0.70f;

    // General & UI Preferences
    bool startMinimized = false;
    bool showQFactor = true;
    bool onboardingDone = false;
};

class ConfigStore {
public:
    static std::wstring getExeDirectory();
    static std::wstring getLocalEqProfilesDir();
    static std::wstring getConfigFilePath();
    static bool load(AppConfig& outConfig);
    static bool save(const AppConfig& config);
    static bool exportBundle(const AppConfig& config, const std::wstring& eqDir, const std::wstring& outFilePath);
    static bool importBundle(AppConfig& config, const std::wstring& eqDir, const std::wstring& inFilePath);

    static bool isAutoRunEnabled();
    static bool setAutoRunEnabled(bool enable);

    static std::string wideToUtf8(const std::wstring& w);
    static std::wstring utf8ToWide(const std::string& s);
    static std::wstring toLower(const std::wstring& s);
};

} // namespace audiohub
