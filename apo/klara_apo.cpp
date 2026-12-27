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
#include <string>

namespace {

HMODULE gModule = nullptr;
std::atomic<long> gDllRefCount{0};

// Standard Windows APO Flags = 13:
// APO_FLAG_INPLACE (1) | APO_FLAG_FRAMESPERSECOND_MUST_MATCH (4) | APO_FLAG_BITSPERSAMPLE_MUST_MATCH (8)
constexpr APO_FLAG kKlaraApoFlags = static_cast<APO_FLAG>(
    APO_FLAG_INPLACE |
    APO_FLAG_FRAMESPERSECOND_MUST_MATCH |
    APO_FLAG_BITSPERSAMPLE_MUST_MATCH);

void appendApoDebug(const char* msg) {
    std::ofstream lf(klara_apo::kDebugLogPath, std::ios::binary | std::ios::app);
    if (lf.is_open()) {
        lf << "[pid=" << GetCurrentProcessId() << "] " << msg << "\n";
    }
}

void formatGuid(REFGUID g, char* buf, size_t bufSz) {
    std::snprintf(buf, bufSz, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                  g.Data1, g.Data2, g.Data3,
                  g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}

bool isFloat32Format(const UNCOMPRESSEDAUDIOFORMAT& fmt) {
    return IsEqualGUID(fmt.guidFormatType, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) &&
           fmt.dwBytesPerSampleContainer == 4 &&
           fmt.dwValidBitsPerSample == 32;
}

// Standard COM Aggregation non-delegating IUnknown (required by Windows audiodg.exe!)
struct INonDelegatingUnknown {
    virtual HRESULT STDMETHODCALLTYPE NonDelegatingQueryInterface(REFIID riid, void** ppv) = 0;
    virtual ULONG STDMETHODCALLTYPE NonDelegatingAddRef() = 0;
    virtual ULONG STDMETHODCALLTYPE NonDelegatingRelease() = 0;
};

class KlaraApoObject final
    : public INonDelegatingUnknown,
      public IAudioProcessingObject,
      public IAudioProcessingObjectRT,
      public IAudioProcessingObjectConfiguration,
      public IAudioSystemEffects2 {
public:
    KlaraApoObject(bool isPreMixPassThru, IUnknown* pUnkOuter)
        : isPreMix_(isPreMixPassThru),
          pUnkOuter_(pUnkOuter ? pUnkOuter
                               : reinterpret_cast<IUnknown*>(static_cast<INonDelegatingUnknown*>(this))) {
        gDllRefCount.fetch_add(1, std::memory_order_relaxed);
        CoCreateFreeThreadedMarshaler(pUnkOuter_, &pMarshaler_);
    }

    ~KlaraApoObject() {
        stopWatcherThread();
        if (pMarshaler_) {
            pMarshaler_->Release();
            pMarshaler_ = nullptr;
        }
        gDllRefCount.fetch_sub(1, std::memory_order_relaxed);
    }

    // --- INonDelegatingUnknown (inner identity for COM aggregation) ---
    HRESULT STDMETHODCALLTYPE NonDelegatingQueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        *ppvObject = nullptr;

        if (IsEqualIID(riid, IID_IUnknown)) {
            *ppvObject = static_cast<INonDelegatingUnknown*>(this);
            NonDelegatingAddRef();
            return S_OK;
        }

        if (IsEqualIID(riid, __uuidof(IAudioProcessingObject))) {
            *ppvObject = static_cast<IAudioProcessingObject*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectRT))) {
            *ppvObject = static_cast<IAudioProcessingObjectRT*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioProcessingObjectConfiguration))) {
            *ppvObject = static_cast<IAudioProcessingObjectConfiguration*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects))) {
            *ppvObject = static_cast<IAudioSystemEffects*>(this);
        } else if (IsEqualIID(riid, __uuidof(IAudioSystemEffects2))) {
            *ppvObject = static_cast<IAudioSystemEffects2*>(this);
        } else if (IsEqualIID(riid, IID_IMarshal) && pMarshaler_) {
            return pMarshaler_->QueryInterface(riid, ppvObject);
        } else {
            return E_NOINTERFACE;
        }

        // Delegate AddRef to outer unknown (standard COM aggregation contract)
        pUnkOuter_->AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE NonDelegatingAddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE NonDelegatingRelease() override {
        long count = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (count == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(count);
    }

    // --- Delegating IUnknown (forwards to outer unknown when aggregated) ---
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        return pUnkOuter_->QueryInterface(riid, ppvObject);
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return pUnkOuter_->AddRef();
    }

    ULONG STDMETHODCALLTYPE Release() override {
        return pUnkOuter_->Release();
    }

    // --- IAudioProcessingObject ---
    HRESULT STDMETHODCALLTYPE Reset() override {
        if (!isPreMix_) dsp_.resetState();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetLatency(HNSTIME* pTime) override {
        if (!pTime) return E_POINTER;
        *pTime = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetRegistrationProperties(APO_REG_PROPERTIES** ppRegProps) override {
        if (!ppRegProps) return E_POINTER;
        auto* props = static_cast<APO_REG_PROPERTIES*>(CoTaskMemAlloc(sizeof(APO_REG_PROPERTIES)));
        if (!props) return E_OUTOFMEMORY;
        std::memset(props, 0, sizeof(APO_REG_PROPERTIES));

        props->clsid = isPreMix_ ? klara_apo::CLSID_KlaraAPO_PreMix : klara_apo::CLSID_KlaraAPO;
        props->Flags = kKlaraApoFlags;
        wcscpy_s(props->szFriendlyName, isPreMix_ ? klara_apo::kPreMixFriendlyName : klara_apo::kFriendlyName);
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

    HRESULT STDMETHODCALLTYPE Initialize(UINT32 cbDataSize, BYTE* pbyData) override {
        if (initialized_) return APOERR_ALREADY_INITIALIZED;
        if (!pbyData || cbDataSize < sizeof(APOInitBaseStruct)) return E_INVALIDARG;

        const auto* base = reinterpret_cast<const APOInitBaseStruct*>(pbyData);
        const CLSID expected = isPreMix_ ? klara_apo::CLSID_KlaraAPO_PreMix : klara_apo::CLSID_KlaraAPO;
        if (!IsEqualCLSID(base->clsid, expected)) {
            appendApoDebug("Initialize: invalid CLSID");
            return APOERR_INVALID_APO_CLSID;
        }

        bool discoveryOnly = false;
        if (cbDataSize >= sizeof(APOInitSystemEffects2)) {
            const auto* init2 = reinterpret_cast<const APOInitSystemEffects2*>(pbyData);
            discoveryOnly = (init2->InitializeForDiscoveryOnly != FALSE);
        }

        initialized_ = true;

        char dbg[160];
        std::snprintf(dbg, sizeof(dbg), "Initialize(%s) OK cb=%u discoveryOnly=%d",
                      isPreMix_ ? "PreMix" : "PostMixEQ", cbDataSize, discoveryOnly ? 1 : 0);
        appendApoDebug(dbg);

        if (!isPreMix_ && !discoveryOnly) {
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
            appendApoDebug("LockForProcess: invalid connection count");
            return APOERR_NUM_CONNECTIONS_INVALID;
        }

        UNCOMPRESSEDAUDIOFORMAT inFmt{};
        UNCOMPRESSEDAUDIOFORMAT outFmt{};
        if (FAILED(ppInputConnections[0]->pFormat->GetUncompressedAudioFormat(&inFmt)) ||
            FAILED(ppOutputConnections[0]->pFormat->GetUncompressedAudioFormat(&outFmt))) {
            appendApoDebug("LockForProcess: failed GetUncompressedAudioFormat");
            return APOERR_INVALID_CONNECTION_FORMAT;
        }

        if (!isFloat32Format(inFmt) || !isFloat32Format(outFmt) ||
            inFmt.dwSamplesPerFrame != outFmt.dwSamplesPerFrame ||
            inFmt.dwSamplesPerFrame < 1 || inFmt.dwSamplesPerFrame > klara_apo::kMaxChannels ||
            std::fabs(inFmt.fFramesPerSecond - outFmt.fFramesPerSecond) > 1.0f) {
            appendApoDebug("LockForProcess: format mismatch");
            return APOERR_INVALID_CONNECTION_FORMAT;
        }

        channels_ = inFmt.dwSamplesPerFrame;
        sampleRate_ = static_cast<double>(inFmt.fFramesPerSecond);
        locked_ = true;

        if (!isPreMix_) {
            dsp_.configureFormat(sampleRate_, static_cast<int>(channels_));
            dsp_.loadFromFile(klara_apo::kLiveEqPath);
            char dbg[160];
            std::snprintf(dbg, sizeof(dbg), "LockForProcess(PostMixEQ) OK fs=%.0f ch=%u filters=%d bypass=%d",
                          sampleRate_, channels_, dsp_.activeFilterCount(), dsp_.isBypassed() ? 1 : 0);
            appendApoDebug(dbg);
            writeStatusFile(true);
        } else {
            char dbg[128];
            std::snprintf(dbg, sizeof(dbg), "LockForProcess(PreMix) OK fs=%.0f ch=%u", sampleRate_, channels_);
            appendApoDebug(dbg);
        }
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
            if (!isPreMix_ && !wasSilent_) {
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

        const auto* inBuf = reinterpret_cast<const float*>(inConn->pBuffer);
        auto* outBuf = reinterpret_cast<float*>(outConn->pBuffer);

        if (isPreMix_) {
            if (inBuf != outBuf) {
                std::memcpy(outBuf, inBuf, static_cast<size_t>(frames) * channels_ * sizeof(float));
            }
        } else {
            wasSilent_ = false;
            dsp_.process(inBuf, outBuf, frames);
        }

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
        uint64_t lastHash = 0;
        size_t lastSize = 0;

        // Open with FILE_SHARE_DELETE so atomic MoveFileExW from Klara.exe is NEVER blocked!
        auto readCompleteLiveEq = [&](std::string& outBuf, uint64_t& outHash) -> bool {
            HANDLE hFile = CreateFileW(
                klara_apo::kLiveEqPath, GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile == INVALID_HANDLE_VALUE) return false;

            LARGE_INTEGER sz{};
            outBuf.clear();
            if (GetFileSizeEx(hFile, &sz) && sz.QuadPart > 0 && sz.QuadPart < 262144) {
                outBuf.resize(static_cast<size_t>(sz.QuadPart));
                DWORD bytesRead = 0;
                if (!ReadFile(hFile, outBuf.data(), static_cast<DWORD>(outBuf.size()), &bytesRead, nullptr) || bytesRead == 0) {
                    outBuf.clear();
                } else {
                    outBuf.resize(bytesRead);
                }
            }
            CloseHandle(hFile);

            // Reject 0-byte or half-written file (never trigger false bypass=1!)
            if (outBuf.empty() || outBuf.back() != '\n') return false;

            uint64_t h = 14695981039346656037ull;
            for (unsigned char c : outBuf) {
                h ^= static_cast<uint64_t>(c);
                h *= 1099511628211ull;
            }
            outHash = h;
            return true;
        };

        auto reloadIfChanged = [&]() -> bool {
            std::string buf;
            uint64_t h = 0;
            if (!readCompleteLiveEq(buf, h)) return false;
            if (h != lastHash || buf.size() != lastSize) {
                if (dsp_.loadFromText(buf)) {
                    lastHash = h;
                    lastSize = buf.size();
                    if (locked_) writeStatusFile(true);
                    return true;
                }
            }
            return false;
        };

        // Seed initial hash from currently loaded file (if valid)
        {
            std::string initBuf;
            uint64_t initHash = 0;
            if (readCompleteLiveEq(initBuf, initHash)) {
                lastHash = initHash;
                lastSize = initBuf.size();
            }
        }

        while (true) {
            // 1000ms lightweight self-healing safety net in addition to instant FindFirstChangeNotificationW!
            DWORD w = WaitForMultipleObjects(2, handles, FALSE, 1000);
            if (w == WAIT_OBJECT_0) break;
            if (w == WAIT_OBJECT_0 + 1) {
                FindNextChangeNotification(hChange);
                // Short backoff retries handle in-flight atomic rename (.tmp -> live_eq.txt) cleanly
                static constexpr DWORD kBackoffsMs[4] = {6, 15, 30, 60};
                for (DWORD delayMs : kBackoffsMs) {
                    if (WaitForSingleObject(hStopEvent_, delayMs) == WAIT_OBJECT_0) {
                        FindCloseChangeNotification(hChange);
                        return;
                    }
                    if (reloadIfChanged()) break;
                }
            } else if (w == WAIT_TIMEOUT) {
                reloadIfChanged();
            } else {
                break;
            }
        }

        FindCloseChangeNotification(hChange);
    }

    bool isPreMix_ = false;
    IUnknown* pUnkOuter_ = nullptr;
    IUnknown* pMarshaler_ = nullptr;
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
    explicit KlaraApoClassFactory(bool isPreMix)
        : isPreMix_(isPreMix) {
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

        // COM Aggregation rule: when aggregated (pUnkOuter != nullptr), caller must request IID_IUnknown
        if (pUnkOuter != nullptr && !IsEqualIID(riid, IID_IUnknown)) {
            appendApoDebug("CreateInstance: aggregated non-IUnknown rejected");
            return CLASS_E_NOAGGREGATION;
        }

        auto* obj = new (std::nothrow) KlaraApoObject(isPreMix_, pUnkOuter);
        if (!obj) return E_OUTOFMEMORY;

        HRESULT hr = obj->NonDelegatingQueryInterface(riid, ppv);
        obj->NonDelegatingRelease();

        if (FAILED(hr)) {
            char gbuf[64], msg[160];
            formatGuid(riid, gbuf, sizeof(gbuf));
            std::snprintf(msg, sizeof(msg), "CreateInstance(%s, agg=%d) QI failed for %s hr=0x%08lX",
                          isPreMix_ ? "PreMix" : "PostMixEQ", pUnkOuter ? 1 : 0, gbuf, hr);
            appendApoDebug(msg);
        }
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) gDllRefCount.fetch_add(1, std::memory_order_relaxed);
        else gDllRefCount.fetch_sub(1, std::memory_order_relaxed);
        return S_OK;
    }

private:
    bool isPreMix_ = false;
    std::atomic<long> refCount_{1};
};

HRESULT registerSingleClsid(const CLSID& clsid, const wchar_t* clsidStr, const wchar_t* friendlyName, const wchar_t* dllPath) {
    std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + clsidStr;
    HKEY hKey = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, clsidKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);
    RegSetValueExW(hKey, nullptr, 0, REG_SZ,
                   reinterpret_cast<const BYTE*>(friendlyName),
                   static_cast<DWORD>((wcslen(friendlyName) + 1) * sizeof(wchar_t)));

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

    APO_REG_PROPERTIES reg{};
    reg.clsid = clsid;
    reg.Flags = kKlaraApoFlags;
    wcscpy_s(reg.szFriendlyName, friendlyName);
    wcscpy_s(reg.szCopyrightInfo, klara_apo::kCopyright);
    reg.u32MajorVersion = 1;
    reg.u32MinorVersion = 0;
    reg.u32MinInputConnections = 1;
    reg.u32MaxInputConnections = 1;
    reg.u32MinOutputConnections = 1;
    reg.u32MaxOutputConnections = 1;
    reg.u32MaxInstances = 0xFFFFFFFF;
    reg.u32NumAPOInterfaces = 1;
    reg.iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
    return RegisterAPO(&reg);
}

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

    bool isPreMix = false;
    if (IsEqualCLSID(rclsid, klara_apo::CLSID_KlaraAPO)) {
        isPreMix = false;
    } else if (IsEqualCLSID(rclsid, klara_apo::CLSID_KlaraAPO_PreMix)) {
        isPreMix = true;
    } else {
        return CLASS_E_CLASSNOTAVAILABLE;
    }

    auto* factory = new (std::nothrow) KlaraApoClassFactory(isPreMix);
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
    HRESULT hr1 = registerSingleClsid(klara_apo::CLSID_KlaraAPO, klara_apo::kClsidStr, klara_apo::kFriendlyName, dllPath);
    HRESULT hr2 = registerSingleClsid(klara_apo::CLSID_KlaraAPO_PreMix, klara_apo::kPreMixClsidStr, klara_apo::kPreMixFriendlyName, dllPath);
    return FAILED(hr1) ? hr1 : hr2;
}

STDAPI DllUnregisterServer() {
    UnregisterAPO(klara_apo::CLSID_KlaraAPO);
    UnregisterAPO(klara_apo::CLSID_KlaraAPO_PreMix);

    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kClsidStr).c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + klara_apo::kPreMixClsidStr).c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + klara_apo::kClsidStr).c_str());
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + klara_apo::kPreMixClsidStr).c_str());
    return S_OK;
}
