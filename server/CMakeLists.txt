add_library(os_server STATIC
    simulation/game_server.cpp
    simulation/server_cfg.cpp
    simulation/listen_server.cpp
)

target_include_directories(os_server PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_server PUBLIC cxx_std_26)
target_link_libraries(os_server PUBLIC os_game_rules os_net os_weapons os_sim os_core)
os_set_warnings(os_server)
add_library(OpenStrike::Server ALIAS os_server)

add_subdirectory(dedicated)
