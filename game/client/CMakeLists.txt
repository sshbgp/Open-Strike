add_executable(openstrike main.cpp client_options.cpp effects.cpp meshes.cpp widgets.cpp game_audio.cpp grenades.cpp settings_screen.cpp main_menu.cpp console_window.cpp)
target_link_libraries(openstrike PRIVATE os_audio os_net os_server os_mapdoc os_game_ui os_game_bots os_game_fx os_renderer os_platform os_weapons os_sim os_input os_core glm::glm)
target_compile_features(openstrike PRIVATE cxx_std_26)
os_set_warnings(openstrike)

os_copy_mingw_runtime(openstrike)
