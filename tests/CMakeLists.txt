include(FetchContent)

set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(googletest)

set(OS_TEST_SOURCES
    movement/movement_tests.cpp
    movement/movement_measurement_tests.cpp
    movement/movement_advanced_tests.cpp
    input/input_tests.cpp
    shooting/weapon_tests.cpp
    shooting/weapon_catalog_tests.cpp
    shooting/combat_tests.cpp
    shooting/grenade_tests.cpp
    shooting/dropped_weapon_tests.cpp
    networking/clock_sync_tests.cpp
    networking/protocol_tests.cpp
    networking/networking_tests.cpp
    networking/interpolation_tests.cpp
    networking/udp_socket_tests.cpp
    networking/lag_compensation_tests.cpp
    networking/game_server_tests.cpp
    networking/shot_security_tests.cpp
    networking/grenade_server_tests.cpp
    networking/server_cfg_tests.cpp
    game/impact_tests.cpp
    game/camera_feel_tests.cpp
    game/benchmark_tests.cpp
    game/match_tests.cpp
    game/viewmodel_tests.cpp
    ui/hud_layout_tests.cpp
    editor/wrench_document_tests.cpp
    editor/brush_geometry_tests.cpp
    editor/layout_tests.cpp
    maps/skinned_blend_tests.cpp
    maps/omap_tests.cpp
    maps/lightmap_tests.cpp
    maps/visibility_navmesh_tests.cpp
    maps/wmap_loader_tests.cpp
    maps/map_pipeline_tests.cpp
    collision/static_bvh_tests.cpp
    core/bc_texture_tests.cpp
    core/frame_stats_tests.cpp
    core/hero_layers_tests.cpp
    core/png_writer_tests.cpp
    core/render_stats_tests.cpp
    core/frustum_tests.cpp
    console/console_tests.cpp
    console/perf_overlay_tests.cpp
    console/video_quality_tests.cpp
    bots/bot_tests.cpp
    audio/audio_tests.cpp
)
set(OS_TEST_LIBS os_game_fx os_mapdoc os_game_rules os_server os_net os_weapons os_sim os_input)
if(WIN32)
    list(APPEND OS_TEST_LIBS os_audio os_game_bots os_wrench_core)
else()
    # Server-only build: drop the suites for the client, editor and audio.
    list(FILTER OS_TEST_SOURCES EXCLUDE REGEX "^(ui|editor|bots|audio)/")
endif()
add_executable(os_tests ${OS_TEST_SOURCES})

target_link_libraries(os_tests PRIVATE ${OS_TEST_LIBS} GTest::gtest_main)
target_compile_definitions(os_tests PRIVATE OS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_compile_features(os_tests PRIVATE cxx_std_26)
os_set_warnings(os_tests)

include(GoogleTest)
# File weapons and maps are read from assets/ next to the source tree. CTest's default
# working directory is the build folder, which does not contain them.
gtest_discover_tests(os_tests WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

os_copy_mingw_runtime(os_tests)
