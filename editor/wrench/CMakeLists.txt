add_library(os_wrench_core STATIC
    assets.cpp
    brush_geometry.cpp
    compiler.cpp
    document.cpp
    interop.cpp
    layout.cpp
    viewmodel_hold.cpp
    model_preview.cpp
    recent.cpp
)

target_include_directories(os_wrench_core PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(os_wrench_core PUBLIC cxx_std_26)
target_link_libraries(os_wrench_core
    PUBLIC os_core os_mapdoc os_weapons nlohmann_json::nlohmann_json
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(os_wrench_core PRIVATE -Wno-deprecated-declarations)
endif()
if(WIN32)
    target_link_libraries(os_wrench_core PUBLIC shell32)
endif()
os_set_warnings(os_wrench_core)
add_library(OpenStrike::WrenchCore ALIAS os_wrench_core)

add_executable(wrench
    document_actions.cpp
    orthographic_views.cpp
    hub.cpp
    main.cpp
    map_tools.cpp
    model_inspector.cpp
    movement_panel.cpp
    playtest.cpp
    scene.cpp
    startup.cpp
    ui_widgets.cpp
    asset_panel.cpp
    inspector.cpp
    weapon_maker.cpp
)

target_link_libraries(wrench PRIVATE
    os_wrench_core os_mapdoc os_imgui os_renderer os_platform os_core os_input os_sim os_net
)
target_compile_features(wrench PRIVATE cxx_std_26)
os_set_warnings(wrench)

os_copy_mingw_runtime(wrench)
