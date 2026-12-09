cmake_minimum_required(VERSION 3.30)

project(OpenStrike
    VERSION 0.1.0
    DESCRIPTION "Open-Strike / Open-Strike Engine"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# We do not use C++ modules yet; disable dependency scanning to keep builds simple
# and avoid unnecessary module flags on newer CMake/GCC combinations.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# MinGW: static-link libgcc, but keep libstdc++ dynamic. GCC 16 in C++26 mode emits
# inline constexpr exception copy constructors that collide with the static libstdc++
# archive. Copying the runtime DLLs next to each executable keeps double-click launch
# working without depending on MSYS2 being on PATH.
if(MINGW)
    add_link_options(-static-libgcc)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(OS_BUILD_TESTS "Build Open-Strike tests" ON)
option(OS_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(OS_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(OS_ENABLE_CLANG_TIDY "Run clang-tidy during compilation" OFF)
option(OS_ENABLE_FUZZERS "Build the libFuzzer protocol target" OFF)

# The game, Wrench and tools are Windows-only (Direct3D 11). Elsewhere only the headless
# dedicated server and its tests are built, for Linux hosting (docs/linux-server.md).
if(WIN32)
    add_compile_definitions(OS_RENDERER_D3D11=1)
else()
    message(STATUS "Non-Windows host: building the dedicated server only")
endif()

if(OS_ENABLE_SANITIZERS)
    if(MSVC)
        message(FATAL_ERROR "OS_ENABLE_SANITIZERS is currently supported for GCC/Clang builds")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    else()
        message(FATAL_ERROR "OS_ENABLE_SANITIZERS requires GCC or Clang")
    endif()
endif()

if(OS_ENABLE_CLANG_TIDY)
    find_program(OS_CLANG_TIDY_EXE NAMES clang-tidy REQUIRED)
    set(CMAKE_CXX_CLANG_TIDY "${OS_CLANG_TIDY_EXE}" CACHE STRING "" FORCE)
endif()

if(OS_ENABLE_FUZZERS)
    if(WIN32)
        message(FATAL_ERROR "Protocol fuzzing is supported only on the Linux server toolchain")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "OS_ENABLE_FUZZERS requires a Clang compiler")
    endif()
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(open_strike_targets)

add_subdirectory(engine)
add_subdirectory(game)
add_subdirectory(server)
add_subdirectory(tools)
if(WIN32)
    add_subdirectory(editor)
endif()

if(OS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

message(STATUS "Open-Strike ${PROJECT_VERSION}")
message(STATUS "  Compiler:   ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  Standard:   C++${CMAKE_CXX_STANDARD}")
message(STATUS "  Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Tests:      ${OS_BUILD_TESTS}")
message(STATUS "  Sanitizers: ${OS_ENABLE_SANITIZERS}")
message(STATUS "  clang-tidy: ${OS_ENABLE_CLANG_TIDY}")
if(WIN32)
    message(STATUS "  Renderer:   d3d11")
else()
    message(STATUS "  Target:     dedicated server only")
endif()
