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

function(os_copy_mingw_runtime target)
    if(NOT MINGW)
        return()
    endif()
    get_filename_component(_mingw_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(_dll libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll)
        if(EXISTS "${_mingw_bin}/${_dll}")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${_mingw_bin}/${_dll}" "$<TARGET_FILE_DIR:${target}>"
                COMMENT "Copying ${_dll} next to ${target}")
        endif()
    endforeach()
endfunction()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(OS_BUILD_TESTS "Build Open-Strike tests" ON)
option(OS_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(OS_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(OS_ENABLE_CLANG_TIDY "Run clang-tidy during compilation" OFF)

set(OS_RENDERER_BACKEND "" CACHE STRING "Rendering backend: d3d11 or vulkan")
if(NOT OS_RENDERER_BACKEND)
    if(WIN32)
        set(OS_RENDERER_BACKEND "d3d11" CACHE STRING "" FORCE)
    else()
        set(OS_RENDERER_BACKEND "vulkan" CACHE STRING "" FORCE)
    endif()
endif()
string(TOLOWER "${OS_RENDERER_BACKEND}" OS_RENDERER_BACKEND)
if(OS_RENDERER_BACKEND STREQUAL "d3d11")
    if(NOT WIN32)
        message(FATAL_ERROR "OS_RENDERER_BACKEND=d3d11 requires Windows")
    endif()
    add_compile_definitions(OS_RENDERER_D3D11=1)
elseif(OS_RENDERER_BACKEND STREQUAL "vulkan")
    add_compile_definitions(OS_RENDERER_VULKAN=1)
else()
    message(FATAL_ERROR "Unknown OS_RENDERER_BACKEND '${OS_RENDERER_BACKEND}'")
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
message(STATUS "  Compiler:   ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "  Standard:   C++${CMAKE_CXX_STANDARD}")
message(STATUS "  Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Tests:      ${OS_BUILD_TESTS}")
message(STATUS "  Sanitizers: ${OS_ENABLE_SANITIZERS}")
message(STATUS "  clang-tidy: ${OS_ENABLE_CLANG_TIDY}")
message(STATUS "  Renderer:   ${OS_RENDERER_BACKEND}")
