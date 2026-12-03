add_executable(openstrike_bsp_compiler
    main.cpp
)

target_link_libraries(openstrike_bsp_compiler PRIVATE os_mapdoc os_core)
target_compile_features(openstrike_bsp_compiler PRIVATE cxx_std_26)
os_set_warnings(openstrike_bsp_compiler)

os_copy_mingw_runtime(openstrike_bsp_compiler)
