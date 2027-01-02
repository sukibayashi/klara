#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// === 64-bit Cascaded RBJ Parametric EQ Engine (shared with Windows KlaraEngine.dll) ===
typedef struct KlaraEqHandle KlaraEqHandle;

KlaraEqHandle* klara_eq_create(void);
void klara_eq_destroy(KlaraEqHandle* eq);
void klara_eq_configure(KlaraEqHandle* eq, double sampleRate, int channels);
bool klara_eq_load_text(KlaraEqHandle* eq, const char* eqTextUtf8);
void klara_eq_process(KlaraEqHandle* eq, const float* inInterleaved, float* outInterleaved, uint32_t frameCount);
void klara_eq_reset(KlaraEqHandle* eq);
bool klara_eq_is_bypassed(KlaraEqHandle* eq);
int klara_eq_filter_count(KlaraEqHandle* eq);
double klara_eq_preamp_db(KlaraEqHandle* eq);

// Evaluates authentic 48 kHz cascaded RBJ magnitude response in dB at given frequencies
void klara_eq_eval_curve(const char* eqTextUtf8, double sampleRate, const double* freqsHz, double* outDb, int count);

// === AI Mic Studio DSP Engine (shared with Windows Klara.exe) ===
typedef struct KlaraDspHandle KlaraDspHandle;

typedef struct KlaraDspConfigC {
    bool aiDenoiseEnabled;
    int aiEngine;             // 0=DeepFilterNet3, 1=RNNoise, 2=KlaraHybrid
    float aiDenoiseStrength;  // 0..1
    float vadGateThreshold;   // 0..0.95
    float dereverbAmount;     // 0..1
    float inputGainDb;        // -12..24

    bool voiceFxEnabled;
    bool headsetMicMode;
    float colorX;             // -1..1
    float colorY;             // -1..1
    float warmthAmount;       // 0..1
    float deEsserAmount;      // 0..1
    float compAmount;         // 0..1

    int funVoiceMode;         // 0..6
    float funVoiceAmount;     // 0..1
    float screamThreshDb;     // -32..-4
} KlaraDspConfigC;

typedef struct KlaraDspTelemetryC {
    float inputPeak;
    float outputPeak;
    float vadProb;
    bool gateOpen;
    bool deepFilterActive;
    bool silenceSleeping;
} KlaraDspTelemetryC;

typedef struct KlaraNoiseProfileC {
    bool active;
    bool hasProfile;
    float floorDb;
    float dominantHz;
    float recommendedAi;
} KlaraNoiseProfileC;

KlaraDspHandle* klara_dsp_create(void);
void klara_dsp_destroy(KlaraDspHandle* dsp);
void klara_dsp_reset(KlaraDspHandle* dsp);
void klara_dsp_warmup(KlaraDspHandle* dsp);
bool klara_dsp_df_available(void);
void klara_dsp_set_config(KlaraDspHandle* dsp, const KlaraDspConfigC* cfg);
void klara_dsp_process(KlaraDspHandle* dsp, const float* inMono, float* outStereo, int numSamples);
void klara_dsp_get_telemetry(KlaraDspHandle* dsp, KlaraDspTelemetryC* outTel);
int klara_dsp_latency_samples(KlaraDspHandle* dsp);

void klara_dsp_learn_noise(KlaraDspHandle* dsp, const float* monoPcm, int numSamples, KlaraNoiseProfileC* outInfo);
void klara_dsp_set_noise_enabled(KlaraDspHandle* dsp, bool enabled);
void klara_dsp_clear_noise(KlaraDspHandle* dsp);
void klara_dsp_get_noise_info(KlaraDspHandle* dsp, KlaraNoiseProfileC* outInfo);

#ifdef __cplusplus
}
#endif
