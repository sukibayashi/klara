#pragma once

#include <string>
#include <vector>

namespace audiohub {

enum class EndpointApoState {
    NoneOrOem = 0,
    KlaraInstalled = 1,
    EqualizerApoInstalled = 2
};

struct RenderEndpointInfo {
    std::wstring fullId;       // e.g. {0.0.0.00000000}.{9428828b-...}
    std::wstring guid;         // e.g. {9428828b-...}
    std::wstring friendlyName; // e.g. 喇叭 (6- Focusrite Usb Audio)
    bool isDefault = false;
    EndpointApoState apoState = EndpointApoState::NoneOrOem;
};

struct KlaraApoLiveStatus {
    bool dllRegistered = false;
    bool anyEndpointInstalled = false;
    bool engineActiveInAudiodg = false;
    int sampleRate = 0;
    int channels = 0;
    int filterCount = 0;
    double preampDb = 0.0;
    bool bypassed = false;
};

class KlaraApoInstaller {
public:
    // Enumerate active Windows playback endpoints and detect whether KlaraAPO or EqualizerAPO is attached
    static std::vector<RenderEndpointInfo> enumerateRenderEndpoints();

    // Inspect registry + live heartbeat written by KlaraAPO.dll inside audiodg.exe
    static KlaraApoLiveStatus queryStatus();

    // Check if current process has Administrator privileges
    static bool isProcessElevated();

    // Launch elevated self ("Klara.exe --install-apo <guid>" or "--uninstall-apo <guid>") and wait
    static bool runElevatedInstall(const std::wstring& endpointGuid, bool isEnglish, std::wstring& outMessage);
    static bool runElevatedUninstall(const std::wstring& endpointGuidOrAll, bool isEnglish, std::wstring& outMessage);

    // Actual elevated workers (called from wWinMain when invoked with --install-apo / --uninstall-apo)
    static bool performInstallElevated(const std::wstring& endpointGuid, std::wstring& outLog);
    static bool performUninstallElevated(const std::wstring& endpointGuidOrAll, std::wstring& outLog);

    // Helper: extract "{xxxxxxxx-...}" GUID suffix from MMDevice ID "{0.0.0.00000000}.{xxxxxxxx-...}"
    static std::wstring extractEndpointGuid(const std::wstring& fullDeviceId);

    // Switches Windows default playback device (eConsole / eMultimedia / eCommunications)
    static bool setDefaultPlaybackEndpoint(const std::wstring& fullDeviceId);
};

} // namespace audiohub
