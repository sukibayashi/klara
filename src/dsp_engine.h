#pragma once

#include "deepfilter_loader.h"

#include <atomic>
#include <array>
#include <complex>
#include <cstdint>
#include <vector>

struct DenoiseState;

namespace klara {

enum class AiDenoiseEngine : int {
    DeepFilterNet3 = 0, // Pro 48kHz DeepFilterNet3 (via deep_filter_ladspa.dll)
    Rnnoise = 1,        // Ultra-lightweight built-in RNNoise (~3MB RAM)
    KlaraHybrid = 2     // Klara Adaptive Hybrid: Near-mic DF3 + Far-mic RNNoise delay-aligned split-band fusion
};

enum class FunVoiceMode : int {
    Off = 0,
    ScreamDuck = 1,
    WalkieTalkie = 2,
    DeepUncle = 3,
    DemonBass = 4,
    LightFemale = 5,
    Chipmunk = 6
};

enum class CalibPhase : int {
    Idle = 0,
    KeyboardStep = 1,   // Step 1: 4s silent keyboard typing
    VoiceStep = 2,      // Step 2: User-paced poem reading (until Enter / Done click)
    Done = 3            // Summary ready
};

struct DspParams {
    // AI Noise Suppression + Hysteresis Keyboard Gate + Room De-Reverb
    std::atomic<bool>  aiDenoiseEnabled{true};
    std::atomic<int>   aiEngine{static_cast<int>(AiDenoiseEngine::DeepFilterNet3)};
    std::atomic<bool>  forceLightweightRnnoise{false}; // Active during games in Plan A Game-Eco mode
    std::atomic<float> aiDenoiseStrength{0.88f}; // 0.0 - 1.0
    std::atomic<float> vadGateThreshold{0.50f};  // 0.0 - 0.95 (open threshold; close = 45% hysteresis)
    std::atomic<float> dereverbAmount{0.30f};    // 0.0 - 1.0 Room Echo Removal
    std::atomic<float> inputGainDb{0.0f};        // -12 dB to +24 dB

    // Studio Voice Color & FX
    std::atomic<bool>  voiceFxEnabled{true};
    std::atomic<bool>  headsetMicMode{false};    // Dedicated gaming boom-mic bandwidth voicing (Headset preset)
    std::atomic<float> colorX{-0.35f};           // -1.0 (Warm Lo) .. +1.0 (Crisp Hi)
    std::atomic<float> colorY{-0.25f};           // -1.0 (Dry) .. +1.0 (Studio Plate Reverb)
    std::atomic<float> warmthAmount{0.35f};      // 0.0 - 1.0 Tube even-harmonic warmth
    std::atomic<float> deEsserAmount{0.45f};     // 0.0 - 1.0 6.8kHz dynamic sibilance softener
    std::atomic<float> compAmount{0.40f};        // 0.0 - 1.0 Vocal Compressor

    // Fun Voice Effects (<100KB RAM, 0% CPU when Off)
    std::atomic<int>   funVoiceMode{static_cast<int>(FunVoiceMode::Off)};
    std::atomic<float> funVoiceAmount{0.70f};    // 0.0 - 1.0 effect intensity / pitch scale
    std::atomic<float> screamThreshDb{-16.0f};   // -32 dB .. -4 dB manual trigger threshold for ScreamDuck

    // 2-Step Guided Calibration Commands
    std::atomic<bool>  calibStartRequested{false};
    std::atomic<bool>  calibFinishVoiceRequested{false};
    std::atomic<bool>  calibCancelRequested{false};
};

struct DspTelemetry {
    std::atomic<float> inputPeak{0.0f};
    std::atomic<float> outputPeak{0.0f};
    std::atomic<float> vadProb{0.0f};
    std::atomic<bool>  gateOpen{false};
    std::atomic<bool>  deepFilterActive{false};
    std::atomic<bool>  silenceSleeping{false};
    std::atomic<bool>  gameEcoActive{false};
    std::atomic<float> screamLevelDb{-60.0f};
    std::atomic<bool>  screamActive{false};

    // Compact 64-point real-time waveform scope for UI visualization
    static constexpr int kScopeSize = 64;
    std::array<std::atomic<float>, kScopeSize> scopeSamples{};
    std::atomic<int> scopeWriteIdx{0};

    // 2-Step Calibration live telemetry (RAM-only, zero audio files saved)
    std::atomic<int>   calibPhase{static_cast<int>(CalibPhase::Idle)};
    std::atomic<int>   calibKeyFramesLeft{0};
    std::atomic<float> calibVoiceSec{0.0f};
    std::atomic<float> calibVoiceLevel{0.0f};

    // Computed optimal recommendations
    std::atomic<float> calibMeasuredPeakVad{0.0f};
    std::atomic<float> calibRecommendedGainDb{0.0f};
    std::atomic<float> calibRecommendedAi{0.85f};
    std::atomic<float> calibRecommendedVad{0.50f};
    std::atomic<float> calibRecommendedDereverb{0.30f};
};

struct NoiseProfileInfo {
    bool active = false;
    bool hasProfile = false;
    float floorDb = -72.0f;
    float dominantHz = 0.0f;
    float recommendedAi = 0.60f;
};

class DspEngine {
public:
    static constexpr int kSampleRate = 48000;
    static constexpr int kRnnFrameSize = 480; // Exact 10ms @ 48 kHz
    static constexpr int kDrFftSize = 1024;   // Long-window Room De-Reverb STFT (46.9 Hz bin resolution)
    static constexpr int kDrHopSize = 256;    // 75% overlap (5.33ms hop)
    static constexpr int kDrBins = kDrFftSize / 2 + 1;

    DspEngine();
    ~DspEngine();

    DspEngine(const DspEngine&) = delete;
    DspEngine& operator=(const DspEngine&) = delete;

    void reset();
    void warmupEngine();
    void releaseHeavyResources();

    void processBlock(const float* inputMono, float* outStereo, int numSamples);

    // Exact live algorithmic latency in samples (for sample-accurate click-free A/B audition dry alignment)
    int getAuditionLatencySamples() const;

    // Custom Environmental Noise Fingerprint (1024-pt STFT Welch power spectrum; RAM-only, 0% overhead when off)
    NoiseProfileInfo learnNoiseProfileFromPcm(const std::vector<float>& monoPcm);
    void setCustomNoiseProfileEnabled(bool enabled);
    void clearNoiseProfile();
    NoiseProfileInfo getNoiseProfileInfo() const;

    DspParams& params() { return params_; }
    const DspTelemetry& telemetry() const { return telemetry_; }
    DspTelemetry& mutableTelemetry() { return telemetry_; }

private:
    struct Biquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void reset() { z1 = 0.0f; z2 = 0.0f; }
        float process(float x) {
            float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    struct CombFilter {
        static constexpr int kMaxLen = 2048;
        std::array<float, kMaxLen> buf{};
        int len = 1000;
        int idx = 0;
        float store = 0.0f;

        void init(int delaySamples) {
            len = delaySamples < kMaxLen ? delaySamples : (kMaxLen - 1);
            idx = 0;
            store = 0.0f;
            buf.fill(0.0f);
        }
        float process(float x, float feedback, float damp) {
            float out = buf[idx];
            store = out * (1.0f - damp) + store * damp;
            buf[idx] = x + store * feedback;
            if (++idx >= len) idx = 0;
            return out;
        }
    };

    struct AllpassFilter {
        static constexpr int kMaxLen = 640;
        std::array<float, kMaxLen> buf{};
        int len = 256;
        int idx = 0;

        void init(int delaySamples) {
            len = delaySamples < kMaxLen ? delaySamples : (kMaxLen - 1);
            idx = 0;
            buf.fill(0.0f);
        }
        float process(float x) {
            float bufOut = buf[idx];
            float out = -x + bufOut;
            buf[idx] = x + bufOut * 0.5f;
            if (++idx >= len) idx = 0;
            return out;
        }
    };

    void finalizeCalibration();
    void processDereverbFrame(float amount, bool applyNoiseProfile);
    float processFunVoiceEffect(float x, FunVoiceMode mode, float amount);
    float processDualTapPitch(float x, float ratio, double winLenSamples = 960.0);
    float processWsolaPitchUp(float x, float ratio, int grainLen = 960);
    static void fftRadix2(std::array<std::complex<float>, kDrFftSize>& data, bool inverse);

    void updateVoiceEqCoeffs(float colorX, float colorY, bool headsetMode);
    static void setHighPass(Biquad& bq, float fc, float q);
    static void setLowPass(Biquad& bq, float fc, float q);
    static void setBandPass(Biquad& bq, float fc, float q);
    static void setLowShelf(Biquad& bq, float fc, float gainDb);
    static void setHighShelf(Biquad& bq, float fc, float gainDb);
    static void setPeaking(Biquad& bq, float fc, float q, float gainDb);

    DspParams params_;
    DspTelemetry telemetry_;

    // DeepFilterNet3 Pro Engine
    DeepFilterLoader deepFilter_;
    bool dfInitAttempted_ = false;
    std::vector<float> stageBufA_;
    std::vector<float> stageBufB_;
    std::vector<float> rawPreGainBuf_;

    // RNNoise built-in engine + neural VAD
    DenoiseState* rnnState_ = nullptr;
    std::array<float, kRnnFrameSize> rnnInBuf_{};
    std::array<float, kRnnFrameSize> rnnOutBuf_{};
    std::array<float, kRnnFrameSize> rawFrameBuf_{};
    int rnnPos_ = 0;
    float lastVadProb_ = 0.0f;

    // 2-Step Guided Calibration state (fixed ~3 KB RAM regardless of reading duration!)
    static constexpr int kCalibKeyFrames = 600; // 6.0 seconds
    CalibPhase calibPhase_ = CalibPhase::Idle;
    std::array<float, kCalibKeyFrames> calibKeyVads_{};
    int calibKeyDone_ = 0;
    float calibKeyMaxRms_ = 0.0f;
    float calibKeyP98Vad_ = 0.0f;

    // Step 2 (Voice reading) O(1)-memory accumulators
    double calibVoiceSumSq_ = 0.0;
    int calibVoiceFrames_ = 0;
    float calibVoicePeak_ = 0.0f;
    std::array<int, 101> calibVoiceVadHist_{};
    int calibPauseFrames_ = 0;
    double calibPauseTailSum_ = 0.0;
    int calibPauseTailCount_ = 0;
    int calibFramesSinceVoice_ = 999;

    // Dual-Threshold Hysteresis VAD Gate + Sub-Band Click Suppressor + Silence Auto-Sleep
    bool gateStateOpen_ = false;
    float gateGain_ = 1.0f;
    int gateHoldSamples_ = 0;
    int vadConsecSpeech_ = 0;
    float lastFrameRawRms_ = 0.0f;
    int silentSamples_ = 0;

    // Zero-latency sub-band (>1.1 kHz) impulsive keyboard & mouse click suppressor (active EVEN while talking!)
    float clickLpState_ = 0.0f;
    float clickLowEnv_ = 0.0f;
    float clickFastEnv_ = 0.0f;
    float clickSlowEnv_ = 0.002f;
    float clickGainSmooth_ = 1.0f;

    // Speech-only gentle Auto-Leveler (bridges far speech -31 dBFS vs close speech -17 dBFS without lifting noise)
    float autoLevelEnv_ = 0.06f;
    float autoLevelGain_ = 1.0f;

    // Room De-Reverb (Multi-Band Long-Window Late-Reverberation Suppressor: covers 27-300ms bare living-room tails)
    static constexpr int kDrDelayFrames = 56;
    std::array<float, kDrFftSize> drWindow_{};
    std::array<float, kDrFftSize> drInRing_{};
    std::array<float, kDrFftSize> drOutAccum_{};
    std::array<float, kDrHopSize> drReadyOut_{};
    int drHopPos_ = 0;
    std::array<std::array<float, kDrBins>, kDrDelayFrames> drPowerHist_{};
    int drHistIdx_ = 0;
    std::array<float, kDrBins> drLateRev_{};
    std::array<float, kDrBins> drPrevGain_{};
    std::array<float, kDrBins> drPrevCurP_{};

    // Learned Environmental Noise Spectral Profile (4s ambient sample -> 513-bin Wiener floor suppression)
    std::atomic<bool> customNoiseHasProfile_{false};
    std::atomic<bool> customNoiseEnabled_{false};
    std::atomic<float> customNoiseFloorDb_{-72.0f};
    std::atomic<float> customNoiseDomHz_{0.0f};
    std::atomic<float> customNoiseRecAi_{0.60f};
    std::array<float, kDrBins> customNoisePower_{};
    std::array<float, kDrBins> customNoiseGainSmooth_{};

    // Klara Adaptive Hybrid Engine: 0ms latency-matched pure single-engine switch (Near = 100% DF3, Far = 100% RNNoise)
    // Empirically both DF3 LADSPA and RNNoise share exact 960-sample (20.00ms) latency -> zero comb filtering / zero robotic phasing!
    static constexpr int kHybridLatencySamples = 960;
    std::vector<float> hybridDfBuf_;
    float hybridNoiseFloor_ = 0.0015f;
    float hybridSpeechEnv_ = 0.05f;
    bool  hybridUseRnn_ = false;      // Hysteresis-latched pure engine (false = 100% DF3, true = 100% RNNoise)
    int   hybridSwitchHold_ = 0;      // Consecutive 10ms speech frames confirming near<->far switch
    float hybridCrossfade_ = 0.0f;    // 0.0 = 100% DF3, 1.0 = 100% RNNoise (only glides during 25ms switch!)

    // Vocal Chain Filters: HPF, 3-band Voice Color EQ, De-Esser sidechain, Reverb HPF
    Biquad hpf_;
    Biquad eqLow_;
    Biquad eqMid_;
    Biquad eqHigh_;
    Biquad deEssBand_;
    Biquad revHpf_;
    float lastColorX_ = -999.0f;
    float lastColorY_ = -999.0f;
    bool lastHeadsetMode_ = false;

    // Tube Warmth 1-pole low-mid split + DC blocker
    float warmthLpState_ = 0.0f;
    float warmthDcPrevIn_ = 0.0f;
    float warmthDcPrevOut_ = 0.0f;

    // De-Esser envelope & Compressor state
    float deEssEnv_ = 0.0f;
    float compEnv_ = 0.0f;

    // Fun Voice Effects state (~32 KB total static RAM)
    static constexpr int kFunBufSize = 4096;
    static constexpr int kFunBufMask = kFunBufSize - 1;
    std::array<float, kFunBufSize> funPitchBuf_{};
    int funPitchWrite_ = 0;
    double funPitchPhase_ = 0.0;
    double wsolaPosA_ = 0.0;
    double wsolaPosB_ = 0.0;
    double wsolaPhaseA_ = 0.0;
    double wsolaPhaseB_ = 0.5;
    bool wsolaInit_ = false;
    std::array<float, kFunBufSize> funEchoBuf_{};
    int funEchoWrite_ = 0;
    double funModPhase_ = 0.0;
    uint32_t funNoiseRng_ = 0x12345678u;
    Biquad funFilter1_;
    Biquad funFilter2_;
    Biquad funFilter3_;
    Biquad funFilter4_;
    float funInEnv_ = 0.0f;
    float funOutEnv_ = 0.0f;
    float screamBroadEnv_ = 0.0f;
    float screamLoEnv_ = 0.0f;
    float screamHiEnv_ = 0.0f;
    float screamNormPeakEnv_ = 0.095f;
    float screamDuckGain_ = 1.0f;
    float screamMuffleMix_ = 0.0f;
    float screamBypassMix_ = 0.0f;
    int screamSilenceSamples_ = 0;
    int screamConfirmSamples_ = 0;
    int screamHoldSamples_ = 0;
    bool screamTriggered_ = false;
    Biquad screamLoBp_;
    Biquad screamDetectBp_;
    int lastFunMode_ = -1;

    // Stereo Studio Plate Reverb
    static constexpr int kPreDelaySize = 1024;
    std::array<float, kPreDelaySize> preDelayBuf_{};
    int preDelayPos_ = 0;
    std::array<CombFilter, 4> combL_{};
    std::array<CombFilter, 4> combR_{};
    std::array<AllpassFilter, 2> apL_{};
    std::array<AllpassFilter, 2> apR_{};
};

} // namespace klara
