#include "deepfilter_loader.h"

#include <dlfcn.h>
#include <mach-o/dyld.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace klara {

namespace {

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

std::string findDylibPathUtf8() {
    namespace fs = std::filesystem;
    std::error_code ec;

    uint32_t sz = 0;
    _NSGetExecutablePath(nullptr, &sz);
    std::string exePath(sz + 1, '\0');
    if (_NSGetExecutablePath(exePath.data(), &sz) == 0) {
        fs::path exeDir = fs::weakly_canonical(fs::path(exePath.c_str()), ec).parent_path();
        const fs::path candidates[] = {
            exeDir / "libdeep_filter_ladspa.dylib",
            exeDir.parent_path() / "Frameworks" / "libdeep_filter_ladspa.dylib",
            exeDir.parent_path() / "Resources" / "libdeep_filter_ladspa.dylib",
            fs::current_path(ec) / "libdeep_filter_ladspa.dylib",
        };
        for (const auto& p : candidates) {
            if (fs::is_regular_file(p, ec)) return p.string();
        }
    }
    return {};
}

} // namespace

struct DeepFilterLoader::Impl {
    void* dll = nullptr;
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
    LADSPA_Data minBuf = 2.0f;
    LADSPA_Data pfBeta = 0.025f;

    std::vector<float> inScratch;
    std::vector<float> outScratch;
};

DeepFilterLoader::DeepFilterLoader() = default;
DeepFilterLoader::~DeepFilterLoader() { shutdown(); }

std::wstring DeepFilterLoader::findDllPath() {
    std::string p = findDylibPathUtf8();
    return std::wstring(p.begin(), p.end());
}

bool DeepFilterLoader::isDllAvailable() {
    return !findDylibPathUtf8().empty();
}

bool DeepFilterLoader::init(unsigned long sampleRate) {
    if (impl_ && impl_->handle) {
        loaded_ = true;
        return true;
    }

    std::string path = findDylibPathUtf8();
    if (path.empty()) return false;

    auto* im = new Impl();
    im->dll = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!im->dll) {
        delete im;
        return false;
    }

    auto getDesc = reinterpret_cast<LADSPA_Descriptor_Function>(dlsym(im->dll, "ladspa_descriptor"));
    if (!getDesc) {
        dlclose(im->dll);
        delete im;
        return false;
    }

    im->desc = getDesc(0);
    if (!im->desc || !im->desc->instantiate || !im->desc->connect_port || !im->desc->run) {
        dlclose(im->dll);
        delete im;
        return false;
    }

    for (unsigned long p = 0; p < im->desc->PortCount; ++p) {
        int pd = im->desc->PortDescriptors[p];
        const char* name = im->desc->PortNames[p] ? im->desc->PortNames[p] : "";
        if ((pd & LADSPA_PORT_AUDIO) && (pd & LADSPA_PORT_INPUT)) im->inAudioPort = p;
        else if ((pd & LADSPA_PORT_AUDIO) && (pd & LADSPA_PORT_OUTPUT)) im->outAudioPort = p;
        else if (pd & LADSPA_PORT_CONTROL) {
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
        dlclose(im->dll);
        delete im;
        return false;
    }

    if (im->attenLimPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->attenLimPort), &im->attenLim);
    if (im->minThreshPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->minThreshPort), &im->minThresh);
    if (im->maxErbPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->maxErbPort), &im->maxErb);
    if (im->maxDfPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->maxDfPort), &im->maxDf);
    if (im->minBufPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->minBufPort), &im->minBuf);
    if (im->pfBetaPort >= 0) im->desc->connect_port(im->handle, static_cast<unsigned long>(im->pfBetaPort), &im->pfBeta);

    if (im->desc->activate) im->desc->activate(im->handle);

    im->inScratch.reserve(2048);
    im->outScratch.reserve(2048);
    impl_ = im;
    loaded_ = true;
    return true;
}

void DeepFilterLoader::shutdown() {
    // Keep Rust worker library mapped cleanly until process exit (matches Windows crash-proof lifecycle)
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
    const float targetAtten = (strength >= 0.99f) ? 99.5f : std::max(1.0f, 100.0f * std::pow(strength, 1.55f));
    const float targetPf    = 0.042f * std::pow(strength, 1.25f) * pfScale;
    if (std::fabs(targetAtten - impl_->attenLim) >= 1.5f) impl_->attenLim = targetAtten;
    if (std::fabs(targetPf - impl_->pfBeta) >= 0.004f) impl_->pfBeta = targetPf;

    impl_->inScratch.assign(inMono, inMono + numSamples);
    impl_->outScratch.resize(static_cast<size_t>(numSamples));

    impl_->desc->connect_port(impl_->handle, impl_->inAudioPort, impl_->inScratch.data());
    impl_->desc->connect_port(impl_->handle, impl_->outAudioPort, impl_->outScratch.data());
    impl_->desc->run(impl_->handle, static_cast<unsigned long>(numSamples));

    std::memcpy(outMono, impl_->outScratch.data(), static_cast<size_t>(numSamples) * sizeof(float));
}

} // namespace klara
