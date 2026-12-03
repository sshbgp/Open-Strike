add_executable(openstrike main.cpp)
target_link_libraries(openstrike PRIVATE os_audio os_net os_mapdoc os_game_ui os_renderer os_platform os_weapons os_sim os_input os_core glm::glm)
target_compile_features(openstrike PRIVATE cxx_std_26)
os_set_warnings(openstrike)

os_copy_mingw_runtime(openstrike)
