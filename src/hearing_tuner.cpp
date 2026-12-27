#include "hearing_tuner.h"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace klara {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kMinLevelDb = -88.0f; // Reaches true human threshold even on high-output external DACs!
constexpr float kMaxLevelDb = -8.0f;
constexpr float kInitStartDb = -18.0f;

// Psychoacoustic diffuse-field headphone threshold baseline relative to 1 kHz (ISO 389-7 / ISO 226)
constexpr float kIsoDiffuseRel[HearingTuner::kNumBands] = {+12.0f, +5.5f, 0.0f, -4.0f, -1.5f, +7.5f};
} // namespace

HearingTuner::HearingTuner() = default;

HearingTuner::~HearingTuner() {
    stopSession();
}

float HearingTuner::computeNextBandStartDb(int nextIdx) const {
    if (nextIdx <= 0 || nextIdx >= kNumBands) return kInitStartDb;
    // Smart Start Inheritance: predict next band's threshold from previous band + expected ISO slope,
    // then start +24 dB above it (clamped [-48, -18]) -> clearly audible even on open flat-head earbuds!
    const float prevThr = thresholdsDb_[nextIdx - 1];
    const float isoShift = kIsoDiffuseRel[nextIdx] - kIsoDiffuseRel[nextIdx - 1];
    const float predicted = prevThr + isoShift + 24.0f;
    return std::clamp(std::round(predicted * 0.5f) * 2.0f, -48.0f, -18.0f);
}

bool HearingTuner::startSession(std::string& outErr) {
    stopSession();

    bandIdx_ = 0;
    bandTrials_ = 0;
    confirmStage_ = 0;
    hadMiss_ = false;
    hadHit_ = false;
    lowestHeardDb_ = kInitStartDb;
    thresholdsDb_ = {-56.0f, -60.0f, -64.0f, -66.0f, -64.0f, -56.0f};
    bandFloored_.fill(false);
    bandHadReversal_.fill(false);

    curFreqHz_.store(kBandFreqs[0], std::memory_order_relaxed);
    curLevelDb_.store(kInitStartDb, std::memory_order_relaxed);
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
    finished_.store(false, std::memory_order_relaxed);
    bandIdx_ = 0;
    bandTrials_ = 0;
    confirmStage_ = 0;
    hadMiss_ = false;
    hadHit_ = false;
    lowestHeardDb_ = kInitStartDb;
    bandFloored_.fill(false);
    bandHadReversal_.fill(false);
}

void HearingTuner::replayTone() {
    if (!running_.load(std::memory_order_relaxed)) return;
    pulseTrigger_.fetch_add(1, std::memory_order_release);
}

void HearingTuner::jumpToBand(int idx) {
    if (!running_.load(std::memory_order_relaxed) || finished_.load(std::memory_order_relaxed)) return;
    if (idx < 0 || idx >= kNumBands || idx == bandIdx_) return;
    bandIdx_ = idx;
    bandTrials_ = 0;
    confirmStage_ = 0;
    hadMiss_ = false;
    hadHit_ = false;
    bandFloored_[idx] = false;
    bandHadReversal_[idx] = false;
    const float startDb = computeNextBandStartDb(idx);
    lowestHeardDb_ = startDb;
    curFreqHz_.store(kBandFreqs[bandIdx_], std::memory_order_relaxed);
    curLevelDb_.store(startDb, std::memory_order_relaxed);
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
    confirmStage_ = 0;
    hadMiss_ = false;
    hadHit_ = false;
    const float startDb = computeNextBandStartDb(bandIdx_);
    lowestHeardDb_ = startDb;
    curFreqHz_.store(kBandFreqs[bandIdx_], std::memory_order_relaxed);
    curLevelDb_.store(startDb, std::memory_order_relaxed);
    pulseTrigger_.fetch_add(1, std::memory_order_release);
}

void HearingTuner::submitResponse(bool heard) {
    if (!running_.load(std::memory_order_relaxed) || finished_.load(std::memory_order_relaxed)) return;

    const float lvl = curLevelDb_.load(std::memory_order_relaxed);
    ++bandTrials_;

    // Smooth Hughson-Westlake clinical staircase tuned for both closed IEMs & open flat-head earbuds:
    // 1) Gentle descent (-6 dB) -> smooth audible fade without falling off a cliff in normal rooms;
    // 2) Ascend (+3 dB) until Heard again;
    // 3) Fine verification (-2 dB) to lock threshold to +/-2 dB precision!
    if (heard) {
        hadHit_ = true;
        if (lvl < lowestHeardDb_) lowestHeardDb_ = lvl;

        if (hadMiss_) {
            bandHadReversal_[bandIdx_] = true;
            if (confirmStage_ == 0 && lvl - 2.0f >= kMinLevelDb && bandTrials_ < 15) {
                confirmStage_ = 1;
                curLevelDb_.store(lvl - 2.0f, std::memory_order_relaxed);
                pulseTrigger_.fetch_add(1, std::memory_order_release);
                return;
            }
            thresholdsDb_[bandIdx_] = lvl;
            advanceToNextBand();
            return;
        }

        // Still in gentle descending phase
        if (lvl <= kMinLevelDb + 0.5f) {
            // Reached -88 dB floor and user still claims audible -> record floor flag for reliability check!
            bandFloored_[bandIdx_] = true;
            thresholdsDb_[bandIdx_] = kMinLevelDb;
            advanceToNextBand();
            return;
        }
        const float nextLvl = std::max(kMinLevelDb, lvl - 6.0f);
        if (bandTrials_ >= 16) {
            thresholdsDb_[bandIdx_] = lowestHeardDb_;
            advanceToNextBand();
            return;
        }
        curLevelDb_.store(nextLvl, std::memory_order_relaxed);
    } else {
        hadMiss_ = true;
        if (confirmStage_ == 1) {
            // Missed the -2 dB fine verification step -> true threshold is lvl + 2 dB!
            bandHadReversal_[bandIdx_] = true;
            thresholdsDb_[bandIdx_] = std::min(kMaxLevelDb, lvl + 2.0f);
            advanceToNextBand();
            return;
        }
        const float step = hadHit_ ? 3.0f : 6.0f;
        const float nextLvl = lvl + step;
        if (nextLvl > kMaxLevelDb || bandTrials_ >= 16) {
            thresholdsDb_[bandIdx_] = std::min(kMaxLevelDb, nextLvl);
            advanceToNextBand();
            return;
        }
        curLevelDb_.store(nextLvl, std::memory_order_relaxed);
    }

    pulseTrigger_.fetch_add(1, std::memory_order_release);
}

int HearingTuner::flooredBandCount() const {
    int c = 0;
    for (bool f : bandFloored_) if (f) ++c;
    return c;
}

bool HearingTuner::isMeasurementReliable() const {
    int floored = flooredBandCount();
    int reversals = 0;
    for (bool r : bandHadReversal_) if (r) ++reversals;
    return (floored < 3) && (reversals >= 2);
}

float HearingTuner::progress01() const {
    if (finished_.load(std::memory_order_relaxed)) return 1.0f;
    float base = static_cast<float>(bandIdx_) / static_cast<float>(kNumBands);
    float sub = std::clamp(static_cast<float>(bandTrials_) / 6.0f, 0.0f, 0.9f) / static_cast<float>(kNumBands);
    return std::clamp(base + sub, 0.0f, 0.99f);
}

EqProfile HearingTuner::buildPersonalizedEq(const std::wstring& fileName) const {
    EqProfile eq;
    eq.fileName = fileName;

    // Modern Hi-Fi musical foundation calibrated to lush vocal pop / K-pop / R&B reference spectra:
    // clean sub-bass atmosphere (65Hz), clear un-bloated low-mid (230Hz), open stage (950Hz),
    // intimate female/male vocal presence (2600Hz), silky sibilance control (5700Hz) & airy sparkle (12.5kHz)!
    static constexpr float kOutFreqs[kNumBands] = {65.0f, 230.0f, 950.0f, 2700.0f, 5700.0f, 12500.0f};
    static constexpr EqFilterType kTypes[kNumBands] = {
        EqFilterType::LS, EqFilterType::PK, EqFilterType::PK,
        EqFilterType::PK, EqFilterType::PK, EqFilterType::HS
    };
    static constexpr float kQs[kNumBands] = {0.71f, 1.15f, 0.86f, 0.89f, 1.92f, 0.71f};
    static constexpr float kMusicalBaseDb[kNumBands] = {+1.6f, -0.9f, -1.25f, +3.75f, -1.7f, +2.25f};

    // Bounded personal compensation: faithfully adapts to ear + headphone response without ever blowing up bass or sibilance!
    static constexpr float kCompMinDb[kNumBands] = {-2.1f, -1.55f, -1.2f, -1.7f, -1.8f, -1.7f};
    static constexpr float kCompMaxDb[kNumBands] = {+2.1f, +1.5f, +1.2f, +1.8f, +1.0f, +2.1f};

    const float ref1k = thresholdsDb_[2];
    eq.bands.clear();
    eq.bands.reserve(kNumBands);

    for (int i = 0; i < kNumBands; ++i) {
        const float rawDelta = (thresholdsDb_[i] - ref1k) - kIsoDiffuseRel[i];
        const float personalComp = std::clamp(rawDelta * 0.28f, kCompMinDb[i], kCompMaxDb[i]);
        const float finalGain = std::clamp(std::round((kMusicalBaseDb[i] + personalComp) * 10.0f) / 10.0f, -6.0f, 6.0f);

        EqBand b;
        b.enabled = true;
        b.type = kTypes[i];
        b.freqHz = kOutFreqs[i];
        b.gainDb = finalGain;
        b.q = kQs[i];
        eq.bands.push_back(b);
    }

    // Auto anti-clipping Preamp so Peak <= -0.2 dB
    eq.preampDb = 0.0f;
    float peak = eq.peakGainDb();
    if (peak > -0.2f) {
        eq.preampDb = std::clamp(std::floor((-peak - 0.2f) * 10.0f) / 10.0f, -12.0f, 0.0f);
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

    REFERENCE_TIME dur = 240000; // 24 ms shared-mode buffer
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

    // Zero-Pop Smooth State Machine:
    // Every keypress smoothly cosine-fades out any playing tone over 15 ms (keeping old freq/phase continuous!),
    // waits a clean 220 ms silent breath, then latches new freq/level and gently fades in -> ZERO clicks, ZERO pops!
    enum class ToneState { SilencedWait, Playing, FadingOut };

    const double dt = 1.0 / static_cast<double>(sr);
    const double beepSec = 0.21;
    const double gapSec = 0.14;
    const double fadeSec = 0.024;
    const double toneCycleSec = (beepSec + gapSec) * 3.0 + 0.90;
    const double fadeOutDurSec = 0.015;  // 15 ms silky cosine fade-out on interrupt
    const double silenceGapSec = 0.220;  // 220 ms clean breath between trials

    ToneState state = ToneState::SilencedWait;
    double stateClock = 0.10; // Short 120ms gentle initial lead-in
    double phase = 0.0;
    double activeFreq = static_cast<double>(curFreqHz_.load(std::memory_order_relaxed));
    double activeAmp = std::pow(10.0, static_cast<double>(curLevelDb_.load(std::memory_order_relaxed)) / 20.0);
    double fadeStartEnv = 0.0;
    double lastSampleEnv = 0.0;
    int lastTrig = pulseTrigger_.load(std::memory_order_acquire);

    while (running_.load(std::memory_order_acquire)) {
        DWORD wait = WaitForSingleObject(hEvent, 40);
        if (!running_.load(std::memory_order_acquire)) break;
        if (wait != WAIT_OBJECT_0) continue;

        int curTrig = pulseTrigger_.load(std::memory_order_acquire);
        if (curTrig != lastTrig) {
            lastTrig = curTrig;
            if (state == ToneState::Playing && lastSampleEnv > 0.0005) {
                state = ToneState::FadingOut;
                fadeStartEnv = lastSampleEnv;
                stateClock = 0.0;
            } else {
                // Already silent or already fading out -> cleanly restart silent breath!
                if (state != ToneState::FadingOut) {
                    state = ToneState::SilencedWait;
                    stateClock = 0.0;
                }
            }
        }

        UINT32 pad = 0;
        if (FAILED(client->GetCurrentPadding(&pad)) || pad >= bufFrames) continue;
        UINT32 framesToWrite = bufFrames - pad;

        BYTE* data = nullptr;
        if (FAILED(render->GetBuffer(framesToWrite, &data)) || !data) continue;

        for (UINT32 f = 0; f < framesToWrite; ++f) {
            double sampleD = 0.0;

            if (state == ToneState::FadingOut) {
                double u = std::clamp(stateClock / fadeOutDurSec, 0.0, 1.0);
                double env = fadeStartEnv * 0.5 * (1.0 + std::cos(kPi * u));
                sampleD = std::sin(phase) * activeAmp * env;
                lastSampleEnv = env;
                phase += kTwoPi * activeFreq * dt;
                if (phase >= kTwoPi) phase -= kTwoPi;
                stateClock += dt;
                if (stateClock >= fadeOutDurSec) {
                    state = ToneState::SilencedWait;
                    stateClock = 0.0;
                    lastSampleEnv = 0.0;
                }
            } else if (state == ToneState::SilencedWait) {
                lastSampleEnv = 0.0;
                stateClock += dt;
                if (stateClock >= silenceGapSec) {
                    // Latch newest target frequency & level strictly at zero-crossing silence!
                    activeFreq = static_cast<double>(curFreqHz_.load(std::memory_order_relaxed));
                    activeAmp = std::pow(10.0, static_cast<double>(curLevelDb_.load(std::memory_order_relaxed)) / 20.0);
                    phase = 0.0;
                    stateClock = 0.0;
                    state = ToneState::Playing;
                }
            } else {
                double t = std::fmod(stateClock, toneCycleSec);
                double env = 0.0;
                for (int b = 0; b < 3; ++b) {
                    double bStart = b * (beepSec + gapSec);
                    if (t >= bStart && t < bStart + beepSec) {
                        double lt = t - bStart;
                        if (lt < fadeSec) env = 0.5 * (1.0 - std::cos(kPi * (lt / fadeSec)));
                        else if (lt > beepSec - fadeSec) env = 0.5 * (1.0 - std::cos(kPi * ((beepSec - lt) / fadeSec)));
                        else env = 1.0;
                        break;
                    }
                }
                sampleD = std::sin(phase) * activeAmp * env;
                lastSampleEnv = env;
                phase += kTwoPi * activeFreq * dt;
                if (phase >= kTwoPi) phase -= kTwoPi;
                stateClock += dt;
            }

            const float sample = static_cast<float>(sampleD);
            if (isFloat) {
                auto* outF = reinterpret_cast<float*>(data) + f * ch;
                for (WORD c = 0; c < ch; ++c) outF[c] = sample;
            } else {
                auto* outI = reinterpret_cast<int16_t*>(data) + f * ch;
                int16_t s16 = static_cast<int16_t>(std::clamp(sample * 32767.0f, -32767.0f, 32767.0f));
                for (WORD c = 0; c < ch; ++c) outI[c] = s16;
            }
        }

        render->ReleaseBuffer(framesToWrite, 0);
    }

    cleanup();
}

} // namespace klara
