add_executable(net_client main.cpp)
target_link_libraries(net_client PRIVATE os_net os_sim os_core)
target_compile_features(net_client PRIVATE cxx_std_23)
os_set_warnings(net_client)
