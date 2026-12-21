#include "klara_apo_common.h"
#include "klara_apo_dsp.h"

#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
#include <audioenginebaseapo.h>
#include <audiomediatype.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace {

HMODULE gModule = nullptr;
std::atomic<long> gDllRefCount{0};

constexpr APO_FLAG kKlaraApoFlags = static_cast<APO_FLAG>(
    APO_FLAG_INPLACE |
    APO_FLAG_SAMPLESPERFRAME_MUST_MATCH |
    APO_FLAG_FRAMESPERSECOND_MUST_MATCH |
    APO_FLAG_BITSPERSAMPLE_MUST_MATCH);

bool isFloat32Format(const UNCOMPRESSEDAUDIOFORMAT& fmt) {
    return IsEqualGUID(fmt.guidFormatType, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) &&
           fmt.dwBytesPerSampleContainer == 4 &&
           fmt.dwValidBitsPerSample == 32;
}

class KlaraApoObject final
    : public IAudioProcessingObject,
      public IAudioProcessingObjectRT,
      public IAudioProcessingObjectConfiguration,
      public IAudioSystemEffects2 {
public:
    KlaraApoObject() {
        gDllRefCount.fetch_add(1, std::memory_order_relaxed);
    }

    ~KlaraApoObject() {
        stopWatcherThread();
        gDllRefCount.fetch_sub(1, std::memory_order_relaxed);
    }

    // --- IUnknown ---
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        *ppvObject = nullptr;

        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IAudioProcessingObject))) {
            *ppvObject = static_cast<IAudioProcessingObject*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectRT))) {
            *ppvObject = static_cast<IAudioProcessingObjectRT*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectConfiguration))) {
            *ppvObject = static_cast<IAudioProcessingObjectConfiguration*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects))) {
            *ppvObject = static_cast<IAudioSystemEffects*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects2))) {
            *ppvObject = static_cast<IAudioSystemEffects2*>(this);
        } else {
            return E_NOINTERFACE;
        }

        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        long count = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (count == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(count);
    }

    // --- IAudioProcessingObject ---
    HRESULT STDMETHODCALLTYPE Reset() override {
        dsp_.resetState();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetLatency(HNSTIME* pTime) override {
        if (!pTime) return E_POINTER;
        *pTime = 0; // Zero added algorithmic latency (IIR biquads)
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetRegistrationProperties(APO_REG_PROPERTIES** ppRegProps) override {
        if (!ppRegProps) return E_POINTER;
        auto* props = static_cast<APO_REG_PROPERTIES*>(CoTaskMemAlloc(sizeof(APO_REG_PROPERTIES)));
        if (!props) return E_OUTOFMEMORY;
        std::memset(props, 0, sizeof(APO_REG_PROPERTIES));

        props->clsid = klara_apo::CLSID_KlaraAPO;
        props->Flags = kKlaraApoFlags;
        wcscpy_s(props->szFriendlyName, klara_apo::kFriendlyName);
        wcscpy_s(props->szCopyrightInfo, klara_apo::kCopyright);
        props->u32MajorVersion = 1;
        props->u32MinorVersion = 0;
        props->u32MinInputConnections = 1;
        props->u32MaxInputConnections = 1;
        props->u32MinOutputConnections = 1;
        props->u32MaxOutputConnections = 1;
        props->u32MaxInstances = 0xFFFFFFFF;
        props->u32NumAPOInterfaces = 1;
        props->iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);

        *ppRegProps = props;
        return S_OK;
    }

    void appendDebugLog(const char* msg) {
        std::ofstream lf("C:\\ProgramData\\Klara\\apo_debug.log", std::ios::binary | std::ios::app);
        if (lf.is_open()) {
            lf << "[pid=" << GetCurrentProcessId() << "] " << msg << "\n";
        }
    }

    HRESULT STDMETHODCALLTYPE Initialize(UINT32 cbDataSize, BYTE* pbyData) override {
        if (initialized_) return APOERR_ALREADY_INITIALIZED;
        if (!pbyData || cbDataSize < sizeof(APOInitBaseStruct)) return E_INVALIDARG;

        const auto* base = reinterpret_cast<const APOInitBaseStruct*>(pbyData);
        if (!IsEqualCLSID(base->clsid, klara_apo::CLSID_KlaraAPO)) {
            appendDebugLog("Initialize: invalid CLSID");
            return APOERR_INVALID_APO_CLSID;
        }

        bool discoveryOnly = false;
        if (cbDataSize >= sizeof(APOInitSystemEffects2)) {
            const auto* init2 = reinterpret_cast<const APOInitSystemEffects2*>(pbyData);
            discoveryOnly = (init2->InitializeForDiscoveryOnly != FALSE);
        }

        initialized_ = true;

        char dbg[128];
        std::snprintf(dbg, sizeof(dbg), "Initialize OK cb=%u discoveryOnly=%d", cbDataSize, discoveryOnly ? 1 : 0);
        appendDebugLog(dbg);

        if (!discoveryOnly) {
            dsp_.loadFromFile(klara_apo::kLiveEqPath);
            startWatcherThread();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE IsInputFormatSupported(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedInputFormat,
        IAudioMediaType** ppSupportedInputFormat) override {
        return checkFormatSupport(pOppositeFormat, pRequestedInputFormat, ppSupportedInputFormat);
    }

    HRESULT STDMETHODCALLTYPE IsOutputFormatSupported(
        IAudioMediaType* pOppositeFormat,
        IAudioMediaType* pRequestedOutputFormat,
        IAudioMediaType** ppSupportedOutputFormat) override {
        return checkFormatSupport(pOppositeFormat, pRequestedOutputFormat, ppSupportedOutputFormat);
    }

    HRESULT STDMETHODCALLTYPE GetInputChannelCount(UINT32* pu32ChannelCount) override {
        if (!pu32ChannelCount) return E_POINTER;
        if (!locked_) return APOERR_NOT_INITIALIZED;
        *pu32ChannelCount = channels_;
        return S_OK;
    }

    // --- IAudioProcessingObjectConfiguration ---
    HRESULT STDMETHODCALLTYPE LockForProcess(
        UINT32 u32NumInputConnections,
        APO_CONNECTION_DESCRIPTOR** ppInputConnections,
        UINT32 u32NumOutputConnections,
        APO_CONNECTION_DESCRIPTOR** ppOutputConnections) override {
        if (locked_) return APOERR_APO_LOCKED;
        if (u32NumInputConnections != 1 || u32NumOutputConnections != 1 ||
            !ppInputConnections || !ppOutputConnections ||
            !ppInputConnections[0] || !ppOutputConnections[0] ||
            !ppInputConnections[0]->pFormat || !ppOutputConnections[0]->pFormat) {
            return APOERR_NUM_CONNECTIONS_INVALID;
        }

        UNCOMPRESSEDAUDIOFORMAT inFmt{};
        UNCOMPRESSEDAUDIOFORMAT outFmt{};
        if (FAILED(ppInputConnections[0]->pFormat->GetUncompressedAudioFormat(&inFmt)) ||
            FAILED(ppOutputConnections[0]->pFormat->GetUncompressedAudioFormat(&outFmt))) {
            return APOERR_INVALID_CONNECTION_FORMAT;
        }

        if (!isFloat32Format(inFmt) || !isFloat32Format(outFmt) ||
            inFmt.dwSamplesPerFrame != outFmt.dwSamplesPerFrame ||
            inFmt.dwSamplesPerFrame < 1 || inFmt.dwSamplesPerFrame > klara_apo::kMaxChannels ||
            std::fabs(inFmt.fFramesPerSecond - outFmt.fFramesPerSecond) > 1.0f) {
            return APOERR_INVALID_CONNECTION_FORMAT;
        }

        channels_ = inFmt.dwSamplesPerFrame;
        sampleRate_ = static_cast<double>(inFmt.fFramesPerSecond);
        dsp_.configureFormat(sampleRate_, static_cast<int>(channels_));
        dsp_.loadFromFile(klara_apo::kLiveEqPath);
        locked_ = true;

        char dbg[128];
        std::snprintf(dbg, sizeof(dbg), "LockForProcess OK fs=%.0f ch=%u filters=%d bypass=%d",
                      sampleRate_, channels_, dsp_.activeFilterCount(), dsp_.isBypassed() ? 1 : 0);
        appendDebugLog(dbg);

        writeStatusFile(true);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE UnlockForProcess() override {
        if (!locked_) return APOERR_ALREADY_UNLOCKED;
        locked_ = false;
        return S_OK;
    }

    // --- IAudioProcessingObjectRT (REAL-TIME AUDIO THREAD) ---
    void STDMETHODCALLTYPE APOProcess(
        UINT32 u32NumInputConnections,
        APO_CONNECTION_PROPERTY** ppInputConnections,
        UINT32 u32NumOutputConnections,
        APO_CONNECTION_PROPERTY** ppOutputConnections) override {
        if (!locked_ || u32NumInputConnections < 1 || u32NumOutputConnections < 1 ||
            !ppInputConnections || !ppOutputConnections ||
            !ppInputConnections[0] || !ppOutputConnections[0]) {
            return;
        }

        APO_CONNECTION_PROPERTY* inConn = ppInputConnections[0];
        APO_CONNECTION_PROPERTY* outConn = ppOutputConnections[0];
        const uint32_t frames = inConn->u32ValidFrameCount;

        if (inConn->u32BufferFlags == BUFFER_SILENT || frames == 0) {
            if (!wasSilent_) {
                dsp_.resetState();
                wasSilent_ = true;
            }
            outConn->u32ValidFrameCount = frames;
            outConn->u32BufferFlags = BUFFER_SILENT;
            return;
        }

        if (inConn->u32BufferFlags == BUFFER_INVALID) {
            outConn->u32ValidFrameCount = 0;
            outConn->u32BufferFlags = BUFFER_INVALID;
            return;
        }

        wasSilent_ = false;
        const auto* inBuf = reinterpret_cast<const float*>(inConn->pBuffer);
        auto* outBuf = reinterpret_cast<float*>(outConn->pBuffer);

        dsp_.process(inBuf, outBuf, frames);

        outConn->u32ValidFrameCount = frames;
        outConn->u32BufferFlags = BUFFER_VALID;
    }

    UINT32 STDMETHODCALLTYPE CalcInputFrames(UINT32 u32OutputFrameCount) override {
        return u32OutputFrameCount;
    }

    UINT32 STDMETHODCALLTYPE CalcOutputFrames(UINT32 u32InputFrameCount) override {
        return u32InputFrameCount;
    }

    // --- IAudioSystemEffects2 ---
    HRESULT STDMETHODCALLTYPE GetEffectsList(LPGUID* ppEffectsIds, UINT* pcEffects, HANDLE /*Event*/) override {
        if (!ppEffectsIds || !pcEffects) return E_POINTER;
        *ppEffectsIds = nullptr;
        *pcEffects = 0;
        return S_OK;
    }

private:
    HRESULT checkFormatSupport(IAudioMediaType* pOpposite,
                               IAudioMediaType* pRequested,
                               IAudioMediaType** ppSupported) {
        if (!pRequested || !ppSupported) return E_POINTER;
        *ppSupported = nullptr;

        BOOL isCompressed = TRUE;
        if (FAILED(pRequested->IsCompressedFormat(&isCompressed)) || isCompressed) {
            return APOERR_FORMAT_NOT_SUPPORTED;
        }

        UNCOMPRESSEDAUDIOFORMAT req{};
        if (FAILED(pRequested->GetUncompressedAudioFormat(&req))) {
            return APOERR_FORMAT_NOT_SUPPORTED;
        }

        UNCOMPRESSEDAUDIOFORMAT target = req;
        if (pOpposite) {
            BOOL oppCompressed = TRUE;
            if (FAILED(pOpposite->IsCompressedFormat(&oppCompressed)) || oppCompressed) {
                return APOERR_FORMAT_NOT_SUPPORTED;
            }
            UNCOMPRESSEDAUDIOFORMAT opp{};
            if (FAILED(pOpposite->GetUncompressedAudioFormat(&opp))) {
                return APOERR_FORMAT_NOT_SUPPORTED;
            }
            target.dwSamplesPerFrame = opp.dwSamplesPerFrame;
            target.fFramesPerSecond = opp.fFramesPerSecond;
            target.dwChannelMask = opp.dwChannelMask;
        }

        target.guidFormatType = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        target.dwBytesPerSampleContainer = 4;
        target.dwValidBitsPerSample = 32;
        if (target.dwSamplesPerFrame < 1) target.dwSamplesPerFrame = 2;
        if (target.dwSamplesPerFrame > klara_apo::kMaxChannels) target.dwSamplesPerFrame = klara_apo::kMaxChannels;
        if (target.fFramesPerSecond < 8000.0f) target.fFramesPerSecond = 48000.0f;
        if (target.fFramesPerSecond > 384000.0f) target.fFramesPerSecond = 384000.0f;

        const bool exactMatch =
            IsEqualGUID(req.guidFormatType, target.guidFormatType) &&
            req.dwBytesPerSampleContainer == target.dwBytesPerSampleContainer &&
            req.dwValidBitsPerSample == target.dwValidBitsPerSample &&
            req.dwSamplesPerFrame == target.dwSamplesPerFrame &&
            std::fabs(req.fFramesPerSecond - target.fFramesPerSecond) < 0.5f &&
            req.dwChannelMask == target.dwChannelMask;

        if (exactMatch) {
            *ppSupported = pRequested;
            pRequested->AddRef();
            return S_OK;
        }

        HRESULT hr = CreateAudioMediaTypeFromUncompressedAudioFormat(&target, ppSupported);
        return SUCCEEDED(hr) ? S_FALSE : hr;
    }

    void writeStatusFile(bool active) {
        std::ofstream out(klara_apo::kStatusPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return;
        out << "active=" << (active ? 1 : 0) << "\n"
            << "sample_rate=" << static_cast<int>(sampleRate_ + 0.5) << "\n"
            << "channels=" << channels_ << "\n"
            << "filters=" << dsp_.activeFilterCount() << "\n"
            << "preamp_db=" << dsp_.activePreampDb() << "\n"
            << "bypass=" << (dsp_.isBypassed() ? 1 : 0) << "\n"
            << "pid=" << GetCurrentProcessId() << "\n"
            << "tick=" << GetTickCount64() << "\n";
    }

    void startWatcherThread() {
        if (hWatcherThread_) return;
        hStopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!hStopEvent_) return;
        hWatcherThread_ = CreateThread(nullptr, 0, &KlaraApoObject::watcherThreadProc, this, 0, nullptr);
    }

    void stopWatcherThread() {
        if (hStopEvent_) SetEvent(hStopEvent_);
        if (hWatcherThread_) {
            WaitForSingleObject(hWatcherThread_, 1500);
            CloseHandle(hWatcherThread_);
            hWatcherThread_ = nullptr;
        }
        if (hStopEvent_) {
            CloseHandle(hStopEvent_);
            hStopEvent_ = nullptr;
        }
    }

    static DWORD WINAPI watcherThreadProc(LPVOID param) {
        auto* self = static_cast<KlaraApoObject*>(param);
        self->watcherLoop();
        return 0;
    }

    void watcherLoop() {
        HANDLE hChange = FindFirstChangeNotificationW(
            klara_apo::kProgramDataDir,
            FALSE,
            FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE);

        if (hChange == INVALID_HANDLE_VALUE) {
            // Directory doesn't exist yet: poll gently every 1s until stop
            while (WaitForSingleObject(hStopEvent_, 1000) == WAIT_TIMEOUT) {
                hChange = FindFirstChangeNotificationW(
                    klara_apo::kProgramDataDir,
                    FALSE,
                    FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE);
                if (hChange != INVALID_HANDLE_VALUE) break;
            }
            if (hChange == INVALID_HANDLE_VALUE) return;
        }

        HANDLE handles[2] = {hStopEvent_, hChange};
        FILETIME lastWrite{};
        auto readLiveEqTimestamp = [&]() -> bool {
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!GetFileAttributesExW(klara_apo::kLiveEqPath, GetFileExInfoStandard, &fad)) {
                return false;
            }
            if (fad.ftLastWriteTime.dwLowDateTime != lastWrite.dwLowDateTime ||
                fad.ftLastWriteTime.dwHighDateTime != lastWrite.dwHighDateTime) {
                lastWrite = fad.ftLastWriteTime;
                return true;
            }
            return false;
        };
        readLiveEqTimestamp();

        while (true) {
            DWORD w = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0) break; // Stop signaled
            if (w == WAIT_OBJECT_0 + 1) {
                // Drain rapid bursts cleanly (atomic rename may fire 2 notifications)
                FindNextChangeNotification(hChange);
                if (WaitForSingleObject(hStopEvent_, 8) == WAIT_OBJECT_0) break;

                if (readLiveEqTimestamp()) {
                    dsp_.loadFromFile(klara_apo::kLiveEqPath);
                    if (locked_) writeStatusFile(true);
                }
            } else {
                break;
            }
        }

        FindCloseChangeNotification(hChange);
    }

    std::atomic<long> refCount_{1};
    bool initialized_ = false;
    bool locked_ = false;
    bool wasSilent_ = false;
    UINT32 channels_ = 2;
    double sampleRate_ = 48000.0;
    klara_apo::KlaraEqDsp dsp_;

    HANDLE hStopEvent_ = nullptr;
    HANDLE hWatcherThread_ = nullptr;
};

class KlaraApoClassFactory final : public IClassFactory {
public:
    KlaraApoClassFactory() {
        gDllRefCount.fetch_add(1, std::memory_order_relaxed);
    }
    ~KlaraApoClassFactory() {
        gDllRefCount.fetch_sub(1, std::memory_order_relaxed);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        long c = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (c == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(c);
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (pUnkOuter != nullptr) return CLASS_E_NOAGGREGATION;

        auto* obj = new (std::nothrow) KlaraApoObject();
        if (!obj) return E_OUTOFMEMORY;

        HRESULT hr = obj->QueryInterface(riid, ppv);
        obj->Release();
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) gDllRefCount.fetch_add(1, std::memory_order_relaxed);
        else gDllRefCount.fetch_sub(1, std::memory_order_relaxed);
        return S_OK;
    }

private:
    std::atomic<long> refCount_{1};
};

} // namespace

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        gModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() {
    return (gDllRefCount.load(std::memory_order_acquire) == 0) ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (!IsEqualCLSID(rclsid, klara_apo::CLSID_KlaraAPO)) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }

    auto* factory = new (std::nothrow) KlaraApoClassFactory();
    if (!factory) return E_OUTOFMEMORY;

    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllRegisterServer() {
    wchar_t dllPath[MAX_PATH] = {};
    if (!GetModuleFileNameW(gModule, dllPath, MAX_PATH)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    // 1. Register COM CLSID
    std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kClsidStr;
    HKEY hKey = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, clsidKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);
    RegSetValueExW(hKey, nullptr, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(klara_apo::kFriendlyName),
                   static_cast<DWORD>((wcslen(klara_apo::kFriendlyName) + 1) * sizeof(wchar_t)));

    HKEY hInproc = nullptr;
    rc = RegCreateKeyExW(hKey, L"InprocServer32", 0, nullptr, 0, KEY_WRITE, nullptr, &hInproc, nullptr);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    RegSetValueExW(hInproc, nullptr, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(dllPath),
                   static_cast<DWORD>((wcslen(dllPath) + 1) * sizeof(wchar_t)));
    const wchar_t* threadingModel = L"Both";
    RegSetValueExW(hInproc, L"ThreadingModel", 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(threadingModel),
                   static_cast<DWORD>((wcslen(threadingModel) + 1) * sizeof(wchar_t)));
    RegCloseKey(hInproc);

    // 2. Register AudioProcessingObjects entry
    std::wstring apoKey = std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + klara_apo::kClsidStr;
    rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, apoKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);

    auto setStr = [&](const wchar_t* name, const wchar_t* val) {
        RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(val),
                       static_cast<DWORD>((wcslen(val) + 1) * sizeof(wchar_t)));
    };
    auto setDword = [&](const wchar_t* name, DWORD val) {
        RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD));
    };

    setStr(L"FriendlyName", klara_apo::kFriendlyName);
    setStr(L"Copyright", klara_apo::kCopyright);
    setDword(L"MajorVersion", 1);
    setDword(L"MinorVersion", 0);
    setDword(L"Flags", static_cast<DWORD>(kKlaraApoFlags));
    setDword(L"MinInputConnections", 1);
    setDword(L"MaxInputConnections", 1);
    setDword(L"MinOutputConnections", 1);
    setDword(L"MaxOutputConnections", 1);
    setDword(L"MaxInstances", 0xFFFFFFFF);
    setDword(L"NumAPOInterfaces", 1);
    setStr(L"APOInterface0", L"{FD7F2B29-24D0-4B5C-B177-592C39F9CA10}"); // IID_IAudioProcessingObject

    RegCloseKey(hKey);
    return S_OK;
}

STDAPI DllUnregisterServer() {
    std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kClsidStr;
    std::wstring apoKey = std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + klara_apo::kClsidStr;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsidKey.c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, apoKey.c_str());
    return S_OK;
}
