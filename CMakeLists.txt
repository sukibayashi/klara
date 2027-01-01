cmake_minimum_required(VERSION 3.20)
project(Klara VERSION 1.4.5 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Compact embedded RNNoise neural denoiser (pure C, ~85KB weights, 48kHz native)
add_library(rnnoise STATIC
    third_party/rnnoise/denoise.c
    third_party/rnnoise/rnn.c
    third_party/rnnoise/rnn_data.c
    third_party/rnnoise/pitch.c
    third_party/rnnoise/celt_lpc.c
    third_party/rnnoise/kiss_fft.c
)
target_include_directories(rnnoise PUBLIC third_party/rnnoise)
target_compile_definitions(rnnoise PRIVATE RNNOISE_BUILD _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES)
if (MSVC)
    target_compile_options(rnnoise PRIVATE /O2 /W0)
endif()

if(APPLE)
    add_subdirectory(macos)
    return()
endif()

# Lightweight Dear ImGui + Win32/DX11 backend
add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/imgui_impl_win32.cpp
    third_party/imgui/imgui_impl_dx11.cpp
)
target_include_directories(imgui PUBLIC third_party/imgui)
target_compile_definitions(imgui PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
if (MSVC)
    target_compile_options(imgui PRIVATE /O2 /W0)
endif()

# Standalone KlaraEngine.dll (native Windows system audio engine, static CRT)
add_library(KlaraEngine SHARED
    apo/klara_apo.cpp
    apo/klara_apo_dsp.cpp
    apo/klara_apo.def
    apo/klara_apo.rc
)
target_include_directories(KlaraEngine PRIVATE apo)
target_compile_definitions(KlaraEngine PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
)
if (MSVC)
    target_compile_options(KlaraEngine PRIVATE /utf-8 /W3 /O2 /EHsc /MT)
endif()
target_link_libraries(KlaraEngine PRIVATE
    AudioBaseProcessingObjectV140
    audioeng
    audiomediatypecrt
    ole32
    advapi32
    uuid
)

add_executable(Klara WIN32
    src/main.cpp
    src/i18n.cpp
    src/app_config.cpp
    src/eq_profile.cpp
    src/eq_engine.cpp
    src/klara_apo_installer.cpp
    src/process_monitor.cpp
    src/dsp_engine.cpp
    src/deepfilter_loader.cpp
    src/wasapi_router.cpp
    src/updater.cpp
    src/autoeq_db.cpp
    src/hearing_tuner.cpp
    src/quick_flyout.cpp
    src/tray_app.cpp
    src/klara.rc
    src/app.manifest
)

target_include_directories(Klara PRIVATE src)

target_compile_definitions(Klara PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
)

if (MSVC)
    target_compile_options(Klara PRIVATE
        /utf-8
        /W3
        /O2
        /EHsc
    )
endif()

target_link_libraries(Klara PRIVATE
    rnnoise
    imgui
    AudioBaseProcessingObjectV140
    audioeng
    d3d11
    dxgi
    user32
    gdi32
    shell32
    comctl32
    comdlg32
    ole32
    advapi32
    mmdevapi
    avrt
    uxtheme
    dwmapi
    imm32
    winhttp
    winmm
    d2d1
    dwrite
)

# Ultra-lightweight standalone uninstaller for Portable & Desktop root (~15-20 KB, zero external dependencies)
add_executable(Uninstall WIN32
    src/uninstaller.cpp
    src/uninstaller.rc
    src/app.manifest
)
target_compile_definitions(Uninstall PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _WIN32_WINNT=0x0A00
)
if (MSVC)
    target_compile_options(Uninstall PRIVATE /utf-8 /W3 /Os /EHsc /MT)
endif()
target_link_libraries(Uninstall PRIVATE
    user32
    shell32
    advapi32
)
