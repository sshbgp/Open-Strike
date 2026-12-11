include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/archive/refs/tags/v3.11.3.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

FetchContent_Declare(
    cgltf
    URL https://github.com/jkuhlmann/cgltf/archive/refs/tags/v1.14.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(cgltf)

add_library(os_mapdoc STATIC
    maps/wmap_loader.cpp
    maps/map_geometry.cpp
    maps/omap.cpp
    maps/lightmap_bake.cpp
    maps/pvs.cpp
    maps/map_bake.cpp
    maps/gltf_loader.cpp
    maps/trenchbroom_import.cpp
    maps/skinned_gltf.cpp
    maps/ragdoll.cpp
    maps/player_model.cpp
    maps/asset_validation.cpp
    maps/animation_state_machine.cpp
    maps/viewmodel_animator.cpp
    viewmodel/skeleton.cpp
    viewmodel/viewmodel_controller.cpp
    viewmodel/sleeves.cpp
)

target_include_directories(os_mapdoc PUBLIC ${PROJECT_SOURCE_DIR})
target_include_directories(os_mapdoc PRIVATE ${cgltf_SOURCE_DIR})
target_compile_features(os_mapdoc PUBLIC cxx_std_26)
target_link_libraries(os_mapdoc PUBLIC os_core os_sim os_game_bots nlohmann_json::nlohmann_json)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(os_mapdoc PRIVATE -Wno-deprecated-declarations)
endif()
os_set_warnings(os_mapdoc)
add_library(OpenStrike::MapDoc ALIAS os_mapdoc)

add_library(os_game_rules STATIC
    rules/match.cpp
)

target_include_directories(os_game_rules PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_game_rules PUBLIC cxx_std_26)
target_link_libraries(os_game_rules PUBLIC os_core)
os_set_warnings(os_game_rules)
add_library(OpenStrike::GameRules ALIAS os_game_rules)

# Bullet impact presentation data (decals, flashes, surface traces). No renderer: tested on
# every platform.
add_library(os_game_fx STATIC
    client/impacts.cpp
)
target_include_directories(os_game_fx PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_game_fx PUBLIC cxx_std_26)
target_link_libraries(os_game_fx PUBLIC os_weapons os_sim os_core)
os_set_warnings(os_game_fx)

add_library(os_game_bots STATIC
    bots/bots.cpp
)

target_include_directories(os_game_bots PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_game_bots PUBLIC cxx_std_26)
target_link_libraries(os_game_bots PUBLIC os_core os_sim os_weapons)
os_set_warnings(os_game_bots)

if(WIN32)
add_library(os_game_ui STATIC
    ui/hud.cpp
    ui/front_end.cpp
    ui/training.cpp
)

target_include_directories(os_game_ui PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_game_ui PUBLIC cxx_std_26)
target_link_libraries(os_game_ui PUBLIC os_core os_imgui os_weapons)
os_set_warnings(os_game_ui)
add_library(OpenStrike::GameUi ALIAS os_game_ui)

add_subdirectory(client)
endif()
