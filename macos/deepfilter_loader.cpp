#include "deepfilter_loader.h"
#include <algorithm>
#include <cmath>

extern "C" {
    void* klara_df_create();
    bool klara_df_process(void*, const float*, float*, float, float);
    void klara_df_destroy(void*);
}

namespace klara {
struct DeepFilterLoader::Impl {
    void* state = klara_df_create();
    ~Impl() { if (state) klara_df_destroy(state); }
};

DeepFilterLoader::DeepFilterLoader() = default;
DeepFilterLoader::~DeepFilterLoader() { shutdown(); }

bool DeepFilterLoader::init(unsigned long sampleRate) {
    if (sampleRate != 48000) return false;
    if (!impl_) impl_ = new Impl;
    loaded_ = impl_->state != nullptr;
    return loaded_;
}

void DeepFilterLoader::shutdown() {
    delete impl_;
    impl_ = nullptr;
    loaded_ = false;
}

void DeepFilterLoader::process(const float* input, float* output, int count, float strength) {
    // The macOS audio adapter assembles exact 10 ms blocks before entering the DSP.
    const float limit = strength >= 0.99f ? 99.5f : 100.f * std::pow(strength, 1.55f);
    const float beta = 0.042f * std::pow(strength, 1.25f);
    if (!loaded_ || count != 480 || !klara_df_process(impl_->state, input, output, limit, beta)) {
        loaded_ = false;
        std::fill_n(output, count, 0.f);
    }
}
} // namespace klara
