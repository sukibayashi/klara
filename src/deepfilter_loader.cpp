#include "deepfilter_loader.h"
#include "app_config.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace klara {

namespace {

// Minimal standard LADSPA 1.1 C ABI structs
typedef float LADSPA_Data;
typedef int LADSPA_Properties;
typedef int LADSPA_PortDescriptor;
typedef void* LADSPA_Handle;

struct LADSPA_PortRangeHint {
    int HintDescriptor;
    LADSPA_Data LowerBound;
    LADSPA_Data UpperBound;
};

struct LADSPA_Descriptor {
    unsigned long UniqueID;
    const char* Label;
    LADSPA_Properties Properties;
    const char* Name;
    const char* Maker;
    const char* Copyright;
    unsigned long PortCount;
    const LADSPA_PortDescriptor* PortDescriptors;
    const char* const* PortNames;
    const LADSPA_PortRangeHint* PortRangeHints;
    void* ImplementationData;

    LADSPA_Handle (*instantiate)(const LADSPA_Descriptor* Descriptor, unsigned long SampleRate);
    void (*connect_port)(LADSPA_Handle Instance, unsigned long Port, LADSPA_Data* DataLocation);
    void (*activate)(LADSPA_Handle Instance);
    void (*run)(LADSPA_Handle Instance, unsigned long SampleCount);
    void (*run_adding)(LADSPA_Handle Instance, unsigned long SampleCount);
    void (*set_run_adding_gain)(LADSPA_Handle Instance, LADSPA_Data Gain);
    void (*deactivate)(LADSPA_Handle Instance);
    void (*cleanup)(LADSPA_Handle Instance);
};

typedef const LADSPA_Descriptor* (*LADSPA_Descriptor_Function)(unsigned long Index);

constexpr int LADSPA_PORT_INPUT   = 0x1;
constexpr int LADSPA_PORT_OUTPUT  = 0x2;
constexpr int LADSPA_PORT_CONTROL = 0x4;
constexpr int LADSPA_PORT_AUDIO   = 0x8;

} // namespace

struct DeepFilterLoader::Impl {
    HMODULE dll = nullptr;
    const LADSPA_Descriptor* desc = nullptr;
    LADSPA_Handle handle = nullptr;

    unsigned long inAudioPort = 0;
    unsigned long outAudioPort = 1;
    int attenLimPort = -1;
    int minThreshPort = -1;
    int maxErbPort = -1;
    int maxDfPort = -1;
    int minBufPort = -1;
    int pfBetaPort = -1;

    LADSPA_Data attenLim = 100.0f;
    LADSPA_Data minThresh = -15.0f;
    LADSPA_Data maxErb = 35.0f;
    LADSPA_Data maxDf = 25.0f;
    LADSPA_Data minBuf = 2.0f; // 20ms internal buffer prevents variable-callback drop clicks
    LADSPA_Data pfBeta = 0.025f;

    std::vector<float> inScratch;
    std::vector<float> outScratch;
};

DeepFilterLoader::DeepFilterLoader() = default;

DeepFilterLoader::~DeepFilterLoader() {
    shutdown();
}

std::wstring DeepFilterLoader::findDllPath() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path exeDir(ConfigStore::getExeDirectory());

    fs::path p1 = exeDir / L"deep_filter_ladspa.dll";
    if (fs::is_regular_file(p1, ec)) return p1.wstring();

    fs::path p2 = exeDir.parent_path().parent_path() / L"deep_filter_ladspa.dll";
    if (fs::is_regular_file(p2, ec)) return p2.wstring();

    return {};
}

bool DeepFilterLoader::isDllAvailable() {
    return !findDllPath().empty();
}

bool DeepFilterLoader::init(unsigned long sampleRate) {
    // If already initialized once, reuse the live Rust instance safely (0ms instant re-enable!)
    if (impl_ && impl_->handle) {
        loaded_ = true;
        return true;
    }

    std::wstring dllPath = findDllPath();
    if (dllPath.empty()) return false;

    auto* im = new Impl();
    im->dll = LoadLibraryW(dllPath.c_str());
    if (!im->dll) {
        delete im;
        return false;
    }

    auto getDesc = reinterpret_cast<LADSPA_Descriptor_Function>(
        GetProcAddress(im->dll, "ladspa_descriptor"));
    if (!getDesc) {
        FreeLibrary(im->dll);
        delete im;
        return false;
    }

    // Index 0 = deep_filter_mono
    im->desc = getDesc(0);
    if (!im->desc || !im->desc->instantiate || !im->desc->connect_port || !im->desc->run) {
        FreeLibrary(im->dll);
        delete im;
        return false;
    }

    // Discover port indices by name & descriptor safely
    for (unsigned long p = 0; p < im->desc->PortCount; ++p) {
        int pd = im->desc->PortDescriptors[p];
        const char* name = im->desc->PortNames[p] ? im->desc->PortNames[p] : "";
        if ((pd & LADSPA_PORT_AUDIO) && (pd & LADSPA_PORT_INPUT)) {
            im->inAudioPort = p;
        } else if ((pd & LADSPA_PORT_AUDIO) && (pd & LADSPA_PORT_OUTPUT)) {
            im->outAudioPort = p;
        } else if (pd & LADSPA_PORT_CONTROL) {
            if (std::strstr(name, "Attenuation")) im->attenLimPort = static_cast<int>(p);
            else if (std::strstr(name, "Min processing threshold")) im->minThreshPort = static_cast<int>(p);
            else if (std::strstr(name, "Max ERB")) im->maxErbPort = static_cast<int>(p);
            else if (std::strstr(name, "Max DF")) im->maxDfPort = static_cast<int>(p);
            else if (std::strstr(name, "Min Processing Buffer")) im->minBufPort = static_cast<int>(p);
            else if (std::strstr(name, "Post Filter")) im->pfBetaPort = static_cast<int>(p);
        }
    }

    im->handle = im->desc->instantiate(im->desc, sampleRate);
    if (!im->handle) {
        FreeLibrary(im->dll);
        delete im;
        return false;
    }

    if (im->attenLimPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->attenLimPort), &im->attenLim);
    if (im->minThreshPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->minThreshPort), &im->minThresh);
    if (im->maxErbPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->maxErbPort), &im->maxErb);
    if (im->maxDfPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->maxDfPort), &im->maxDf);
    if (im->minBufPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->minBufPort), &im->minBuf);
    if (im->pfBetaPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->pfBetaPort), &im->pfBeta);

    if (im->desc->activate) {
        im->desc->activate(im->handle);
    }

    im->inScratch.reserve(2048);
    im->outScratch.reserve(2048);

    impl_ = im;
    loaded_ = true;
    return true;
}

void DeepFilterLoader::shutdown() {
    // IMPORTANT: DeepFilterNet3 LADSPA spawns a background Rust worker thread inside the DLL
    // without a graceful join hook. Calling FreeLibrary() while running causes an access violation!
    // Therefore we keep the DLL mapped safely until process exit and simply bypass process() when off.
    loaded_ = false;
}

void DeepFilterLoader::process(const float* inMono, float* outMono, int numSamples, float strength, float pfScale) {
    if (!loaded_ || !impl_ || numSamples <= 0) {
        if (inMono != outMono && numSamples > 0) {
            std::memcpy(outMono, inMono, static_cast<size_t>(numSamples) * sizeof(float));
        }
        return;
    }

    strength = std::clamp(strength, 0.0f, 1.0f);
    pfScale  = std::clamp(pfScale, 0.0f, 1.0f);
    // Perceptually smooth logarithmic mapping (dB): gentle at 20-40% (preserves far speech),
    // clean balanced at 55-75%, full broadcast isolation at 90-100%.
    // Quantize/debounce control port updates so upstream deep_filter_ladspa.dll never stalls its Rust worker
    // syncing micro-changes on every 10ms frame (e.g. during Klara Hybrid near/far adaptation).
    const float targetAtten = (strength >= 0.99f) ? 99.5f : std::max(1.0f, 100.0f * std::pow(strength, 1.55f));
    const float targetPf    = 0.042f * std::pow(strength, 1.25f) * pfScale;
    if (std::fabs(targetAtten - impl_->attenLim) >= 1.5f) {
        impl_->attenLim = targetAtten;
    }
    if (std::fabs(targetPf - impl_->pfBeta) >= 0.004f) {
        impl_->pfBeta = targetPf;
    }

    impl_->inScratch.assign(inMono, inMono + numSamples);
    impl_->outScratch.resize(static_cast<size_t>(numSamples));

    impl_->desc->connect_port(impl_->handle, impl_->inAudioPort, impl_->inScratch.data());
    impl_->desc->connect_port(impl_->handle, impl_->outAudioPort, impl_->outScratch.data());
    impl_->desc->run(impl_->handle, static_cast<unsigned long>(numSamples));

    std::memcpy(outMono, impl_->outScratch.data(), static_cast<size_t>(numSamples) * sizeof(float));
}

} // namespace klara
