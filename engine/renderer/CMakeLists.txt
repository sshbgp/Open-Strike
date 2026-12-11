include(FetchContent)
FetchContent_Declare(
    imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1-docking.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(imgui)


add_library(os_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
target_include_directories(os_imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_features(os_imgui PUBLIC cxx_std_26)
target_link_libraries(os_imgui PUBLIC SDL3::SDL3-static d3d11 dxgi)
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



add_library(os_renderer STATIC
    d3d11_renderer.cpp
)

target_include_directories(os_renderer PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_renderer PUBLIC cxx_std_26)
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
target_include_directories(os_renderer PRIVATE ${stb_SOURCE_DIR})
os_set_warnings(os_renderer)
add_library(OpenStrike::Renderer ALIAS os_renderer)
