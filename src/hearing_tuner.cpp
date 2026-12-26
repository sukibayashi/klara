#include "hearing_tuner.h"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace audiohub {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
} // namespace

HearingTuner::HearingTuner() = default;

HearingTuner::~HearingTuner() {
    stopSession();
}

bool HearingTuner::startSession(std::string& outErr) {
    stopSession();

    bandIdx_ = 0;
    bandTrials_ = 0;
    hadMiss_ = false;
    hadHit_ = false;
    lowestHeardDb_ = -26.0f;
    thresholdsDb_ = {-38.0f, -42.0f, -44.0f, -44.0f, -42.0f, -38.0f};

    curFreqHz_.store(kBandFreqs[0], std::memory_order_relaxed);
    curLevelDb_.store(-26.0f, std::memory_order_relaxed);
    finished_.store(false, std::memory_order_relaxed);
    running_.store(true, std::memory_order_release);
    pulseTrigger_.fetch_add(1, std::memory_order_release);

    audioThread_ = std::thread(&HearingTuner::audioThreadProc, this);
    (void)outErr;
    return true;
}

void HearingTuner::stopSession() {
    running_.store(false, std::memory_order_release);
    if (audioThread_.joinable()) {
        audioThread_.join();
    }
}

void HearingTuner::resetSession() {
    stopSession();
    finished_.store(false, std::memory_order_release);
    bandIdx_ = 0;
    bandTrials_ = 0;
    hadMiss_ = false;
    hadHit_ = false;
    lowestHeardDb_ = -26.0f;
}

void HearingTuner::replayTone() {
    if (!running_.load(std::memory_order_relaxed)) return;
    pulseTrigger_.fetch_add(1, std::memory_order_release);
}

void HearingTuner::advanceToNextBand() {
    ++bandIdx_;
    if (bandIdx_ >= kNumBands) {
        finished_.store(true, std::memory_order_release);
        stopSession();
        return;
    }
    bandTrials_ = 0;
    hadMiss_ = false;
    hadHit_ = false;
    lowestHeardDb_ = -26.0f;
    curFreqHz_.store(kBandFreqs[bandIdx_], std::memory_order_relaxed);
    curLevelDb_.store(-26.0f, std::memory_order_relaxed);
    pulseTrigger_.fetch_add(1, std::memory_order_release);
}

void HearingTuner::submitResponse(bool heard) {
    if (!running_.load(std::memory_order_relaxed) || finished_.load(std::memory_order_relaxed)) return;

    float lvl = curLevelDb_.load(std::memory_order_relaxed);
    ++bandTrials_;

    if (heard) {
        hadHit_ = true;
        if (lvl < lowestHeardDb_) lowestHeardDb_ = lvl;

        if (hadMiss_) {
            // Reversed from a miss back to a hit -> precise threshold locked!
            thresholdsDb_[bandIdx_] = lvl;
            advanceToNextBand();
            return;
        }
        // Step down (-6 dB coarse -> -4 dB once quiet)
        float step = (lvl > -44.0f) ? 6.0f : 4.0f;
        float nextLvl = lvl - step;
        if (nextLvl < -66.0f || bandTrials_ >= 7) {
            thresholdsDb_[bandIdx_] = std::max(-66.0f, lowestHeardDb_);
            advanceToNextBand();
            return;
        }
        curLevelDb_.store(nextLvl, std::memory_order_relaxed);
    } else {
        hadMiss_ = true;
        // Step up (+3 dB fine convergence after a hit, +6 dB if not heard yet from the start)
        float step = hadHit_ ? 3.0f : 6.0f;
        float nextLvl = lvl + step;
        if (nextLvl > -8.0f || bandTrials_ >= 7) {
            thresholdsDb_[bandIdx_] = std::min(-8.0f, nextLvl);
            advanceToNextBand();
            return;
        }
        curLevelDb_.store(nextLvl, std::memory_order_relaxed);
    }

    pulseTrigger_.fetch_add(1, std::memory_order_release);
}

float HearingTuner::progress01() const {
    if (finished_.load(std::memory_order_relaxed)) return 1.0f;
    float base = static_cast<float>(bandIdx_) / static_cast<float>(kNumBands);
    float sub = std::clamp(static_cast<float>(bandTrials_) / 5.5f, 0.0f, 0.9f) / static_cast<float>(kNumBands);
    return std::clamp(base + sub, 0.0f, 0.99f);
}

EqProfile HearingTuner::buildPersonalizedEq(const std::wstring& fileName) const {
    EqProfile eq;
    eq.fileName = fileName;

    // Gentle ISO 226 quiet-threshold ear baseline relative to 1000 Hz (dB) so a normal ear yields ~0 dB flat
    // instead of over-boosting low bass & upper treble!
    static constexpr float kIsoBaselineRel[kNumBands] = {+5.0f, +2.0f, 0.0f, -1.5f, +1.0f, +4.5f};
    static constexpr EqFilterType kTypes[kNumBands] = {
        EqFilterType::LS, EqFilterType::PK, EqFilterType::PK,
        EqFilterType::PK, EqFilterType::PK, EqFilterType::HS
    };
    static constexpr float kQs[kNumBands] = {0.71f, 1.10f, 1.00f, 1.15f, 1.20f, 0.71f};

    const float ref1k = thresholdsDb_[2];
    eq.bands.clear();
    eq.bands.reserve(kNumBands);

    for (int i = 0; i < kNumBands; ++i) {
        // Positive deficit means the user needed a louder tone at this frequency relative to 1 kHz
        float rawRel = (thresholdsDb_[i] - ref1k) - kIsoBaselineRel[i];
        // Half-Gain Rule (0.45x smooth compensation) + safe +/-6.0 dB ceiling prevents piercing or muddy EQ!
        float compDb = std::clamp(std::round(rawRel * 0.45f * 10.0f) / 10.0f, -6.0f, 6.0f);

        EqBand b;
        b.enabled = true;
        b.type = kTypes[i];
        b.freqHz = kBandFreqs[i];
        b.gainDb = compDb;
        b.q = kQs[i];
        eq.bands.push_back(b);
    }

    // Center mean gain around 0 dB & set anti-clipping Preamp so Peak <= -0.1 dB
    eq.preampDb = 0.0f;
    float peak = eq.peakGainDb();
    if (peak > -0.1f) {
        eq.preampDb = std::clamp(std::floor((-peak - 0.1f) * 10.0f) / 10.0f, -12.0f, 0.0f);
    }
    return eq;
}

void HearingTuner::audioThreadProc() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    WAVEFORMATEX* mixFmt = nullptr;
    HANDLE hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    auto cleanup = [&]() {
        if (client) client->Stop();
        if (mixFmt) CoTaskMemFree(mixFmt);
        if (render) render->Release();
        if (client) client->Release();
        if (device) device->Release();
        if (enumerator) enumerator->Release();
        if (hEvent) CloseHandle(hEvent);
        CoUninitialize();
    };

    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) || !enumerator) {
        cleanup();
        return;
    }
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) || !device) {
        cleanup();
        return;
    }
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) || !client) {
        cleanup();
        return;
    }
    if (FAILED(client->GetMixFormat(&mixFmt)) || !mixFmt) {
        cleanup();
        return;
    }

    const UINT32 sr = mixFmt->nSamplesPerSec;
    const WORD ch = mixFmt->nChannels;
    const bool isFloat = (mixFmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                         (mixFmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                          reinterpret_cast<WAVEFORMATEXTENSIBLE*>(mixFmt)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);

    REFERENCE_TIME dur = 300000; // 30 ms shared-mode buffer
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, dur, 0, mixFmt, nullptr))) {
        cleanup();
        return;
    }
    if (FAILED(client->SetEventHandle(hEvent))) {
        cleanup();
        return;
    }
    UINT32 bufFrames = 0;
    if (FAILED(client->GetBufferSize(&bufFrames)) || bufFrames == 0) {
        cleanup();
        return;
    }
    if (FAILED(client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render))) || !render) {
        cleanup();
        return;
    }
    if (FAILED(client->Start())) {
        cleanup();
        return;
    }

    // Gentle rhythmic 3-beep cadence: [220ms beep + 140ms gap] x 3, then 950ms quiet pause, repeating smoothly
    const double beepSec = 0.22;
    const double gapSec = 0.14;
    const double fadeSec = 0.022;
    const double cycleSec = (beepSec + gapSec) * 3.0 + 0.85;

    double phase = 0.0;
    double clockSec = 0.0;
    int lastTrig = pulseTrigger_.load(std::memory_order_acquire);

    while (running_.load(std::memory_order_acquire)) {
        DWORD wait = WaitForSingleObject(hEvent, 40);
        if (!running_.load(std::memory_order_acquire)) break;
        if (wait != WAIT_OBJECT_0) continue;

        int curTrig = pulseTrigger_.load(std::memory_order_acquire);
        if (curTrig != lastTrig) {
            lastTrig = curTrig;
            clockSec = 0.0; // Restart clean 3-beep burst immediately when frequency/level updates!
            phase = 0.0;
        }

        UINT32 pad = 0;
        if (FAILED(client->GetCurrentPadding(&pad))) break;
        UINT32 avail = (bufFrames > pad) ? (bufFrames - pad) : 0;
        if (avail == 0) continue;

        BYTE* data = nullptr;
        if (FAILED(render->GetBuffer(avail, &data)) || !data) break;

        const double freq = static_cast<double>(curFreqHz_.load(std::memory_order_relaxed));
        const double db = static_cast<double>(curLevelDb_.load(std::memory_order_relaxed));
        const double amp = std::pow(10.0, db / 20.0);
        const double dt = 1.0 / static_cast<double>(sr);
        const double dPhase = kTwoPi * freq * dt;

        for (UINT32 f = 0; f < avail; ++f) {
            // Compute smooth cosine-windowed beep envelope
            double t = std::fmod(clockSec, cycleSec);
            double env = 0.0;
            const double slot = beepSec + gapSec;
            if (t < slot * 3.0) {
                double inSlot = std::fmod(t, slot);
                if (inSlot < beepSec) {
                    if (inSlot < fadeSec) {
                        env = 0.5 - 0.5 * std::cos(kPi * inSlot / fadeSec);
                    } else if (inSlot > beepSec - fadeSec) {
                        env = 0.5 - 0.5 * std::cos(kPi * (beepSec - inSlot) / fadeSec);
                    } else {
                        env = 1.0;
                    }
                }
            }

            float sample = static_cast<float>(std::sin(phase) * amp * env);
            phase += dPhase;
            if (phase >= kTwoPi) phase -= kTwoPi;
            clockSec += dt;

            if (isFloat) {
                auto* outF = reinterpret_cast<float*>(data);
                for (WORD c = 0; c < ch; ++c) outF[f * ch + c] = sample;
            } else if (mixFmt->wBitsPerSample == 16) {
                auto* outI = reinterpret_cast<int16_t*>(data);
                int16_t s16 = static_cast<int16_t>(std::clamp(sample * 32767.0f, -32767.0f, 32767.0f));
                for (WORD c = 0; c < ch; ++c) outI[f * ch + c] = s16;
            }
        }

        render->ReleaseBuffer(avail, 0);
    }

    cleanup();
}

} // namespace audiohub
