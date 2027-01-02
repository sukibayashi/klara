#include "wasapi_router.h"
#include "i18n.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <avrt.h>
#include <timeapi.h>
#include <ksmedia.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace klara {

namespace {

template <typename T>
void safeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

WAVEFORMATEXTENSIBLE makeFloat48kFormat(WORD channels) {
    WAVEFORMATEXTENSIBLE wf{};
    wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wf.Format.nChannels = channels;
    wf.Format.nSamplesPerSec = DspEngine::kSampleRate;
    wf.Format.wBitsPerSample = 32;
    wf.Format.nBlockAlign = static_cast<WORD>(channels * sizeof(float));
    wf.Format.nAvgBytesPerSec = wf.Format.nSamplesPerSec * wf.Format.nBlockAlign;
    wf.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wf.Samples.wValidBitsPerSample = 32;
    wf.dwChannelMask = (channels == 1) ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
    wf.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return wf;
}

IMMDevice* getDeviceByIdOrDefault(IMMDeviceEnumerator* enumerator, const std::wstring& deviceId, EDataFlow flow) {
    IMMDevice* dev = nullptr;
    if (!deviceId.empty()) {
        if (SUCCEEDED(enumerator->GetDevice(deviceId.c_str(), &dev)) && dev) {
            return dev;
        }
    }
    enumerator->GetDefaultAudioEndpoint(flow, eConsole, &dev);
    return dev;
}

} // namespace

WasapiRouter::WasapiRouter() = default;

WasapiRouter::~WasapiRouter() {
    stop();
}

bool WasapiRouter::isVirtualAudioDeviceName(const std::wstring& name) {
    std::wstring l = name;
    std::transform(l.begin(), l.end(), l.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return l.find(L"vb-audio") != std::wstring::npos ||
           l.find(L"voicemeeter") != std::wstring::npos ||
           l.find(L"cable input") != std::wstring::npos ||
           l.find(L"cable in") != std::wstring::npos ||
           l.find(L"virtual") != std::wstring::npos ||
           l.find(L"steam streaming") != std::wstring::npos;
}

std::vector<AudioDeviceInfo> WasapiRouter::enumerateDevices(bool capture) {
    std::vector<AudioDeviceInfo> list;

    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool didInit = SUCCEEDED(hrInit);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDeviceCollection* collection = nullptr;

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (SUCCEEDED(hr) && enumerator) {
        hr = enumerator->EnumAudioEndpoints(capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, &collection);
        if (SUCCEEDED(hr) && collection) {
            UINT count = 0;
            collection->GetCount(&count);
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (SUCCEEDED(collection->Item(i, &dev)) && dev) {
                    LPWSTR idStr = nullptr;
                    if (SUCCEEDED(dev->GetId(&idStr)) && idStr) {
                        AudioDeviceInfo info;
                        info.id = idStr;
                        CoTaskMemFree(idStr);

                        IPropertyStore* props = nullptr;
                        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
                            PROPVARIANT varName;
                            PropVariantInit(&varName);
                            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName)) &&
                                varName.vt == VT_LPWSTR && varName.pwszVal) {
                                info.name = varName.pwszVal;
                            }
                            PropVariantClear(&varName);
                            safeRelease(props);
                        }
                        if (info.name.empty()) {
                            info.name = info.id;
                        }
                        info.isVirtual = isVirtualAudioDeviceName(info.name);
                        list.push_back(std::move(info));
                    }
                    safeRelease(dev);
                }
            }
        }
    }

    safeRelease(collection);
    safeRelease(enumerator);
    if (didInit) {
        CoUninitialize();
    }
    return list;
}

bool WasapiRouter::start(const std::wstring& captureDeviceId,
                         const std::wstring& renderDeviceId,
                         bool monitorEnabled,
                         const std::wstring& monitorDeviceId,
                         InputChannelMode channelMode,
                         AppLang lang,
                         std::wstring& outError,
                         bool captureOnly) {
    stop();

    if (captureDeviceId.empty()) {
        outError = trW(lang, "请先选择输入麦克风设备。", "Please select a microphone input device first.");
        return false;
    }
    if (!captureOnly && renderDeviceId.empty() && !monitorEnabled) {
        outError = trW(lang,
            "当前未选择虚拟声卡输出，且未开启「监听耳返」。\n\n• 想在耳机里试听效果：请直接打开「监听耳返」开关。\n• 想给游戏 / 语音 / 录屏软件使用：请点击「声音面板」启用 CABLE Input，再选为虚拟输出。",
            "No virtual sound card selected and 'Sidetone' is off.\n\n- To hear your voice in headphones, turn on the 'Sidetone' toggle.\n- To feed games / voice / recording apps, click 'Sound' to enable 'CABLE Input' and select it under Virtual.");
        return false;
    }

    primaryRing_.clear();
    monitorRing_.clear();
    dsp_.reset();
    dsp_.warmupEngine();

    channelMode_.store(static_cast<int>(channelMode), std::memory_order_relaxed);
    stopRequested_.store(false, std::memory_order_release);
    currentPrimaryRenderId_ = renderDeviceId;
    primaryActive_.store(!renderDeviceId.empty(), std::memory_order_release);
    running_.store(true, std::memory_order_release);

    captureThread_ = std::thread(&WasapiRouter::captureThreadFunc, this, captureDeviceId);

    if (!renderDeviceId.empty()) {
        primaryRenderThread_ = std::thread(&WasapiRouter::renderLoop, this,
                                           renderDeviceId, std::ref(primaryRing_), std::ref(stopRequested_));
    }

    {
        std::lock_guard<std::mutex> lock(monitorMutex_);
        if (monitorEnabled) {
            startMonitorThreadLocked(monitorDeviceId);
        }
    }
    return true;
}

void WasapiRouter::stop() {
    auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(monitorMutex_);
        stopMonitorThreadLocked();
    }

    stopRequested_.store(true, std::memory_order_release);
    if (captureThread_.joinable()) {
        captureThread_.join();
    }
    if (primaryRenderThread_.joinable()) {
        primaryRenderThread_.join();
    }
    primaryActive_.store(false, std::memory_order_release);
    running_.store(false, std::memory_order_release);
    currentPrimaryRenderId_.clear();
}

void WasapiRouter::startAuditionRecord(int maxSeconds) {
    int sec = (maxSeconds < 2) ? 2 : ((maxSeconds > 15) ? 15 : maxSeconds);
    std::lock_guard<std::mutex> lk(auditionMutex_);
    auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
    auditionMaxSamples_.store(static_cast<size_t>(sec) * 48000u, std::memory_order_relaxed);
    auditionPcm_.clear();
    auditionPcm_.reserve(static_cast<size_t>(sec) * 48000u);
    auditionClipSamples_.store(0, std::memory_order_release);
    auditionCursor_.store(0, std::memory_order_relaxed);
    auditionMode_.store(static_cast<int>(AuditionMode::RecordingVoice), std::memory_order_release);
}

void WasapiRouter::stopAuditionRecord() {
    if (auditionMode() == AuditionMode::RecordingVoice) {
        auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
    }
}

void WasapiRouter::startAuditionPlayback(bool bypassDsp) {
    if (!hasAuditionClip()) return;
    auditionBypass_.store(bypassDsp, std::memory_order_relaxed);
    auditionCursor_.store(0, std::memory_order_relaxed);
    auditionResetDelay_.store(true, std::memory_order_release);
    monitorRing_.clear();
    auditionMode_.store(static_cast<int>(AuditionMode::PlayingLoop), std::memory_order_release);
}

void WasapiRouter::setAuditionBypass(bool bypassDsp) {
    auditionBypass_.store(bypassDsp, std::memory_order_relaxed);
}

void WasapiRouter::stopAuditionPlayback() {
    if (auditionMode() == AuditionMode::PlayingLoop) {
        auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
        monitorRing_.clear();
    }
}

void WasapiRouter::clearAuditionClip() {
    std::lock_guard<std::mutex> lk(auditionMutex_);
    auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
    auditionPcm_.clear();
    auditionPcm_.shrink_to_fit();
    auditionClipSamples_.store(0, std::memory_order_release);
    auditionCursor_.store(0, std::memory_order_relaxed);
}

void WasapiRouter::startNoiseSampleRecord(int seconds) {
    int sec = (seconds < 2) ? 2 : ((seconds > 8) ? 8 : seconds);
    std::lock_guard<std::mutex> lk(auditionMutex_);
    auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
    noiseSampleReady_.store(false, std::memory_order_release);
    noiseTargetSamples_.store(static_cast<size_t>(sec) * 48000u, std::memory_order_relaxed);
    noiseRecordedSamples_.store(0, std::memory_order_relaxed);
    noisePcm_.clear();
    noisePcm_.reserve(static_cast<size_t>(sec) * 48000u);
    auditionMode_.store(static_cast<int>(AuditionMode::RecordingNoise), std::memory_order_release);
}

void WasapiRouter::cancelNoiseSampleRecord() {
    if (auditionMode() == AuditionMode::RecordingNoise) {
        auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
    }
}

float WasapiRouter::noiseSampleProgress01() const {
    size_t target = noiseTargetSamples_.load(std::memory_order_relaxed);
    if (target == 0) return 0.0f;
    size_t rec = noiseRecordedSamples_.load(std::memory_order_relaxed);
    float p = static_cast<float>(rec) / static_cast<float>(target);
    return (p < 0.0f) ? 0.0f : ((p > 1.0f) ? 1.0f : p);
}

bool WasapiRouter::consumeNoiseSampleReady(NoiseProfileInfo& outInfo) {
    if (!noiseSampleReady_.exchange(false, std::memory_order_acq_rel)) {
        return false;
    }
    std::vector<float> snapshot;
    {
        std::lock_guard<std::mutex> lk(auditionMutex_);
        snapshot = std::move(noisePcm_);
        noisePcm_.clear();
        noisePcm_.shrink_to_fit();
    }
    outInfo = dsp_.learnNoiseProfileFromPcm(snapshot);
    return outInfo.hasProfile;
}

void WasapiRouter::updateMonitor(bool enable, const std::wstring& monitorDeviceId) {
    std::lock_guard<std::mutex> lock(monitorMutex_);
    stopMonitorThreadLocked();
    if (enable && running_.load(std::memory_order_acquire)) {
        startMonitorThreadLocked(monitorDeviceId);
    }
}

void WasapiRouter::startMonitorThreadLocked(const std::wstring& monitorDeviceId) {
    if (!currentPrimaryRenderId_.empty() && !monitorDeviceId.empty() &&
        currentPrimaryRenderId_ == monitorDeviceId) {
        monitorActive_.store(true, std::memory_order_release);
        return;
    }

    monitorRing_.clear();
    monitorStopRequested_.store(false, std::memory_order_release);
    monitorActive_.store(true, std::memory_order_release);
    monitorRenderThread_ = std::thread(&WasapiRouter::renderLoop, this,
                                       monitorDeviceId, std::ref(monitorRing_), std::ref(monitorStopRequested_));
}

void WasapiRouter::stopMonitorThreadLocked() {
    monitorActive_.store(false, std::memory_order_release);
    monitorStopRequested_.store(true, std::memory_order_release);
    if (monitorRenderThread_.joinable()) {
        monitorRenderThread_.join();
    }
}

void WasapiRouter::captureThreadFunc(std::wstring deviceId) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    // 1ms Windows timer resolution while mic engine is active:
    // Prevents upstream deep_filter_ladspa.dll's 1ms worker wait from rounding up to 15.6ms (RTF 1.56 -> Rust panic 0xc0000409!).
    // Released cleanly via timeEndPeriod(1) on thread exit so idle power-saving is untouched!
    const bool timerBoosted = (timeBeginPeriod(1) == TIMERR_NOERROR);

    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    std::vector<float> monoIn;
    std::vector<float> stereoOut;
    monoIn.reserve(2048);
    stereoOut.reserve(4096);

    IMMDeviceEnumerator* enumerator = nullptr;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                     __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));

    // Auto-reconnect supervision loop: seamlessly recovers from USB mic hot-unplug/replug & Bluetooth HFP/A2DP mode switches!
    while (!stopRequested_.load(std::memory_order_acquire)) {
        IMMDevice* device = nullptr;
        IAudioClient* client = nullptr;
        IAudioCaptureClient* captureClient = nullptr;

        HRESULT hr = E_FAIL;
        if (enumerator) {
            device = getDeviceByIdOrDefault(enumerator, deviceId, eCapture);
        }
        if (device) {
            hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        }

        WORD channels = 2;
        WAVEFORMATEXTENSIBLE wf = makeFloat48kFormat(channels);
        if (SUCCEEDED(hr) && client) {
            const REFERENCE_TIME bufferDuration = 400000; // 40 ms shared buffer
            DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                          AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                          AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0,
                                    reinterpret_cast<WAVEFORMATEX*>(&wf), nullptr);
            if (FAILED(hr)) {
                channels = 1;
                wf = makeFloat48kFormat(channels);
                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0,
                                        reinterpret_cast<WAVEFORMATEX*>(&wf), nullptr);
            }
        }

        if (SUCCEEDED(hr) && client && eventHandle) {
            ResetEvent(eventHandle);
            hr = client->SetEventHandle(eventHandle);
        }
        if (SUCCEEDED(hr) && client) {
            hr = client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&captureClient));
        }
        if (SUCCEEDED(hr) && client && captureClient) {
            hr = client->Start();
        }

        if (SUCCEEDED(hr) && captureClient) {
            bool deviceLost = false;
            while (!stopRequested_.load(std::memory_order_acquire) && !deviceLost) {
                DWORD waitRes = WaitForSingleObject(eventHandle, 50);
                if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) {
                    deviceLost = true;
                    break;
                }

                UINT32 packetLength = 0;
                HRESULT pktHr = captureClient->GetNextPacketSize(&packetLength);
                if (FAILED(pktHr)) {
                    deviceLost = true;
                    break;
                }
                while (pktHr == S_OK && packetLength > 0) {
                    BYTE* data = nullptr;
                    UINT32 framesAvailable = 0;
                    DWORD flags = 0;
                    HRESULT bufHr = captureClient->GetBuffer(&data, &framesAvailable, &flags, nullptr, nullptr);
                    if (FAILED(bufHr)) {
                        deviceLost = true;
                        break;
                    }

                    monoIn.resize(framesAvailable);
                    stereoOut.resize(static_cast<size_t>(framesAvailable) * 2);

                    if (flags & AUDCLNT_BUFFERFLAGS_SILENT || !data) {
                        std::fill(monoIn.begin(), monoIn.end(), 0.0f);
                    } else {
                        const float* fdata = reinterpret_cast<const float*>(data);
                        const auto chMode = static_cast<InputChannelMode>(channelMode_.load(std::memory_order_relaxed));
                        if (channels == 1) {
                            for (UINT32 i = 0; i < framesAvailable; ++i) {
                                monoIn[i] = fdata[i];
                            }
                        } else {
                            for (UINT32 i = 0; i < framesAvailable; ++i) {
                                float l = fdata[i * 2];
                                float r = fdata[i * 2 + 1];
                                if (chMode == InputChannelMode::LeftOnly) {
                                    monoIn[i] = l;
                                } else if (chMode == InputChannelMode::RightOnly) {
                                    monoIn[i] = r;
                                } else {
                                    monoIn[i] = 0.5f * (l + r);
                                }
                            }
                        }
                    }

                    captureClient->ReleaseBuffer(framesAvailable);

                    const auto aMode = static_cast<AuditionMode>(auditionMode_.load(std::memory_order_acquire));
                    if (aMode == AuditionMode::RecordingVoice) {
                        std::unique_lock<std::mutex> lk(auditionMutex_, std::try_to_lock);
                        if (lk.owns_lock()) {
                            size_t cap = auditionMaxSamples_.load(std::memory_order_relaxed);
                            size_t remain = (auditionPcm_.size() < cap) ? (cap - auditionPcm_.size()) : 0;
                            size_t toTake = (framesAvailable < remain) ? static_cast<size_t>(framesAvailable) : remain;
                            if (toTake > 0) {
                                auditionPcm_.insert(auditionPcm_.end(), monoIn.begin(), monoIn.begin() + toTake);
                                auditionClipSamples_.store(auditionPcm_.size(), std::memory_order_release);
                                auditionCursor_.store(auditionPcm_.size(), std::memory_order_relaxed);
                            }
                            if (auditionPcm_.size() >= cap) {
                                auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
                            }
                        }
                        // Still run normal DSP for live meter & virtual mic if active
                        dsp_.processBlock(monoIn.data(), stereoOut.data(), static_cast<int>(framesAvailable));
                        if (primaryActive_.load(std::memory_order_relaxed)) {
                            primaryRing_.push(stereoOut.data(), framesAvailable);
                        }
                    } else if (aMode == AuditionMode::RecordingNoise) {
                        std::unique_lock<std::mutex> lk(auditionMutex_, std::try_to_lock);
                        if (lk.owns_lock()) {
                            size_t target = noiseTargetSamples_.load(std::memory_order_relaxed);
                            size_t remain = (noisePcm_.size() < target) ? (target - noisePcm_.size()) : 0;
                            size_t toTake = (framesAvailable < remain) ? static_cast<size_t>(framesAvailable) : remain;
                            if (toTake > 0) {
                                noisePcm_.insert(noisePcm_.end(), monoIn.begin(), monoIn.begin() + toTake);
                                noiseRecordedSamples_.store(noisePcm_.size(), std::memory_order_relaxed);
                            }
                            if (noisePcm_.size() >= target) {
                                auditionMode_.store(static_cast<int>(AuditionMode::Idle), std::memory_order_release);
                                noiseSampleReady_.store(true, std::memory_order_release);
                            }
                        }
                        dsp_.processBlock(monoIn.data(), stereoOut.data(), static_cast<int>(framesAvailable));
                        if (primaryActive_.load(std::memory_order_relaxed)) {
                            primaryRing_.push(stereoOut.data(), framesAvailable);
                        }
                    } else if (aMode == AuditionMode::PlayingLoop) {
                        // Feed recorded clip through A (Raw) or B (Live Klara DSP) to monitor speakers ONLY (zero leak to Discord/virtual mic!)
                        bool filled = false;
                        {
                            std::unique_lock<std::mutex> lk(auditionMutex_, std::try_to_lock);
                            if (lk.owns_lock() && !auditionPcm_.empty()) {
                                size_t n = auditionPcm_.size();
                                size_t cur = auditionCursor_.load(std::memory_order_relaxed) % n;
                                for (UINT32 i = 0; i < framesAvailable; ++i) {
                                    monoIn[i] = auditionPcm_[cur];
                                    if (++cur >= n) cur = 0;
                                }
                                auditionCursor_.store(cur, std::memory_order_relaxed);
                                filled = true;
                            }
                        }
                        if (filled) {
                            // Always hot-run DSP during loop playback so internal STFT/DF3/reverb buffers NEVER freeze
                            // (eliminates stale rewind/repeated-syllable glitches when toggling Raw <-> Denoised!)
                            const bool wantBypass = auditionBypass_.load(std::memory_order_relaxed);
                            if (auditionResetDelay_.exchange(false, std::memory_order_acquire)) {
                                auditionDryDelayBuf_.fill(0.0f);
                                auditionDryDelayPos_ = 0;
                                auditionBypassMix_ = wantBypass ? 1.0f : 0.0f;
                            }
                            dsp_.processBlock(monoIn.data(), stereoOut.data(), static_cast<int>(framesAvailable));

                            // Sample-accurate delay-aligned dry tap + 6ms (288-sample) click-free A/B crossfade
                            const size_t delayTap = static_cast<size_t>(std::clamp(dsp_.getAuditionLatencySamples(), 0, 4095));
                            const float targetMix = wantBypass ? 1.0f : 0.0f;
                            constexpr float kXfadeStep = 1.0f / 288.0f; // 6.0 ms @ 48 kHz
                            for (UINT32 i = 0; i < framesAvailable; ++i) {
                                auditionDryDelayBuf_[auditionDryDelayPos_] = monoIn[i];
                                const float dryAligned = auditionDryDelayBuf_[(auditionDryDelayPos_ - delayTap) & 4095u];
                                auditionDryDelayPos_ = (auditionDryDelayPos_ + 1u) & 4095u;

                                if (auditionBypassMix_ < targetMix) {
                                    auditionBypassMix_ = std::min(targetMix, auditionBypassMix_ + kXfadeStep);
                                } else if (auditionBypassMix_ > targetMix) {
                                    auditionBypassMix_ = std::max(targetMix, auditionBypassMix_ - kXfadeStep);
                                }
                                const float m = auditionBypassMix_;
                                if (m > 0.0001f) {
                                    stereoOut[i * 2]     = stereoOut[i * 2]     * (1.0f - m) + dryAligned * m;
                                    stereoOut[i * 2 + 1] = stereoOut[i * 2 + 1] * (1.0f - m) + dryAligned * m;
                                }
                            }
                            if (monitorActive_.load(std::memory_order_relaxed)) {
                                monitorRing_.push(stereoOut.data(), framesAvailable);
                            }
                        }
                    } else {
                        // Normal live studio path: mono input -> true stereo studio output
                        dsp_.processBlock(monoIn.data(), stereoOut.data(), static_cast<int>(framesAvailable));

                        if (primaryActive_.load(std::memory_order_relaxed)) {
                            primaryRing_.push(stereoOut.data(), framesAvailable);
                        }
                        if (monitorActive_.load(std::memory_order_relaxed)) {
                            monitorRing_.push(stereoOut.data(), framesAvailable);
                        }
                    }
                    pktHr = captureClient->GetNextPacketSize(&packetLength);
                    if (FAILED(pktHr)) {
                        deviceLost = true;
                        break;
                    }
                }
            }
            client->Stop();
        }

        safeRelease(captureClient);
        safeRelease(client);
        safeRelease(device);

        // If stopped intentionally, exit immediately; otherwise wait 600ms (checking every 50ms) and auto-reconnect!
        for (int waitStep = 0; waitStep < 12 && !stopRequested_.load(std::memory_order_acquire); ++waitStep) {
            Sleep(50);
        }
    }

    if (eventHandle) CloseHandle(eventHandle);
    safeRelease(enumerator);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    if (timerBoosted) timeEndPeriod(1);
    CoUninitialize();
}

void WasapiRouter::renderLoop(std::wstring deviceId, StereoRingBuffer& ring, std::atomic<bool>& stopFlag) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    IMMDeviceEnumerator* enumerator = nullptr;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                     __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));

    // Auto-reconnect supervision loop: seamlessly recovers when USB DAC / Bluetooth headset reconnects or switches sample rate!
    while (!stopFlag.load(std::memory_order_acquire) && !stopRequested_.load(std::memory_order_acquire)) {
        IMMDevice* device = nullptr;
        IAudioClient* client = nullptr;
        IAudioRenderClient* renderClient = nullptr;

        HRESULT hr = E_FAIL;
        if (enumerator) {
            device = getDeviceByIdOrDefault(enumerator, deviceId, eRender);
        }
        if (device) {
            hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        }

        WORD channels = 2;
        WAVEFORMATEXTENSIBLE wf = makeFloat48kFormat(channels);
        UINT32 bufferFrameCount = 0;

        if (SUCCEEDED(hr) && client) {
            REFERENCE_TIME defPeriod = 100000;
            REFERENCE_TIME minPeriod = 100000;
            client->GetDevicePeriod(&defPeriod, &minPeriod);
            const REFERENCE_TIME bufferDuration = std::clamp<REFERENCE_TIME>(defPeriod * 2, 200000, 300000);
            DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                          AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                          AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0,
                                    reinterpret_cast<WAVEFORMATEX*>(&wf), nullptr);
            if (FAILED(hr)) {
                channels = 1;
                wf = makeFloat48kFormat(channels);
                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0,
                                        reinterpret_cast<WAVEFORMATEX*>(&wf), nullptr);
            }
        }

        if (SUCCEEDED(hr) && client && eventHandle) {
            ResetEvent(eventHandle);
            hr = client->SetEventHandle(eventHandle);
        }
        if (SUCCEEDED(hr) && client) {
            hr = client->GetBufferSize(&bufferFrameCount);
        }
        if (SUCCEEDED(hr) && client) {
            hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&renderClient));
        }

        if (SUCCEEDED(hr) && renderClient && bufferFrameCount > 0) {
            BYTE* data = nullptr;
            if (SUCCEEDED(renderClient->GetBuffer(bufferFrameCount, &data))) {
                renderClient->ReleaseBuffer(bufferFrameCount, AUDCLNT_BUFFERFLAGS_SILENT);
            }
            hr = client->Start();
        }

        const size_t kTargetFill = std::max<size_t>(1440, std::min<size_t>(2400, static_cast<size_t>(bufferFrameCount) + 480));
        const size_t kResumeFill = std::max<size_t>(960, kTargetFill * 3 / 4);
        const size_t kMaxFill = kTargetFill + 2400;
        bool prebuffering = true;
        int fadeInSamples = 0;
        int xfadeSamples = 0;
        float xfadeFromL = 0.0f, xfadeFromR = 0.0f;
        double fracPos = 0.0;
        double smoothStep = 1.0;
        float lastL = 0.0f, lastR = 0.0f;

        if (SUCCEEDED(hr) && renderClient) {
            bool deviceLost = false;
            while (!stopFlag.load(std::memory_order_acquire) &&
                   !stopRequested_.load(std::memory_order_acquire) && !deviceLost) {
                DWORD waitRes = WaitForSingleObject(eventHandle, 50);
                if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) {
                    deviceLost = true;
                    break;
                }

                UINT32 padding = 0;
                HRESULT padHr = client->GetCurrentPadding(&padding);
                if (FAILED(padHr)) {
                    if (padHr == AUDCLNT_E_DEVICE_INVALIDATED || padHr == AUDCLNT_E_SERVICE_NOT_RUNNING ||
                        padHr == AUDCLNT_E_ENDPOINT_CREATE_FAILED) {
                        deviceLost = true;
                        break;
                    }
                    continue;
                }
                UINT32 framesToWrite = (bufferFrameCount > padding) ? (bufferFrameCount - padding) : 0;
                if (framesToWrite == 0) {
                    continue;
                }

                BYTE* data = nullptr;
                HRESULT bufHr = renderClient->GetBuffer(framesToWrite, &data);
                if (FAILED(bufHr) || !data) {
                    if (bufHr == AUDCLNT_E_DEVICE_INVALIDATED || bufHr == AUDCLNT_E_SERVICE_NOT_RUNNING) {
                        deviceLost = true;
                        break;
                    }
                    continue;
                }

                float* out = reinterpret_cast<float*>(data);
                size_t w = ring.writePos.load(std::memory_order_acquire);
                size_t r = ring.readPos.load(std::memory_order_relaxed);
                size_t avail = (w - r) & StereoRingBuffer::kMask;

                if (prebuffering) {
                    if (avail >= kResumeFill) {
                        prebuffering = false;
                        fracPos = 0.0;
                        smoothStep = 1.0;
                        fadeInSamples = 192; // 4ms click-free fade-in
                    } else {
                        std::fill(out, out + framesToWrite * channels, 0.0f);
                        renderClient->ReleaseBuffer(framesToWrite, AUDCLNT_BUFFERFLAGS_SILENT);
                        continue;
                    }
                }

                if (avail > kMaxFill) {
                    size_t drop = avail - kTargetFill;
                    xfadeFromL = lastL;
                    xfadeFromR = lastR;
                    xfadeSamples = 128;
                    r = (r + drop) & StereoRingBuffer::kMask;
                    avail -= drop;
                    fracPos = 0.0;
                }

                const double fillErr = static_cast<double>(avail) - static_cast<double>(kTargetFill);
                const double targetStep = std::clamp(1.0 + fillErr * 0.000004, 0.996, 1.004);
                smoothStep += 0.08 * (targetStep - smoothStep);

                for (UINT32 i = 0; i < framesToWrite; ++i) {
                    float sL = 0.0f, sR = 0.0f;
                    if (!prebuffering && avail >= 2) {
                        size_t i0 = r * 2;
                        size_t i1 = ((r + 1) & StereoRingBuffer::kMask) * 2;
                        float f = static_cast<float>(fracPos);
                        sL = ring.data[i0] + f * (ring.data[i1] - ring.data[i0]);
                        sR = ring.data[i0 + 1] + f * (ring.data[i1 + 1] - ring.data[i0 + 1]);

                        fracPos += smoothStep;
                        int adv = static_cast<int>(fracPos);
                        if (adv > 0) {
                            fracPos -= static_cast<double>(adv);
                            if (static_cast<size_t>(adv) >= avail) {
                                r = (r + avail - 1) & StereoRingBuffer::kMask;
                                avail = 1;
                                fracPos = 0.0;
                            } else {
                                r = (r + static_cast<size_t>(adv)) & StereoRingBuffer::kMask;
                                avail -= static_cast<size_t>(adv);
                            }
                        }

                        if (fadeInSamples > 0) {
                            float env = static_cast<float>(192 - fadeInSamples) / 192.0f;
                            sL *= env;
                            sR *= env;
                            --fadeInSamples;
                        }
                        if (xfadeSamples > 0) {
                            float t = static_cast<float>(128 - xfadeSamples) / 128.0f;
                            sL = xfadeFromL * (1.0f - t) + sL * t;
                            sR = xfadeFromR * (1.0f - t) + sR * t;
                            --xfadeSamples;
                        }
                        lastL = sL;
                        lastR = sR;
                    } else {
                        prebuffering = true;
                        fracPos = 0.0;
                        lastL *= 0.985f;
                        lastR *= 0.985f;
                        if (std::fabs(lastL) < 1e-6f) lastL = 0.0f;
                        if (std::fabs(lastR) < 1e-6f) lastR = 0.0f;
                        sL = lastL;
                        sR = lastR;
                    }

                    if (channels == 1) {
                        out[i] = 0.5f * (sL + sR);
                    } else {
                        out[i * 2] = sL;
                        out[i * 2 + 1] = sR;
                    }
                }

                ring.readPos.store(r, std::memory_order_release);
                renderClient->ReleaseBuffer(framesToWrite, 0);
            }
            client->Stop();
        }

        safeRelease(renderClient);
        safeRelease(client);
        safeRelease(device);
        ring.clear();

        // Wait 600ms (checking stop flags every 50ms) before attempting seamless device reconnection
        for (int waitStep = 0; waitStep < 12 &&
             !stopFlag.load(std::memory_order_acquire) &&
             !stopRequested_.load(std::memory_order_acquire); ++waitStep) {
            Sleep(50);
        }
    }

    if (eventHandle) CloseHandle(eventHandle);
    safeRelease(enumerator);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    CoUninitialize();
}

} // namespace klara
