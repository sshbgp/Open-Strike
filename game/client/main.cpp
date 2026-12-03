// Open-Strike client.

#include "engine/audio/audio.h"
#include "engine/console/console.h"
#include "engine/core/clock.h"
#include "engine/core/frame_stats.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/networking/network_client.h"
#include "engine/networking/udp_socket.h"
#include "engine/platform/platform.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/weapon.h"
#include "game/maps/animation_state_machine.h"
#include "game/maps/gltf_loader.h"
#include "game/maps/map_geometry.h"
#include "game/maps/player_model.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/wmap_loader.h"
#include "game/ui/hud.h"

#include "engine/weapons/weapon_catalog.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace {

using namespace ose;

constexpr float kMouseSensitivity = ose::kCS2DefaultSensitivity; // CS2 sensitivity multiplier
constexpr double kMaxFrameTime = 0.1;                            // seconds; clamp long stalls
constexpr double kTitleInterval = 0.25;                          // seconds

ose::Platform* g_binding_platform = nullptr;
int g_binding_action = -1;

void forward_sdl_event(const void* event) {
    ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event));
    const auto* sdl_event = static_cast<const SDL_Event*>(event);
    if (g_binding_platform != nullptr && g_binding_action >= 0 &&
        sdl_event->type == SDL_EVENT_KEY_DOWN && !sdl_event->key.repeat) {
        if (sdl_event->key.scancode != SDL_SCANCODE_ESCAPE) {
            g_binding_platform->set_binding(static_cast<ose::InputAction>(g_binding_action),
                                            static_cast<int>(sdl_event->key.scancode));
        }
        g_binding_action = -1;
    }
}

[[nodiscard]] ose::net::Endpoint parse_endpoint(std::string_view value) {
    ose::net::Endpoint endpoint;
    const auto colon = value.find(':');
    if (colon == std::string_view::npos) {
        endpoint.address = std::string{value};
        return endpoint;
    }
    endpoint.address = std::string{value.substr(0, colon)};
    endpoint.port = static_cast<uint16_t>(std::atoi(std::string{value.substr(colon + 1)}.c_str()));
    return endpoint;
}

struct Tracer {
    Vec3 start{};
    Vec3 end{};
    float life = 0.0f;
    float max_life = 0.06f;
};

struct Particle {
    Vec3 position{};
    Vec3 velocity{};
    Vec3 color{1.0f, 0.8f, 0.3f};
    float life = 0.0f;
    float max_life = 0.35f;
    float size = 2.0f;
};

void append_effect_quad(RenderMesh& mesh, const Vec3& center, const Vec3& right, const Vec3& up,
                        const Vec3& color, float half_size) {
    const Vec3 normal = normalized(cross(right, up));
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(
        {center - right * half_size - up * half_size, normal, color, 0.0f, 0.0f, 0.0f});
    mesh.vertices.push_back(
        {center + right * half_size - up * half_size, normal, color, 1.0f, 0.0f, 0.0f});
    mesh.vertices.push_back(
        {center + right * half_size + up * half_size, normal, color, 1.0f, 1.0f, 0.0f});
    mesh.vertices.push_back(
        {center - right * half_size + up * half_size, normal, color, 0.0f, 1.0f, 0.0f});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void append_effect_line(RenderMesh& mesh, const Vec3& a, const Vec3& b, const Vec3& color,
                        float thickness, const Vec3& camera_forward, const Vec3& camera_right) {
    const Vec3 direction = normalized(b - a);
    Vec3 side = normalized(cross(direction, camera_forward));
    if (length_squared(side) < 1.0e-6f) {
        side = camera_right;
    }
    const Vec3 up = normalized(cross(side, direction));
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({a - side * thickness, up, color, 0.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({a + side * thickness, up, color, 1.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({b + side * thickness, up, color, 1.0f, 1.0f, 0.0f});
    mesh.vertices.push_back({b - side * thickness, up, color, 0.0f, 1.0f, 0.0f});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void append_effect_wire_box(RenderMesh& mesh, const Aabb& box, const Vec3& color,
                            const Vec3& camera_forward, const Vec3& camera_right) {
    const std::array<Vec3, 8> corners{{
        {box.min.x, box.min.y, box.min.z},
        {box.max.x, box.min.y, box.min.z},
        {box.max.x, box.max.y, box.min.z},
        {box.min.x, box.max.y, box.min.z},
        {box.min.x, box.min.y, box.max.z},
        {box.max.x, box.min.y, box.max.z},
        {box.max.x, box.max.y, box.max.z},
        {box.min.x, box.max.y, box.max.z},
    }};
    constexpr std::array<std::pair<int, int>, 12> edges{{
        {0, 1},
        {1, 2},
        {2, 3},
        {3, 0},
        {4, 5},
        {5, 6},
        {6, 7},
        {7, 4},
        {0, 4},
        {1, 5},
        {2, 6},
        {3, 7},
    }};
    for (const auto& [a, b] : edges) {
        append_effect_line(mesh, corners[static_cast<std::size_t>(a)],
                           corners[static_cast<std::size_t>(b)], color, 0.35f, camera_forward,
                           camera_right);
    }
}

void append_tracer(RenderMesh& mesh, const Tracer& tracer, const Vec3& camera_forward,
                   const Vec3& camera_right, const Vec3& camera_up) {
    const Vec3 direction = normalized(tracer.end - tracer.start);
    Vec3 side = normalized(cross(direction, camera_forward));
    if (length_squared(side) < 1.0e-6f) {
        side = camera_right;
    }
    const Vec3 up = normalized(cross(side, direction));
    (void)camera_up;
    const float width = 2.0f;
    const Vec3 color{1.0f, 0.82f, 0.28f};
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({tracer.start - side * width, up, color, 0.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({tracer.start + side * width, up, color, 1.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({tracer.end + side * width, up, color, 1.0f, 1.0f, 0.0f});
    mesh.vertices.push_back({tracer.end - side * width, up, color, 0.0f, 1.0f, 0.0f});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

struct ViewmodelBob {
    float time = 0.0f;
    float last_time = 0.0f;
    float last_speed = 0.0f;
    float vertical = 0.0f;
    float lateral = 0.0f;
};

struct ViewmodelTransform {
    Vec3 center{};
    Vec3 offset{};
    float scale = 1.0f;
    float rotate_x_degrees = 0.0f;
    float rotate_y_degrees = 0.0f;
};

[[nodiscard]] Vec3 rotate_x(const Vec3& value, float degrees) {
    const float radians = degrees * (kPi / 180.0f);
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    return {value.x, value.y * c - value.z * s, value.y * s + value.z * c};
}

[[nodiscard]] Vec3 rotate_y(const Vec3& value, float degrees) {
    const float radians = degrees * (kPi / 180.0f);
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    return {value.x * c + value.z * s, value.y, -value.x * s + value.z * c};
}

[[nodiscard]] ViewmodelTransform compute_viewmodel_transform(const maps::SkinnedModel& model) {
    ViewmodelTransform transform;
    maps::GeometryMesh bind;
    maps::sample_skinned_model(model, -1, 0.0f, bind);
    if (bind.vertices.empty()) {
        return transform;
    }
    Vec3 min = bind.vertices.front().position;
    Vec3 max = min;
    for (const maps::GeometryVertex& vertex : bind.vertices) {
        min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y),
               std::min(min.z, vertex.position.z)};
        max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y),
               std::max(max.z, vertex.position.z)};
    }
    const Vec3 extent = max - min;
    const Vec3 center = (min + max) * 0.5f;
    if (extent.y >= extent.x && extent.y >= extent.z) {
        transform.rotate_x_degrees = -90.0f;
    } else if (extent.x > extent.z) {
        transform.rotate_y_degrees = 90.0f;
    }
    const float longest = std::max({extent.x, extent.y, extent.z, 0.001f});
    transform.scale = 28.0f / longest;
    transform.center = center;
    transform.offset = {0.0f, 0.0f, 0.0f};
    (void)center;
    return transform;
}

[[nodiscard]] RenderMesh to_viewmodel_render_mesh(const maps::GeometryMesh& geometry,
                                                  const ViewmodelTransform& transform) {
    RenderMesh mesh;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const maps::GeometryVertex& vertex : geometry.vertices) {
        Vec3 position = vertex.position - transform.center;
        position = rotate_x(position, transform.rotate_x_degrees);
        position = rotate_y(position, transform.rotate_y_degrees);
        position = position * transform.scale + transform.offset;
        Vec3 normal = rotate_x(vertex.normal, transform.rotate_x_degrees);
        normal = rotate_y(normal, transform.rotate_y_degrees);
        mesh.vertices.push_back(
            {position, normal, vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] std::string lower_copy(std::string_view text) {
    std::string value{text};
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

[[nodiscard]] int find_clip(const ose::maps::SkinnedModel& model, std::string_view name) {
    const std::string key = lower_copy(name);
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        if (lower_copy(model.clips[i].name) == key) {
            return static_cast<int>(i);
        }
    }
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        const std::string clip = lower_copy(model.clips[i].name);
        const bool matches = (key == "idle" && clip.find("idle") != std::string::npos) ||
                             (key == "walk" && clip.find("walk") != std::string::npos) ||
                             (key == "fire" && (clip.find("shot") != std::string::npos ||
                                                clip.find("fire") != std::string::npos)) ||
                             (key == "reload" && clip.find("reload") != std::string::npos);
        if (matches) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

[[nodiscard]] ose::RenderMesh to_world_weapon_render_mesh(const ose::maps::GeometryMesh& geometry,
                                                          float target_length) {
    ose::RenderMesh mesh;
    if (geometry.vertices.empty()) {
        return mesh;
    }
    ose::Vec3 min = geometry.vertices.front().position;
    ose::Vec3 max = min;
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y),
               std::min(min.z, vertex.position.z)};
        max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y),
               std::max(max.z, vertex.position.z)};
    }
    const ose::Vec3 extent = max - min;
    const float longest = std::max({extent.x, extent.y, extent.z, 0.001f});
    const float scale = target_length / longest;
    const ose::Vec3 center = (min + max) * 0.5f;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        const ose::Vec3 position = (vertex.position - center) * scale;
        mesh.vertices.push_back(
            {position, vertex.normal, vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] glm::mat4 matrix_from_array(const std::array<float, 16>& values) {
    glm::mat4 result{1.0f};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            result[column][row] = values[column * 4 + row];
        }
    }
    return result;
}

[[nodiscard]] std::array<float, 16> array_from_matrix(const glm::mat4& matrix) {
    std::array<float, 16> result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            result[column * 4 + row] = matrix[column][row];
        }
    }
    return result;
}

[[nodiscard]] ose::RenderSkinnedModel
to_render_skinned_model(const ose::maps::SkinnedModel& model) {
    ose::RenderSkinnedModel mesh;
    mesh.vertices.reserve(model.vertices.size());
    for (const ose::maps::SkinVertex& source : model.vertices) {
        ose::RenderSkinnedVertex vertex;
        vertex.position = source.vertex.position;
        vertex.normal = source.vertex.normal;
        vertex.color = source.vertex.color;
        vertex.u = source.vertex.u;
        vertex.v = source.vertex.v;
        vertex.material = source.vertex.material;
        vertex.joints = source.joints;
        vertex.weights = source.weights;
        mesh.vertices.push_back(vertex);
    }
    mesh.indices = model.indices;
    return mesh;
}

[[nodiscard]] ose::RenderMesh to_render_mesh(const ose::maps::GeometryMesh& geometry) {
    ose::RenderMesh mesh;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        mesh.vertices.push_back(
            {vertex.position, vertex.normal, vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] ose::CombatTarget make_local_target() {
    using namespace ose;
    CombatTarget target;
    target.id = 1;
    target.health = 10000.0f; // local test target for repeated shots
    target.alive = true;

    target.hitboxes.boxes[hit_group_index(HitGroup::head)] =
        Aabb{{200.0f, -8.0f, 56.0f}, {216.0f, 8.0f, 72.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::chest)] =
        Aabb{{200.0f, -10.0f, 36.0f}, {216.0f, 10.0f, 56.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::stomach)] =
        Aabb{{200.0f, -10.0f, 16.0f}, {216.0f, 10.0f, 36.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::legs)] =
        Aabb{{200.0f, -10.0f, 0.0f}, {216.0f, 10.0f, 16.0f}};
    return target;
}

} // namespace

int main(int argc, char** argv) {
    using namespace ose;

    // Smoke-test mode: --frames N runs N render frames then exits. Used by the
    // automated build to verify window/input bring-up without manual interaction.
    int max_frames = 0;
    int window_width = 1920;
    int window_height = 1080;
    float mouse_sensitivity = kMouseSensitivity;
    float mouse_yaw = ose::kDefaultMouseYaw;
    float mouse_pitch = ose::kDefaultMousePitch;
    int mouse_dpi = 800;
    DisplayMode initial_display_mode = DisplayMode::fullscreen_windowed;
    std::string connect_address;
    std::string map_path = "assets/maps/os_foundry.bsp";
    bool force_buy_menu = false;
    bool start_console = false;
    MovementProfile movement_profile = MovementProfile::csgo_inspired;
    std::vector<std::string> startup_commands;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--frames" && i + 1 < argc) {
            max_frames = std::atoi(argv[++i]);
        } else if (arg == "--width" && i + 1 < argc) {
            window_width = std::max(320, std::atoi(argv[++i]));
        } else if (arg == "--height" && i + 1 < argc) {
            window_height = std::max(240, std::atoi(argv[++i]));
        } else if (arg == "--sensitivity" && i + 1 < argc) {
            mouse_sensitivity = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.0001f, 2.0f);
        } else if (arg == "--windowed") {
            initial_display_mode = DisplayMode::windowed;
        } else if (arg == "--fullscreen") {
            initial_display_mode = DisplayMode::fullscreen;
        } else if (arg == "--fullscreen-windowed" || arg == "--borderless") {
            initial_display_mode = DisplayMode::fullscreen_windowed;
        } else if (arg == "--map" && i + 1 < argc) {
            map_path = argv[++i];
        } else if (arg == "--connect" && i + 1 < argc) {
            connect_address = argv[++i];
        } else if (arg == "--buy-menu") {
            force_buy_menu = true;
        } else if (arg == "--console") {
            start_console = true;
        } else if (arg == "--profile" && i + 1 < argc) {
            const std::string_view name{argv[++i]};
            if (!movement_profile_from_name(name, movement_profile)) {
                log::warn("Unknown movement profile: {}", name);
            }
        } else if (arg == "--exec" && i + 1 < argc) {
            startup_commands.emplace_back(argv[++i]);
        } else if (arg == "--help") {
            log::info(
                "usage: openstrike [--frames N] [--connect IP:PORT] [--map PATH] "
                "[--buy-menu] [--width N] [--height N] [--sensitivity CS2_VALUE] [--m-yaw N] "
                "[--m-pitch N] [--dpi N] "
                "[--windowed|--fullscreen|--fullscreen-windowed] [--console] [--exec COMMAND]");
            return 0;
        }
    }

    PlatformConfig config;
    config.title = "Open-Strike | Move WASD/ZQSD, Space jump, Ctrl crouch, "
                   "Mouse fire, R reload, E plant/defuse, B buy menu, 1/2 items, Esc settings";
    config.width = window_width;
    config.height = window_height;
    config.display_mode = initial_display_mode;
    config.vsync = false;

    Platform platform;
    std::string error;
    if (!platform.create(config, error)) {
        log::error("{}", error);
        return 1;
    }
    platform.set_event_callback(forward_sdl_event);
    g_binding_platform = &platform;

    Renderer renderer;
    std::string renderer_error;
    if (!renderer.init(platform, renderer_error)) {
        log::error("Renderer init failed: {}", renderer_error);
        platform.destroy();
        return 1;
    }
    platform.set_relative_mouse(true);
    log::info("Mouse: sensitivity {:.2f}, m_yaw {:.3f}, m_pitch {:.3f}, raw relative input",
              mouse_sensitivity, mouse_yaw, mouse_pitch);

    AudioEngine audio;
    std::string audio_error;
    if (audio.init(audio_error)) {
        for (const auto& [name, path] : std::array<std::pair<const char*, const char*>, 6>{
                 std::pair{"gunshot_rifle", "assets/audio/gunshot_rifle.wav"},
                 std::pair{"footstep", "assets/audio/footstep.wav"},
                 std::pair{"reload", "assets/audio/reload.wav"},
                 std::pair{"jump", "assets/audio/jump.wav"},
                 std::pair{"land", "assets/audio/land.wav"},
                 std::pair{"ui_click", "assets/audio/ui_click.wav"}}) {
            std::string clip_error;
            if (!audio.load_clip(name, path, clip_error)) {
                log::warn("{}", clip_error);
            }
        }
    } else {
        log::warn("Audio disabled: {}", audio_error);
    }

    MovementRules rules = make_movement_rules(movement_profile);
    rules.fixed_dt = 1.0 / 128.0;
    log::info("Movement profile: {}", movement_profile_name(movement_profile));
    Movement movement{rules};

    maps::RuntimeMap runtime_map;
    bool has_map = false;
    if (!map_path.empty()) {
        std::string map_error;
        has_map = maps::load_runtime_map(map_path, runtime_map, map_error);
        if (!has_map) {
            log::error("Map load failed: {}", map_error);
        } else {
            log::info("Loaded map '{}' ({} brushes, {} T spawns, {} CT spawns, "
                      "{} bombsites, {} props, {} lights)",
                      runtime_map.name, runtime_map.brushes.size(),
                      runtime_map.terrorist_spawns.size(),
                      runtime_map.counter_terrorist_spawns.size(), runtime_map.bombsites.size(),
                      runtime_map.props.size(), runtime_map.lights.size());
            for (const std::string& issue : maps::validate_runtime_map(runtime_map)) {
                log::warn("Map validation: {}", issue);
            }
        }
    }

    CollisionWorld world;
    world.set_walkable_normal_z(rules.walkable_normal_z);
    if (has_map) {
        for (const maps::MapBrush& brush : runtime_map.brushes) {
            maps::add_brush_to_collision(world, brush);
        }
        const std::vector<maps::GeometryChunk> chunks = maps::build_map_chunks(runtime_map);
        std::vector<RenderChunk> render_chunks;
        render_chunks.reserve(chunks.size());
        for (const maps::GeometryChunk& chunk : chunks) {
            RenderChunk render_chunk;
            render_chunk.mesh = to_render_mesh(chunk.mesh);
            render_chunk.bounds_min = chunk.bounds.min;
            render_chunk.bounds_max = chunk.bounds.max;
            render_chunks.push_back(std::move(render_chunk));
        }
        renderer.set_world_chunks(render_chunks);
        log::info("World geometry: {} culling chunks", render_chunks.size());
    }

    MovementState state;
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;

    if (has_map) {
        const maps::MapSpawn* spawn = nullptr;
        if (!runtime_map.terrorist_spawns.empty()) {
            spawn = &runtime_map.terrorist_spawns.front();
        } else if (!runtime_map.counter_terrorist_spawns.empty()) {
            spawn = &runtime_map.counter_terrorist_spawns.front();
        }
        if (spawn != nullptr) {
            state.position = spawn->position;
            yaw_degrees = spawn->angle;
        }
    }

    std::unique_ptr<net::NetworkClient> network;
    if (!connect_address.empty()) {
        network = std::make_unique<net::NetworkClient>(
            rules, world, parse_endpoint(connect_address), rules.fixed_dt);
        std::string net_error;
        if (!network->open(net_error)) {
            log::error("Network client failed: {}", net_error);
            renderer.shutdown();
            platform.destroy();
            return 1;
        }
        log::info("Network mode: connecting to {}", network->server().to_string());
    }
    uint32_t last_client_tick = 0;
    bool logged_welcome = false;
    bool buy_menu_open = force_buy_menu;
    Console console;
    bool settings_open = false;
    bool console_open = start_console;
    bool console_focus = start_console;
    bool console_scroll_to_bottom = start_console;
    char console_input[512]{};
    std::vector<std::string> console_history;
    int console_history_index = -1;
    std::vector<Tracer> tracers;
    std::vector<Particle> particles;
    double footstep_timer = 0.0;
    bool previous_grounded = true;
    DisplayMode current_display_mode = platform.display_mode();
    std::vector<DisplayResolution> resolutions = platform.available_resolutions();
    int settings_width = window_width;
    int settings_height = window_height;

    Weapon weapon{make_default_rifle()};
    WeaponState weapon_state;
    weapon.reset(weapon_state);

    maps::SkinnedModel viewmodel_asset;
    std::string viewmodel_error;
    const std::string initial_viewmodel =
        weapon.def().viewmodel.empty() ? "assets/models/vm_m9.glb" : weapon.def().viewmodel;
    const bool has_skinned_viewmodel =
        maps::load_skinned_gltf(initial_viewmodel, viewmodel_asset, viewmodel_error);
    if (!has_skinned_viewmodel) {
        log::warn("Skinned viewmodel unavailable, using placeholder: {}", viewmodel_error);
    } else {
        log::info("Loaded skinned viewmodel: {} vertices, {} joints, {} clips",
                  viewmodel_asset.vertices.size(), viewmodel_asset.joints.size(),
                  viewmodel_asset.clips.size());
    }
    int idle_clip = find_clip(viewmodel_asset, "idle");
    int walk_clip = find_clip(viewmodel_asset, "walk");
    int fire_clip = find_clip(viewmodel_asset, "fire");
    int reload_clip = find_clip(viewmodel_asset, "reload");
    int viewmodel_clip = idle_clip;
    int viewmodel_previous_clip = idle_clip;
    maps::AnimationStateMachine viewmodel_anim;
    struct RemoteAnimation {
        maps::AnimationStateMachine machine;
        float run_weight = 0.0f;
    };
    std::unordered_map<uint32_t, RemoteAnimation> remote_anims;
    double viewmodel_clip_start = now_seconds();
    double viewmodel_previous_start = viewmodel_clip_start;
    double viewmodel_blend_start = -1.0;
    double viewmodel_fire_until = 0.0;
    ViewmodelTransform viewmodel_transform = compute_viewmodel_transform(viewmodel_asset);
    ViewmodelBob viewmodel_bob;
    auto switch_viewmodel = [&](const std::string& name) {
        std::string path;
        if (name == "knife") {
            path = "assets/models/vm_knife.glb";
        } else if (name == "m9") {
            path = "assets/models/vm_m9.glb";
        } else if (name == "m9_old") {
            path = "assets/models/vm_m9.glb";
        } else if (name == "ak47") {
            path = "assets/models/vm_ak47.glb";
        } else if (name == "ak47_old") {
            path = "assets/models/vm_ak47.glb";
        } else if (name.ends_with(".glb")) {
            path = name;
        } else {
            path = "assets/models/vm_" + name + ".glb";
        }
        maps::SkinnedModel loaded;
        std::string load_error;
        if (!maps::load_skinned_gltf(path, loaded, load_error)) {
            return false;
        }
        viewmodel_asset = std::move(loaded);
        idle_clip = find_clip(viewmodel_asset, "idle");
        walk_clip = find_clip(viewmodel_asset, "walk");
        fire_clip = find_clip(viewmodel_asset, "fire");
        reload_clip = find_clip(viewmodel_asset, "reload");
        viewmodel_clip = idle_clip;
        viewmodel_previous_clip = idle_clip;
        viewmodel_clip_start = now_seconds();
        viewmodel_previous_start = viewmodel_clip_start;
        viewmodel_blend_start = -1.0;
        viewmodel_transform = compute_viewmodel_transform(viewmodel_asset);
        log::info("Viewmodel switched to {} ({} vertices)", path, viewmodel_asset.vertices.size());
        return true;
    };

    maps::SkinnedModel remote_player_asset = maps::make_blockout_player_model();
    const int remote_idle_clip = find_clip(remote_player_asset, "idle");
    const int remote_run_clip = find_clip(remote_player_asset, "run");
    renderer.set_skinned_model(to_render_skinned_model(remote_player_asset));
    log::info("Remote player model: {} vertices, {} joints, {} clips",
              remote_player_asset.vertices.size(), remote_player_asset.joints.size(),
              remote_player_asset.clips.size());
    {
        maps::GeometryMesh rifle_mesh;
        maps::GeometryMesh pistol_mesh;
        std::string weapon_error;
        if (maps::load_gltf_mesh("assets/models/external/ak47_quaternius_cc0.glb", rifle_mesh,
                                 weapon_error)) {
            renderer.set_world_weapon_model(1, to_world_weapon_render_mesh(rifle_mesh, 32.0f));
            log::info("World rifle mesh: {} vertices", rifle_mesh.vertices.size());
        } else {
            log::warn("World rifle unavailable: {}", weapon_error);
        }
        if (maps::load_gltf_mesh("assets/models/external/m9_bayonet_cc0.glb", pistol_mesh,
                                 weapon_error)) {
            renderer.set_world_weapon_model(2, to_world_weapon_render_mesh(pistol_mesh, 24.0f));
            log::info("World pistol mesh: {} vertices", pistol_mesh.vertices.size());
        } else {
            log::warn("World pistol unavailable: {}", weapon_error);
        }
    }

    CombatWorld combat_world;
    combat_world.targets.push_back(make_local_target());
    std::string last_shot_status = "ready";

    double accumulator = 0.0;
    double last_time = now_seconds();
    double title_timer = 0.0;
    int frames_since_title = 0;
    int title_ticks = 0;
    uint64_t sim_tick = 0;
    bool jump_pending = false;
    MovementStep debug_step;
    FrameStats frame_stats;

    log::info("Client started. Simulation rate: {:.0f} Hz.", 1.0 / rules.fixed_dt);

    bool running = true;
    console.register_default_commands();
    console.print("Open-Strike console. Type help, cvarlist or find <text>.");
    console.print("Development mode: sv_cheats defaults to 1.");

    console.register_cvar(
        "sensitivity", std::format("{:.2f}", mouse_sensitivity), "CS2 sensitivity multiplier",
        CvarFlags::archive, [&](std::string_view value) {
            mouse_sensitivity = std::clamp(
                static_cast<float>(std::atof(std::string{value}.c_str())), 0.0001f, 8.0f);
        });
    console.register_cvar(
        "m_yaw", std::format("{:.3f}", mouse_yaw),
        "Horizontal degrees per count before sensitivity", CvarFlags::archive,
        [&](std::string_view value) {
            mouse_yaw =
                std::clamp(static_cast<float>(std::atof(std::string{value}.c_str())), 0.001f, 1.0f);
        });
    console.register_cvar(
        "m_pitch", std::format("{:.3f}", mouse_pitch),
        "Vertical degrees per count before sensitivity", CvarFlags::archive,
        [&](std::string_view value) {
            mouse_pitch =
                std::clamp(static_cast<float>(std::atof(std::string{value}.c_str())), 0.001f, 1.0f);
        });
    console.register_cvar("dpi", std::to_string(mouse_dpi), "Mouse DPI (info only)",
                          CvarFlags::archive, [&](std::string_view value) {
                              mouse_dpi =
                                  std::clamp(std::atoi(std::string{value}.c_str()), 100, 32000);
                          });
    console.register_cvar("mouse_inverty", "0", "Invert vertical mouse look", CvarFlags::archive);
    console.register_cvar("sensitivity_y_scale", "1.0", "Vertical sensitivity multiplier",
                          CvarFlags::archive);
    console.register_cvar("m_rawinput", "1", "Raw relative mouse input (always on)");
    console.register_cvar("m_customaccel", "0", "Mouse acceleration (always off)");

    console.register_cvar("fov", "90", "Horizontal world FOV", CvarFlags::archive);
    console.register_cvar("viewmodel_fov", "60", "Viewmodel FOV (60-68)", CvarFlags::archive);
    console.register_cvar("viewmodel_offset_x", "1", "Viewmodel horizontal offset",
                          CvarFlags::archive);
    console.register_cvar("viewmodel_offset_y", "1", "Viewmodel depth offset", CvarFlags::archive);
    console.register_cvar("viewmodel_offset_z", "-1", "Viewmodel vertical offset",
                          CvarFlags::archive);
    console.register_cvar("cl_prefer_lefthanded", "0", "Prefer left-handed viewmodel",
                          CvarFlags::archive);
    console.register_cvar("cl_righthand", "1", "CS:GO-style right-hand viewmodel",
                          CvarFlags::archive);
    console.register_cvar("r_drawviewmodel", "1", "Draw the first-person viewmodel",
                          CvarFlags::archive);
    console.register_cvar("r_drawhitboxes", "0", "Draw remote-player hitboxes", CvarFlags::archive);
    console.register_cvar("cl_bob", "1", "Enable viewmodel bob", CvarFlags::archive);
    console.register_cvar("cl_bobcycle", "0.98", "Viewmodel bob cycle", CvarFlags::archive);
    console.register_cvar("cl_bobup", "0.5", "Viewmodel bob up fraction", CvarFlags::archive);
    console.register_cvar("cl_bobamt_vert", "0.25", "Vertical bob amount", CvarFlags::archive);
    console.register_cvar("cl_bobamt_lat", "0.4", "Lateral bob amount", CvarFlags::archive);
    console.register_cvar("cl_bob_lower_amt", "21", "Viewmodel lowering when moving",
                          CvarFlags::archive);
    console.register_cvar("viewmodel_presetpos", "1", "Viewmodel preset (1 Desktop, 2 Classic)",
                          CvarFlags::archive);
    console.register_cvar("fps_max", "0", "Frame limit (0 = uncapped)", CvarFlags::archive);
    console.register_cvar("vsync", "0", "Vertical sync (stored setting)", CvarFlags::archive);
    console.register_cvar("r_anti_aliasing", "1",
                          "0 none, 1 CMAA2, 2 2x MSAA, 3 4x MSAA, 4 8x MSAA", CvarFlags::archive);
    console.register_cvar("r_shadow_quality", "3", "0 low, 1 medium, 2 high, 3 ultra",
                          CvarFlags::archive);
    console.register_cvar("r_dynamic_shadows", "2", "0 off, 1 sun only, 2 all", CvarFlags::archive);
    console.register_cvar("r_shadows", "1", "Directional shadow enable", CvarFlags::archive);
    console.register_cvar("r_sun_intensity", "1.15", "Sun intensity", CvarFlags::archive);
    console.register_cvar("r_sun_azimuth", "-128", "Sun azimuth degrees", CvarFlags::archive);
    console.register_cvar("r_sun_elevation", "55", "Sun elevation degrees", CvarFlags::archive);
    console.register_cvar("r_shadow_softness", "1.25", "Shadow PCF softness", CvarFlags::archive);
    console.register_cvar("r_shadow_strength", "0.72", "Shadow strength", CvarFlags::archive);
    console.register_cvar("r_model_texture_detail", "2", "0 low, 1 medium, 2 high",
                          CvarFlags::archive);
    console.register_cvar("r_texture_filtering", "4", "0 bilinear .. 6 anisotropic 16x",
                          CvarFlags::archive);
    console.register_cvar("r_shader_detail", "2", "0 low, 1 medium, 2 high", CvarFlags::archive);
    console.register_cvar("r_particle_detail", "2", "0 low, 1 medium, 2 high", CvarFlags::archive);
    console.register_cvar("r_ambient_occlusion", "0", "0 off, 1 low, 2 medium, 3 high",
                          CvarFlags::archive);
    console.register_cvar("r_hdr", "1", "0 performance, 1 quality", CvarFlags::archive);
    console.register_cvar("r_fsr", "0", "0 off, 1 quality, 2 balanced, 3 performance",
                          CvarFlags::archive);
    console.register_cvar("r_reflex", "1", "0 off, 1 on, 2 on + boost", CvarFlags::archive);
    console.register_cvar("r_boost_player_contrast", "1", "Boost player contrast",
                          CvarFlags::archive);
    console.register_cvar("volume", "1.0", "Master volume (audio backend pending)",
                          CvarFlags::archive);
    console.register_cvar("snd_mute", "0", "Mute all audio", CvarFlags::archive);
    console.register_cvar("snd_musicvolume", "1.0", "Music volume", CvarFlags::archive);
    console.register_cvar("voice_modenable", "1", "Voice chat enabled", CvarFlags::archive);
    console.register_cvar("net_graph", "0", "Network graph (stored setting)", CvarFlags::archive);
    console.register_cvar("cl_crosshairsize", "5", "Crosshair size", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor", "1", "Crosshair colour", CvarFlags::archive);
    console.register_cvar("cl_crosshairgap", "0", "Crosshair gap", CvarFlags::archive);
    console.register_cvar("cl_crosshairthickness", "0.5", "Crosshair thickness",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairstyle", "2", "Crosshair style", CvarFlags::archive);
    console.register_cvar("cl_radar_scale", "1.0", "Radar scale", CvarFlags::archive);
    console.register_cvar("cl_radar_always_centered", "1", "Centre radar on player",
                          CvarFlags::archive);
    console.register_cvar("cl_autowepswitch", "0", "Auto-switch to picked-up weapons",
                          CvarFlags::archive);
    console.register_cvar("cl_use_opens_buy_menu", "1", "E opens the buy menu", CvarFlags::archive);
    console.register_cvar("cl_teamid_overhead_always", "0", "Always show team IDs",
                          CvarFlags::archive);

    const auto add_cvar = [&](std::string name, std::string value, std::string help,
                              CvarFlags flags = CvarFlags::archive) {
        console.register_cvar(std::move(name), std::move(value), std::move(help), flags);
    };
    add_cvar("sv_gravity", "800", "World gravity", CvarFlags::cheat);
    add_cvar("sv_maxspeed", "320", "Maximum run speed", CvarFlags::cheat);
    add_cvar("sv_accelerate", "5.5", "Ground acceleration", CvarFlags::cheat);
    add_cvar("sv_friction", "5.2", "Ground friction", CvarFlags::cheat);
    add_cvar("sv_infinite_ammo", "0", "Infinite ammunition", CvarFlags::cheat);
    add_cvar("sv_showimpacts", "0", "Show bullet impacts", CvarFlags::cheat);
    add_cvar("sv_showlagcompensation", "0", "Show lag-compensation boxes", CvarFlags::cheat);
    add_cvar("sv_grenade_trajectory", "0", "Show grenade trajectories", CvarFlags::cheat);
    add_cvar("host_timescale", "1.0", "Simulation timescale", CvarFlags::cheat);
    add_cvar("mp_freezetime", "15", "Freeze time in seconds");
    add_cvar("mp_roundtime", "1.92", "Round time in minutes");
    add_cvar("mp_buytime", "20", "Buy time in seconds");
    add_cvar("mp_startmoney", "800", "Starting money");
    add_cvar("mp_maxrounds", "24", "Maximum regulation rounds");
    add_cvar("mp_halftime", "1", "Enable halftime");
    add_cvar("mp_overtime_enable", "1", "Enable overtime");
    add_cvar("mp_overtime_maxrounds", "6", "Overtime rounds");
    add_cvar("mp_overtime_startmoney", "10000", "Overtime starting money");
    add_cvar("mp_winlimit", "0", "Win limit (0 = disabled)");
    add_cvar("mp_timelimit", "0", "Time limit in minutes (0 = disabled)");

    console.register_command("quit", "Exit the game",
                             [&](Console& c, const std::vector<std::string>&) {
                                 c.print("Quitting.");
                                 running = false;
                             });
    console.register_command("disconnect", "Disconnect from the current server",
                             [&](Console& c, const std::vector<std::string>&) {
                                 if (network) {
                                     network->close();
                                     network.reset();
                                     c.print("Disconnected.");
                                 } else {
                                     c.print("Not connected.");
                                 }
                             });
    console.register_command(
        "status", "Show local status", [&](Console& c, const std::vector<std::string>&) {
            c.print(std::format("map: {}", has_map ? runtime_map.name : "none"));
            c.print(std::format(
                "player: {}  hp: {:.0f}  sens: {:.2f}  m_yaw: {:.3f}  m_pitch: {:.3f}",
                network ? network->player_id() : 0, network ? network->health() : 100.0f,
                mouse_sensitivity, mouse_yaw, mouse_pitch));
            c.print(std::format("display: {}x{}  sv_cheats: {}", settings_width, settings_height,
                                console.cheats_enabled() ? 1 : 0));
        });
    console.register_command(
        "connect", "Connect to a server: connect IP:PORT",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 2) {
                c.print("usage: connect <ip:port>");
            } else {
                c.print("In-session connect is not wired yet; launch with --connect " + args[1]);
            }
        });
    console.register_command(
        "map", "Load a map: map <path>", [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 2) {
                c.print("usage: map <path>");
            } else {
                c.print("In-session map change is not wired yet; launch with --map " + args[1]);
            }
        });
    console.register_command(
        "mat_setvideomode",
        "mat_setvideomode <width> <height> <0 windowed|1 fullscreen|2 borderless>",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 4) {
                c.print("usage: mat_setvideomode <width> <height> <mode>");
                return;
            }
            const int width = std::clamp(std::atoi(args[1].c_str()), 320, 7680);
            const int height = std::clamp(std::atoi(args[2].c_str()), 240, 4320);
            const int mode = std::atoi(args[3].c_str());
            current_display_mode = mode == 0   ? DisplayMode::windowed
                                   : mode == 1 ? DisplayMode::fullscreen
                                               : DisplayMode::fullscreen_windowed;
            settings_width = width;
            settings_height = height;
            std::string display_error;
            if (!platform.set_display_mode(current_display_mode, width, height, display_error)) {
                c.print("Display change failed: " + display_error);
            } else {
                c.print(std::format("Display {}x{} mode {}", width, height, mode));
            }
        });
    console.register_command("exec", "Execute commands from a file: exec <path>",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (args.size() < 2) {
                                     c.print("usage: exec <path>");
                                     return;
                                 }
                                 std::ifstream file{args[1]};
                                 if (!file) {
                                     c.print("Cannot open " + args[1]);
                                     return;
                                 }
                                 std::string line;
                                 while (std::getline(file, line)) {
                                     (void)c.execute(line);
                                 }
                             });
    console.register_command(
        "key_listboundkeys", "List the active key bindings",
        [&](Console& c, const std::vector<std::string>&) {
            for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
                const auto action = static_cast<InputAction>(i);
                if (action == InputAction::fire) {
                    c.print("Fire = Mouse1 (fixed)");
                    continue;
                }
                c.print(std::format("{} = {}", input_action_name(action),
                                    platform.scancode_name(platform.binding(action))));
            }
        });
    console.register_command("bind", "Key rebinding lives in Settings > Mouse / Keyboard",
                             [](Console& c, const std::vector<std::string>&) {
                                 c.print("Use Esc > Mouse / Keyboard to rebind keys.");
                             });

    console.register_command("viewmodel", "Switch viewmodel: viewmodel knife|m9|ak47|<path>",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (args.size() < 2) {
                                     c.print("usage: viewmodel knife|m9|ak47|<path.glb>");
                                     return;
                                 }
                                 if (switch_viewmodel(args[1])) {
                                     c.print("Viewmodel: " + args[1]);
                                 } else {
                                     c.print("Could not load viewmodel: " + args[1]);
                                 }
                             });

    console.register_command("switchhands", "Toggle left/right viewmodel hand",
                             [&](Console& c, const std::vector<std::string>&) {
                                 const bool left = !c.get_bool("cl_prefer_lefthanded");
                                 (void)c.set_cvar("cl_prefer_lefthanded", left ? "1" : "0");
                                 c.print(left ? "Left-handed viewmodel."
                                              : "Right-handed viewmodel.");
                             });
    console.register_command("switchhandsleft", "Force left-handed viewmodel",
                             [&](Console& c, const std::vector<std::string>&) {
                                 (void)c.set_cvar("cl_prefer_lefthanded", "1");
                                 c.print("Left-handed viewmodel.");
                             });
    console.register_command("switchhandsright", "Force right-handed viewmodel",
                             [&](Console& c, const std::vector<std::string>&) {
                                 (void)c.set_cvar("cl_prefer_lefthanded", "0");
                                 c.print("Right-handed viewmodel.");
                             });

    for (const std::string& command : startup_commands) {
        console.print("] " + command);
        (void)console.execute(command);
    }

    std::string config_error;
    (void)console.exec_file("openstrike.cfg", config_error);

    int frame_count = 0;
    while (running) {
        InputFrame frame;
        if (!platform.poll(frame)) {
            break;
        }
        if (frame.console.pressed) {
            console_open = !console_open;
            console_focus = console_open;
            console_scroll_to_bottom = console_open;
            if (console_open) {
                settings_open = false;
                buy_menu_open = false;
            }
        }
        if (frame.quit) {
            if (console_open) {
                console_open = false;
            } else {
                settings_open = !settings_open;
                if (settings_open) {
                    console_open = false;
                    buy_menu_open = false;
                }
            }
            console_focus = console_open;
        }
        platform.set_relative_mouse(!(settings_open || console_open));
        platform.set_text_input(console_open);
        if (settings_open || console_open) {
            frame = InputFrame{};
        }
        if (audio.valid()) {
            audio.set_master_volume(console.get_float("volume", 1.0f));
            audio.set_muted(console.get_bool("snd_mute", false));
        }

        const float yaw_start = yaw_degrees;
        const LookDelta look = look_delta_from_mouse(frame.mouse_dx, frame.mouse_dy,
                                                     mouse_sensitivity, mouse_yaw, mouse_pitch);
        const float pitch_scale = console.get_float("sensitivity_y_scale", 1.0f);
        const float pitch_delta =
            console.get_bool("mouse_inverty") ? -look.pitch_degrees : look.pitch_degrees;
        yaw_degrees += look.yaw_degrees;
        pitch_degrees = clamp(pitch_degrees + pitch_delta * pitch_scale, -89.0f, 89.0f);
        jump_pending = jump_pending || frame.jump.pressed;

        const double now = now_seconds();
        const double raw_frame_time = now - last_time;
        last_time = now;
        frame_stats.add(raw_frame_time * 1000.0);
        double frame_time = std::min(raw_frame_time, kMaxFrameTime);
        accumulator += frame_time;

        const float yaw_end = yaw_degrees;
        const int pending_ticks = static_cast<int>(accumulator / rules.fixed_dt);
        int tick_in_frame = 0;
        while (accumulator >= rules.fixed_dt) {
            const float yaw_alpha = pending_ticks > 0 ? static_cast<float>(tick_in_frame + 1) /
                                                            static_cast<float>(pending_ticks)
                                                      : 1.0f;
            const float wish_yaw = yaw_start + (yaw_end - yaw_start) * yaw_alpha;
            MovementInput input;
            input.wish_dir = wish_dir_from_input(frame, wish_yaw);
            input.jump = frame.jump.down || jump_pending;
            input.crouch = frame.crouch.down;
            input.walk = frame.walk.down;

            if (network && (network->round_phase() != 2 || !network->alive())) {
                // Freeze time / round end / dead: do not predict movement.
                input = MovementInput{};
            }

            if (network) {
                const net::InputCommand command = network->send_input(input, wish_yaw, now);
                last_client_tick = command.client_tick;
                state = network->predicted_state();
                debug_step.stuck = false;
                debug_step.ground_normal =
                    state.grounded ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 0.0f, 0.0f};
            } else {
                const MovementStep step = movement.step(state, input, world);
                state = step.state;
                debug_step = step;
            }

            jump_pending = false;
            ++tick_in_frame;
            accumulator -= rules.fixed_dt;
            ++sim_tick;
            ++title_ticks;
        }

        if (network) {
            network->receive(now);
            state = network->predicted_state();
            if (!logged_welcome && network->welcome_received()) {
                log::info("Server assigned player {} ({}, hp {:.0f})", network->player_id(),
                          network->team() == 1 ? "T" : "CT", network->health());
                logged_welcome = true;
            }

            if (frame.use.pressed) {
                if (network->team() == 1) {
                    (void)network->send_plant(state.position);
                } else if (network->team() == 2) {
                    (void)network->send_defuse();
                }
            }
            if (frame.buy.pressed) {
                buy_menu_open = !buy_menu_open;
            }
            if (buy_menu_open && frame.buy_rifle.pressed) {
                (void)network->send_buy(0); // rifle
            }
            if (buy_menu_open && frame.buy_armor.pressed) {
                (void)network->send_buy(1); // armor
            }
            if (frame.reload.pressed) {
                (void)network->send_reload();
            }
        }

        // Weapon state, reload and hitscan firing.
        weapon.tick(weapon_state, now);
        if (frame.reload.pressed) {
            if (audio.valid()) {
                audio.play("reload", 0.7f);
            }
            (void)weapon.start_reload(weapon_state, now);
        }
        if (!buy_menu_open && frame.fire.down) {
            const float yaw_rad = yaw_degrees * (kPi / 180.0f);
            const float pitch_rad = pitch_degrees * (kPi / 180.0f);
            const float cp = std::cos(pitch_rad);

            FireContext fire;
            fire.origin = state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)};
            fire.direction = {cp * std::cos(yaw_rad), cp * std::sin(yaw_rad), std::sin(pitch_rad)};
            fire.horizontal_speed = length_2d(state.velocity);
            fire.grounded = state.grounded;
            fire.crouched = state.ducking > 0.5f;
            fire.rng_seed =
                static_cast<uint64_t>(now * 1000.0) ^ (sim_tick * 0x9E3779B97F4A7C15ULL);

            bool shot_fired = false;
            ShotEvent shot;
            if (weapon.try_fire(weapon_state, now, fire, shot)) {
                shot_fired = true;
                viewmodel_fire_until = now + 0.35;
                if (network) {
                    // Server-authoritative hit registration with lag compensation.
                    if (last_client_tick > 0) {
                        network->send_shot(fire.origin, fire.direction, last_client_tick);
                    }
                    last_shot_status = "sent";
                } else {
                    const ResolvedShot hit = resolve_shot(shot, weapon.def(), combat_world);
                    if (hit.hit_target) {
                        last_shot_status =
                            std::format("{} {:.0f}", hit_group_name(hit.group), hit.damage);
                        log::debug("Hit {} with {} for {:.1f} (walls {})", hit.target_id,
                                   hit_group_name(hit.group), hit.damage, hit.walls_penetrated);
                    } else {
                        last_shot_status = "miss";
                    }
                }
            }
            if (shot_fired) {
                if (audio.valid()) {
                    audio.play("gunshot_rifle", 0.85f);
                }
                Vec3 effect_end = fire.origin + fire.direction * 3000.0f;
                Vec3 effect_normal{0.0f, 0.0f, 1.0f};
                float nearest = 3000.0f;
                for (const Aabb& box : world.boxes()) {
                    const RayHit wall_hit = ray_vs_aabb(fire.origin, fire.direction, nearest, box);
                    if (wall_hit.hit && wall_hit.t_enter < nearest) {
                        nearest = wall_hit.t_enter;
                        effect_normal = wall_hit.normal;
                    }
                }
                effect_end = fire.origin + fire.direction * nearest;
                tracers.push_back({fire.origin + fire.direction * 24.0f, effect_end, 0.10f, 0.10f});
                std::uint32_t spark_seed = static_cast<std::uint32_t>(sim_tick * 747796405u) ^
                                           static_cast<std::uint32_t>(tracers.size() * 2891336453u);
                for (int i = 0; i < 8; ++i) {
                    spark_seed = spark_seed * 1664525u + 1013904223u;
                    const float rand_a = static_cast<float>(spark_seed >> 8u) / 16777216.0f - 0.5f;
                    spark_seed = spark_seed * 1664525u + 1013904223u;
                    const float rand_b = static_cast<float>(spark_seed >> 8u) / 16777216.0f - 0.5f;
                    Particle spark;
                    spark.position = effect_end;
                    spark.velocity =
                        effect_normal * (90.0f + std::abs(rand_a) * 160.0f) +
                        Vec3{rand_a * 180.0f, rand_b * 180.0f, std::abs(rand_b) * 120.0f};
                    spark.color = {1.0f, 0.62f - std::abs(rand_a) * 0.2f, 0.18f};
                    spark.life = 0.25f + std::abs(rand_b) * 0.25f;
                    spark.max_life = spark.life;
                    spark.size = 1.2f + std::abs(rand_a) * 1.8f;
                    particles.push_back(spark);
                }
            }
        }

        if (has_skinned_viewmodel) {
            maps::AnimationContext animation_context;
            animation_context.horizontal_speed = length_2d(state.velocity);
            animation_context.vertical_speed = state.velocity.z;
            animation_context.ducking = state.ducking;
            animation_context.grounded = state.grounded;
            animation_context.firing = now < viewmodel_fire_until;
            animation_context.reloading =
                weapon_state.reloading || (network && network->reloading());
            viewmodel_anim.update(animation_context, static_cast<float>(frame_time));
            int wanted = idle_clip;
            switch (viewmodel_anim.state()) {
            case maps::AnimationState::fire:
                wanted = fire_clip;
                break;
            case maps::AnimationState::reload:
                wanted = reload_clip;
                break;
            case maps::AnimationState::walk:
            case maps::AnimationState::run:
            case maps::AnimationState::crouch_walk:
                wanted = walk_clip;
                break;
            case maps::AnimationState::idle:
            case maps::AnimationState::crouch_idle:
            case maps::AnimationState::jump:
            case maps::AnimationState::fall:
            case maps::AnimationState::land:
            case maps::AnimationState::switching:
            case maps::AnimationState::inspect:
            case maps::AnimationState::death:
            case maps::AnimationState::hit:
                wanted = idle_clip;
                break;
            }
            if (wanted < 0) {
                wanted = idle_clip;
            }
            if (wanted != viewmodel_clip) {
                viewmodel_previous_clip = viewmodel_clip;
                viewmodel_previous_start = viewmodel_clip_start;
                viewmodel_clip = wanted;
                viewmodel_clip_start = now;
                viewmodel_blend_start = now;
            }
            maps::GeometryMesh animated;
            constexpr double kViewmodelBlendSeconds = 0.12;
            const float blend =
                viewmodel_blend_start < 0.0
                    ? 1.0f
                    : static_cast<float>(std::clamp(
                          (now - viewmodel_blend_start) / kViewmodelBlendSeconds, 0.0, 1.0));
            if (blend < 1.0f && viewmodel_previous_clip >= 0) {
                maps::sample_skinned_model_blend(
                    viewmodel_asset, viewmodel_previous_clip,
                    static_cast<float>(now - viewmodel_previous_start), viewmodel_clip,
                    static_cast<float>(now - viewmodel_clip_start), blend, animated);
            } else {
                viewmodel_blend_start = -1.0;
                maps::sample_skinned_model(viewmodel_asset, viewmodel_clip,
                                           static_cast<float>(now - viewmodel_clip_start),
                                           animated);
            }
            renderer.set_viewmodel_mesh(to_viewmodel_render_mesh(animated, viewmodel_transform));
        }

        RenderCamera camera;
        camera.position = state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)};
        camera.yaw_degrees = yaw_degrees;
        camera.pitch_degrees = pitch_degrees;
        camera.fov_degrees = std::clamp(console.get_float("fov", 90.0f), 60.0f, 120.0f);
        renderer.set_camera(camera);

        RenderSun sun;
        const float azimuth = console.get_float("r_sun_azimuth", -128.0f) * (kPi / 180.0f);
        const float elevation = console.get_float("r_sun_elevation", 55.0f) * (kPi / 180.0f);
        sun.direction = {std::cos(elevation) * std::cos(azimuth),
                         std::cos(elevation) * std::sin(azimuth), std::sin(elevation)};
        sun.intensity = std::clamp(console.get_float("r_sun_intensity", 1.15f), 0.0f, 4.0f);
        sun.shadow_softness =
            std::clamp(console.get_float("r_shadow_softness", 1.25f), 0.25f, 6.0f);
        sun.shadow_strength = std::clamp(console.get_float("r_shadow_strength", 0.72f), 0.0f, 1.0f);
        sun.shadows_enabled =
            console.get_bool("r_shadows", true) && console.get_int("r_dynamic_shadows", 2) > 0;
        renderer.set_sun(sun);
        renderer.set_shadow_quality(console.get_int("r_shadow_quality", 3));
        const int aa_mode = console.get_int("r_anti_aliasing", 2);
        renderer.set_msaa_samples(aa_mode == 0 ? 1 : (aa_mode == 1 ? 2 : (aa_mode == 2 ? 4 : 8)));
        RenderViewmodel viewmodel_render;
        const bool left_handed =
            console.get_bool("cl_prefer_lefthanded") || !console.get_bool("cl_righthand", true);
        const float offset_x =
            std::clamp(console.get_float("viewmodel_offset_x", 1.0f), -2.0f, 2.5f);
        const float offset_y =
            std::clamp(console.get_float("viewmodel_offset_y", 1.0f), -2.0f, 2.0f);
        const float offset_z =
            std::clamp(console.get_float("viewmodel_offset_z", -1.0f), -2.0f, 2.0f);
        viewmodel_render.fov_degrees =
            std::clamp(console.get_float("viewmodel_fov", 60.0f), 60.0f, 68.0f);
        viewmodel_render.mirrored = left_handed;
        viewmodel_render.position =
            left_handed ? Vec3{-7.0f - offset_x, -7.0f + offset_z, -16.0f - offset_y}
                        : Vec3{7.0f + offset_x, -7.0f + offset_z, -16.0f - offset_y};
        viewmodel_render.scale = 1.0f;

        if (console.get_bool("cl_bob", true) && frame_time > 0.0) {
            const float bob_cycle = std::max(console.get_float("cl_bobcycle", 0.98f), 0.1f);
            const float bob_up = std::clamp(console.get_float("cl_bobup", 0.5f), 0.05f, 0.95f);
            const float bob_vert_amt = console.get_float("cl_bobamt_vert", 0.25f);
            const float bob_lat_amt = console.get_float("cl_bobamt_lat", 0.4f);
            const float lower_amt = console.get_float("cl_bob_lower_amt", 21.0f);

            const float dt = static_cast<float>(frame_time);
            float bob_speed = std::clamp(length_2d(state.velocity), 0.0f, 320.0f);
            const float max_delta = std::max(0.0f, dt * 620.0f);
            bob_speed = std::clamp(bob_speed, viewmodel_bob.last_speed - max_delta,
                                   viewmodel_bob.last_speed + max_delta);
            bob_speed = std::clamp(bob_speed, 0.0f, 320.0f);
            viewmodel_bob.last_speed = bob_speed;
            const float speed_offset = bob_speed / 320.0f;
            viewmodel_bob.time += dt * speed_offset;

            const float cycle_time = (((1000.0f - 150.0f) / 3.5f) * 0.001f) * bob_cycle * 1.25f;
            auto bob_wave = [&](float divisor) {
                float cycle =
                    std::fmod(viewmodel_bob.time, cycle_time * divisor) / (cycle_time * divisor);
                if (cycle < bob_up) {
                    return kPi * cycle / bob_up;
                }
                return kPi + kPi * (cycle - bob_up) / (1.0f - bob_up);
            };
            const float bob_scale = state.grounded ? 0.00625f : 0.00125f;
            float vertical = bob_speed * (bob_scale * bob_vert_amt);
            vertical = vertical * 0.3f + vertical * 0.7f * std::sin(bob_wave(1.0f));
            vertical = std::clamp(vertical - lower_amt * bob_speed * 0.001f, -8.0f, 4.0f);
            float lateral = bob_speed * (bob_scale * bob_lat_amt);
            lateral = lateral * 0.3f + lateral * 0.7f * std::sin(bob_wave(2.0f));
            lateral = std::clamp(lateral, -7.0f, 4.0f);
            viewmodel_bob.vertical = vertical;
            viewmodel_bob.lateral = lateral;

            viewmodel_render.position.x += lateral * 0.2f;
            viewmodel_render.position.y += vertical * 0.1f;
            viewmodel_render.position.z -= vertical * 0.4f;
        }

        if (audio.valid()) {
            const float speed_now = length_2d(state.velocity);
            if (state.grounded && speed_now > 20.0f) {
                footstep_timer -= frame_time;
                if (footstep_timer <= 0.0) {
                    audio.play("footstep", std::clamp(speed_now / 250.0f, 0.25f, 0.75f));
                    footstep_timer = std::clamp(0.52f - speed_now * 0.0011f, 0.22f, 0.52f);
                }
            } else {
                footstep_timer = std::min(footstep_timer, 0.05);
            }
            if (!previous_grounded && state.grounded) {
                audio.play("land", 0.55f);
            }
            previous_grounded = state.grounded;
        }

        renderer.set_viewmodel(viewmodel_render);
        renderer.set_viewmodel_visible(console.get_bool("r_drawviewmodel", true));
        for (Tracer& tracer : tracers) {
            tracer.life -= static_cast<float>(frame_time);
        }
        tracers.erase(std::remove_if(tracers.begin(), tracers.end(),
                                     [](const Tracer& tracer) { return tracer.life <= 0.0f; }),
                      tracers.end());
        for (Particle& particle : particles) {
            particle.life -= static_cast<float>(frame_time);
            particle.position += particle.velocity * static_cast<float>(frame_time);
            particle.velocity.z -= 500.0f * static_cast<float>(frame_time);
        }
        particles.erase(
            std::remove_if(particles.begin(), particles.end(),
                           [](const Particle& particle) { return particle.life <= 0.0f; }),
            particles.end());

        const float camera_yaw = camera.yaw_degrees * (kPi / 180.0f);
        const float camera_pitch = camera.pitch_degrees * (kPi / 180.0f);
        const Vec3 camera_forward{std::cos(camera_pitch) * std::cos(camera_yaw),
                                  std::cos(camera_pitch) * std::sin(camera_yaw),
                                  std::sin(camera_pitch)};
        const Vec3 camera_right = normalized(cross(camera_forward, {0.0f, 0.0f, 1.0f}));
        const Vec3 camera_up = normalized(cross(camera_right, camera_forward));
        RenderMesh effect_mesh;
        for (const Tracer& tracer : tracers) {
            append_tracer(effect_mesh, tracer, camera_forward, camera_right, camera_up);
        }
        for (const Particle& particle : particles) {
            const float fade =
                std::clamp(particle.life / std::max(particle.max_life, 0.001f), 0.0f, 1.0f);
            append_effect_quad(effect_mesh, particle.position, camera_right, camera_up,
                               particle.color * fade, particle.size * (0.5f + fade * 0.5f));
        }
        std::vector<RenderSkinnedPlayer> remote_players;
        if (network && network->clock_synced()) {
            const double render_time = network->estimated_server_time(now);
            const bool draw_hitboxes = console.get_bool("r_drawhitboxes", false);
            for (const net::PlayerSnapshot& player : network->latest_players()) {
                if (player.player_id == network->player_id() || !player.alive) {
                    continue;
                }
                const net::InterpolatedPlayer interpolated =
                    network->interpolator().interpolate_player(player.player_id, render_time);
                if (!interpolated.valid) {
                    continue;
                }
                const Vec3 tint = player.team == 1   ? Vec3{0.95f, 0.55f, 0.15f}
                                  : player.team == 2 ? Vec3{0.20f, 0.55f, 1.0f}
                                                     : Vec3{0.7f, 0.7f, 0.7f};
                RemoteAnimation& animation = remote_anims[player.player_id];
                maps::AnimationContext animation_context;
                animation_context.horizontal_speed = length_2d(interpolated.velocity);
                animation_context.vertical_speed = interpolated.velocity.z;
                animation_context.ducking = interpolated.ducking;
                animation_context.grounded = interpolated.grounded;
                animation.machine.update(animation_context, static_cast<float>(frame_time));
                const bool wants_run =
                    animation.machine.state() == maps::AnimationState::run ||
                    animation.machine.state() == maps::AnimationState::crouch_walk;
                const float target_run_weight = wants_run ? 1.0f : 0.0f;
                animation.run_weight += (target_run_weight - animation.run_weight) *
                                        std::min(1.0f, static_cast<float>(frame_time) * 12.0f);
                const float run_weight = std::clamp(animation.run_weight, 0.0f, 1.0f);
                const auto idle_palette = maps::sample_skin_palette(
                    remote_player_asset, remote_idle_clip, static_cast<float>(now));
                const auto run_palette = maps::sample_skin_palette(
                    remote_player_asset, remote_run_clip, static_cast<float>(now));
                RenderSkinnedPlayer render_player;
                render_player.position = interpolated.position;
                render_player.yaw_degrees = interpolated.yaw_degrees;
                render_player.tint = tint;
                render_player.joints =
                    maps::blend_skin_palettes(idle_palette, run_palette, run_weight);
                const int socket_index = maps::find_joint(remote_player_asset, "weapon_socket");
                if (socket_index >= 0) {
                    const int socket_clip = run_weight > 0.5f ? remote_run_clip : remote_idle_clip;
                    const auto socket_world = maps::sample_bone_world_matrices(
                        remote_player_asset, socket_clip, static_cast<float>(now));
                    if (socket_index < static_cast<int>(socket_world.size())) {
                        glm::mat4 player_model =
                            glm::translate(glm::mat4(1.0f), glm::vec3{interpolated.position.x,
                                                                      interpolated.position.y,
                                                                      interpolated.position.z});
                        player_model =
                            glm::rotate(player_model, glm::radians(interpolated.yaw_degrees),
                                        glm::vec3{0.0f, 0.0f, 1.0f});
                        const glm::mat4 socket =
                            matrix_from_array(socket_world[static_cast<std::size_t>(socket_index)]);
                        const glm::mat4 weapon_local =
                            glm::translate(glm::mat4(1.0f), glm::vec3{10.0f, 0.0f, 0.0f});
                        render_player.weapon_transform =
                            array_from_matrix(player_model * socket * weapon_local);
                        render_player.weapon_slot = player.weapon_slot == 1 ? 1 : 2;
                    }
                }
                remote_players.push_back(std::move(render_player));

                if (draw_hitboxes) {
                    const HitboxSet hitboxes =
                        make_player_hitboxes(interpolated.position, interpolated.ducking);
                    constexpr std::array<Vec3, static_cast<std::size_t>(HitGroup::count)> colors{{
                        {1.0f, 0.20f, 0.18f},
                        {1.0f, 0.82f, 0.22f},
                        {1.0f, 0.48f, 0.16f},
                        {0.30f, 0.95f, 0.42f},
                    }};
                    for (std::size_t group = 0; group < colors.size(); ++group) {
                        append_effect_wire_box(effect_mesh, hitboxes.boxes[group], colors[group],
                                               camera_forward, camera_right);
                    }
                }
            }
        }
        renderer.set_skinned_players(remote_players);
        renderer.set_effect_mesh(effect_mesh);

        if (renderer.ui_available() && renderer.begin_ui_frame()) {
            ui::HudState hud;
            if (network) {
                hud.networked = true;
                hud.health = static_cast<int>(network->health());
                hud.armor = static_cast<int>(network->armor());
                hud.ammo = network->ammo();
                hud.reserve = network->reserve();
                hud.money = network->money();
                hud.round_phase = network->round_phase();
                hud.round_number = network->round_number();
                hud.score_t = network->score_terrorists();
                hud.score_ct = network->score_counter_terrorists();
                hud.alive_t = network->alive_terrorists();
                hud.alive_ct = network->alive_counter_terrorists();
                hud.phase_time_left = network->phase_time_left();
                hud.bomb_planted = network->bomb().planted;
                hud.bomb_timer = network->bomb().timer;
                hud.team = network->team();
                hud.alive = network->alive();
                hud.weapon_slot = network->weapon_slot();
                hud.reloading = network->reloading();
            } else {
                hud.health = 100;
                hud.armor = 0;
                hud.ammo = weapon_state.ammo_in_mag;
                hud.reserve = weapon_state.reserve_ammo;
                hud.money = 800;
                hud.team = 0;
                hud.alive = true;
                hud.weapon_slot = 1;
                hud.reloading = weapon_state.reloading;
            }
            hud.buy_menu_open = buy_menu_open;
            if (!settings_open && !console_open) {
                ui::draw_hud(hud);
                const int style = console.get_int("cl_crosshairstyle", 2);
                if (style != 0) {
                    const ImVec2 display_size = ImGui::GetIO().DisplaySize;
                    const ImVec2 center{display_size.x * 0.5f, display_size.y * 0.5f};
                    const float ui_scale = display_size.y / 1080.0f;
                    const float size =
                        std::clamp(console.get_float("cl_crosshairsize", 5.0f), 1.0f, 20.0f) *
                        ui_scale;
                    const float gap =
                        std::clamp(console.get_float("cl_crosshairgap", 0.0f), -10.0f, 20.0f) *
                        ui_scale;
                    const float thickness =
                        std::max(1.0f, console.get_float("cl_crosshairthickness", 0.5f) * ui_scale);
                    ImU32 color = IM_COL32(80, 255, 120, 230);
                    switch (console.get_int("cl_crosshaircolor", 1)) {
                    case 0:
                        color = IM_COL32(255, 70, 70, 230);
                        break;
                    case 2:
                        color = IM_COL32(255, 220, 60, 230);
                        break;
                    case 3:
                        color = IM_COL32(80, 150, 255, 230);
                        break;
                    case 4:
                        color = IM_COL32(80, 230, 230, 230);
                        break;
                    case 5:
                        color = IM_COL32(255, 90, 220, 230);
                        break;
                    default:
                        break;
                    }
                    ImDrawList* crosshair = ImGui::GetForegroundDrawList();
                    crosshair->AddLine({center.x - gap - size, center.y},
                                       {center.x - gap, center.y}, color, thickness);
                    crosshair->AddLine({center.x + gap, center.y},
                                       {center.x + gap + size, center.y}, color, thickness);
                    crosshair->AddLine({center.x, center.y - gap - size},
                                       {center.x, center.y - gap}, color, thickness);
                    crosshair->AddLine({center.x, center.y + gap},
                                       {center.x, center.y + gap + size}, color, thickness);
                }
            }

            if (settings_open) {
                ImGui::SetNextWindowSize({620.0f, 620.0f}, ImGuiCond_FirstUseEver);
                ImGui::SetNextWindowPos(
                    {ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f},
                    ImGuiCond_FirstUseEver, ImVec2{0.5f, 0.5f});
                ImGui::Begin("Settings", &settings_open, ImGuiWindowFlags_NoCollapse);

                if (ImGui::BeginTabBar("settings_tabs")) {
                    if (ImGui::BeginTabItem("Video")) {
                        int mode = static_cast<int>(current_display_mode);
                        if (ImGui::RadioButton("Windowed", &mode,
                                               static_cast<int>(DisplayMode::windowed))) {
                            current_display_mode = DisplayMode::windowed;
                        }
                        if (ImGui::RadioButton("Fullscreen", &mode,
                                               static_cast<int>(DisplayMode::fullscreen))) {
                            current_display_mode = DisplayMode::fullscreen;
                        }
                        if (ImGui::RadioButton(
                                "Fullscreen Windowed (borderless)", &mode,
                                static_cast<int>(DisplayMode::fullscreen_windowed))) {
                            current_display_mode = DisplayMode::fullscreen_windowed;
                        }
                        settings_width = std::clamp(settings_width, 320, 7680);
                        settings_height = std::clamp(settings_height, 240, 4320);
                        const std::string current_resolution =
                            std::format("{} x {}", settings_width, settings_height);
                        if (ImGui::BeginCombo("Resolution", current_resolution.c_str())) {
                            for (const DisplayResolution& resolution : resolutions) {
                                std::string label =
                                    std::format("{} x {}", resolution.width, resolution.height);
                                if (resolution.refresh_hz > 0) {
                                    label += std::format(" @ {} Hz", resolution.refresh_hz);
                                }
                                const bool selected = settings_width == resolution.width &&
                                                      settings_height == resolution.height;
                                if (ImGui::Selectable(label.c_str(), selected)) {
                                    settings_width = resolution.width;
                                    settings_height = resolution.height;
                                }
                                if (selected) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndCombo();
                        }
                        if (ImGui::Button("Refresh resolution list")) {
                            resolutions = platform.available_resolutions();
                        }
                        if (current_display_mode == DisplayMode::fullscreen_windowed) {
                            ImGui::TextWrapped(
                                "Borderless uses the desktop resolution; width/height "
                                "are used by windowed and exclusive fullscreen.");
                        }
                        if (ImGui::Button("Apply Display")) {
                            std::string display_error;
                            if (!platform.set_display_mode(current_display_mode, settings_width,
                                                           settings_height, display_error)) {
                                log::warn("Display change failed: {}", display_error);
                            }
                        }
                        ImGui::Spacing();
                        bool vsync = console.get_bool("vsync");
                        if (ImGui::Checkbox("VSync (stored, renderer pending)", &vsync)) {
                            (void)console.set_cvar("vsync", vsync ? "1" : "0");
                        }
                        float fov = console.get_float("fov", 90.0f);
                        if (ImGui::SliderFloat("World FOV", &fov, 60.0f, 120.0f, "%.0f")) {
                            (void)console.set_cvar("fov", std::format("{:.1f}", fov));
                        }
                        float fps_max = static_cast<float>(console.get_float("fps_max", 0.0f));
                        if (ImGui::DragFloat("FPS limit (0 = unlimited)", &fps_max, 1.0f, 0.0f,
                                             1000.0f, "%.0f")) {
                            (void)console.set_cvar("fps_max", std::format("{:.0f}", fps_max));
                        }

                        ImGui::Spacing();
                        ImGui::SeparatorText("Advanced Video");
                        int anti_aliasing = console.get_int("r_anti_aliasing", 1);
                        static constexpr const char* aa_modes[] = {"None", "CMAA2", "2x MSAA",
                                                                   "4x MSAA", "8x MSAA"};
                        if (ImGui::Combo("Anti-Aliasing", &anti_aliasing, aa_modes,
                                         static_cast<int>(std::size(aa_modes)))) {
                            (void)console.set_cvar("r_anti_aliasing",
                                                   std::to_string(anti_aliasing));
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("MSAA is applied by the Vulkan renderer; "
                                              "unsupported sample counts fall back safely.");
                        }
                        int shadow_quality = console.get_int("r_shadow_quality", 3);
                        static constexpr const char* shadow_quality_modes[] = {"Low", "Medium",
                                                                               "High", "Ultra"};
                        if (ImGui::Combo("Global Shadow Quality", &shadow_quality,
                                         shadow_quality_modes,
                                         static_cast<int>(std::size(shadow_quality_modes)))) {
                            (void)console.set_cvar("r_shadow_quality",
                                                   std::to_string(shadow_quality));
                        }
                        int dynamic_shadows = console.get_int("r_dynamic_shadows", 2);
                        static constexpr const char* dynamic_shadow_modes[] = {"Off", "Sun Only",
                                                                               "All"};
                        if (ImGui::Combo("Dynamic Shadows", &dynamic_shadows, dynamic_shadow_modes,
                                         static_cast<int>(std::size(dynamic_shadow_modes)))) {
                            (void)console.set_cvar("r_dynamic_shadows",
                                                   std::to_string(dynamic_shadows));
                        }
                        int model_detail = console.get_int("r_model_texture_detail", 2);
                        static constexpr const char* detail_modes[] = {"Low", "Medium", "High"};
                        if (ImGui::Combo("Model / Texture Detail", &model_detail, detail_modes,
                                         static_cast<int>(std::size(detail_modes)))) {
                            (void)console.set_cvar("r_model_texture_detail",
                                                   std::to_string(model_detail));
                        }
                        int filtering = console.get_int("r_texture_filtering", 4);
                        static constexpr const char* filtering_modes[] = {
                            "Bilinear",       "Trilinear",      "Anisotropic 2x",
                            "Anisotropic 4x", "Anisotropic 8x", "Anisotropic 16x"};
                        if (ImGui::Combo("Texture Filtering Mode", &filtering, filtering_modes,
                                         static_cast<int>(std::size(filtering_modes)))) {
                            (void)console.set_cvar("r_texture_filtering",
                                                   std::to_string(filtering));
                        }
                        int shader_detail = console.get_int("r_shader_detail", 2);
                        if (ImGui::Combo("Shader Detail", &shader_detail, detail_modes,
                                         static_cast<int>(std::size(detail_modes)))) {
                            (void)console.set_cvar("r_shader_detail",
                                                   std::to_string(shader_detail));
                        }
                        int particle_detail = console.get_int("r_particle_detail", 2);
                        if (ImGui::Combo("Particle Detail", &particle_detail, detail_modes,
                                         static_cast<int>(std::size(detail_modes)))) {
                            (void)console.set_cvar("r_particle_detail",
                                                   std::to_string(particle_detail));
                        }
                        int ambient_occlusion = console.get_int("r_ambient_occlusion", 0);
                        static constexpr const char* ao_modes[] = {"Off", "Low", "Medium", "High"};
                        if (ImGui::Combo("Ambient Occlusion", &ambient_occlusion, ao_modes,
                                         static_cast<int>(std::size(ao_modes)))) {
                            (void)console.set_cvar("r_ambient_occlusion",
                                                   std::to_string(ambient_occlusion));
                        }
                        int hdr = console.get_int("r_hdr", 1);
                        static constexpr const char* hdr_modes[] = {"Performance", "Quality"};
                        if (ImGui::Combo("High Dynamic Range", &hdr, hdr_modes,
                                         static_cast<int>(std::size(hdr_modes)))) {
                            (void)console.set_cvar("r_hdr", std::to_string(hdr));
                        }
                        int fsr = console.get_int("r_fsr", 0);
                        static constexpr const char* fsr_modes[] = {"Disabled", "Quality",
                                                                    "Balanced", "Performance"};
                        if (ImGui::Combo("FidelityFX Super Resolution", &fsr, fsr_modes,
                                         static_cast<int>(std::size(fsr_modes)))) {
                            (void)console.set_cvar("r_fsr", std::to_string(fsr));
                        }
                        int reflex = console.get_int("r_reflex", 1);
                        static constexpr const char* reflex_modes[] = {"Off", "Enabled",
                                                                       "Enabled + Boost"};
                        if (ImGui::Combo("NVIDIA Reflex Low Latency", &reflex, reflex_modes,
                                         static_cast<int>(std::size(reflex_modes)))) {
                            (void)console.set_cvar("r_reflex", std::to_string(reflex));
                        }
                        bool boost_contrast = console.get_bool("r_boost_player_contrast", true);
                        if (ImGui::Checkbox("Boost Player Contrast", &boost_contrast)) {
                            (void)console.set_cvar("r_boost_player_contrast",
                                                   boost_contrast ? "1" : "0");
                        }
                        bool shadows = console.get_bool("r_shadows", true);
                        if (ImGui::Checkbox("Render Shadows", &shadows)) {
                            (void)console.set_cvar("r_shadows", shadows ? "1" : "0");
                        }

                        if (ImGui::CollapsingHeader("Sun & Shadows")) {
                            float sun_intensity = console.get_float("r_sun_intensity", 1.15f);
                            if (ImGui::SliderFloat("Sun Intensity", &sun_intensity, 0.0f, 4.0f,
                                                   "%.2f")) {
                                (void)console.set_cvar("r_sun_intensity",
                                                       std::format("{:.3f}", sun_intensity));
                            }
                            float sun_azimuth = console.get_float("r_sun_azimuth", -128.0f);
                            if (ImGui::SliderFloat("Sun Azimuth", &sun_azimuth, -180.0f, 180.0f,
                                                   "%.1f deg")) {
                                (void)console.set_cvar("r_sun_azimuth",
                                                       std::format("{:.1f}", sun_azimuth));
                            }
                            float sun_elevation = console.get_float("r_sun_elevation", 55.0f);
                            if (ImGui::SliderFloat("Sun Elevation", &sun_elevation, 5.0f, 89.0f,
                                                   "%.1f deg")) {
                                (void)console.set_cvar("r_sun_elevation",
                                                       std::format("{:.1f}", sun_elevation));
                            }
                            float shadow_softness = console.get_float("r_shadow_softness", 1.25f);
                            if (ImGui::SliderFloat("Shadow Softness", &shadow_softness, 0.25f, 6.0f,
                                                   "%.2f")) {
                                (void)console.set_cvar("r_shadow_softness",
                                                       std::format("{:.2f}", shadow_softness));
                            }
                            float shadow_strength = console.get_float("r_shadow_strength", 0.72f);
                            if (ImGui::SliderFloat("Shadow Strength", &shadow_strength, 0.0f, 1.0f,
                                                   "%.2f")) {
                                (void)console.set_cvar("r_shadow_strength",
                                                       std::format("{:.2f}", shadow_strength));
                            }
                        }

                        if (ImGui::Button("Competitive preset")) {
                            (void)console.set_cvar("r_anti_aliasing", "1");
                            (void)console.set_cvar("r_shadow_quality", "2");
                            (void)console.set_cvar("r_dynamic_shadows", "2");
                            (void)console.set_cvar("r_model_texture_detail", "0");
                            (void)console.set_cvar("r_shader_detail", "0");
                            (void)console.set_cvar("r_particle_detail", "0");
                            (void)console.set_cvar("r_ambient_occlusion", "0");
                            (void)console.set_cvar("r_hdr", "0");
                            (void)console.set_cvar("r_fsr", "0");
                            (void)console.set_cvar("r_reflex", "1");
                            (void)console.set_cvar("r_boost_player_contrast", "1");
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("Cinematic preset")) {
                            (void)console.set_cvar("r_anti_aliasing", "3");
                            (void)console.set_cvar("r_shadow_quality", "3");
                            (void)console.set_cvar("r_dynamic_shadows", "2");
                            (void)console.set_cvar("r_model_texture_detail", "2");
                            (void)console.set_cvar("r_shader_detail", "2");
                            (void)console.set_cvar("r_particle_detail", "2");
                            (void)console.set_cvar("r_ambient_occlusion", "2");
                            (void)console.set_cvar("r_hdr", "1");
                            (void)console.set_cvar("r_fsr", "0");
                            (void)console.set_cvar("r_reflex", "0");
                            (void)console.set_cvar("r_boost_player_contrast", "0");
                        }

                        ImGui::Spacing();
                        ImGui::TextUnformatted("Viewmodel");
                        ImGui::Separator();
                        float vm_fov = console.get_float("viewmodel_fov", 60.0f);
                        if (ImGui::SliderFloat("Viewmodel FOV", &vm_fov, 60.0f, 68.0f, "%.0f")) {
                            (void)console.set_cvar("viewmodel_fov", std::format("{:.1f}", vm_fov));
                        }
                        float vm_x = console.get_float("viewmodel_offset_x", 1.0f);
                        if (ImGui::DragFloat("Offset X (right)", &vm_x, 0.01f, -2.0f, 2.5f,
                                             "%.2f")) {
                            (void)console.set_cvar("viewmodel_offset_x",
                                                   std::format("{:.2f}", vm_x));
                        }
                        float vm_y = console.get_float("viewmodel_offset_y", 1.0f);
                        if (ImGui::DragFloat("Offset Y (forward)", &vm_y, 0.01f, -2.0f, 2.0f,
                                             "%.2f")) {
                            (void)console.set_cvar("viewmodel_offset_y",
                                                   std::format("{:.2f}", vm_y));
                        }
                        float vm_z = console.get_float("viewmodel_offset_z", -1.0f);
                        if (ImGui::DragFloat("Offset Z (up)", &vm_z, 0.01f, -2.0f, 2.0f, "%.2f")) {
                            (void)console.set_cvar("viewmodel_offset_z",
                                                   std::format("{:.2f}", vm_z));
                        }
                        bool left_hand = console.get_bool("cl_prefer_lefthanded");
                        if (ImGui::Checkbox("Left-handed viewmodel", &left_hand)) {
                            (void)console.set_cvar("cl_prefer_lefthanded", left_hand ? "1" : "0");
                        }
                        bool draw_vm = console.get_bool("r_drawviewmodel", true);
                        if (ImGui::Checkbox("Draw viewmodel", &draw_vm)) {
                            (void)console.set_cvar("r_drawviewmodel", draw_vm ? "1" : "0");
                        }
                        bool bob = console.get_bool("cl_bob", true);
                        if (ImGui::Checkbox("Viewmodel bob", &bob)) {
                            (void)console.set_cvar("cl_bob", bob ? "1" : "0");
                        }
                        float bob_cycle = console.get_float("cl_bobcycle", 0.98f);
                        if (ImGui::DragFloat("Bob cycle", &bob_cycle, 0.01f, 0.1f, 2.0f, "%.2f")) {
                            (void)console.set_cvar("cl_bobcycle", std::format("{:.2f}", bob_cycle));
                        }
                        float bob_vert = console.get_float("cl_bobamt_vert", 0.25f);
                        if (ImGui::DragFloat("Bob vertical", &bob_vert, 0.01f, 0.0f, 2.0f,
                                             "%.2f")) {
                            (void)console.set_cvar("cl_bobamt_vert",
                                                   std::format("{:.2f}", bob_vert));
                        }
                        float bob_lat = console.get_float("cl_bobamt_lat", 0.4f);
                        if (ImGui::DragFloat("Bob lateral", &bob_lat, 0.01f, 0.0f, 2.0f, "%.2f")) {
                            (void)console.set_cvar("cl_bobamt_lat", std::format("{:.2f}", bob_lat));
                        }
                        float bob_lower = console.get_float("cl_bob_lower_amt", 21.0f);
                        if (ImGui::DragFloat("Bob lowering", &bob_lower, 1.0f, 0.0f, 30.0f,
                                             "%.0f")) {
                            (void)console.set_cvar("cl_bob_lower_amt",
                                                   std::format("{:.0f}", bob_lower));
                        }
                        if (ImGui::Button("Desktop preset")) {
                            (void)console.set_cvar("viewmodel_fov", "60");
                            (void)console.set_cvar("viewmodel_offset_x", "1");
                            (void)console.set_cvar("viewmodel_offset_y", "1");
                            (void)console.set_cvar("viewmodel_offset_z", "-1");
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("Classic preset")) {
                            (void)console.set_cvar("viewmodel_fov", "68");
                            (void)console.set_cvar("viewmodel_offset_x", "2.5");
                            (void)console.set_cvar("viewmodel_offset_y", "0");
                            (void)console.set_cvar("viewmodel_offset_z", "-1.5");
                        }
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Audio")) {
                        ImGui::TextUnformatted("Audio backend is not connected yet.");
                        float volume = console.get_float("volume", 1.0f);
                        if (ImGui::SliderFloat("Master volume", &volume, 0.0f, 1.0f, "%.2f")) {
                            (void)console.set_cvar("volume", std::format("{:.2f}", volume));
                        }
                        float music = console.get_float("snd_musicvolume", 1.0f);
                        if (ImGui::SliderFloat("Music volume", &music, 0.0f, 1.0f, "%.2f")) {
                            (void)console.set_cvar("snd_musicvolume", std::format("{:.2f}", music));
                        }
                        bool mute = console.get_bool("snd_mute");
                        if (ImGui::Checkbox("Mute all audio", &mute)) {
                            (void)console.set_cvar("snd_mute", mute ? "1" : "0");
                        }
                        bool voice = console.get_bool("voice_modenable");
                        if (ImGui::Checkbox("Voice chat enabled", &voice)) {
                            (void)console.set_cvar("voice_modenable", voice ? "1" : "0");
                        }
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Game")) {
                        bool showfps = console.get_bool("cl_showfps");
                        if (ImGui::Checkbox("Show FPS (cl_showfps 1)", &showfps)) {
                            (void)console.set_cvar("cl_showfps", showfps ? "1" : "0");
                        }
                        bool netgraph = console.get_bool("net_graph");
                        if (ImGui::Checkbox("Network graph (stored)", &netgraph)) {
                            (void)console.set_cvar("net_graph", netgraph ? "1" : "0");
                        }
                        bool cheats = console.get_bool("sv_cheats", true);
                        if (ImGui::Checkbox("sv_cheats (development)", &cheats)) {
                            (void)console.set_cvar("sv_cheats", cheats ? "1" : "0");
                        }
                        float radar = console.get_float("cl_radar_scale", 1.0f);
                        if (ImGui::SliderFloat("Radar scale", &radar, 0.5f, 2.0f, "%.2f")) {
                            (void)console.set_cvar("cl_radar_scale", std::format("{:.2f}", radar));
                        }
                        ImGui::Spacing();
                        ImGui::TextUnformatted("Crosshair (stored; renderer pending)");
                        float size = console.get_float("cl_crosshairsize", 5.0f);
                        if (ImGui::SliderFloat("Size", &size, 0.0f, 20.0f, "%.1f")) {
                            (void)console.set_cvar("cl_crosshairsize", std::format("{:.1f}", size));
                        }
                        float gap = console.get_float("cl_crosshairgap", 0.0f);
                        if (ImGui::SliderFloat("Gap", &gap, -10.0f, 20.0f, "%.1f")) {
                            (void)console.set_cvar("cl_crosshairgap", std::format("{:.1f}", gap));
                        }
                        ImGui::EndTabItem();
                    }
                    if (ImGui::BeginTabItem("Mouse / Keyboard")) {
                        ImGui::TextUnformatted("CS2 mouse law");
                        ImGui::Separator();
                        float sensitivity = console.get_float("sensitivity", 2.5f);
                        if (ImGui::SliderFloat("Sensitivity (CS2 scale)", &sensitivity, 0.0001f,
                                               8.0f, "%.2f", ImGuiSliderFlags_Logarithmic)) {
                            (void)console.set_cvar("sensitivity",
                                                   std::format("{:.4f}", sensitivity));
                        }
                        float yaw = console.get_float("m_yaw", 0.022f);
                        if (ImGui::DragFloat("m_yaw", &yaw, 0.001f, 0.001f, 1.0f, "%.3f")) {
                            (void)console.set_cvar("m_yaw", std::format("{:.3f}", yaw));
                        }
                        float pitch = console.get_float("m_pitch", 0.022f);
                        if (ImGui::DragFloat("m_pitch", &pitch, 0.001f, 0.001f, 1.0f, "%.3f")) {
                            (void)console.set_cvar("m_pitch", std::format("{:.3f}", pitch));
                        }
                        bool invert = console.get_bool("mouse_inverty");
                        if (ImGui::Checkbox("Invert vertical look", &invert)) {
                            (void)console.set_cvar("mouse_inverty", invert ? "1" : "0");
                        }
                        float yscale = console.get_float("sensitivity_y_scale", 1.0f);
                        if (ImGui::SliderFloat("Vertical sensitivity scale", &yscale, 0.1f, 2.0f,
                                               "%.2f")) {
                            (void)console.set_cvar("sensitivity_y_scale",
                                                   std::format("{:.2f}", yscale));
                        }
                        int dpi = console.get_int("dpi", mouse_dpi);
                        if (ImGui::InputInt("Mouse DPI (info only)", &dpi, 100, 400)) {
                            dpi = std::clamp(dpi, 100, 32000);
                            (void)console.set_cvar("dpi", std::to_string(dpi));
                        }
                        const float cm360 =
                            914.4f / (static_cast<float>(std::max(dpi, 100)) *
                                      std::max(sensitivity, 0.0001f) * std::max(yaw, 0.001f));
                        ImGui::Text("Approx. 360 distance: %.2f cm", cm360);
                        ImGui::TextDisabled("Raw relative input. DPI and polling rate are set by "
                                            "your mouse/OS.");
                        ImGui::Spacing();
                        ImGui::Spacing();
                        ImGui::TextUnformatted("Key bindings");
                        ImGui::Separator();
                        if (ImGui::BeginTable("bindings", 2,
                                              ImGuiTableFlags_RowBg |
                                                  ImGuiTableFlags_BordersInnerH)) {
                            ImGui::TableSetupColumn("Action");
                            ImGui::TableSetupColumn("Bound key");
                            ImGui::TableHeadersRow();
                            for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
                                const auto action = static_cast<InputAction>(i);
                                ImGui::TableNextRow();
                                ImGui::TableSetColumnIndex(0);
                                ImGui::TextUnformatted(input_action_name(action));
                                ImGui::TableSetColumnIndex(1);
                                if (action == InputAction::fire) {
                                    ImGui::TextUnformatted("Mouse1 (fixed)");
                                    continue;
                                }
                                const std::string key =
                                    platform.scancode_name(platform.binding(action));
                                if (ImGui::Button((key + "##bind" + std::to_string(i)).c_str())) {
                                    g_binding_action = i;
                                }
                                if (g_binding_action == i) {
                                    ImGui::SameLine();
                                    ImGui::TextColored({1.0f, 0.8f, 0.3f, 1.0f},
                                                       "Press a key (Esc cancels)");
                                }
                            }
                            ImGui::EndTable();
                        }
                        if (g_binding_action >= 0) {
                            ImGui::TextColored({1.0f, 0.8f, 0.3f, 1.0f},
                                               "Waiting for key... Esc cancels the bind.");
                        }
                        if (ImGui::Button("Reset all key bindings")) {
                            platform.reset_bindings();
                            g_binding_action = -1;
                        }
                        ImGui::TextDisabled("Esc settings, grave/backtick console are separate.");
                        ImGui::EndTabItem();
                    }
                    ImGui::EndTabBar();
                }

                ImGui::Spacing();
                ImGui::Separator();
                if (ImGui::Button("Resume")) {
                    settings_open = false;
                }
                ImGui::SameLine();
                if (ImGui::Button("Quit to desktop")) {
                    running = false;
                }
                ImGui::TextDisabled("Esc toggles this menu. Use grave/backtick for console.");
                ImGui::End();
                if (!settings_open) {
                    g_binding_action = -1;
                    platform.set_relative_mouse(true);
                }
            }

            if (console_open) {
                ImGui::SetNextWindowSize({780.0f, 420.0f}, ImGuiCond_FirstUseEver);
                ImGui::SetNextWindowPos({0.0f, 0.0f}, ImGuiCond_FirstUseEver);
                ImGui::Begin("Console", &console_open, ImGuiWindowFlags_NoCollapse);
                ImGui::BeginChild("##console_output", {0.0f, -56.0f}, true,
                                  ImGuiWindowFlags_HorizontalScrollbar);
                for (const std::string& line : console.output()) {
                    ImGui::TextUnformatted(line.c_str());
                }
                if (console_scroll_to_bottom) {
                    ImGui::SetScrollHereY(1.0f);
                    console_scroll_to_bottom = false;
                }
                ImGui::EndChild();

                ImGui::TextDisabled("Drag the title bar to move. Esc or the X closes the console.");
                if (console_focus) {
                    ImGui::SetKeyboardFocusHere();
                }
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputText("##console_input", console_input, sizeof(console_input),
                                     ImGuiInputTextFlags_EnterReturnsTrue)) {
                    const std::string command = console_input;
                    if (!command.empty()) {
                        console.print("] " + command);
                        (void)console.execute(command);
                        console_history.push_back(command);
                        console_history_index = -1;
                    }
                    console_input[0] = '\0';
                    console_scroll_to_bottom = true;
                    console_focus = true;
                }
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && !console_history.empty()) {
                    console_history_index = std::min(console_history_index + 1,
                                                     static_cast<int>(console_history.size()) - 1);
                    const std::string& previous = console_history[static_cast<std::size_t>(
                        console_history.size() - 1 - console_history_index)];
                    std::snprintf(console_input, sizeof(console_input), "%s", previous.c_str());
                }
                if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && console_history_index >= 0) {
                    --console_history_index;
                    if (console_history_index < 0) {
                        console_input[0] = '\0';
                    } else {
                        const std::string& next = console_history[static_cast<std::size_t>(
                            console_history.size() - 1 - console_history_index)];
                        std::snprintf(console_input, sizeof(console_input), "%s", next.c_str());
                    }
                }
                ImGui::End();
                if (!console_open) {
                    platform.set_relative_mouse(true);
                }
            }

            if (console.get_bool("cl_showmovement")) {
                ImGui::SetNextWindowPos({12.0f, 12.0f}, ImGuiCond_Always);
                ImGui::SetNextWindowBgAlpha(0.45f);
                ImGui::Begin("##movement_debug", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
                ImGui::Text("speed %.1f  vz %.1f", length_2d(state.velocity), state.velocity.z);
                ImGui::Text("grounded %s  duck %.2f", state.grounded ? "yes" : "no", state.ducking);
                ImGui::Text("tick %llu  stuck %s", static_cast<unsigned long long>(sim_tick),
                            debug_step.stuck ? "yes" : "no");
                ImGui::Text("ground normal (%.2f, %.2f, %.2f)", debug_step.ground_normal.x,
                            debug_step.ground_normal.y, debug_step.ground_normal.z);
                ImGui::End();
            }

            if (console.get_bool("cl_showfps")) {
                ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x - 12.0f, 12.0f},
                                        ImGuiCond_Always, ImVec2{1.0f, 0.0f});
                ImGui::SetNextWindowBgAlpha(0.35f);
                ImGui::Begin("##fps_counter", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
                ImGui::Text("%.0f FPS  %.2f ms", ImGui::GetIO().Framerate,
                            1000.0f / std::max(ImGui::GetIO().Framerate, 1.0f));
                ImGui::End();
            }
        }

        // Draw the first shader-driven geometry. The clear colour still reflects
        // horizontal speed for quick visual feedback.
        const float speed = length_2d(state.velocity);
        const float tint = std::min(speed / 1000.0f, 1.0f);
        if (!renderer.draw(0.04f + tint * 0.10f, 0.05f, 0.08f)) {
            log::error("Renderer draw failed; exiting.");
            break;
        }

        ++frames_since_title;
        title_timer += frame_time;
        if (title_timer >= kTitleInterval) {
            const double fps = static_cast<double>(frames_since_title) / title_timer;
            const double tps = static_cast<double>(title_ticks) / title_timer;

            std::string match_status = "local";
            if (network) {
                const char* phase = "?";
                switch (network->round_phase()) {
                case 0:
                    phase = "warmup";
                    break;
                case 1:
                    phase = "freeze";
                    break;
                case 2:
                    phase = "live";
                    break;
                case 3:
                    phase = "roundend";
                    break;
                case 4:
                    phase = "halftime";
                    break;
                case 5:
                    phase = "matchend";
                    break;
                default:
                    break;
                }
                const char* team = network->team() == 1   ? "T"
                                   : network->team() == 2 ? "CT"
                                                          : "spec";
                std::string bomb = "";
                if (network->bomb().planted) {
                    bomb = std::format(" bomb{:.0f}s", network->bomb().timer);
                }
                const char* weapon_name = network->weapon_slot() == 1 ? "rifle" : "pistol";
                const std::string buy_hint =
                    buy_menu_open ? " BUY[1 rifle $2700 | 2 armor $650]" : "";
                match_status =
                    std::format("{} r{} {} {}:{} {:.0f}s ${} {} | {} {}/{}{}{}{}", team,
                                network->round_number(), phase, network->score_terrorists(),
                                network->score_counter_terrorists(), network->phase_time_left(),
                                network->money(), network->alive() ? "alive" : "dead", weapon_name,
                                network->ammo(), network->reserve(),
                                network->reloading() ? " R" : "", bomb, buy_hint);
            }

            platform.set_title(std::format(
                "Open-Strike | {} | kbd {} | player {} hp {:.0f} | {} | FPS {:.0f} | "
                "avg {:.2f}ms | p99 {:.2f}ms | 1% low {:.0f} | sim {:.0f}Hz | tick {} | "
                "pos ({:.1f}, {:.1f}, {:.1f}) | speed {:.1f} | grounded {} | "
                "duck {:.2f} | ammo {}/{} | {}",
                renderer.device_name(), platform.keyboard_layout_name(),
                network ? network->player_id() : 0, network ? network->health() : 100.0f,
                match_status, fps, frame_stats.average_ms(), frame_stats.percentile_ms(0.99),
                frame_stats.one_percent_low_fps(), tps, sim_tick, state.position.x,
                state.position.y, state.position.z, speed, state.grounded ? "yes" : "no",
                state.ducking, weapon_state.ammo_in_mag, weapon_state.reserve_ammo,
                last_shot_status));
            title_timer = 0.0;
            frames_since_title = 0;
            title_ticks = 0;
        }

        // Allow Alt+F4 / window close to be handled promptly next iteration.
        if (audio.valid() && frame.jump.pressed) {
            audio.play("jump", 0.45f);
        }
        running = platform.valid();
        ++frame_count;
        if (max_frames > 0 && frame_count >= max_frames) {
            log::info("Smoke frame limit reached ({}).", max_frames);
            running = false;
        }
    }

    std::string config_save_error;
    if (!console.save_config("openstrike.cfg", config_save_error)) {
        log::warn("Could not save config: {}", config_save_error);
    }

    platform.set_relative_mouse(false);
    if (network) {
        network->close();
    }
    audio.shutdown();
    renderer.shutdown();
    platform.destroy();
    log::info("Client exited after {} simulation ticks and {} shots; frames {} "
              "(avg {:.2f} ms, p99 {:.2f} ms, 1% low {:.0f} FPS).",
              sim_tick, weapon_state.shots_fired, frame_stats.count(), frame_stats.average_ms(),
              frame_stats.percentile_ms(0.99), frame_stats.one_percent_low_fps());
    if (network) {
        log::info("Network: player {} | snapshots {} | avg correction {:.2f} | hp {:.0f}",
                  network->player_id(), network->snapshots_received(),
                  network->average_prediction_error(), network->health());
    }
    return 0;
}
