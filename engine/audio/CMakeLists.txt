add_library(os_audio STATIC
    audio.cpp
    sound_synth.cpp
)

target_include_directories(os_audio PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_audio PUBLIC cxx_std_26)
target_link_libraries(os_audio PUBLIC os_core PRIVATE SDL3::SDL3-static)
os_set_warnings(os_audio)
add_library(OpenStrike::Audio ALIAS os_audio)
