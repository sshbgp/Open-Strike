find_package(Vulkan REQUIRED)

include(FetchContent)
FetchContent_Declare(
    imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(os_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(os_imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_features(os_imgui PUBLIC cxx_std_26)
target_link_libraries(os_imgui PUBLIC SDL3::SDL3-static Vulkan::Vulkan)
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

find_program(GLSLANG_VALIDATOR NAMES glslangValidator glslangValidator.exe)
if(NOT GLSLANG_VALIDATOR)
    message(FATAL_ERROR
        "glslangValidator not found. Run scripts/setup_windows.ps1 or install glslang.")
endif()

set(OS_SHADER_SOURCE_DIR ${PROJECT_SOURCE_DIR}/engine/shaders)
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

add_library(os_renderer STATIC
    vulkan_renderer.cpp
)

target_include_directories(os_renderer PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_renderer PUBLIC cxx_std_26)
target_compile_definitions(os_renderer PRIVATE
    OS_SHADER_DIR="${OS_SHADER_OUTPUT_DIR}")
target_include_directories(os_renderer PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(os_renderer
    PUBLIC os_core os_platform
    PRIVATE Vulkan::Vulkan os_imgui glm::glm
)
add_dependencies(os_renderer os_shaders)
os_set_warnings(os_renderer)
add_library(OpenStrike::Renderer ALIAS os_renderer)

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
