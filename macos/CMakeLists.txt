enable_language(OBJCXX)
add_library(klara_audio STATIC
    ../src/dsp_engine.cpp
    ../apo/klara_apo_dsp.cpp
    deepfilter_loader.cpp
    AudioEngine.mm
    Route.mm
)
target_include_directories(klara_audio PRIVATE ../src ../apo)
target_link_libraries(klara_audio PRIVATE rnnoise)
target_compile_options(klara_audio PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
set_target_properties(klara_audio PROPERTIES OBJCXX_STANDARD 20)
