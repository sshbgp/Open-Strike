if(NOT stb_SOURCE_DIR)
    include(FetchContent)
    FetchContent_Declare(
        stb
        URL https://github.com/nothings/stb/archive/6b5799bae8a1fe3792691ef4b72ae26434c3e799.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(stb)
endif()

add_executable(compress_materials main.cpp)
target_include_directories(compress_materials PRIVATE ${PROJECT_SOURCE_DIR} ${stb_SOURCE_DIR})
target_compile_features(compress_materials PRIVATE cxx_std_26)
os_set_warnings(compress_materials)
os_copy_mingw_runtime(compress_materials)
