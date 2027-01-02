cmake_minimum_required(VERSION 3.20)
project(KlaraMacCore LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_OSX_DEPLOYMENT_TARGET "14.2" CACHE STRING "Minimum macOS version")

get_filename_component(KLARA_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# 1. Shared Built-in RNNoise static library (100% pure C)
add_library(rnnoise STATIC
    "${KLARA_ROOT}/third_party/rnnoise/denoise.c"
    "${KLARA_ROOT}/third_party/rnnoise/rnn.c"
    "${KLARA_ROOT}/third_party/rnnoise/rnn_data.c"
    "${KLARA_ROOT}/third_party/rnnoise/pitch.c"
    "${KLARA_ROOT}/third_party/rnnoise/celt_lpc.c"
    "${KLARA_ROOT}/third_party/rnnoise/kiss_fft.c"
)
target_include_directories(rnnoise PUBLIC "${KLARA_ROOT}/third_party/rnnoise")
target_compile_options(rnnoise PRIVATE -O3 -w)

# 2. Shared Cross-Platform C++20 Core (64-bit RBJ EQ + AI Mic DSP + C Bridge)
add_library(klara_core STATIC
    "${KLARA_ROOT}/apo/klara_apo_dsp.cpp"
    "${KLARA_ROOT}/src/dsp_engine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/bridge/deepfilter_loader_macos.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/bridge/klara_core_c.cpp"
)
target_include_directories(klara_core PUBLIC
    "${KLARA_ROOT}/apo"
    "${KLARA_ROOT}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/bridge"
)
target_link_libraries(klara_core PUBLIC rnnoise)
target_compile_options(klara_core PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter)

# 3. Offline DSP Self-Test CLI (runs in CI on macos-15!)
add_executable(klara_selftest "${CMAKE_CURRENT_SOURCE_DIR}/bridge/klara_selftest.cpp")
target_link_libraries(klara_selftest PRIVATE klara_core)
