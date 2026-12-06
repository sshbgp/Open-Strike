add_library(os_core STATIC
    core/log.cpp
    console/console.cpp
)

target_include_directories(os_core PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_core PUBLIC cxx_std_26)
os_set_warnings(os_core)
add_library(OpenStrike::Core ALIAS os_core)

add_library(os_input STATIC
    input/input.cpp
)

target_include_directories(os_input PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_input PUBLIC cxx_std_26)
target_link_libraries(os_input PUBLIC os_core)
os_set_warnings(os_input)
add_library(OpenStrike::Input ALIAS os_input)

add_library(os_sim STATIC
    collision/collision.cpp
    movement/movement.cpp
    movement/movement_validation.cpp
)

target_include_directories(os_sim PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_sim PUBLIC cxx_std_26)
target_link_libraries(os_sim PUBLIC os_core)
os_set_warnings(os_sim)
add_library(OpenStrike::Sim ALIAS os_sim)

add_library(os_weapons STATIC
    weapons/weapon.cpp
    weapons/weapon_catalog.cpp
    weapons/combat.cpp
    weapons/grenade.cpp
    weapons/weapon_file.cpp
    weapons/dropped_weapons.cpp
)

target_include_directories(os_weapons PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_weapons PUBLIC cxx_std_26)
target_link_libraries(os_weapons PUBLIC os_sim os_core PRIVATE nlohmann_json::nlohmann_json)
# nlohmann/json 3.11 uses std::is_trivial, deprecated in C++26 (same as os_wrench_core).
set_source_files_properties(weapons/weapon_file.cpp PROPERTIES COMPILE_OPTIONS -Wno-deprecated-declarations)
os_set_warnings(os_weapons)
add_library(OpenStrike::Weapons ALIAS os_weapons)

add_library(os_net STATIC
    networking/clock_sync.cpp
    networking/protocol.cpp
    networking/simulated_network.cpp
    networking/authoritative_server.cpp
    networking/predicting_client.cpp
    networking/snapshot_interpolation.cpp
    networking/lag_compensation.cpp
    networking/udp_socket.cpp
    networking/network_client.cpp
    networking/control_server.cpp
)

target_include_directories(os_net PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_net PUBLIC cxx_std_26)
target_link_libraries(os_net PUBLIC os_sim os_core)
if(WIN32)
    target_link_libraries(os_net PUBLIC ws2_32)
endif()
os_set_warnings(os_net)
add_library(OpenStrike::Net ALIAS os_net)

if(WIN32)
    add_subdirectory(platform)
    add_subdirectory(audio)
    add_subdirectory(renderer)
endif()
