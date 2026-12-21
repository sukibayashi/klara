#include "wasapi_router.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <avrt.h>
#include <ksmedia.h>

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace audiohub {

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
                         bool isEnglish,
                         std::wstring& outError,
                         bool captureOnly) {
    stop();

    if (captureDeviceId.empty()) {
        outError = isEnglish
            ? L"Please select a microphone input device first."
            : L"请先选择输入麦克风设备。";
        return false;
    }
    if (!captureOnly && renderDeviceId.empty() && !monitorEnabled) {
        outError = isEnglish
            ? L"No virtual sound card selected.\n\n- To test your voice in headphones, check 'Monitor (Instant Test)'.\n- To feed games / Discord / NVIDIA, enable 'CABLE Input' or 'Voicemeeter Input' in Windows Sound Settings and select it under Virtual Out."
            : L"当前未选择虚拟声卡输出，且未开启监听测试。\n\n• 想在耳机里试听效果：请直接勾选「监听测试 (勾选即试听)」。\n• 想给游戏 / 语音软件 / NVIDIA 录制使用：请点击「声音面板」启用 CABLE Input 或 Voicemeeter Input，再选为虚拟输出。";
        return false;
    }

    primaryRing_.clear();
    monitorRing_.clear();
    dsp_.reset();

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

    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioCaptureClient* captureClient = nullptr;
    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    std::vector<float> monoIn;
    std::vector<float> stereoOut;
    monoIn.reserve(2048);
    stereoOut.reserve(4096);

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (SUCCEEDED(hr) && enumerator) {
        device = getDeviceByIdOrDefault(enumerator, deviceId, eCapture);
    }
    if (device) {
        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    }

    WORD channels = 2;
    WAVEFORMATEXTENSIBLE wf = makeFloat48kFormat(channels);
    if (client) {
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
        hr = client->SetEventHandle(eventHandle);
    }
    if (SUCCEEDED(hr) && client) {
        hr = client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&captureClient));
    }
    if (SUCCEEDED(hr) && client && captureClient) {
        hr = client->Start();
    }

    if (SUCCEEDED(hr) && captureClient) {
        while (!stopRequested_.load(std::memory_order_acquire)) {
            DWORD waitRes = WaitForSingleObject(eventHandle, 50);
            if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) {
                break;
            }

            UINT32 packetLength = 0;
            while (SUCCEEDED(captureClient->GetNextPacketSize(&packetLength)) && packetLength > 0) {
                BYTE* data = nullptr;
                UINT32 framesAvailable = 0;
                DWORD flags = 0;
                if (FAILED(captureClient->GetBuffer(&data, &framesAvailable, &flags, nullptr, nullptr))) {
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

                // Process mono input -> true stereo studio output (RNNoise + Voice Color + Comp + Stereo Reverb)
                dsp_.processBlock(monoIn.data(), stereoOut.data(), static_cast<int>(framesAvailable));

                if (primaryActive_.load(std::memory_order_relaxed)) {
                    primaryRing_.push(stereoOut.data(), framesAvailable);
                }
                if (monitorActive_.load(std::memory_order_relaxed)) {
                    monitorRing_.push(stereoOut.data(), framesAvailable);
                }
            }
        }
        client->Stop();
    }

    if (eventHandle) CloseHandle(eventHandle);
    safeRelease(captureClient);
    safeRelease(client);
    safeRelease(device);
    safeRelease(enumerator);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    CoUninitialize();
}

void WasapiRouter::renderLoop(std::wstring deviceId, StereoRingBuffer& ring, std::atomic<bool>& stopFlag) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* renderClient = nullptr;
    HANDLE eventHandle = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));
    if (SUCCEEDED(hr) && enumerator) {
        device = getDeviceByIdOrDefault(enumerator, deviceId, eRender);
    }
    if (device) {
        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    }

    WORD channels = 2;
    WAVEFORMATEXTENSIBLE wf = makeFloat48kFormat(channels);
    UINT32 bufferFrameCount = 0;

    if (client) {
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

    constexpr size_t kTargetFill = 960;      // 20 ms jitter buffer @ 48 kHz
    constexpr size_t kLowDrift = 640;
    constexpr size_t kHighDrift = 1440;
    constexpr size_t kMaxFill = 3840;
    bool prebuffering = true;
    int fadeInSamples = 0;
    double fracPos = 0.0;
    float lastL = 0.0f, lastR = 0.0f;

    if (SUCCEEDED(hr) && renderClient) {
        while (!stopFlag.load(std::memory_order_acquire) && !stopRequested_.load(std::memory_order_acquire)) {
            DWORD waitRes = WaitForSingleObject(eventHandle, 50);
            if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_TIMEOUT) {
                break;
            }

            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding))) {
                continue;
            }
            UINT32 framesToWrite = (bufferFrameCount > padding) ? (bufferFrameCount - padding) : 0;
            if (framesToWrite == 0) {
                continue;
            }

            BYTE* data = nullptr;
            if (FAILED(renderClient->GetBuffer(framesToWrite, &data)) || !data) {
                continue;
            }

            float* out = reinterpret_cast<float*>(data);
            size_t w = ring.writePos.load(std::memory_order_acquire);
            size_t r = ring.readPos.load(std::memory_order_relaxed);
            size_t avail = (w - r) & StereoRingBuffer::kMask;

            if (prebuffering) {
                if (avail >= kTargetFill) {
                    prebuffering = false;
                    fracPos = 0.0;
                    fadeInSamples = 64;
                } else {
                    std::fill(out, out + framesToWrite * channels, 0.0f);
                    renderClient->ReleaseBuffer(framesToWrite, AUDCLNT_BUFFERFLAGS_SILENT);
                    continue;
                }
            }

            if (avail > kMaxFill) {
                size_t drop = avail - kTargetFill;
                r = (r + drop) & StereoRingBuffer::kMask;
                avail -= drop;
                fracPos = 0.0;
            }

            double step = 1.0;
            if (avail < kLowDrift) {
                step = 0.9992;
            } else if (avail > kHighDrift) {
                step = 1.0008;
            }

            for (UINT32 i = 0; i < framesToWrite; ++i) {
                float sL = 0.0f, sR = 0.0f;
                if (!prebuffering && avail >= 2) {
                    if (step == 1.0 && fracPos == 0.0) {
                        sL = ring.data[r * 2];
                        sR = ring.data[r * 2 + 1];
                        r = (r + 1) & StereoRingBuffer::kMask;
                        --avail;
                    } else {
                        size_t i0 = r * 2;
                        size_t i1 = ((r + 1) & StereoRingBuffer::kMask) * 2;
                        float f = static_cast<float>(fracPos);
                        sL = ring.data[i0] + f * (ring.data[i1] - ring.data[i0]);
                        sR = ring.data[i0 + 1] + f * (ring.data[i1 + 1] - ring.data[i0 + 1]);

                        fracPos += step;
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
                    }

                    if (fadeInSamples > 0) {
                        float env = static_cast<float>(64 - fadeInSamples) / 64.0f;
                        sL *= env;
                        sR *= env;
                        --fadeInSamples;
                    }
                    lastL = sL;
                    lastR = sR;
                } else {
                    prebuffering = true;
                    fracPos = 0.0;
                    lastL *= 0.85f;
                    lastR *= 0.85f;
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

    if (eventHandle) CloseHandle(eventHandle);
    safeRelease(renderClient);
    safeRelease(client);
    safeRelease(device);
    safeRelease(enumerator);
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
    CoUninitialize();
}

} // namespace audiohub
