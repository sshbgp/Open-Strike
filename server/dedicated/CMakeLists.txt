add_executable(openstrike_server main.cpp)
target_link_libraries(openstrike_server PRIVATE os_server os_net os_mapdoc os_sim os_core)
if(WIN32)
    target_link_libraries(openstrike_server PRIVATE winmm)
endif()
target_compile_features(openstrike_server PRIVATE cxx_std_26)
os_set_warnings(openstrike_server)

os_copy_mingw_runtime(openstrike_server)
