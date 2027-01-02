#include "dsp_engine.h"

#include "rnnoise.h"

#include <algorithm>
#include <cmath>

namespace klara {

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
    setBandPass(screamLoBp_, 300.0f, 0.65f);      // Chest-voice fundamental band (135-600 Hz)
    setBandPass(screamDetectBp_, 2600.0f, 1.05f); // High-pitch shriek harmonic band (1.6-4.1 kHz)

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
    hybridDfBuf_.reserve(2048);

    reset();
}

DspEngine::~DspEngine() {
    deepFilter_.shutdown();
    if (rnnState_) {
        rnnoise_destroy(rnnState_);
        rnnState_ = nullptr;
    }
}

void DspEngine::warmupEngine() {
    // Pre-initialize DeepFilterNet3 BEFORE WASAPI capture starts streaming so Google Meet / Discord
    // never experience a 150-300ms cold-start hiccup on the very first spoken word!
    const bool aiOn = params_.aiDenoiseEnabled.load(std::memory_order_relaxed);
    const auto engine = static_cast<AiDenoiseEngine>(params_.aiEngine.load(std::memory_order_relaxed));
    const bool needsDf = (engine == AiDenoiseEngine::DeepFilterNet3 || engine == AiDenoiseEngine::KlaraHybrid);
    if (aiOn && needsDf && !dfInitAttempted_) {
        dfInitAttempted_ = true;
        deepFilter_.init(kSampleRate);
        telemetry_.deepFilterActive.store(deepFilter_.isLoaded(), std::memory_order_relaxed);
    }
}

int DspEngine::getAuditionLatencySamples() const {
    int lat = 0;
    const bool aiOn = params_.aiDenoiseEnabled.load(std::memory_order_relaxed);
    if (aiOn) {
        // Empirically verified under timeBeginPeriod(1): BOTH DF3 LADSPA and RNNoise total = 960 samples (20.00 ms)
        lat += kHybridLatencySamples;
    }
    const float dr = params_.dereverbAmount.load(std::memory_order_relaxed);
    const bool cn = customNoiseEnabled_.load(std::memory_order_relaxed);
    if (dr > 0.01f || cn) {
        lat += (kDrFftSize - kDrHopSize); // 768 samples (16ms) STFT overlap-add delay
    }
    return lat;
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
    vadConsecSpeech_ = 0;
    lastFrameRawRms_ = 0.0f;
    silentSamples_ = 0;
    clickLpState_ = 0.0f;
    clickLowEnv_ = 0.0f;
    clickFastEnv_ = 0.0f;
    clickSlowEnv_ = 0.002f;
    clickGainSmooth_ = 1.0f;
    autoLevelEnv_ = 0.06f;
    autoLevelGain_ = 1.0f;
    hybridNoiseFloor_ = 0.0015f;
    hybridSpeechEnv_ = 0.05f;
    hybridUseRnn_ = false;
    hybridSwitchHold_ = 0;
    hybridCrossfade_ = 0.0f;
    customNoiseGainSmooth_.fill(1.0f);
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
    drPrevCurP_.fill(0.0f);

    hpf_.reset();
    eqLow_.reset();
    eqMid_.reset();
    eqHigh_.reset();
    deEssBand_.reset();
    revHpf_.reset();
    screamLoBp_.reset();
    screamDetectBp_.reset();
    lastColorX_ = -999.0f;
    lastColorY_ = -999.0f;
    lastHeadsetMode_ = false;
    screamBroadEnv_ = 0.0f;
    screamLoEnv_ = 0.0f;
    screamHiEnv_ = 0.0f;
    screamNormPeakEnv_ = 0.095f;
    screamDuckGain_ = 1.0f;
    screamMuffleMix_ = 0.0f;
    screamBypassMix_ = 0.0f;
    screamSilenceSamples_ = 0;
    screamConfirmSamples_ = 0;
    screamHoldSamples_ = 0;
    screamTriggered_ = false;

    warmthLpState_ = 0.0f;
    warmthDcPrevIn_ = 0.0f;
    warmthDcPrevOut_ = 0.0f;
    deEssEnv_ = 0.0f;
    compEnv_ = 0.0f;

    funPitchBuf_.fill(0.0f);
    funPitchWrite_ = 0;
    funPitchPhase_ = 0.0;
    wsolaPosA_ = 0.0;
    wsolaPosB_ = 0.0;
    wsolaPhaseA_ = 0.0;
    wsolaPhaseB_ = 0.5;
    wsolaInit_ = false;
    funEchoBuf_.fill(0.0f);
    funEchoWrite_ = 0;
    funModPhase_ = 0.0;
    funFilter1_.reset();
    funFilter2_.reset();
    funFilter3_.reset();
    funFilter4_.reset();
    lastFunMode_ = -1;
    telemetry_.screamLevelDb.store(-60.0f, std::memory_order_relaxed);
    telemetry_.screamActive.store(false, std::memory_order_relaxed);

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

NoiseProfileInfo DspEngine::learnNoiseProfileFromPcm(const std::vector<float>& monoPcm) {
    NoiseProfileInfo info{};
    if (monoPcm.size() < static_cast<size_t>(kDrFftSize * 2)) {
        return info;
    }

    // Pause active spectral subtraction while writing power bins to avoid audio-thread tear
    const bool wasEnabled = customNoiseEnabled_.exchange(false, std::memory_order_acq_rel);
    (void)wasEnabled;

    std::array<double, kDrBins> sumPower{};
    double sumSq = 0.0;
    int frames = 0;

    for (size_t pos = 0; pos + static_cast<size_t>(kDrFftSize) <= monoPcm.size(); pos += static_cast<size_t>(kDrHopSize)) {
        std::array<std::complex<float>, kDrFftSize> spec{};
        for (int i = 0; i < kDrFftSize; ++i) {
            float s = monoPcm[pos + static_cast<size_t>(i)];
            sumSq += static_cast<double>(s) * static_cast<double>(s);
            spec[i] = std::complex<float>(s * drWindow_[i], 0.0f);
        }
        fftRadix2(spec, false);
        for (int k = 0; k < kDrBins; ++k) {
            sumPower[k] += static_cast<double>(std::norm(spec[k]));
        }
        ++frames;
    }
    if (frames <= 0) return info;

    double rms = std::sqrt(sumSq / std::max(1.0, static_cast<double>(frames) * static_cast<double>(kDrFftSize)));
    float floorDb = 20.0f * std::log10(static_cast<float>(rms) + 1e-6f);
    floorDb = clampf(floorDb, -84.0f, -6.0f);

    int peakBin = 1;
    double peakPow = -1.0;
    for (int k = 0; k < kDrBins; ++k) {
        double avgP = sumPower[k] / static_cast<double>(frames);
        customNoisePower_[k] = static_cast<float>(avgP);
        // Dominant audible environmental peak (46 Hz .. 12 kHz)
        if (k >= 1 && k <= 256 && avgP > peakPow) {
            peakPow = avgP;
            peakBin = k;
        }
    }
    customNoiseGainSmooth_.fill(1.0f);

    float domHz = static_cast<float>(peakBin) * (static_cast<float>(kSampleRate) / static_cast<float>(kDrFftSize));
    // Smart adaptive recommendation: keep voices natural in quiet rooms, push stronger only for heavy roadwork/AC/fan
    float recAi = 0.62f;
    if (floorDb < -54.0f) recAi = 0.45f;
    else if (floorDb < -44.0f) recAi = 0.60f;
    else if (floorDb < -34.0f) recAi = 0.75f;
    else recAi = 0.85f;

    customNoiseFloorDb_.store(floorDb, std::memory_order_relaxed);
    customNoiseDomHz_.store(domHz, std::memory_order_relaxed);
    customNoiseRecAi_.store(recAi, std::memory_order_relaxed);
    customNoiseHasProfile_.store(true, std::memory_order_release);
    customNoiseEnabled_.store(true, std::memory_order_release);

    info.hasProfile = true;
    info.active = true;
    info.floorDb = floorDb;
    info.dominantHz = domHz;
    info.recommendedAi = recAi;
    return info;
}

void DspEngine::setCustomNoiseProfileEnabled(bool enabled) {
    if (!customNoiseHasProfile_.load(std::memory_order_acquire)) {
        customNoiseEnabled_.store(false, std::memory_order_release);
        return;
    }
    customNoiseEnabled_.store(enabled, std::memory_order_release);
}

void DspEngine::clearNoiseProfile() {
    customNoiseEnabled_.store(false, std::memory_order_release);
    customNoiseHasProfile_.store(false, std::memory_order_release);
    customNoisePower_.fill(0.0f);
    customNoiseGainSmooth_.fill(1.0f);
    customNoiseFloorDb_.store(-72.0f, std::memory_order_relaxed);
    customNoiseDomHz_.store(0.0f, std::memory_order_relaxed);
}

NoiseProfileInfo DspEngine::getNoiseProfileInfo() const {
    NoiseProfileInfo info{};
    info.hasProfile = customNoiseHasProfile_.load(std::memory_order_acquire);
    info.active = info.hasProfile && customNoiseEnabled_.load(std::memory_order_acquire);
    info.floorDb = customNoiseFloorDb_.load(std::memory_order_relaxed);
    info.dominantHz = customNoiseDomHz_.load(std::memory_order_relaxed);
    info.recommendedAi = customNoiseRecAi_.load(std::memory_order_relaxed);
    return info;
}

void DspEngine::processDereverbFrame(float amount, bool applyNoiseProfile) {
    std::array<std::complex<float>, kDrFftSize> spec{};
    for (int i = 0; i < kDrFftSize; ++i) {
        spec[i] = std::complex<float>(drInRing_[i] * drWindow_[i], 0.0f);
    }

    fftRadix2(spec, false);

    const bool doDereverb = (amount > 0.01f);
    const float revAlpha = 0.28f + amount * 0.50f;
    const float overSub  = 1.05f + amount * 1.75f;
    const float minGain  = 0.26f - amount * 0.21f;
    const int earlyTap   = (drHistIdx_ + kDrDelayFrames - 5)  % kDrDelayFrames;
    const int midTap     = (drHistIdx_ + kDrDelayFrames - 14) % kDrDelayFrames;
    const int tailTap    = (drHistIdx_ + kDrDelayFrames - 29) % kDrDelayFrames;

    std::array<float, kDrBins> rawGain{};
    std::array<float, kDrBins> rawNoiseGain{};
    for (int k = 0; k < kDrBins; ++k) {
        float curP = std::norm(spec[k]);
        if (doDereverb) {
            float longTailP = drPowerHist_[drHistIdx_][k];
            float refP = 0.18f * drPowerHist_[earlyTap][k] +
                         0.34f * drPowerHist_[midTap][k] +
                         0.30f * drPowerHist_[tailTap][k] +
                         0.18f * longTailP;
            drPowerHist_[drHistIdx_][k] = curP;

            float bandGamma = 0.89f + amount * 0.03f;
            if (k >= 3 && k <= 10)      bandGamma = 0.945f + amount * 0.028f;
            else if (k > 10 && k <= 47) bandGamma = 0.938f + amount * 0.032f;
            else if (k > 117)           bandGamma = 0.80f + amount * 0.03f;

            drLateRev_[k] = std::max(bandGamma * drLateRev_[k], revAlpha * refP);

            const float riseRatio = curP / (drPrevCurP_[k] + 1e-8f);
            drPrevCurP_[k] = 0.68f * drPrevCurP_[k] + 0.32f * curP;
            const float onsetBlend = clampf((riseRatio - 1.08f) * 1.45f, 0.0f, 1.0f);
            const float decayBoost = clampf((0.88f - riseRatio) * 1.6f, 0.0f, 1.0f);
            const float effOverSub = overSub * (1.0f - 0.62f * onsetBlend + 0.38f * decayBoost);

            float cleanP = std::max(0.0f, curP - effOverSub * drLateRev_[k]);
            float targetGain = cleanP / (curP + 1e-7f);
            rawGain[k] = std::sqrt(clampf(targetGain, minGain * minGain, 1.0f));
        } else {
            rawGain[k] = 1.0f;
        }

        if (applyNoiseProfile) {
            // Smooth Wiener spectral suppression against learned 4s environmental noise fingerprint
            // Extra-firm on sub-250Hz structural/roadwork rumble (k <= 5), gentle above 4kHz to keep speech natural
            const float nOverSub = (k <= 5) ? 2.45f : ((k <= 85) ? 1.85f : 1.45f);
            const float nFloor = (k <= 5) ? 0.06f : 0.12f;
            float nClean = std::max(0.0f, curP - nOverSub * customNoisePower_[k]);
            float nRatio = nClean / (curP + 1e-8f);
            rawNoiseGain[k] = std::sqrt(clampf(nRatio, nFloor * nFloor, 1.0f));
        } else {
            rawNoiseGain[k] = 1.0f;
        }
    }
    if (doDereverb) {
        drHistIdx_ = (drHistIdx_ + 1) % kDrDelayFrames;
    }

    for (int k = 0; k < kDrBins; ++k) {
        float finalGain = 1.0f;
        if (doDereverb) {
            float freqSmooth = rawGain[k];
            if (k > 0 && k < kDrBins - 1) {
                freqSmooth = 0.22f * rawGain[k - 1] + 0.56f * rawGain[k] + 0.22f * rawGain[k + 1];
            }
            const float smoothCoeff = (freqSmooth > drPrevGain_[k]) ? 0.44f : 0.66f;
            float smoothed = smoothCoeff * drPrevGain_[k] + (1.0f - smoothCoeff) * freqSmooth;
            drPrevGain_[k] = smoothed;
            const float wetBlend = std::pow(amount, 0.65f);
            finalGain *= (1.0f - wetBlend) + wetBlend * smoothed;
        }
        if (applyNoiseProfile) {
            float nSmoothF = rawNoiseGain[k];
            if (k > 0 && k < kDrBins - 1) {
                nSmoothF = 0.22f * rawNoiseGain[k - 1] + 0.56f * rawNoiseGain[k] + 0.22f * rawNoiseGain[k + 1];
            }
            const float nCoeff = (nSmoothF > customNoiseGainSmooth_[k]) ? 0.42f : 0.72f;
            float nSmoothed = nCoeff * customNoiseGainSmooth_[k] + (1.0f - nCoeff) * nSmoothF;
            customNoiseGainSmooth_[k] = nSmoothed;
            finalGain *= nSmoothed;
        }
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

void DspEngine::setLowPass(Biquad& bq, float fc, float q) {
    const float w0 = kTwoPi * fc / static_cast<float>(kSampleRate);
    const float cosW0 = std::cos(w0);
    const float sinW0 = std::sin(w0);
    const float alpha = sinW0 / (2.0f * q);
    const float a0 = 1.0f + alpha;
    bq.b0 = ((1.0f - cosW0) * 0.5f) / a0;
    bq.b1 = (1.0f - cosW0) / a0;
    bq.b2 = ((1.0f - cosW0) * 0.5f) / a0;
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

void DspEngine::updateVoiceEqCoeffs(float colorX, float colorY, bool headsetMode) {
    if (headsetMode == lastHeadsetMode_ &&
        std::fabs(colorX - lastColorX_) < 0.005f && std::fabs(colorY - lastColorY_) < 0.005f) {
        return;
    }
    lastColorX_ = colorX;
    lastColorY_ = colorY;
    lastHeadsetMode_ = headsetMode;

    if (headsetMode) {
        // Gaming electret boom-mic bandwidth voicing:
        // Tightens dynamic-mic proximity bass (<190Hz), lifts forward esports comms presence (2.25kHz),
        // and applies natural boom-mic air rolloff (>6.8kHz) so dynamic mics sound like crisp gaming headsets!
        setLowShelf(eqLow_, 190.0f, -6.8f);
        setPeaking(eqMid_, 2250.0f, 0.95f, +4.4f);
        setHighShelf(eqHigh_, 6800.0f, -4.6f);
        return;
    }

    float lowDb  = clampf(-colorX * 7.0f - std::max(0.0f, colorY) * 1.5f, -6.0f, 7.5f);
    float midDb  = clampf(colorX * 3.5f + colorY * 1.5f, -2.5f, 4.5f);
    float highDb = clampf(colorX * 4.5f + colorY * 3.0f, -4.5f, 6.0f);

    setLowShelf(eqLow_, 165.0f, lowDb);
    setPeaking(eqMid_, 2700.0f, 1.0f, midDb);
    setHighShelf(eqHigh_, 7200.0f, highDb);
}

void DspEngine::finalizeCalibration() {
    // 1. Optimal Input Gain (natural conversational target ~ -25 dBFS RMS, restrained -2..+6 dB so small voices stay clear without noise boost)
    float recGainDb = 1.0f;
    float voiceRms = 0.0f;
    if (calibVoiceFrames_ > 10) {
        voiceRms = static_cast<float>(std::sqrt(calibVoiceSumSq_ / static_cast<double>(calibVoiceFrames_)));
        if (voiceRms > 1e-5f) {
            float voiceDb = 20.0f * std::log10(voiceRms);
            float desiredGain = -25.0f - voiceDb;
            // Enforce generous peak headroom so loud bursts stay <= -6 dBFS
            if (calibVoicePeak_ > 1e-5f) {
                float peakDb = 20.0f * std::log10(calibVoicePeak_);
                float maxSafeGain = -6.0f - peakDb;
                desiredGain = std::min(desiredGain, maxSafeGain);
            }
            recGainDb = std::round(clampf(desiredGain, -2.0f, 6.0f));
        }
    }

    // 2. Optimal Hysteresis VAD Open Threshold (50%..65%: blocks mechanical keyboard while preserving soft whispered speech)
    float softVoiceVad = 0.68f;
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
    float recVad = clampf(std::max(calibKeyP98Vad_ + 0.04f, midPoint), 0.50f, 0.65f);
    recVad = std::round(recVad * 20.0f) / 20.0f; // clean 5% steps

    // 3. Optimal AI Denoise Strength (gentle 35%..55% sweet spot: removes fan/key noise while preserving natural soft voice detail!)
    float keyPeakDb = (calibKeyMaxRms_ > 1e-6f) ? (20.0f * std::log10(calibKeyMaxRms_)) : -90.0f;
    float recAi = 0.40f;
    if (keyPeakDb > -22.0f && calibKeyP98Vad_ > 0.78f) recAi = 0.55f;
    else if (keyPeakDb > -30.0f || calibKeyP98Vad_ > 0.62f) recAi = 0.45f;
    else if (keyPeakDb > -42.0f) recAi = 0.40f;
    else recAi = 0.35f;

    // 4. Optimal Room De-Reverb (restrained 10%..25%, natural baseline 15%)
    float recDereverb = 0.15f;
    if (calibPauseTailCount_ > 5 && voiceRms > 1e-4f) {
        float avgTailRms = static_cast<float>(calibPauseTailSum_ / static_cast<double>(calibPauseTailCount_));
        float ambientFloor = calibKeyMaxRms_ * 0.18f;
        float netTail = std::max(0.0f, avgTailRms - ambientFloor);
        float tailRatio = netTail / (voiceRms + 1e-6f);
        if (tailRatio > 0.28f) recDereverb = 0.25f;
        else if (tailRatio > 0.18f) recDereverb = 0.20f;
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

float DspEngine::processWsolaPitchUp(float x, float ratio, int grainLen) {
    funPitchBuf_[funPitchWrite_] = x;
    const int L = std::clamp(grainLen, 512, 1280);
    const double invL = 1.0 / static_cast<double>(L);
    const double safeMinDelay = std::ceil(static_cast<double>(L) * std::max(0.05, static_cast<double>(ratio) - 1.0)) + 96.0;
    constexpr int kSearchSpan = 320; // ~6.7ms pitch-period correlation span (covers 150-500 Hz fundamentals)

    if (!wsolaInit_) {
        wsolaInit_ = true;
        wsolaPhaseA_ = 0.0;
        wsolaPhaseB_ = 0.5;
        double startPos = static_cast<double>(funPitchWrite_) - (safeMinDelay + 160.0);
        while (startPos < 0.0) startPos += static_cast<double>(kFunBufSize);
        wsolaPosA_ = startPos;
        wsolaPosB_ = startPos;
    }

    auto readBuf = [this](double pos) -> float {
        while (pos < 0.0) pos += static_cast<double>(kFunBufSize);
        int i0 = static_cast<int>(pos) & kFunBufMask;
        int i1 = (i0 + 1) & kFunBufMask;
        float frac = static_cast<float>(pos - std::floor(pos));
        return funPitchBuf_[i0] + frac * (funPitchBuf_[i1] - funPitchBuf_[i0]);
    };

    auto findPhaseLockedStart = [this, safeMinDelay](double otherPos) -> double {
        // Strictly causal 248-sample backward template (32 taps x stride 8) phase-locks fresh grain to peak-weight grain!
        const int refBase = (static_cast<int>(otherPos) - 248 + kFunBufSize) & kFunBufMask;
        float refE = 1e-7f;
        float refTap[32];
        for (int k = 0; k < 32; ++k) {
            float v = funPitchBuf_[(refBase + k * 8) & kFunBufMask];
            refTap[k] = v;
            refE += v * v;
        }
        const int baseCand = (funPitchWrite_ - static_cast<int>(safeMinDelay) - kSearchSpan + kFunBufSize) & kFunBufMask;
        int bestShift = kSearchSpan / 2;
        float bestScore = -1e9f;
        for (int s = 0; s <= kSearchSpan; s += 4) {
            const int cBase = (baseCand + s - 248 + kFunBufSize) & kFunBufMask;
            float dot = 0.0f;
            float candE = 1e-7f;
            for (int k = 0; k < 32; ++k) {
                float v = funPitchBuf_[(cBase + k * 8) & kFunBufMask];
                dot += refTap[k] * v;
                candE += v * v;
            }
            float score = dot / std::sqrt(refE * candE);
            if (score > bestScore) {
                bestScore = score;
                bestShift = s;
            }
        }
        double res = static_cast<double>(funPitchWrite_) - (safeMinDelay + static_cast<double>(kSearchSpan - bestShift));
        while (res < 0.0) res += static_cast<double>(kFunBufSize);
        while (res >= static_cast<double>(kFunBufSize)) res -= static_cast<double>(kFunBufSize);
        return res;
    };

    float sA = readBuf(wsolaPosA_);
    float sB = readBuf(wsolaPosB_);
    float sinA = std::sin(3.14159265358979323846f * static_cast<float>(wsolaPhaseA_));
    float wA = sinA * sinA;
    float out = sA * wA + sB * (1.0f - wA);

    wsolaPosA_ += static_cast<double>(ratio);
    if (wsolaPosA_ >= static_cast<double>(kFunBufSize)) wsolaPosA_ -= static_cast<double>(kFunBufSize);
    wsolaPosB_ += static_cast<double>(ratio);
    if (wsolaPosB_ >= static_cast<double>(kFunBufSize)) wsolaPosB_ -= static_cast<double>(kFunBufSize);

    wsolaPhaseA_ += invL;
    if (wsolaPhaseA_ >= 1.0) {
        wsolaPhaseA_ -= 1.0;
        wsolaPosA_ = findPhaseLockedStart(wsolaPosB_);
    }
    wsolaPhaseB_ += invL;
    if (wsolaPhaseB_ >= 1.0) {
        wsolaPhaseB_ -= 1.0;
        wsolaPosB_ = findPhaseLockedStart(wsolaPosA_);
    }

    funPitchWrite_ = (funPitchWrite_ + 1) & kFunBufMask;
    return out;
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
        funPitchWrite_ = 0;
        funPitchPhase_ = 0.0;
        wsolaInit_ = false;
        funEchoBuf_.fill(0.0f);
        funInEnv_ = 0.01f;
        funOutEnv_ = 0.01f;
        screamBroadEnv_ = 0.0f;
        screamLoEnv_ = 0.0f;
        screamHiEnv_ = 0.0f;
        screamNormPeakEnv_ = 0.095f;
        screamDuckGain_ = 1.0f;
        screamMuffleMix_ = 0.0f;
        screamBypassMix_ = 0.0f;
        screamSilenceSamples_ = 0;
        screamConfirmSamples_ = 0;
        screamHoldSamples_ = 0;
        screamTriggered_ = false;
        screamLoBp_.reset();
        screamDetectBp_.reset();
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
                // Clean natural feminine timbre: gentle male chest rolloff (<155Hz), subtle vocal sheen (2.45k/5.2k),
                // smooth high-end rolloff (8.5kHz) without nasal 1.1kHz honk!
                setHighPass(funFilter1_, 155.0f, 0.72f);
                setPeaking(funFilter2_, 2450.0f, 0.85f, 1.8f);
                setPeaking(funFilter3_, 5200.0f, 0.90f, 1.5f);
                setLowPass(funFilter4_, 8500.0f, 0.71f);
                break;
            case FunVoiceMode::Chipmunk:
                // Crisp adorable cartoon voice with smooth anti-aliasing rolloff (>6.5kHz)
                setHighPass(funFilter1_, 240.0f, 0.75f);
                setPeaking(funFilter2_, 2300.0f, 0.90f, 1.0f);
                setLowPass(funFilter3_, 6500.0f, 0.75f);
                break;
            case FunVoiceMode::ScreamDuck:
                // Authentic gaming-headset ANC over-suppression signature:
                // 100% transparent on normal speech; when volume surges or pitch shrieks, morphs into
                // distant muffled narrowband voice (340-1200 Hz) with smooth -12..-16dB ducking (never silent!)
                setLowPass(funFilter2_, 1200.0f, 0.78f);
                setHighPass(funFilter3_, 340.0f, 0.80f);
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
            // Phase-locked WSOLA pitch shift (+2.6 .. +5.0 semitones; 70% = +4.3 st natural bright female register)
            // Unity-gain WSOLA + Fletcher-Munson high-register trim (0.72x) + soft anti-clip knee (no latency-mismatch boost!)
            float semitones = 2.6f + amt * 2.4f;
            float ratio = std::pow(2.0f, semitones / 12.0f);
            y = processWsolaPitchUp(x, ratio, 1024);
            y = funFilter1_.process(y);
            y = funFilter2_.process(y);
            y = funFilter3_.process(y);
            y = funFilter4_.process(y);
            y *= 0.72f;
            return 0.62f * std::tanh(y / 0.62f);
        }
        case FunVoiceMode::Chipmunk: {
            // Phase-locked WSOLA cartoon shift (+7.0 .. +11.5 semitones; zero 65Hz warble & zero clipping!)
            // Fletcher-Munson 2-4kHz loudness trim (0.58x) + silky anti-clip knee so loud laughs never blow out!
            float semitones = 7.0f + amt * 4.5f;
            float ratio = std::pow(2.0f, semitones / 12.0f);
            y = processWsolaPitchUp(x, ratio, 896);
            y = funFilter1_.process(y);
            y = funFilter2_.process(y);
            y = funFilter3_.process(y);
            y *= 0.58f;
            return 0.54f * std::tanh(y / 0.54f);
        }
        case FunVoiceMode::ScreamDuck: {
            // Soft-knee continuous ANC muffle-duck: 100% transparent in safe zone (< thresh - 5 dB),
            // smoothly cushions inside the 5 dB approach zone, and progressively deepens above threshold!
            const float muffled = funFilter3_.process(funFilter2_.process(x)) * 1.45f;
            if (screamDuckGain_ >= 0.999f && screamMuffleMix_ <= 0.001f) {
                return clampf(x, -0.95f, 0.95f);
            }
            const float m = clampf(screamMuffleMix_, 0.0f, 1.0f);
            y = (x * (1.0f - m) + muffled * m) * screamDuckGain_;
            return clampf(y, -0.95f, 0.95f);
        }
        default:
            return x;
    }

    // Unified Automatic Loudness Matcher for WalkieTalkie / DeepUncle / DemonBass (capped to prevent onset spikes)
    const float absIn = std::fabs(x);
    const float absOut = std::fabs(y);
    const float envAlpha = 0.0015f; // ~14ms smooth envelope
    funInEnv_ += envAlpha * (absIn - funInEnv_);
    funOutEnv_ += envAlpha * (absOut - funOutEnv_);
    if (funInEnv_ > 0.006f && funOutEnv_ > 0.008f) {
        float targetGain = clampf(funInEnv_ / funOutEnv_, 0.45f, 1.35f);
        y *= (0.40f + 0.60f * targetGain);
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
    const bool headsetMode = params_.headsetMicMode.load(std::memory_order_relaxed);
    const float colorX = clampf(params_.colorX.load(std::memory_order_relaxed), -1.0f, 1.0f);
    const float colorY = clampf(params_.colorY.load(std::memory_order_relaxed), -1.0f, 1.0f);
    const float warmthAmt = clampf(params_.warmthAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float deEssAmt = clampf(params_.deEsserAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float compAmt = clampf(params_.compAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const auto funMode = static_cast<FunVoiceMode>(std::clamp(params_.funVoiceMode.load(std::memory_order_relaxed), 0, 6));
    const float funAmt = clampf(params_.funVoiceAmount.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float screamThreshDb = clampf(params_.screamThreshDb.load(std::memory_order_relaxed), -32.0f, -4.0f);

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
    const bool engineUsesDf = (engineMode == AiDenoiseEngine::DeepFilterNet3 || engineMode == AiDenoiseEngine::KlaraHybrid);
    telemetry_.gameEcoActive.store(aiOn && engineUsesDf && gameEco, std::memory_order_relaxed);

    // Safe one-time load for DeepFilterNet3 (NEVER call FreeLibrary on toggle -> 100% crash-proof!)
    // In Game Eco mode, DeepFilterNet3 is bypassed in favor of ultra-light RNNoise (~1% single-core CPU).
    const bool wantDeepFilter = aiOn && engineUsesDf && !gameEco;
    if (wantDeepFilter && !deepFilter_.isLoaded() && !dfInitAttempted_) {
        dfInitAttempted_ = true;
        deepFilter_.init(kSampleRate);
        telemetry_.deepFilterActive.store(deepFilter_.isLoaded(), std::memory_order_relaxed);
    }
    const bool useDeepFilter = wantDeepFilter && deepFilter_.isLoaded();
    const bool useHybrid = useDeepFilter && (engineMode == AiDenoiseEngine::KlaraHybrid);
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
                lastFrameRawRms_ = rawRms * inputGain;

                // In Pure RNNoise, Game-Eco, OR Klara Hybrid mode, run RNNoise denoising on the exact same VAD pass (0% extra CPU!)
                float rnnStr = (aiOn && (!useDeepFilter || useHybrid)) ? aiStrength : 0.0f;
                lastVadProb_ = rnnoise_process_frame_ex(rnnState_, rnnOutBuf_.data(), rnnInBuf_.data(), rnnStr);
                telemetry_.vadProb.store(lastVadProb_, std::memory_order_relaxed);
                rnnPos_ = 0;

                // Acoustic Near/Far Distance & SNR hysteresis detector for Klara Pure Single-Engine Hybrid Switch
                if (useHybrid) {
                    if (lastVadProb_ < 0.25f) {
                        const float nf = clampf(lastFrameRawRms_, 0.0002f, 0.06f);
                        hybridNoiseFloor_ += ((nf < hybridNoiseFloor_) ? 0.08f : 0.025f) * (nf - hybridNoiseFloor_);
                    } else if (lastVadProb_ >= 0.55f && lastFrameRawRms_ >= 0.0012f) {
                        hybridSpeechEnv_ += ((lastFrameRawRms_ > hybridSpeechEnv_) ? 0.18f : 0.06f) *
                                            (lastFrameRawRms_ - hybridSpeechEnv_);
                        const float speechDb = 20.0f * std::log10(hybridSpeechEnv_ + 1e-6f);
                        const float snrDb    = 20.0f * std::log10((hybridSpeechEnv_ + 1e-6f) / (hybridNoiseFloor_ + 1e-6f));
                        // Wide hysteresis band prevents mid-word flapping:
                        //   Near mic (speech >= -24.5 dBFS && SNR >= 14.5 dB for 140ms) -> 100% pure DeepFilterNet3
                        //   Far mic  (speech <= -31.0 dBFS || SNR <= 10.5 dB for 180ms) -> 100% pure RNNoise
                        if (!hybridUseRnn_) {
                            if (speechDb <= -31.0f || snrDb <= 10.5f) {
                                if (++hybridSwitchHold_ >= 18) {
                                    hybridUseRnn_ = true;
                                    hybridSwitchHold_ = 0;
                                }
                            } else {
                                hybridSwitchHold_ = 0;
                            }
                        } else {
                            if (speechDb >= -24.5f && snrDb >= 14.5f) {
                                if (++hybridSwitchHold_ >= 14) {
                                    hybridUseRnn_ = false;
                                    hybridSwitchHold_ = 0;
                                }
                            } else {
                                hybridSwitchHold_ = 0;
                            }
                        }
                    }
                }

                // Track consecutive voiced 10ms frames to block single-frame keyboard/mouse false opens
                // while allowing gentle far-distance sustained speech (rawRms >= -48 dBFS) to open cleanly!
                const bool strongVoiceFrame = (lastVadProb_ >= vadOpenThresh);
                const bool farVoiceFrame = (lastFrameRawRms_ >= 0.0040f && lastVadProb_ >= vadOpenThresh * 0.78f);
                if (strongVoiceFrame || farVoiceFrame) {
                    vadConsecSpeech_ = std::min(vadConsecSpeech_ + 1, 20);
                } else {
                    vadConsecSpeech_ = 0;
                }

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
                    // Require genuine speech VAD + audible level so stray keyboard thuds NEVER count as spoken words!
                    bool isSpeechFrame = (rawRms > 0.0020f && lastVadProb_ >= 0.35f);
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
    // Wake immediately on soft far-speech onset (blockInPeak >= 0.0025f) so DeepFilterNet3 never clips the first syllable!
    const bool screamModeOn = (funMode == FunVoiceMode::ScreamDuck);
    const bool voiceTrigger = (aiOn && vadOpenThresh > 0.02f &&
                               (lastVadProb_ >= vadOpenThresh * 0.78f || blockInPeak >= 0.004f));
    if (calibActive || voiceTrigger || gateStateOpen_ || gateGain_ >= 0.01f || (screamModeOn && blockInPeak >= 0.02f)) {
        if (voiceTrigger || calibActive || (screamModeOn && blockInPeak >= 0.02f)) {
            silentSamples_ = 0;
        }
    } else {
        silentSamples_ = std::min(silentSamples_ + numSamples, kSampleRate * 2);
    }

    const bool silenceSleepNow = (!calibActive && aiOn && (vadOpenThresh > 0.02f) &&
                                  !voiceTrigger && !gateStateOpen_ && (gateGain_ < 0.01f) &&
                                  (silentSamples_ >= kSampleRate));
    telemetry_.silenceSleeping.store(silenceSleepNow, std::memory_order_relaxed);

    if (silenceSleepNow) {
        std::fill(outStereo, outStereo + static_cast<size_t>(numSamples) * 2, 0.0f);
        float prevIn = telemetry_.inputPeak.load(std::memory_order_relaxed);
        float prevOut = telemetry_.outputPeak.load(std::memory_order_relaxed);
        telemetry_.inputPeak.store(std::max(blockInPeak, prevIn * 0.85f), std::memory_order_relaxed);
        telemetry_.outputPeak.store(prevOut * 0.70f, std::memory_order_relaxed);
        telemetry_.gateOpen.store(false, std::memory_order_relaxed);
        telemetry_.screamLevelDb.store(-60.0f, std::memory_order_relaxed);
        telemetry_.screamActive.store(false, std::memory_order_relaxed);
        screamDuckGain_ = 1.0f;
        screamMuffleMix_ = 0.0f;
        screamBypassMix_ = 0.0f;
        screamSilenceSamples_ = 0;
        screamTriggered_ = false;
        screamConfirmSamples_ = 0;
        screamHoldSamples_ = 0;
        int sIdx = telemetry_.scopeWriteIdx.load(std::memory_order_relaxed);
        telemetry_.scopeSamples[sIdx].store(0.0f, std::memory_order_relaxed);
        telemetry_.scopeWriteIdx.store((sIdx + 1) % DspTelemetry::kScopeSize, std::memory_order_relaxed);
        return;
    }

    if (aiOn) {
        if (useHybrid) {
            // Klara Pure Single-Engine Hybrid Switch (0ms differential latency: DF3 = 960, RNNoise = 960):
            // Keeps BOTH engines hot so switching never glitches, outputs 100% pure DF3 (near) OR 100% pure RNNoise (far)
            // with ZERO continuous waveform summing (eliminates comb filtering & robotic phase distortion completely!).
            hybridDfBuf_.resize(static_cast<size_t>(numSamples));
            deepFilter_.process(stageBufA_.data(), hybridDfBuf_.data(), numSamples, aiStrength, 1.0f);

            const float targetFade = hybridUseRnn_ ? 1.0f : 0.0f;
            constexpr float kSwitchStep = 1.0f / 1200.0f; // 25.0 ms smooth crossfade ONLY during near<->far switch
            for (int i = 0; i < numSamples; ++i) {
                if (hybridCrossfade_ < targetFade) {
                    hybridCrossfade_ = std::min(targetFade, hybridCrossfade_ + kSwitchStep);
                } else if (hybridCrossfade_ > targetFade) {
                    hybridCrossfade_ = std::max(targetFade, hybridCrossfade_ - kSwitchStep);
                }
                const float rnnSample = stageBufB_[i];
                const float dfSample  = hybridDfBuf_[i];
                if (hybridCrossfade_ <= 0.0001f) {
                    stageBufB_[i] = dfSample;
                } else if (hybridCrossfade_ >= 0.9999f) {
                    stageBufB_[i] = rnnSample;
                } else {
                    stageBufB_[i] = dfSample * (1.0f - hybridCrossfade_) + rnnSample * hybridCrossfade_;
                }
            }
        } else if (useDeepFilter) {
            deepFilter_.process(stageBufA_.data(), stageBufB_.data(), numSamples, aiStrength);
        }
    } else {
        std::copy(stageBufA_.begin(), stageBufA_.end(), stageBufB_.begin());
    }

    if (fxOn) {
        updateVoiceEqCoeffs(colorX, colorY, headsetMode);
    }

    const float compThreshLin = dbToLinear(-4.0f - compAmt * 22.0f);
    const float compRatio = 1.0f + compAmt * 3.8f;
    const float compMakeup = dbToLinear(compAmt * 7.5f);

    // Stereo Studio Plate Reverb engages cleanly only in upper half of 2D pad (Y > 0) and is bypassed in Headset mode
    const float spaceNorm = headsetMode ? 0.0f : clampf(colorY, 0.0f, 1.0f);
    const float reverbWet = fxOn ? (spaceNorm * spaceNorm * 0.34f) : 0.0f;
    const float reverbFeedback = 0.62f + spaceNorm * 0.20f;
    const float reverbDamp = 0.44f;
    constexpr int kPreDelaySamples = 864; // 18ms vocal pre-delay

    // Dual-Threshold Hysteresis Gate timing (48 kHz):
    // 200ms hold + silky 110ms release prevents trailing keyboard bursts while keeping word endings clean!
    constexpr float kGateOpenSpeed = 0.010f;     // ~2.2ms click-free attack (zero first-syllable clip)
    constexpr float kGateCloseSpeed = 0.00022f;  // ~110ms silky tail fade
    constexpr int kGateHoldSamples = 9600;       // 200ms hold
    constexpr float kClickLpAlpha = 0.134f;      // ~1100 Hz 1-pole crossover for sub-band De-Clicker

    // Tube Warmth 1-pole low-mid split @ ~520 Hz
    constexpr float kWarmthLpAlpha = 0.064f;
    const float warmthDrive = 1.0f + warmthAmt * 2.6f;

    // Per-Utterance Monotonic Soft-Knee ScreamDuck:
    // Within a single spoken sentence:
    //   1. Below (thresh - 5 dB): 100% pure unmodified normal voice
    //   2. Approach knee (thresh - 5 dB .. thresh) -> Over threshold (or high-pitch shriek):
    //      monotonically deepens ducking & ANC muffle (ONLY goes deeper within the sentence, NEVER rebounds
    //      when breath weakens mid-sentence -> zero stuttering / zero word-chopping!)
    //   3. Keeps ducked ANC state steadily until the entire utterance ends in silence (gate closed or
    //      >= 160ms silence < -42 dBFS), then silently resets to 1.0/0.0 ready for the next sentence!
    constexpr float kApproachKneeDb = 5.0f;
    constexpr float kScreamFloor = 0.17f;       // -15.4 dB distant ANC floor (NEVER silent!)
    constexpr int kUtteranceEndSilence = 8160;  // 170ms genuine silence resets latch for next sentence

    float blockOutPeak = 0.0f;
    float blockScreamPeakEnv = 0.0f;

    for (int i = 0; i < numSamples; ++i) {
        const float rawSig = stageBufA_[i];
        float sig = stageBufB_[i];

        bool screamActiveNow = false;
        if (screamModeOn) {
            const float absRaw = std::fabs(rawSig);
            const float absLo  = std::fabs(screamLoBp_.process(rawSig));
            const float absHi  = std::fabs(screamDetectBp_.process(rawSig));
            screamBroadEnv_ += ((absRaw > screamBroadEnv_) ? 0.0030f : 0.00035f) * (absRaw - screamBroadEnv_);
            screamLoEnv_    += ((absLo > screamLoEnv_)     ? 0.0015f : 0.00040f) * (absLo - screamLoEnv_);
            screamHiEnv_    += ((absHi > screamHiEnv_)     ? 0.0015f : 0.00040f) * (absHi - screamHiEnv_);
            blockScreamPeakEnv = std::max(blockScreamPeakEnv, screamBroadEnv_);

            const float meterDb = 20.0f * std::log10(screamBroadEnv_ * 1.35f + 1e-6f);
            const float hiLoRatio = screamHiEnv_ / (screamLoEnv_ + 0.008f);
            const float shriekBoostDb = (meterDb > screamThreshDb - 9.0f && hiLoRatio > 1.25f)
                ? clampf((hiLoRatio - 1.25f) * 14.0f, 0.0f, 9.0f) : 0.0f;
            const float effectiveDb = meterDb + shriekBoostDb;
            const float overDb = effectiveDb - screamThreshDb;

            // Detect genuine end-of-utterance silence (either noise gate fully closed, or 160ms raw silence < -42 dBFS)
            const bool isQuietSample = (screamBroadEnv_ < 0.0060f) || (aiOn && vadOpenThresh > 0.02f && gateGain_ < 0.015f);
            if (isQuietSample) {
                screamSilenceSamples_ = std::min(screamSilenceSamples_ + 1, kUtteranceEndSilence * 2);
            } else {
                screamSilenceSamples_ = 0;
            }

            const bool utteranceEnded = (aiOn && vadOpenThresh > 0.02f && gateGain_ < 0.012f && screamBroadEnv_ < 0.012f) ||
                                        (screamSilenceSamples_ >= kUtteranceEndSilence);

            float desiredBypass = 0.0f;
            if (utteranceEnded) {
                // Utterance finished cleanly in silence -> silently reset latch for next sentence!
                screamDuckGain_ = 1.0f;
                screamMuffleMix_ = 0.0f;
                screamTriggered_ = false;
                screamHoldSamples_ = 0;
                desiredBypass = 0.0f;
            } else {
                // Still inside an active utterance: compute monotonic target (ONLY deepens, NEVER releases mid-sentence!)
                float targetDuck = 1.0f;
                float targetMuffle = 0.0f;
                if (overDb > -kApproachKneeDb) {
                    if (overDb < 0.0f) {
                        float t = (overDb + kApproachKneeDb) / kApproachKneeDb;
                        float u = t * t;
                        targetDuck   = 1.0f - 0.34f * u; // 1.0 -> 0.66 (-3.6 dB)
                        targetMuffle = 0.32f * u;
                        desiredBypass = 0.45f * u;
                    } else {
                        float depth = clampf(overDb / 6.0f, 0.0f, 1.0f);
                        targetDuck   = 0.66f * std::pow(kScreamFloor / 0.66f, std::pow(depth, 0.72f));
                        targetMuffle = clampf(0.32f + 0.68f * std::pow(depth, 0.65f), 0.32f, 1.0f);
                        desiredBypass = 1.0f;
                        screamTriggered_ = true;
                    }
                } else {
                    // Breath weakening toward the end of the sentence: hand room-tail cleanup smoothly back to AI denoise
                    // while keeping screamDuckGain_ & screamMuffleMix_ LATCHED steady!
                    desiredBypass = (screamTriggered_ && screamBroadEnv_ >= 0.025f) ? 0.55f : 0.0f;
                }

                // Monotonic Per-Utterance Latch: smooth progressive deepening, ZERO upward rebound mid-sentence!
                if (targetDuck < screamDuckGain_) {
                    screamDuckGain_ += 0.0014f * (targetDuck - screamDuckGain_);
                }
                if (targetMuffle > screamMuffleMix_) {
                    screamMuffleMix_ += 0.0016f * (targetMuffle - screamMuffleMix_);
                }

                screamActiveNow = (overDb >= -1.0f);
            }

            // Smooth bypass blend so AI denoise never eats active screams yet cleans trailing silence
            const float bypSpeed = (desiredBypass > screamBypassMix_) ? 0.0032f : 0.00075f;
            screamBypassMix_ += bypSpeed * (desiredBypass - screamBypassMix_);

            if (screamBypassMix_ > 0.001f) {
                sig = sig * (1.0f - screamBypassMix_) + rawSig * screamBypassMix_;
            }
        } else {
            screamBypassMix_ = 0.0f;
            screamDuckGain_ = 1.0f;
            screamMuffleMix_ = 0.0f;
            screamSilenceSamples_ = 0;
            screamConfirmSamples_ = 0;
            screamHoldSamples_ = 0;
            screamTriggered_ = false;
        }

        // Stage 3: Sustained-Speech Hysteresis Keyboard Gate + Sub-Band Click/Keyboard Suppressor
        if (aiOn && vadOpenThresh > 0.02f) {
            if (screamActiveNow) {
                // Keep gate locked open ONLY while scream is actively triggered (zero lingering raw tail!)
                gateStateOpen_ = true;
                gateHoldSamples_ = kGateHoldSamples / 2;
            } else if (!gateStateOpen_) {
                // Require 2 consecutive voiced 10ms frames (20ms) OR 3 far-speech frames to block single key/mouse clicks!
                const bool openByStrong = (lastVadProb_ >= vadOpenThresh && vadConsecSpeech_ >= 2);
                const bool openByFar    = (lastFrameRawRms_ >= 0.0040f && lastVadProb_ >= vadOpenThresh * 0.78f && vadConsecSpeech_ >= 3);
                if (openByStrong || openByFar) {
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
                gateGain_ += kGateCloseSpeed * (0.002f - gateGain_);
            }
        } else {
            gateStateOpen_ = true;
            gateGain_ += kGateOpenSpeed * (1.0f - gateGain_);
        }
        sig *= gateGain_;

        // Stage 3b: Zero-Latency Sub-Band (>1.1 kHz) Impulsive Keyboard & Mouse De-Clicker
        // Works EVEN WHILE TALKING ("边打字边说话")! Only attenuates unvoiced high-crest clicks where
        // >1.1kHz spikes sharply ABOVE both slow consonant floor AND vocal chest body (never touches sustained vowels!).
        if (aiOn && vadOpenThresh > 0.05f && !screamActiveNow) {
            clickLpState_ += kClickLpAlpha * (sig - clickLpState_);
            const float lowVoice = clickLpState_;
            const float highBand = sig - lowVoice;
            const float absLo = std::fabs(lowVoice);
            const float absHi = std::fabs(highBand);

            clickLowEnv_  += ((absLo > clickLowEnv_)  ? 0.005f : 0.0008f) * (absLo - clickLowEnv_);
            clickFastEnv_ += ((absHi > clickFastEnv_) ? 0.018f : 0.0028f) * (absHi - clickFastEnv_);
            clickSlowEnv_ += ((absHi > clickSlowEnv_) ? 0.00075f : 0.00035f) * (absHi - clickSlowEnv_);

            float targetClickGain = 1.0f;
            const float ratioThresh = 2.85f - vadOpenThresh * 0.55f; // ~2.5 at 65%
            const bool unvoicedSpike = (clickFastEnv_ > clickLowEnv_ * 0.65f);
            if (unvoicedSpike && clickFastEnv_ > clickSlowEnv_ * ratioThresh && clickFastEnv_ > 0.0028f) {
                float excess = clickFastEnv_ / (clickSlowEnv_ * ratioThresh + 1e-6f);
                float strength = vadOpenThresh * 2.4f;
                targetClickGain = clampf(1.0f / (1.0f + (excess - 1.0f) * strength), 0.16f, 1.0f);
            }
            const float cgAlpha = (targetClickGain < clickGainSmooth_) ? 0.06f : 0.0035f;
            clickGainSmooth_ += cgAlpha * (targetClickGain - clickGainSmooth_);
            sig = lowVoice + highBand * clickGainSmooth_;
        }

        // Stage 4: Long-Window Multi-Band Room Echo Removal + Learned Custom Noise Spectral Profile (before Compressor)
        const bool customNoiseOn = customNoiseEnabled_.load(std::memory_order_acquire);
        if ((dereverbAmt > 0.01f || customNoiseOn) && !screamActiveNow) {
            drInRing_[(kDrFftSize - kDrHopSize) + drHopPos_] = sig;
            float dereverbed = drReadyOut_[drHopPos_];
            ++drHopPos_;
            if (drHopPos_ >= kDrHopSize) {
                processDereverbFrame(dereverbAmt, customNoiseOn);
                for (int k = 0; k < kDrFftSize - kDrHopSize; ++k) {
                    drInRing_[k] = drInRing_[k + kDrHopSize];
                }
                drHopPos_ = 0;
            }
            sig = dereverbed;
        }

        // Stage 4.5: Gentle Speech-Only Auto-Leveler (lifts far-distance speech ~+5dB without boosting room noise or keys!)
        if ((aiOn || fxOn) && !screamActiveNow) {
            const bool confirmedSpeech = gateStateOpen_ && (lastVadProb_ >= 0.65f) && (lastFrameRawRms_ >= 0.005f);
            if (confirmedSpeech) {
                const float absS = std::fabs(sig);
                autoLevelEnv_ += ((absS > autoLevelEnv_) ? 0.00018f : 0.000045f) * (absS - autoLevelEnv_);
                const float desiredGain = clampf(0.055f / (autoLevelEnv_ + 0.010f), 0.68f, 2.05f);
                autoLevelGain_ += 0.00009f * (desiredGain - autoLevelGain_);
            } else if (!gateStateOpen_) {
                // Slowly relax toward unity during long silence so next onset has no sudden jump
                autoLevelGain_ += 0.000015f * (1.0f - autoLevelGain_);
            }
            sig *= autoLevelGain_;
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
    if (screamModeOn) {
        float curDb = 20.0f * std::log10(blockScreamPeakEnv * 1.35f + 1e-6f);
        curDb = clampf(curDb, -60.0f, 0.0f);
        float prevDb = telemetry_.screamLevelDb.load(std::memory_order_relaxed);
        telemetry_.screamLevelDb.store(curDb > prevDb ? curDb : (prevDb * 0.88f + curDb * 0.12f),
                                       std::memory_order_relaxed);
        telemetry_.screamActive.store(screamTriggered_ || screamDuckGain_ < 0.85f, std::memory_order_relaxed);
    } else {
        telemetry_.screamLevelDb.store(-60.0f, std::memory_order_relaxed);
        telemetry_.screamActive.store(false, std::memory_order_relaxed);
    }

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

} // namespace klara
