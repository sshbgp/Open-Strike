include(FetchContent)

# SDL3 is fetched from a pinned release tarball. We only need the static library;
# tests, examples and installation are disabled to keep the build small.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    SDL3
    URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.4.22.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(SDL3)

add_library(os_platform STATIC
    platform.cpp
)

target_include_directories(os_platform PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_platform PUBLIC cxx_std_23)
target_link_libraries(os_platform
    PUBLIC os_core os_input
    PRIVATE SDL3::SDL3-static
)
os_set_warnings(os_platform)
add_library(OpenStrike::Platform ALIAS os_platform)
