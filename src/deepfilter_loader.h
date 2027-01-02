#pragma once

#include <string>
#include <vector>

namespace klara {

// Lightweight dynamic loader for DeepFilterNet3 LADSPA Windows DLL (deep_filter_ladspa.dll)
// Uses standard LADSPA C ABI with zero extra dependencies.
class DeepFilterLoader {
public:
    DeepFilterLoader();
    ~DeepFilterLoader();

    DeepFilterLoader(const DeepFilterLoader&) = delete;
    DeepFilterLoader& operator=(const DeepFilterLoader&) = delete;

    // Checks if deep_filter_ladspa.dll exists next to exe (or in project root)
    static std::wstring findDllPath();
    static bool isDllAvailable();

    // Loads DLL and instantiates mono 48kHz DeepFilterNet3 plugin
    bool init(unsigned long sampleRate = 48000);
    void shutdown();

    bool isLoaded() const { return loaded_; }

    // Processes mono float32 block through DeepFilterNet3.
    // strength in [0.0, 1.0] maps cleanly to Attenuation Limit (0..100 dB) + subtle post-filter.
    // pfScale in [0.0, 1.0] optionally softens the post-filter for far-field speech in Klara Hybrid mode.
    void process(const float* inMono, float* outMono, int numSamples, float strength, float pfScale = 1.0f);

private:
    struct Impl;
    Impl* impl_ = nullptr;
    bool loaded_ = false;
};

} // namespace klara
