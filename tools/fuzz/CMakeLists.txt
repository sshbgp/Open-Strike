add_executable(protocol_fuzzer protocol_fuzzer.cpp)

target_compile_features(protocol_fuzzer PRIVATE cxx_std_26)
target_link_libraries(protocol_fuzzer PRIVATE os_net)
target_compile_options(protocol_fuzzer PRIVATE
    -fsanitize=fuzzer,address,undefined
    -fno-omit-frame-pointer
)
target_link_options(protocol_fuzzer PRIVATE
    -fsanitize=fuzzer,address,undefined
)
os_set_warnings(protocol_fuzzer)
