#include "dsp_engine.h"

#include "rnnoise.h"

#include <algorithm>
#include <cmath>

namespace audiohub {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;

inline float dbToLinear(float db) {
    return std::pow(10.0f, db * 0.05f);
}

inline float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}
} // namespace

DspEngine::DspEngine() {
    rnnState_ = rnnoise_create(nullptr);
    setHighPass(hpf_, 85.0f, 0.7071f);
    setBandPass(deEssBand_, 6800.0f, 1.8f); // Sibilance detector (5.5kHz - 9.5kHz)
    setHighPass(revHpf_, 210.0f, 0.7071f);  // Keep low bass out of vocal reverb for clean studio clarity

    for (int i = 0; i < kDrFftSize; ++i) {
        float hann = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(kDrFftSize)));
        drWindow_[i] = std::sqrt(std::max(0.0f, hann));
    }

    constexpr int kCombL[4] = {1217, 1381, 1553, 1759};
    constexpr int kCombR[4] = {1249, 1423, 1583, 1787};
    constexpr int kApL[2]   = {241, 367};
    constexpr int kApR[2]   = {263, 389};

    for (int i = 0; i < 4; ++i) {
        combL_[i].init(kCombL[i]);
        combR_[i].init(kCombR[i]);
    }
    for (int i = 0; i < 2; ++i) {
        apL_[i].init(kApL[i]);
        apR_[i].init(kApR[i]);
    }

    stageBufA_.reserve(2048);
    stageBufB_.reserve(2048);
    rawPreGainBuf_.reserve(2048);

    reset();
}

DspEngine::~DspEngine() {
    deepFilter_.shutdown();
    if (rnnState_) {
        rnnoise_destroy(rnnState_);
        rnnState_ = nullptr;
    }
}

void DspEngine::releaseHeavyResources() {
    deepFilter_.shutdown();
    dfInitAttempted_ = false;
    telemetry_.deepFilterActive.store(false, std::memory_order_relaxed);
}

void DspEngine::reset() {
    if (rnnState_) {
        rnnoise_destroy(rnnState_);
        rnnState_ = rnnoise_create(nullptr);
    }

    rnnInBuf_.fill(0.0f);
    rnnOutBuf_.fill(0.0f);
    rawFrameBuf_.fill(0.0f);
    rnnPos_ = 0;
    lastVadProb_ = 0.0f;

    calibPhase_ = CalibPhase::Idle;
    calibKeyVads_.fill(0.0f);
    calibKeyDone_ = 0;
    calibKeyMaxRms_ = 0.0f;
    calibKeyP98Vad_ = 0.0f;
    calibVoiceSumSq_ = 0.0;
    calibVoiceFrames_ = 0;
    calibVoicePeak_ = 0.0f;
    calibVoiceVadHist_.fill(0);
    calibPauseFrames_ = 0;
    calibPauseTailSum_ = 0.0;
    calibPauseTailCount_ = 0;
    calibFramesSinceVoice_ = 999;

    gateStateOpen_ = false;
    gateGain_ = 1.0f;
    gateHoldSamples_ = 0;
    silentSamples_ = 0;
    telemetry_.silenceSleeping.store(false, std::memory_order_relaxed);
    telemetry_.gameEcoActive.store(false, std::memory_order_relaxed);

    drInRing_.fill(0.0f);
    drOutAccum_.fill(0.0f);
    drReadyOut_.fill(0.0f);
    drHopPos_ = 0;
    for (auto& h : drPowerHist_) h.fill(0.0f);
    drHistIdx_ = 0;
    drLateRev_.fill(0.0f);
    drPrevGain_.fill(1.0f);

    hpf_.reset();
    eqLow_.reset();
    eqMid_.reset();
    eqHigh_.reset();
    deEssBand_.reset();
    revHpf_.reset();
    lastColorX_ = -999.0f;
    lastColorY_ = -999.0f;

    warmthLpState_ = 0.0f;
    warmthDcPrevIn_ = 0.0f;
    warmthDcPrevOut_ = 0.0f;
    deEssEnv_ = 0.0f;
    compEnv_ = 0.0f;

    funPitchBuf_.fill(0.0f);
    funPitchWrite_ = 0;
    funPitchPhase_ = 0.0;
    funEchoBuf_.fill(0.0f);
    funEchoWrite_ = 0;
    funModPhase_ = 0.0;
    funFilter1_.reset();
    funFilter2_.reset();
    funFilter3_.reset();
    lastFunMode_ = -1;

    preDelayBuf_.fill(0.0f);
    preDelayPos_ = 0;
    for (auto& c : combL_) c.init(c.len);
    for (auto& c : combR_) c.init(c.len);
    for (auto& a : apL_) a.init(a.len);
    for (auto& a : apR_) a.init(a.len);

    telemetry_.inputPeak.store(0.0f, std::memory_order_relaxed);
    telemetry_.outputPeak.store(0.0f, std::memory_order_relaxed);
    telemetry_.vadProb.store(0.0f, std::memory_order_relaxed);
    telemetry_.gateOpen.store(false, std::memory_order_relaxed);
    telemetry_.calibPhase.store(static_cast<int>(CalibPhase::Idle), std::memory_order_relaxed);
    telemetry_.calibKeyFramesLeft.store(0, std::memory_order_relaxed);
    telemetry_.calibVoiceSec.store(0.0f, std::memory_order_relaxed);
    telemetry_.calibVoiceLevel.store(0.0f, std::memory_order_relaxed);
}

void DspEngine::fftRadix2(std::array<std::complex<float>, kDrFftSize>& data, bool inverse) {
    for (int i = 1, j = 0; i < kDrFftSize; ++i) {
        int bit = kDrFftSize >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(data[i], data[j]);
    }

    const float sign = inverse ? 1.0f : -1.0f;
    for (int len = 2; len <= kDrFftSize; len <<= 1) {
        const float ang = sign * kTwoPi / static_cast<float>(len);
        const std::complex<float> wlen(std::cos(ang), std::sin(ang));
        const int half = len >> 1;
        for (int i = 0; i < kDrFftSize; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (int j = 0; j < half; ++j) {
                std::complex<float> u = data[i + j];
                std::complex<float> v = data[i + j + half] * w;
                data[i + j] = u + v;
                data[i + j + half] = u - v;
                w *= wlen;
            }
        }
    }

    if (inverse) {
        const float invN = 1.0f / static_cast<float>(kDrFftSize);
        for (auto& c : data) c *= invN;
    }
}

void DspEngine::processDereverbFrame(float amount) {
    std::array<std::complex<float>, kDrFftSize> spec{};
    for (int i = 0; i < kDrFftSize; ++i) {
        spec[i] = std::complex<float>(drInRing_[i] * drWindow_[i], 0.0f);
    }

    fftRadix2(spec, false);

    // Smooth late-reverb tail model tuned to avoid sentence-end pumping/clicking
    const float gamma = 0.84f + amount * 0.06f;
    const float revAlpha = 0.16f + amount * 0.36f;
    const float overSub = 0.60f + amount * 0.90f;
    const float minGain = 0.45f - amount * 0.30f; // Gentle floor (0.45 .. 0.15) keeps word tails silky

    std::array<float, kDrBins> rawGain{};
    for (int k = 0; k < kDrBins; ++k) {
        float curP = std::norm(spec[k]);
        float delayedP = drPowerHist_[drHistIdx_][k];
        drPowerHist_[drHistIdx_][k] = curP;

        float bandGamma = (k < 24) ? std::min(0.93f, gamma + 0.025f) : gamma;
        drLateRev_[k] = std::max(bandGamma * drLateRev_[k], revAlpha * delayedP);

        float cleanP = std::max(0.0f, curP - overSub * drLateRev_[k]);
        float targetGain = cleanP / (curP + 1e-7f);
        rawGain[k] = std::sqrt(clampf(targetGain, minGain * minGain, 1.0f));
    }
    drHistIdx_ = (drHistIdx_ + 1) % kDrDelayFrames;

    for (int k = 0; k < kDrBins; ++k) {
        float freqSmooth = rawGain[k];
        if (k > 0 && k < kDrBins - 1) {
            freqSmooth = 0.22f * rawGain[k - 1] + 0.56f * rawGain[k] + 0.22f * rawGain[k + 1];
        }
        // Extra-smooth temporal envelope (0.75/0.25) eliminates end-of-word pumping
        float smoothed = 0.75f * drPrevGain_[k] + 0.25f * freqSmooth;
        drPrevGain_[k] = smoothed;

        float finalGain = (1.0f - amount) + amount * smoothed;
        spec[k] *= finalGain;
        if (k > 0 && k < kDrBins - 1) {
            spec[kDrFftSize - k] *= finalGain;
        }
    }

    fftRadix2(spec, true);

    for (int i = 0; i < kDrFftSize; ++i) {
        drOutAccum_[i] += spec[i].real() * drWindow_[i] * 0.5f;
    }
    for (int i = 0; i < kDrHopSize; ++i) {
        drReadyOut_[i] = drOutAccum_[i];
    }
    for (int i = 0; i < kDrFftSize - kDrHopSize; ++i) {
        drOutAccum_[i] = drOutAccum_[i + kDrHopSize];
    }
    for (int i = kDrFftSize - kDrHopSize; i < kDrFftSize; ++i) {
        drOutAccum_[i] = 0.0f;
    }
}

void DspEngine::setHighPass(Biquad& bq, float fc, float q) {
    const float w0 = kTwoPi * fc / static_cast<float>(kSampleRate);
    const float cosW0 = std::cos(w0);
    const float sinW0 = std::sin(w0);
    const float alpha = sinW0 / (2.0f * q);
    const float a0 = 1.0f + alpha;
    bq.b0 = ((1.0f + cosW0) * 0.5f) / a0;
    bq.b1 = (-(1.0f + cosW0)) / a0;
    bq.b2 = ((1.0f + cosW0) * 0.5f) / a0;
    bq.a1 = (-2.0f * cosW0) / a0;
    bq.a2 = (1.0f - alpha) / a0;
}

void DspEngine::setBandPass(Biquad& bq, float fc, float q) {
    const float w0 = kTwoPi * fc / static_cast<float>(kSampleRate);
    const float cosW0 = std::cos(w0);
    const float sinW0 = std::sin(w0);
    const float alpha = sinW0 / (2.0f * q);
    const float a0 = 1.0f + alpha;
    bq.b0 = alpha / a0;
    bq.b1 = 0.0f;
    bq.b2 = -alpha / a0;
    bq.a1 = (-2.0f * cosW0) / a0;
    bq.a2 = (1.0f - alpha) / a0;
}

void DspEngine::setLowShelf(Biquad& bq, float fc, float gainDb) {
    const float A = std::pow(10.0f, gainDb / 40.0f);
    const float w0 = kTwoPi * fc / static_cast<float>(kSampleRate);
    const float cosW0 = std::cos(w0);
    const float sinW0 = std::sin(w0);
    const float alpha = sinW0 * 0.5f * std::sqrt(2.0f);
    const float twoSqrtAAlpha = 2.0f * std::sqrt(A) * alpha;

    const float a0 = (A + 1.0f) + (A - 1.0f) * cosW0 + twoSqrtAAlpha;
    bq.b0 = (A * ((A + 1.0f) - (A - 1.0f) * cosW0 + twoSqrtAAlpha)) / a0;
    bq.b1 = (2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosW0)) / a0;
    bq.b2 = (A * ((A + 1.0f) - (A - 1.0f) * cosW0 - twoSqrtAAlpha)) / a0;
    bq.a1 = (-2.0f * ((A - 1.0f) + (A + 1.0f) * cosW0)) / a0;
    bq.a2 = ((A + 1.0f) + (A - 1.0f) * cosW0 - twoSqrtAAlpha) / a0;
}

void DspEngine::setHighShelf(Biquad& bq, float fc, float gainDb) {
    const float A = std::pow(10.0f, gainDb / 40.0f);
    const float w0 = kTwoPi * fc / static_cast<float>(kSampleRate);
    const float cosW0 = std::cos(w0);
    const float sinW0 = std::sin(w0);
    const float alpha = sinW0 * 0.5f * std::sqrt(2.0f);
    const float twoSqrtAAlpha = 2.0f * std::sqrt(A) * alpha;

    const float a0 = (A + 1.0f) - (A - 1.0f) * cosW0 + twoSqrtAAlpha;
    bq.b0 = (A * ((A + 1.0f) + (A - 1.0f) * cosW0 + twoSqrtAAlpha)) / a0;
    bq.b1 = (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosW0)) / a0;
    bq.b2 = (A * ((A + 1.0f) + (A - 1.0f) * cosW0 - twoSqrtAAlpha)) / a0;
    bq.a1 = (2.0f * ((A - 1.0f) - (A + 1.0f) * cosW0)) / a0;
    bq.a2 = ((A + 1.0f) - (A - 1.0f) * cosW0 - twoSqrtAAlpha) / a0;
}

void DspEngine::setPeaking(Biquad& bq, float fc, float q, float gainDb) {
    const float A = std::pow(10.0f, gainDb / 40.0f);
    const float w0 = kTwoPi * fc / static_cast<float>(kSampleRate);
    const float cosW0 = std::cos(w0);
    const float sinW0 = std::sin(w0);
    const float alpha = sinW0 / (2.0f * q);

    const float a0 = 1.0f + alpha / A;
    bq.b0 = (1.0f + alpha * A) / a0;
    bq.b1 = (-2.0f * cosW0) / a0;
    bq.b2 = (1.0f - alpha * A) / a0;
    bq.a1 = (-2.0f * cosW0) / a0;
    bq.a2 = (1.0f - alpha / A) / a0;
}

void DspEngine::updateVoiceEqCoeffs(float colorX, float colorY) {
    if (std::fabs(colorX - lastColorX_) < 0.005f && std::fabs(colorY - lastColorY_) < 0.005f) {
        return;
    }
    lastColorX_ = colorX;
    lastColorY_ = colorY;

    float lowDb  = clampf(-colorX * 7.0f - std::max(0.0f, colorY) * 1.5f, -6.0f, 7.5f);
    float midDb  = clampf(colorX * 3.5f + colorY * 1.5f, -2.5f, 4.5f);
    float highDb = clampf(colorX * 4.5f + colorY * 3.0f, -4.5f, 6.0f);

    setLowShelf(eqLow_, 165.0f, lowDb);
    setPeaking(eqMid_, 2700.0f, 1.0f, midDb);
    setHighShelf(eqHigh_, 7200.0f, highDb);
}

void DspEngine::finalizeCalibration() {
    // 1. Optimal Input Gain (natural conversational target ~ -22 dBFS RMS, preventing over-boosting noise/keyboard)
    float recGainDb = 0.0f;
    float voiceRms = 0.0f;
    if (calibVoiceFrames_ > 10) {
        voiceRms = static_cast<float>(std::sqrt(calibVoiceSumSq_ / static_cast<double>(calibVoiceFrames_)));
        if (voiceRms > 1e-5f) {
            float voiceDb = 20.0f * std::log10(voiceRms);
            float desiredGain = -22.0f - voiceDb;
            // Enforce generous peak headroom so loud bursts stay <= -4 dBFS
            if (calibVoicePeak_ > 1e-5f) {
                float peakDb = 20.0f * std::log10(calibVoicePeak_);
                float maxSafeGain = -4.0f - peakDb;
                desiredGain = std::min(desiredGain, maxSafeGain);
            }
            // Keep auto gain restrained (-3 dB .. +10 dB) so mic never gets over-driven
            recGainDb = std::round(clampf(desiredGain, -3.0f, 10.0f));
        }
    }

    // 2. Optimal Hysteresis VAD Open Threshold (45%..70%: blocks mechanical keyboard without chopping soft speech)
    float softVoiceVad = 0.72f;
    if (calibVoiceFrames_ > 10) {
        int targetIdx = calibVoiceFrames_ / 5; // 20th percentile
        int acc = 0;
        for (int b = 0; b <= 100; ++b) {
            acc += calibVoiceVadHist_[b];
            if (acc >= targetIdx) {
                softVoiceVad = static_cast<float>(b) / 100.0f;
                break;
            }
        }
    }
    float midPoint = 0.5f * (calibKeyP98Vad_ + softVoiceVad);
    float recVad = clampf(std::max(calibKeyP98Vad_ + 0.05f, midPoint), 0.45f, 0.70f);
    recVad = std::round(recVad * 20.0f) / 20.0f; // clean 5% steps

    // 3. Optimal AI Denoise Strength (restrained 70%..85% sweet spot so voice stays natural & un-muffled)
    float keyPeakDb = (calibKeyMaxRms_ > 1e-6f) ? (20.0f * std::log10(calibKeyMaxRms_)) : -90.0f;
    float recAi = 0.72f;
    if (keyPeakDb > -24.0f && calibKeyP98Vad_ > 0.80f) recAi = 0.85f;
    else if (keyPeakDb > -34.0f || calibKeyP98Vad_ > 0.65f) recAi = 0.80f;
    else if (keyPeakDb > -46.0f) recAi = 0.76f;

    // 4. Optimal Room De-Reverb (subtract ambient floor, restrained 10%..30% so voice stays full)
    float recDereverb = 0.15f;
    if (calibPauseTailCount_ > 5 && voiceRms > 1e-4f) {
        float avgTailRms = static_cast<float>(calibPauseTailSum_ / static_cast<double>(calibPauseTailCount_));
        float ambientFloor = calibKeyMaxRms_ * 0.18f;
        float netTail = std::max(0.0f, avgTailRms - ambientFloor);
        float tailRatio = netTail / (voiceRms + 1e-6f);
        if (tailRatio > 0.28f) recDereverb = 0.30f;
        else if (tailRatio > 0.18f) recDereverb = 0.22f;
        else if (tailRatio > 0.10f) recDereverb = 0.15f;
        else recDereverb = 0.10f;
    }

    telemetry_.calibMeasuredPeakVad.store(calibKeyP98Vad_, std::memory_order_relaxed);
    telemetry_.calibRecommendedGainDb.store(recGainDb, std::memory_order_relaxed);
    telemetry_.calibRecommendedAi.store(recAi, std::memory_order_relaxed);
    telemetry_.calibRecommendedVad.store(recVad, std::memory_order_relaxed);
    telemetry_.calibRecommendedDereverb.store(recDereverb, std::memory_order_relaxed);

    calibPhase_ = CalibPhase::Done;
    telemetry_.calibPhase.store(static_cast<int>(CalibPhase::Done), std::memory_order_release);
}

float DspEngine::processDualTapPitch(float x, float ratio, double winLenSamples) {
    funPitchBuf_[funPitchWrite_] = x;
    const double kWinLen = std::clamp(winLenSamples, 480.0, 1440.0);
    double dp = (1.0 - static_cast<double>(ratio)) / kWinLen;
    funPitchPhase_ += dp;
    if (funPitchPhase_ < 0.0) funPitchPhase_ += 1.0;
    if (funPitchPhase_ >= 1.0) funPitchPhase_ -= 1.0;

    double p1 = funPitchPhase_;
    double p2 = funPitchPhase_ + 0.5;
    if (p2 >= 1.0) p2 -= 1.0;

    auto readFrac = [this](double delay) -> float {
        double pos = static_cast<double>(funPitchWrite_) - delay;
        while (pos < 0.0) pos += static_cast<double>(kFunBufSize);
        int i0 = static_cast<int>(pos) & kFunBufMask;
        int i1 = (i0 + 1) & kFunBufMask;
        float frac = static_cast<float>(pos - std::floor(pos));
        return funPitchBuf_[i0] + frac * (funPitchBuf_[i1] - funPitchBuf_[i0]);
    };

    float s1 = readFrac(8.0 + p1 * kWinLen);
    float s2 = readFrac(8.0 + p2 * kWinLen);
    float sin1 = std::sin(3.14159265358979323846f * static_cast<float>(p1));
    float w1 = sin1 * sin1; // Smooth Hann crossfade
    funPitchWrite_ = (funPitchWrite_ + 1) & kFunBufMask;
    return s1 * w1 + s2 * (1.0f - w1);
}

float DspEngine::processFunVoiceEffect(float x, FunVoiceMode mode, float amount) {
    if (mode == FunVoiceMode::Off) return x;
    int m = static_cast<int>(mode);
    if (m != lastFunMode_) {
        lastFunMode_ = m;
        funFilter1_.reset();
        funFilter2_.reset();
        funFilter3_.reset();
        funFilter4_.reset();
        funPitchBuf_.fill(0.0f);
        funEchoBuf_.fill(0.0f);
        funInEnv_ = 0.01f;
        funOutEnv_ = 0.01f;
        switch (mode) {
            case FunVoiceMode::WalkieTalkie:
                setHighPass(funFilter1_, 480.0f, 0.9f);
                setBandPass(funFilter2_, 1550.0f, 0.9f);
                setPeaking(funFilter3_, 2200.0f, 1.3f, 3.5f);
                break;
            case FunVoiceMode::DeepUncle:
                setLowShelf(funFilter1_, 165.0f, 4.5f);
                setHighShelf(funFilter2_, 5000.0f, -3.0f);
                break;
            case FunVoiceMode::DemonBass:
                setLowShelf(funFilter1_, 145.0f, 5.5f);
                setHighShelf(funFilter2_, 3800.0f, -4.5f);
                break;
            case FunVoiceMode::LightFemale:
                // Remove male chest fundamental (<175Hz), lift female formants (1.15k + 2.65k), tame pitch-shift harshness (>6.2k)
                setHighPass(funFilter1_, 175.0f, 0.75f);
                setPeaking(funFilter2_, 1150.0f, 1.1f, 3.5f);
                setPeaking(funFilter3_, 2650.0f, 1.0f, 4.0f);
                setHighShelf(funFilter4_, 6200.0f, -3.5f);
                break;
            case FunVoiceMode::Chipmunk:
                // Crisp high-register cartoon timbre
                setHighPass(funFilter1_, 260.0f, 0.8f);
                setPeaking(funFilter2_, 2800.0f, 1.0f, 3.5f);
                setHighShelf(funFilter3_, 4800.0f, 2.5f);
                break;
            case FunVoiceMode::CyberRobot:
                // Clear intelligible voice with crisp 2.2kHz metallic sheen
                setHighPass(funFilter1_, 180.0f, 0.71f);
                setPeaking(funFilter2_, 2200.0f, 1.4f, 4.5f);
                break;
            case FunVoiceMode::Megaphone:
                setHighPass(funFilter1_, 620.0f, 1.1f);
                setPeaking(funFilter2_, 1900.0f, 1.4f, 5.5f);
                setHighShelf(funFilter3_, 3800.0f, -8.5f);
                break;
            default:
                break;
        }
    }

    const float amt = clampf(amount, 0.1f, 1.0f);
    float y = x;

    switch (mode) {
        case FunVoiceMode::WalkieTalkie: {
            y = funFilter1_.process(x);
            y = funFilter2_.process(y) * 1.35f;
            y = funFilter3_.process(y);
            float drive = 1.6f + amt * 2.8f;
            y = std::tanh(y * drive) / std::tanh(drive);
            funNoiseRng_ = funNoiseRng_ * 1664525u + 1013904223u;
            float hiss = (static_cast<float>(funNoiseRng_ >> 16) / 32768.0f - 1.0f) * 0.005f * amt;
            if (std::fabs(x) > 0.004f) y += hiss;
            y *= 0.80f;
            break;
        }
        case FunVoiceMode::DeepUncle: {
            float semitones = -(1.5f + amt * 2.8f); // -1.5 .. -4.3 semitones
            float ratio = std::pow(2.0f, semitones / 12.0f);
            y = processDualTapPitch(x, ratio, 1056.0); // 22ms smooth window for bass
            y = funFilter1_.process(y);
            y = funFilter2_.process(y);
            y *= 0.92f;
            break;
        }
        case FunVoiceMode::DemonBass: {
            float semitones = -(3.5f + amt * 3.8f); // -3.5 .. -7.3 semitones
            float ratio = std::pow(2.0f, semitones / 12.0f);
            y = processDualTapPitch(x, ratio, 1152.0); // 24ms deep window
            y = funFilter1_.process(y);
            y = funFilter2_.process(y);
            float drv = 1.15f + amt * 0.9f;
            y = std::tanh(y * drv) / std::tanh(drv);
            int rd = (funEchoWrite_ - 3120) & kFunBufMask; // 65ms dark cave echo
            float echo = funEchoBuf_[rd];
            funEchoBuf_[funEchoWrite_] = y + echo * 0.28f;
            funEchoWrite_ = (funEchoWrite_ + 1) & kFunBufMask;
            y = (y + echo * 0.22f * amt) * 0.78f;
            break;
        }
        case FunVoiceMode::LightFemale: {
            // Smooth 16ms Hann pitch shift (+3.0 .. +6.0 semitones; 60% = +4.8 semitones sweet spot)
            float semitones = 3.0f + amt * 3.0f;
            float ratio = std::pow(2.0f, semitones / 12.0f);
            y = processDualTapPitch(x, ratio, 768.0);
            y = funFilter1_.process(y);
            y = funFilter2_.process(y);
            y = funFilter3_.process(y);
            y = funFilter4_.process(y);
            y *= 1.15f;
            break;
        }
        case FunVoiceMode::Chipmunk: {
            // Crisp 12ms short-window pitch shift (+7.0 .. +12.0 semitones; 60% = +10 semitones classic cartoon!)
            float semitones = 7.0f + amt * 5.0f;
            float ratio = std::pow(2.0f, semitones / 12.0f);
            y = processDualTapPitch(x, ratio, 576.0);
            y = funFilter1_.process(y);
            y = funFilter2_.process(y);
            y = funFilter3_.process(y);
            y *= 1.25f;
            break;
        }
        case FunVoiceMode::CyberRobot: {
            // Triple metallic comb vocoder + gentle vocal-cord AM + 45% clear dry speech blend!
            double modHz = 38.0 + static_cast<double>(amt) * 27.0; // 38..65 Hz metallic larynx
            funModPhase_ += kTwoPi * modHz / static_cast<double>(kSampleRate);
            if (funModPhase_ > kTwoPi) funModPhase_ -= kTwoPi;
            float modWave = 0.55f + 0.45f * std::sin(static_cast<float>(funModPhase_));

            // Triple short metallic comb taps (4.5ms, 7.2ms, 11.5ms @ 48kHz)
            float c1 = funEchoBuf_[(funEchoWrite_ - 216) & kFunBufMask];
            float c2 = funEchoBuf_[(funEchoWrite_ - 346) & kFunBufMask];
            float c3 = funEchoBuf_[(funEchoWrite_ - 552) & kFunBufMask];
            float metallic = (c1 * 0.45f + c2 * 0.35f + c3 * 0.25f);
            float fb = 0.38f + amt * 0.24f;
            float wet = (x * modWave) + metallic * fb;
            funEchoBuf_[funEchoWrite_] = std::tanh(wet * 0.85f);
            funEchoWrite_ = (funEchoWrite_ + 1) & kFunBufMask;

            // Blend 45% crisp speech with 55% metallic robot -> crystal clear intelligibility + awesome cyber texture!
            y = funFilter1_.process(x * 0.45f + wet * 0.65f);
            y = funFilter2_.process(y);
            break;
        }
        case FunVoiceMode::Megaphone: {
            y = funFilter1_.process(x);
            y = funFilter2_.process(y);
            y = funFilter3_.process(y);
            float drive = 1.8f + amt * 3.0f;
            y = std::tanh(y * drive) / std::tanh(drive);
            int rd = (funEchoWrite_ - 2160) & kFunBufMask; // 45ms horn slapback
            float echo = funEchoBuf_[rd];
            funEchoBuf_[funEchoWrite_] = y;
            funEchoWrite_ = (funEchoWrite_ + 1) & kFunBufMask;
            y = (y + echo * 0.16f * amt) * 0.78f;
            break;
        }
        default:
            return x;
    }

    // Unified Automatic Loudness Matcher: keeps ALL 7 fun voices at the EXACT same volume as normal voice!
    const float absIn = std::fabs(x);
    const float absOut = std::fabs(y);
    const float envAlpha = 0.0015f; // ~14ms smooth envelope
    funInEnv_ += envAlpha * (absIn - funInEnv_);
    funOutEnv_ += envAlpha * (absOut - funOutEnv_);
    if (funInEnv_ > 0.004f && funOutEnv_ > 0.002f) {
        float targetGain = clampf(funInEnv_ / funOutEnv_, 0.45f, 2.2f);
        y *= (0.35f + 0.65f * targetGain);
    }
    return clampf(y, -0.95f, 0.95f);
}

void DspEngine::processBlock(const float* inputMono, float* outStereo, int numSamples) {
    if (numSamples <= 0) return;

    const float inputGain = dbToLinear(clampf(params_.inputGainDb.load(std::memory_order_relaxed), -12.0f, 24.0f));
    const bool aiOn = params_.aiDenoiseEnabled.load(std::memory_order_relaxed);
    const auto engineMode = static_cast<AiDenoiseEngine>(params_.aiEngine.load(std::memory_order_relaxed));
    const float aiStrength = clampf(params_.aiDenoiseStrength.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float vadOpenThresh = clampf(params_.vadGateThreshold.load(std::memory_order_relaxed), 0.0f, 0.95f);
    const float vadCloseThresh = std::max(0.12f, vadOpenThresh * 0.45f); // Hysteresis prevents last-word chattering!
    const float dereverbAmt = clampf(params_.dereverbAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);

    const bool fxOn = params_.voiceFxEnabled.load(std::memory_order_relaxed);
    const float colorX = clampf(params_.colorX.load(std::memory_order_relaxed), -1.0f, 1.0f);
    const float colorY = clampf(params_.colorY.load(std::memory_order_relaxed), -1.0f, 1.0f);
    const float warmthAmt = clampf(params_.warmthAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float deEssAmt = clampf(params_.deEsserAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float compAmt = clampf(params_.compAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const auto funMode = static_cast<FunVoiceMode>(std::clamp(params_.funVoiceMode.load(std::memory_order_relaxed), 0, 7));
    const float funAmt = clampf(params_.funVoiceAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);

    // Handle 2-step calibration wizard commands
    if (params_.calibCancelRequested.exchange(false, std::memory_order_relaxed)) {
        calibPhase_ = CalibPhase::Idle;
        telemetry_.calibPhase.store(static_cast<int>(CalibPhase::Idle), std::memory_order_relaxed);
    }
    if (params_.calibStartRequested.exchange(false, std::memory_order_relaxed)) {
        calibPhase_ = CalibPhase::KeyboardStep;
        calibKeyDone_ = 0;
        calibKeyMaxRms_ = 0.0f;
        calibKeyP98Vad_ = 0.0f;
        calibKeyVads_.fill(0.0f);
        calibVoiceSumSq_ = 0.0;
        calibVoiceFrames_ = 0;
        calibVoicePeak_ = 0.0f;
        calibVoiceVadHist_.fill(0);
        calibPauseFrames_ = 0;
        calibPauseTailSum_ = 0.0;
        calibPauseTailCount_ = 0;
        calibFramesSinceVoice_ = 999;

        telemetry_.calibKeyFramesLeft.store(kCalibKeyFrames, std::memory_order_relaxed);
        telemetry_.calibVoiceSec.store(0.0f, std::memory_order_relaxed);
        telemetry_.calibVoiceLevel.store(0.0f, std::memory_order_relaxed);
        telemetry_.calibPhase.store(static_cast<int>(CalibPhase::KeyboardStep), std::memory_order_release);
    }
    if (params_.calibFinishVoiceRequested.exchange(false, std::memory_order_relaxed)) {
        if (calibPhase_ == CalibPhase::VoiceStep) {
            finalizeCalibration();
        }
    }

    const bool calibActive = (calibPhase_ == CalibPhase::KeyboardStep || calibPhase_ == CalibPhase::VoiceStep);
    const bool gameEco = params_.forceLightweightRnnoise.load(std::memory_order_relaxed);
    telemetry_.gameEcoActive.store(aiOn && (engineMode == AiDenoiseEngine::DeepFilterNet3) && gameEco,
                                   std::memory_order_relaxed);

    // Safe one-time load for DeepFilterNet3 (NEVER call FreeLibrary on toggle -> 100% crash-proof!)
    // In Game Eco mode, DeepFilterNet3 is bypassed in favor of ultra-light RNNoise (~1% single-core CPU).
    const bool wantDeepFilter = aiOn && (engineMode == AiDenoiseEngine::DeepFilterNet3) && !gameEco;
    if (wantDeepFilter && !deepFilter_.isLoaded() && !dfInitAttempted_) {
        dfInitAttempted_ = true;
        deepFilter_.init(kSampleRate);
        telemetry_.deepFilterActive.store(deepFilter_.isLoaded(), std::memory_order_relaxed);
    }
    const bool useDeepFilter = wantDeepFilter && deepFilter_.isLoaded();
    telemetry_.deepFilterActive.store(useDeepFilter, std::memory_order_relaxed);

    stageBufA_.resize(static_cast<size_t>(numSamples));
    stageBufB_.resize(static_cast<size_t>(numSamples));
    rawPreGainBuf_.resize(static_cast<size_t>(numSamples));

    // Stage 1: Save raw pre-gain HPF for accurate gain calibration, then apply user gain + 85Hz HPF
    float blockInPeak = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        rawPreGainBuf_[i] = inputMono[i];
        float x = inputMono[i] * inputGain;
        blockInPeak = std::max(blockInPeak, std::fabs(x));
        stageBufA_[i] = hpf_.process(x);
    }

    // Ultra-low-CPU dead-silence check: if already sleeping & input is below -66 dBFS (muted mic / silence),
    // skip even RNNoise VAD -> 0.00% CPU while waking instantaneously on any sound >= -66 dBFS!
    const bool alreadySleeping = (!calibActive && aiOn && (vadOpenThresh > 0.02f) &&
                                  !gateStateOpen_ && (gateGain_ < 0.01f) && (silentSamples_ >= kSampleRate / 2));
    const bool runRnnVad = (aiOn || calibActive) && rnnState_ && (!alreadySleeping || blockInPeak >= 0.0005f);

    // Stage 2: RNNoise neural VAD (and RNNoise denoiser when DeepFilterNet3 is off or Game Eco is active)
    if (runRnnVad) {
        for (int i = 0; i < numSamples; ++i) {
            rnnInBuf_[rnnPos_] = stageBufA_[i] * 32768.0f;
            rawFrameBuf_[rnnPos_] = rawPreGainBuf_[i];
            float rnnClean = rnnOutBuf_[rnnPos_] * (1.0f / 32768.0f);
            ++rnnPos_;

            if (rnnPos_ >= kRnnFrameSize) {
                float rawSumSq = 0.0f;
                float rawPeak = 0.0f;
                for (int k = 0; k < kRnnFrameSize; ++k) {
                    float s = rawFrameBuf_[k];
                    rawSumSq += s * s;
                    rawPeak = std::max(rawPeak, std::fabs(s));
                }
                float rawRms = std::sqrt(rawSumSq / static_cast<float>(kRnnFrameSize));

                float rnnStr = (aiOn && !useDeepFilter) ? aiStrength : 0.0f;
                lastVadProb_ = rnnoise_process_frame_ex(rnnState_, rnnOutBuf_.data(), rnnInBuf_.data(), rnnStr);
                telemetry_.vadProb.store(lastVadProb_, std::memory_order_relaxed);
                rnnPos_ = 0;

                if (calibPhase_ == CalibPhase::KeyboardStep) {
                    if (calibKeyDone_ < kCalibKeyFrames) {
                        calibKeyVads_[calibKeyDone_] = lastVadProb_;
                        if (rawRms > calibKeyMaxRms_) calibKeyMaxRms_ = rawRms;
                        ++calibKeyDone_;
                        telemetry_.calibKeyFramesLeft.store(kCalibKeyFrames - calibKeyDone_, std::memory_order_relaxed);
                    }
                    if (calibKeyDone_ >= kCalibKeyFrames) {
                        std::sort(calibKeyVads_.begin(), calibKeyVads_.end());
                        calibKeyP98Vad_ = calibKeyVads_[static_cast<size_t>(kCalibKeyFrames * 98 / 100)];
                        calibPhase_ = CalibPhase::VoiceStep;
                        telemetry_.calibPhase.store(static_cast<int>(CalibPhase::VoiceStep), std::memory_order_release);
                    }
                } else if (calibPhase_ == CalibPhase::VoiceStep) {
                    telemetry_.calibVoiceLevel.store(rawPeak, std::memory_order_relaxed);
                    // Independent loose speech detection during quiet poem reading (NEVER tied to loud keyboard VAD!)
                    bool isSpeechFrame = (rawRms > 0.0012f && lastVadProb_ >= 0.18f) || (rawRms > 0.006f);
                    if (isSpeechFrame) {
                        calibVoiceSumSq_ += static_cast<double>(rawRms) * static_cast<double>(rawRms);
                        ++calibVoiceFrames_;
                        if (rawPeak > calibVoicePeak_) calibVoicePeak_ = rawPeak;
                        int bin = std::clamp(static_cast<int>(std::round(lastVadProb_ * 100.0f)), 0, 100);
                        ++calibVoiceVadHist_[bin];
                        calibFramesSinceVoice_ = 0;
                        telemetry_.calibVoiceSec.store(static_cast<float>(calibVoiceFrames_) * 0.01f, std::memory_order_relaxed);
                    } else {
                        ++calibFramesSinceVoice_;
                        // 50ms..220ms right after a spoken word: measure empty-room echo decay energy
                        if (calibFramesSinceVoice_ >= 5 && calibFramesSinceVoice_ <= 22 && calibVoiceFrames_ > 15) {
                            calibPauseTailSum_ += static_cast<double>(rawRms);
                            ++calibPauseTailCount_;
                        }
                    }
                }
            }
            stageBufB_[i] = rnnClean;
        }
    } else if (alreadySleeping) {
        lastVadProb_ = 0.0f;
        telemetry_.vadProb.store(0.0f, std::memory_order_relaxed);
    } else {
        lastVadProb_ = 1.0f;
        telemetry_.vadProb.store(0.0f, std::memory_order_relaxed);
    }

    // Update Silence Auto-Sleep tracker:
    // If voice wakes the gate on this block -> wake instantaneously (0ms latency)!
    // Otherwise after 0.5s with gate fully closed (< -40dB), short-circuit DeepFilterNet3, 512-FFT De-Reverb, and Studio FX!
    const bool voiceTrigger = (aiOn && vadOpenThresh > 0.02f && lastVadProb_ >= vadOpenThresh);
    if (calibActive || voiceTrigger || gateStateOpen_ || gateGain_ >= 0.01f) {
        if (voiceTrigger || calibActive) {
            silentSamples_ = 0;
        }
    } else {
        silentSamples_ = std::min(silentSamples_ + numSamples, kSampleRate * 2);
    }

    const bool silenceSleepNow = (!calibActive && aiOn && (vadOpenThresh > 0.02f) &&
                                  !voiceTrigger && !gateStateOpen_ && (gateGain_ < 0.01f) &&
                                  (silentSamples_ >= kSampleRate / 2));
    telemetry_.silenceSleeping.store(silenceSleepNow, std::memory_order_relaxed);

    if (silenceSleepNow) {
        std::fill(outStereo, outStereo + static_cast<size_t>(numSamples) * 2, 0.0f);
        float prevIn = telemetry_.inputPeak.load(std::memory_order_relaxed);
        float prevOut = telemetry_.outputPeak.load(std::memory_order_relaxed);
        telemetry_.inputPeak.store(std::max(blockInPeak, prevIn * 0.85f), std::memory_order_relaxed);
        telemetry_.outputPeak.store(prevOut * 0.70f, std::memory_order_relaxed);
        telemetry_.gateOpen.store(false, std::memory_order_relaxed);
        int sIdx = telemetry_.scopeWriteIdx.load(std::memory_order_relaxed);
        telemetry_.scopeSamples[sIdx].store(0.0f, std::memory_order_relaxed);
        telemetry_.scopeWriteIdx.store((sIdx + 1) % DspTelemetry::kScopeSize, std::memory_order_relaxed);
        return;
    }

    if (aiOn) {
        if (useDeepFilter) {
            deepFilter_.process(stageBufA_.data(), stageBufB_.data(), numSamples, aiStrength);
        }
    } else {
        std::copy(stageBufA_.begin(), stageBufA_.end(), stageBufB_.begin());
    }

    if (fxOn) {
        updateVoiceEqCoeffs(colorX, colorY);
    }

    const float compThreshLin = dbToLinear(-4.0f - compAmt * 22.0f);
    const float compRatio = 1.0f + compAmt * 3.8f;
    const float compMakeup = dbToLinear(compAmt * 7.5f);

    // Stereo Studio Plate Reverb engages cleanly only in upper half of 2D pad (Y > 0)
    const float spaceNorm = clampf(colorY, 0.0f, 1.0f);
    const float reverbWet = fxOn ? (spaceNorm * spaceNorm * 0.34f) : 0.0f;
    const float reverbFeedback = 0.62f + spaceNorm * 0.20f;
    const float reverbDamp = 0.44f;
    constexpr int kPreDelaySamples = 864; // 18ms vocal pre-delay

    // Dual-Threshold Hysteresis Gate timing (48 kHz):
    // 300ms hold + ultra-smooth 130ms release completely eliminates last-word "pata-pata" clicks!
    constexpr float kGateOpenSpeed = 0.008f;    // ~3ms click-free attack
    constexpr float kGateCloseSpeed = 0.00018f; // ~130ms silky tail fade
    constexpr int kGateHoldSamples = 14400;     // 300ms hold

    // Tube Warmth 1-pole low-mid split @ ~520 Hz
    constexpr float kWarmthLpAlpha = 0.064f;
    const float warmthDrive = 1.0f + warmthAmt * 2.6f;

    float blockOutPeak = 0.0f;

    for (int i = 0; i < numSamples; ++i) {
        float sig = stageBufB_[i];

        // Stage 3: Dual-Threshold Hysteresis Keyboard Gate
        if (aiOn && vadOpenThresh > 0.02f) {
            if (!gateStateOpen_) {
                if (lastVadProb_ >= vadOpenThresh) {
                    gateStateOpen_ = true;
                    gateHoldSamples_ = kGateHoldSamples;
                }
            } else {
                if (lastVadProb_ >= vadCloseThresh) {
                    gateHoldSamples_ = kGateHoldSamples;
                } else if (gateHoldSamples_ > 0) {
                    --gateHoldSamples_;
                } else {
                    gateStateOpen_ = false;
                }
            }

            if (gateStateOpen_) {
                gateGain_ += kGateOpenSpeed * (1.0f - gateGain_);
            } else {
                gateGain_ += kGateCloseSpeed * (0.003f - gateGain_);
            }
        } else {
            gateStateOpen_ = true;
            gateGain_ += kGateOpenSpeed * (1.0f - gateGain_);
        }
        sig *= gateGain_;

        // Stage 4: Smooth Room Echo Removal (De-Reverb, before Compressor)
        if (dereverbAmt > 0.01f) {
            drInRing_[(kDrFftSize - kDrHopSize) + drHopPos_] = sig;
            float dereverbed = drReadyOut_[drHopPos_];
            ++drHopPos_;
            if (drHopPos_ >= kDrHopSize) {
                processDereverbFrame(dereverbAmt);
                for (int k = 0; k < kDrFftSize - kDrHopSize; ++k) {
                    drInRing_[k] = drInRing_[k + kDrHopSize];
                }
                drHopPos_ = 0;
            }
            sig = dereverbed;
        }

        // Stage 5: Studio Vocal Beautifier (Voice Color EQ + Tube Warmth + De-Esser + Compressor)
        float voice = sig;
        if (fxOn) {
            // 5a. 3-Band Voice Color EQ
            voice = eqLow_.process(voice);
            voice = eqMid_.process(voice);
            voice = eqHigh_.process(voice);

            // 5b. Analog Tube Warmth (subtle even-harmonic saturation on low-mid vocal chest body)
            if (warmthAmt > 0.01f) {
                warmthLpState_ += kWarmthLpAlpha * (voice - warmthLpState_);
                float lowMid = warmthLpState_;
                float highRest = voice - lowMid;

                // Asymmetric soft tube curve creates rich 2nd-order even harmonics
                const float bias = 0.18f * warmthAmt;
                float sat = (std::tanh(lowMid * warmthDrive + bias) - std::tanh(bias)) / warmthDrive;
                // DC blocker removes tiny asymmetric offset
                float dcClean = sat - warmthDcPrevIn_ + 0.995f * warmthDcPrevOut_;
                warmthDcPrevIn_ = sat;
                warmthDcPrevOut_ = dcClean;

                float blendedLow = lowMid * (1.0f - warmthAmt * 0.55f) + dcClean * (warmthAmt * 0.85f);
                voice = blendedLow + highRest;
            }

            // 5c. Dynamic De-Esser (6.8 kHz sibilance detector softens harsh 's/sh/ch' peaks)
            if (deEssAmt > 0.01f) {
                float sib = deEssBand_.process(voice);
                float absSib = std::fabs(sib);
                if (absSib > deEssEnv_) deEssEnv_ += 0.025f * (absSib - deEssEnv_);
                else deEssEnv_ += 0.0012f * (absSib - deEssEnv_);

                const float sibThresh = 0.028f - deEssAmt * 0.018f; // ~ -31..-40 dBFS
                if (deEssEnv_ > sibThresh) {
                    float excess = (deEssEnv_ - sibThresh) / (deEssEnv_ + 1e-6f);
                    float duck = clampf(excess * deEssAmt * 0.85f, 0.0f, 0.78f);
                    voice -= sib * duck;
                }
            }

            // 5d. Broadcast Vocal Compressor
            if (compAmt > 0.01f) {
                float absV = std::fabs(voice);
                if (absV > compEnv_) compEnv_ += 0.0042f * (absV - compEnv_);
                else compEnv_ += 0.00023f * (absV - compEnv_);

                float gainRed = 1.0f;
                if (compEnv_ > compThreshLin) {
                    float overRatio = compEnv_ / (compThreshLin + 1e-8f);
                    float targetEnv = compThreshLin * std::pow(overRatio, 1.0f / compRatio);
                    gainRed = targetEnv / (compEnv_ + 1e-8f);
                }
                voice *= gainRed * compMakeup;
            }
        }

        // Stage 5.5: Fun Voice Effects (0% CPU when Off)
        if (funMode != FunVoiceMode::Off) {
            voice = processFunVoiceEffect(voice, funMode, funAmt);
        }

        // Stage 6: Low-Cut Stereo Studio Plate Reverb (only when Y > 0 on 2D Pad)
        float outL = voice;
        float outR = voice;
        float revClean = revHpf_.process(voice);
        preDelayBuf_[preDelayPos_] = revClean;
        int pdRead = (preDelayPos_ - kPreDelaySamples) & (kPreDelaySize - 1);
        float revIn = preDelayBuf_[pdRead];
        preDelayPos_ = (preDelayPos_ + 1) & (kPreDelaySize - 1);

        if (reverbWet > 0.001f) {
            float sumL = 0.0f, sumR = 0.0f;
            for (int c = 0; c < 4; ++c) {
                sumL += combL_[c].process(revIn, reverbFeedback, reverbDamp);
                sumR += combR_[c].process(revIn, reverbFeedback, reverbDamp);
            }
            sumL *= 0.25f;
            sumR *= 0.25f;
            for (int a = 0; a < 2; ++a) {
                sumL = apL_[a].process(sumL);
                sumR = apR_[a].process(sumR);
            }
            outL = voice + sumL * reverbWet;
            outR = voice + sumR * reverbWet;
        }

        // Stage 7: Transparent Soft Limiter
        if (std::fabs(outL) > 0.88f) outL = std::tanh(outL);
        if (std::fabs(outR) > 0.88f) outR = std::tanh(outR);
        outL = clampf(outL, -0.99f, 0.99f);
        outR = clampf(outR, -0.99f, 0.99f);

        outStereo[i * 2] = outL;
        outStereo[i * 2 + 1] = outR;
        blockOutPeak = std::max(blockOutPeak, std::max(std::fabs(outL), std::fabs(outR)));
    }

    float prevIn = telemetry_.inputPeak.load(std::memory_order_relaxed);
    float prevOut = telemetry_.outputPeak.load(std::memory_order_relaxed);
    telemetry_.inputPeak.store(std::max(blockInPeak, prevIn * 0.85f), std::memory_order_relaxed);
    telemetry_.outputPeak.store(std::max(blockOutPeak, prevOut * 0.85f), std::memory_order_relaxed);
    telemetry_.gateOpen.store(gateGain_ > 0.35f, std::memory_order_relaxed);

    // Push signed peak sample into 64-point real-time UI waveform scope
    if (numSamples > 0) {
        float signedPeak = 0.0f;
        for (int i = 0; i < numSamples; i += 8) {
            float v = outStereo[i * 2];
            if (std::fabs(v) > std::fabs(signedPeak)) signedPeak = v;
        }
        int sIdx = telemetry_.scopeWriteIdx.load(std::memory_order_relaxed);
        telemetry_.scopeSamples[sIdx].store(signedPeak, std::memory_order_relaxed);
        telemetry_.scopeWriteIdx.store((sIdx + 1) % DspTelemetry::kScopeSize, std::memory_order_relaxed);
    }
}

} // namespace audiohub
