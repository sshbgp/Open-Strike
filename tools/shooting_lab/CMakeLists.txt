add_executable(shooting_lab main.cpp)
target_link_libraries(shooting_lab PRIVATE os_weapons os_sim os_core)
target_compile_features(shooting_lab PRIVATE cxx_std_26)
os_set_warnings(shooting_lab)

os_copy_mingw_runtime(shooting_lab)
