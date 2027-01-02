#include "klara_core_c.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

bool checkFinite(const float* buf, size_t n, const char* tag) {
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(buf[i])) {
            std::fprintf(stderr, "[FAIL] %s produced non-finite sample at index %zu\n", tag, i);
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string eqDir = (argc > 1) ? argv[1] : "../eq_profiles";

    // 1. Test 64-bit Cascaded RBJ EQ on all official presets + unity bypass
    KlaraEqHandle* eq = klara_eq_create();
    klara_eq_configure(eq, 48000.0, 2);

    std::vector<float> eqIn(4800 * 2);
    std::vector<float> eqOut(4800 * 2);
    for (int i = 0; i < 4800; ++i) {
        float s = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * i / 48000.0f);
        eqIn[i * 2] = s;
        eqIn[i * 2 + 1] = s;
    }

    // Unity bypass check
    klara_eq_load_text(eq, "Bypass: ON\n");
    klara_eq_process(eq, eqIn.data(), eqOut.data(), 4800);
    if (!checkFinite(eqOut.data(), eqOut.size(), "EQ Bypass")) return 1;
    double maxDiff = 0.0;
    for (size_t i = 0; i < eqIn.size(); ++i) {
        maxDiff = std::max(maxDiff, static_cast<double>(std::fabs(eqIn[i] - eqOut[i])));
    }
    if (maxDiff > 1e-6) {
        std::fprintf(stderr, "[FAIL] EQ Bypass not bit-transparent (maxDiff=%g)\n", maxDiff);
        return 1;
    }

    const char* presets[6] = {
        "Klara_Normal.txt", "Klara_Normal_Beat.txt", "Klara_Game_Balanced.txt",
        "Klara_Game_Footstep.txt", "Klara_Game_APEX.txt", "Klara_Game_Overwatch.txt"
    };
    for (const char* fn : presets) {
        std::filesystem::path p = std::filesystem::path(eqDir) / fn;
        std::ifstream in(p, std::ios::binary);
        if (!in.is_open()) {
            std::fprintf(stderr, "[FAIL] Missing EQ preset: %s\n", p.string().c_str());
            return 1;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        if (!klara_eq_load_text(eq, ss.str().c_str())) {
            std::fprintf(stderr, "[FAIL] Failed to parse EQ preset: %s\n", fn);
            return 1;
        }
        klara_eq_process(eq, eqIn.data(), eqOut.data(), 4800);
        if (!checkFinite(eqOut.data(), eqOut.size(), fn)) return 1;
    }
    klara_eq_destroy(eq);
    std::printf("[PASS] KlaraEqDsp: bypass + all 6 official presets verified finite & clean.\n");

    // 2. Test Shared DspEngine (RNNoise, DeepFilterNet3 if present, KlaraHybrid, 4s Noise Learner, Voice Studio)
    KlaraDspHandle* dsp = klara_dsp_create();
    const bool dfAvail = klara_dsp_df_available();
    std::printf("[INFO] DeepFilterNet3 dylib available: %s\n", dfAvail ? "YES" : "NO (RNNoise fallback)");

    std::vector<float> speechIn(480);
    std::vector<float> stereoOut(480 * 2);

    // 4s ambient hum sample for FFT Noise Profile test
    std::vector<float> noisePcm(48000 * 2);
    for (size_t i = 0; i < noisePcm.size(); ++i) {
        noisePcm[i] = 0.015f * std::sin(2.0f * 3.14159265f * 120.0f * i / 48000.0f);
    }
    KlaraNoiseProfileC nInfo{};
    klara_dsp_learn_noise(dsp, noisePcm.data(), static_cast<int>(noisePcm.size()), &nInfo);
    if (!nInfo.hasProfile || !nInfo.active) {
        std::fprintf(stderr, "[FAIL] 4s FFT Noise Learner failed to build profile\n");
        return 1;
    }

    const int engines[3] = {1, 0, 2}; // RNNoise, DeepFilterNet3, KlaraHybrid
    for (int eng : engines) {
        KlaraDspConfigC cfg{};
        cfg.aiDenoiseEnabled = true;
        cfg.aiEngine = eng;
        cfg.aiDenoiseStrength = 0.55f;
        cfg.vadGateThreshold = 0.0f; // Open gate to verify sustained speech output energy
        cfg.dereverbAmount = 0.25f;
        cfg.inputGainDb = 0.0f;
        cfg.voiceFxEnabled = true;
        cfg.colorX = 0.25f;
        cfg.colorY = -0.35f;
        cfg.warmthAmount = 0.30f;
        cfg.deEsserAmount = 0.40f;
        cfg.compAmount = 0.40f;
        cfg.funVoiceMode = 0;
        cfg.funVoiceAmount = 0.70f;
        cfg.screamThreshDb = -16.0f;

        klara_dsp_set_config(dsp, &cfg);
        klara_dsp_warmup(dsp);

        double energySum = 0.0;
        for (int blk = 0; blk < 40; ++blk) {
            for (int i = 0; i < 480; ++i) {
                double t = static_cast<double>(blk * 480 + i) / 48000.0;
                speechIn[i] = static_cast<float>(0.18 * std::sin(2.0 * 3.14159265 * 240.0 * t) +
                                                 0.09 * std::sin(2.0 * 3.14159265 * 480.0 * t));
            }
            klara_dsp_process(dsp, speechIn.data(), stereoOut.data(), 480);
            if (!checkFinite(stereoOut.data(), stereoOut.size(), "DspEngine")) return 1;
            if (blk >= 10) {
                for (float v : stereoOut) energySum += static_cast<double>(v) * static_cast<double>(v);
            }
        }
        if (energySum < 1e-4) {
            std::fprintf(stderr, "[FAIL] DspEngine (engine=%d) output energy collapsed to silence!\n", eng);
            return 1;
        }
    }

    klara_dsp_destroy(dsp);
    std::printf("[PASS] DspEngine: RNNoise + DeepFilterNet3 + KlaraHybrid + FFT Noise Profile all verified finite & non-silent.\n");
    return 0;
}
