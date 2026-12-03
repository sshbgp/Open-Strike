cmake_minimum_required(VERSION 3.28)

project(OpenStrike
    VERSION 0.1.0
    DESCRIPTION "Open-Strike / Open-Strike Engine"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# We do not use C++ modules yet; disable dependency scanning to keep builds simple
# and avoid unnecessary module flags on newer CMake/GCC combinations.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# MinGW builds must not depend on GCC runtime DLLs being on PATH. This matters when
# users launch Wrench or the client directly from Explorer instead of an MSYS2 shell.
if(MINGW)
    add_link_options(-static-libgcc -static-libstdc++ -static)
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(OS_BUILD_TESTS "Build Open-Strike tests" ON)
option(OS_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)

function(os_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        if(OS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)
        if(OS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

add_subdirectory(engine)
add_subdirectory(game)
add_subdirectory(server)
add_subdirectory(tools)
add_subdirectory(editor)

if(OS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

message(STATUS "Open-Strike ${PROJECT_VERSION}")
message(STATUS "  Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Tests:      ${OS_BUILD_TESTS}")
