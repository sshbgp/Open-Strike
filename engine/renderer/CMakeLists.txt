if(OS_RENDERER_BACKEND STREQUAL "vulkan")
    find_package(Vulkan REQUIRED)
endif()

include(FetchContent)
FetchContent_Declare(
    imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(imgui)

set(OS_IMGUI_BACKEND_SOURCES)
if(OS_RENDERER_BACKEND STREQUAL "d3d11")
    list(APPEND OS_IMGUI_BACKEND_SOURCES ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
else()
    list(APPEND OS_IMGUI_BACKEND_SOURCES ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
endif()

add_library(os_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${OS_IMGUI_BACKEND_SOURCES}
)
target_include_directories(os_imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_features(os_imgui PUBLIC cxx_std_26)
if(OS_RENDERER_BACKEND STREQUAL "d3d11")
    target_link_libraries(os_imgui PUBLIC SDL3::SDL3-static d3d11 dxgi)
else()
    target_link_libraries(os_imgui PUBLIC SDL3::SDL3-static Vulkan::Vulkan)
endif()
add_library(OpenStrike::ImGui ALIAS os_imgui)

FetchContent_Declare(
    stb
    URL https://github.com/nothings/stb/archive/6b5799bae8a1fe3792691ef4b72ae26434c3e799.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(stb)

FetchContent_Declare(
    glm
    URL https://github.com/g-truc/glm/archive/refs/tags/1.0.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(glm)

set(OS_SHADER_SOURCE_DIR ${PROJECT_SOURCE_DIR}/engine/shaders)

if(OS_RENDERER_BACKEND STREQUAL "vulkan")
find_program(GLSLANG_VALIDATOR NAMES glslangValidator glslangValidator.exe)
if(NOT GLSLANG_VALIDATOR)
    message(FATAL_ERROR
        "glslangValidator not found. Run scripts/setup_windows.ps1 or install glslang.")
endif()

set(OS_SHADER_OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${OS_SHADER_OUTPUT_DIR})

set(OS_SHADERS
    ${OS_SHADER_OUTPUT_DIR}/triangle.vert.spv
    ${OS_SHADER_OUTPUT_DIR}/triangle.frag.spv
    ${OS_SHADER_OUTPUT_DIR}/mesh.vert.spv
    ${OS_SHADER_OUTPUT_DIR}/mesh.frag.spv
    ${OS_SHADER_OUTPUT_DIR}/skinned.vert.spv
    ${OS_SHADER_OUTPUT_DIR}/shadow.vert.spv
    ${OS_SHADER_OUTPUT_DIR}/shadow.frag.spv
    ${OS_SHADER_OUTPUT_DIR}/sky.vert.spv
    ${OS_SHADER_OUTPUT_DIR}/sky.frag.spv
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/triangle.vert.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/triangle.vert
            -o ${OS_SHADER_OUTPUT_DIR}/triangle.vert.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/triangle.vert
    COMMENT "Compiling triangle.vert"
    VERBATIM
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/triangle.frag.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/triangle.frag
            -o ${OS_SHADER_OUTPUT_DIR}/triangle.frag.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/triangle.frag
    COMMENT "Compiling triangle.frag"
    VERBATIM
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/mesh.vert.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/mesh.vert
            -o ${OS_SHADER_OUTPUT_DIR}/mesh.vert.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/mesh.vert
    COMMENT "Compiling mesh.vert"
    VERBATIM
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/mesh.frag.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/mesh.frag
            -o ${OS_SHADER_OUTPUT_DIR}/mesh.frag.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/mesh.frag
    COMMENT "Compiling mesh.frag"
    VERBATIM
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/skinned.vert.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/skinned.vert
            -o ${OS_SHADER_OUTPUT_DIR}/skinned.vert.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/skinned.vert
    COMMENT "Compiling skinned.vert"
    VERBATIM
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/sky.vert.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/sky.vert
            -o ${OS_SHADER_OUTPUT_DIR}/sky.vert.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/sky.vert
    COMMENT "Compiling sky.vert"
    VERBATIM
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/sky.frag.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/sky.frag
            -o ${OS_SHADER_OUTPUT_DIR}/sky.frag.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/sky.frag
    COMMENT "Compiling sky.frag"
    VERBATIM
)

add_custom_target(os_shaders ALL DEPENDS ${OS_SHADERS})
endif()


if(OS_RENDERER_BACKEND STREQUAL "d3d11")
    add_library(os_renderer STATIC
        d3d11_renderer.cpp
    )
else()
    add_library(os_renderer STATIC
        vulkan_renderer.cpp
    )
endif()

target_include_directories(os_renderer PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_renderer PUBLIC cxx_std_26)
if(OS_RENDERER_BACKEND STREQUAL "d3d11")
    set(OS_D3D11_HLSL ${OS_SHADER_SOURCE_DIR}/d3d11_mesh.hlsl)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${OS_D3D11_HLSL})
    file(READ ${OS_D3D11_HLSL} OS_D3D11_HLSL_SOURCE)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/d3d11_shaders_generated.h
        "#pragma once\ninline constexpr const char* kD3D11ShaderSource = R\"OSHLSL(\n${OS_D3D11_HLSL_SOURCE}\n)OSHLSL\";\n")
    target_include_directories(os_renderer PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    target_link_libraries(os_renderer
        PUBLIC os_core os_platform
        PRIVATE d3d11 dxgi d3dcompiler os_imgui glm::glm
    )
else()
    target_compile_definitions(os_renderer PRIVATE
        OS_SHADER_DIR="${OS_SHADER_OUTPUT_DIR}")
    target_link_libraries(os_renderer
        PUBLIC os_core os_platform
        PRIVATE Vulkan::Vulkan os_imgui glm::glm
    )
    add_dependencies(os_renderer os_shaders)
endif()
target_include_directories(os_renderer PRIVATE ${stb_SOURCE_DIR})
os_set_warnings(os_renderer)
add_library(OpenStrike::Renderer ALIAS os_renderer)

if(OS_RENDERER_BACKEND STREQUAL "vulkan")
add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/shadow.vert.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/shadow.vert
            -o ${OS_SHADER_OUTPUT_DIR}/shadow.vert.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/shadow.vert
    COMMENT "Compiling shadow.vert"
    VERBATIM
)

add_custom_command(
    OUTPUT ${OS_SHADER_OUTPUT_DIR}/shadow.frag.spv
    COMMAND ${GLSLANG_VALIDATOR} -V ${OS_SHADER_SOURCE_DIR}/shadow.frag
            -o ${OS_SHADER_OUTPUT_DIR}/shadow.frag.spv
    DEPENDS ${OS_SHADER_SOURCE_DIR}/shadow.frag
    COMMENT "Compiling shadow.frag"
    VERBATIM
)
endif()
