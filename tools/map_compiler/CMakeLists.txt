add_executable(openstrike_map_compiler
    main.cpp
)

target_link_libraries(openstrike_map_compiler PRIVATE os_mapdoc os_core)
target_compile_features(openstrike_map_compiler PRIVATE cxx_std_23)
os_set_warnings(openstrike_map_compiler)
