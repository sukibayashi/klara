#include "klara_core_c.h"

#include "../../apo/klara_apo_dsp.h"
#include "../../src/dsp_engine.h"

#include <cmath>
#include <complex>
#include <vector>

struct KlaraEqHandle {
    klara_apo::KlaraEqDsp eq;
};

struct KlaraDspHandle {
    klara::DspEngine dsp;
};

extern "C" {

KlaraEqHandle* klara_eq_create(void) {
    return new KlaraEqHandle();
}

void klara_eq_destroy(KlaraEqHandle* h) {
    delete h;
}

void klara_eq_configure(KlaraEqHandle* h, double sampleRate, int channels) {
    if (!h) return;
    h->eq.configureFormat(sampleRate, channels);
}

bool klara_eq_load_text(KlaraEqHandle* h, const char* eqTextUtf8) {
    if (!h || !eqTextUtf8) return false;
    return h->eq.loadFromText(std::string(eqTextUtf8));
}

void klara_eq_process(KlaraEqHandle* h, const float* inInterleaved, float* outInterleaved, uint32_t frameCount) {
    if (!h) return;
    h->eq.process(inInterleaved, outInterleaved, frameCount);
}

void klara_eq_reset(KlaraEqHandle* h) {
    if (!h) return;
    h->eq.resetState();
}

bool klara_eq_is_bypassed(KlaraEqHandle* h) {
    return h ? h->eq.isBypassed() : true;
}

int klara_eq_filter_count(KlaraEqHandle* h) {
    return h ? h->eq.activeFilterCount() : 0;
}

double klara_eq_preamp_db(KlaraEqHandle* h) {
    return h ? h->eq.activePreampDb() : 0.0;
}

void klara_eq_eval_curve(const char* eqTextUtf8, double sampleRate, const double* freqsHz, double* outDb, int count) {
    if (!freqsHz || !outDb || count <= 0) return;
    klara_apo::ParsedEqConfig parsed{};
    klara_apo::BiquadBank bank{};
    if (eqTextUtf8 && eqTextUtf8[0]) {
        klara_apo::KlaraEqDsp::parseEqText(std::string(eqTextUtf8), parsed);
        klara_apo::KlaraEqDsp::computeBank(parsed, sampleRate > 8000.0 ? sampleRate : 48000.0, bank);
    }
    const double fs = sampleRate > 8000.0 ? sampleRate : 48000.0;
    constexpr double kTwoPi = 6.28318530717958647692;
    for (int i = 0; i < count; ++i) {
        if (bank.bypass) {
            outDb[i] = 0.0;
            continue;
        }
        const double w = kTwoPi * freqsHz[i] / fs;
        const std::complex<double> z1(std::cos(-w), std::sin(-w));
        const std::complex<double> z2(std::cos(-2.0 * w), std::sin(-2.0 * w));
        double totalDb = bank.preampDb;
        for (int s = 0; s < bank.filterCount; ++s) {
            const auto& c = bank.stages[s];
            std::complex<double> num = c.b0 + c.b1 * z1 + c.b2 * z2;
            std::complex<double> den = 1.0 + c.a1 * z1 + c.a2 * z2;
            double mag = std::abs(num) / std::max(1e-12, std::abs(den));
            totalDb += 20.0 * std::log10(std::max(1e-6, mag));
        }
        outDb[i] = totalDb;
    }
}

KlaraDspHandle* klara_dsp_create(void) {
    return new KlaraDspHandle();
}

void klara_dsp_destroy(KlaraDspHandle* h) {
    delete h;
}

void klara_dsp_reset(KlaraDspHandle* h) {
    if (h) h->dsp.reset();
}

void klara_dsp_warmup(KlaraDspHandle* h) {
    if (h) h->dsp.warmupEngine();
}

bool klara_dsp_df_available(void) {
    return klara::DeepFilterLoader::isDllAvailable();
}

void klara_dsp_set_config(KlaraDspHandle* h, const KlaraDspConfigC* cfg) {
    if (!h || !cfg) return;
    auto& p = h->dsp.params();
    p.aiDenoiseEnabled.store(cfg->aiDenoiseEnabled, std::memory_order_relaxed);
    p.aiEngine.store(cfg->aiEngine, std::memory_order_relaxed);
    p.forceLightweightRnnoise.store(false, std::memory_order_relaxed);
    p.aiDenoiseStrength.store(cfg->aiDenoiseStrength, std::memory_order_relaxed);
    p.vadGateThreshold.store(cfg->vadGateThreshold, std::memory_order_relaxed);
    p.dereverbAmount.store(cfg->dereverbAmount, std::memory_order_relaxed);
    p.inputGainDb.store(cfg->inputGainDb, std::memory_order_relaxed);
    p.voiceFxEnabled.store(cfg->voiceFxEnabled, std::memory_order_relaxed);
    p.headsetMicMode.store(cfg->headsetMicMode, std::memory_order_relaxed);
    p.colorX.store(cfg->colorX, std::memory_order_relaxed);
    p.colorY.store(cfg->colorY, std::memory_order_relaxed);
    p.warmthAmount.store(cfg->warmthAmount, std::memory_order_relaxed);
    p.deEsserAmount.store(cfg->deEsserAmount, std::memory_order_relaxed);
    p.compAmount.store(cfg->compAmount, std::memory_order_relaxed);
    p.funVoiceMode.store(cfg->funVoiceMode, std::memory_order_relaxed);
    p.funVoiceAmount.store(cfg->funVoiceAmount, std::memory_order_relaxed);
    p.screamThreshDb.store(cfg->screamThreshDb, std::memory_order_relaxed);
}

void klara_dsp_process(KlaraDspHandle* h, const float* inMono, float* outStereo, int numSamples) {
    if (!h || !inMono || !outStereo || numSamples <= 0) return;
    h->dsp.processBlock(inMono, outStereo, numSamples);
}

void klara_dsp_get_telemetry(KlaraDspHandle* h, KlaraDspTelemetryC* outTel) {
    if (!h || !outTel) return;
    const auto& t = h->dsp.telemetry();
    outTel->inputPeak = t.inputPeak.load(std::memory_order_relaxed);
    outTel->outputPeak = t.outputPeak.load(std::memory_order_relaxed);
    outTel->vadProb = t.vadProb.load(std::memory_order_relaxed);
    outTel->gateOpen = t.gateOpen.load(std::memory_order_relaxed);
    outTel->deepFilterActive = t.deepFilterActive.load(std::memory_order_relaxed);
    outTel->silenceSleeping = t.silenceSleeping.load(std::memory_order_relaxed);
}

int klara_dsp_latency_samples(KlaraDspHandle* h) {
    return h ? h->dsp.getAuditionLatencySamples() : 0;
}

void klara_dsp_learn_noise(KlaraDspHandle* h, const float* monoPcm, int numSamples, KlaraNoiseProfileC* outInfo) {
    if (!h || !monoPcm || numSamples <= 0) return;
    std::vector<float> buf(monoPcm, monoPcm + numSamples);
    auto info = h->dsp.learnNoiseProfileFromPcm(buf);
    if (outInfo) {
        outInfo->active = info.active;
        outInfo->hasProfile = info.hasProfile;
        outInfo->floorDb = info.floorDb;
        outInfo->dominantHz = info.dominantHz;
        outInfo->recommendedAi = info.recommendedAi;
    }
}

void klara_dsp_set_noise_enabled(KlaraDspHandle* h, bool enabled) {
    if (h) h->dsp.setCustomNoiseProfileEnabled(enabled);
}

void klara_dsp_clear_noise(KlaraDspHandle* h) {
    if (h) h->dsp.clearNoiseProfile();
}

void klara_dsp_get_noise_info(KlaraDspHandle* h, KlaraNoiseProfileC* outInfo) {
    if (!h || !outInfo) return;
    auto info = h->dsp.getNoiseProfileInfo();
    outInfo->active = info.active;
    outInfo->hasProfile = info.hasProfile;
    outInfo->floorDb = info.floorDb;
    outInfo->dominantHz = info.dominantHz;
    outInfo->recommendedAi = info.recommendedAi;
}

} // extern "C"
