add_executable(movement_lab main.cpp)
target_link_libraries(movement_lab PRIVATE os_sim)
target_compile_features(movement_lab PRIVATE cxx_std_26)
os_set_warnings(movement_lab)

os_copy_mingw_runtime(movement_lab)
