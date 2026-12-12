// Open-Strike client.

#include "engine/console/console.h"
#include "engine/core/clock.h"
#include "engine/core/frame_stats.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/networking/control_server.h"
#include "engine/networking/network_client.h"
#include "engine/networking/udp_socket.h"
#include "engine/platform/platform.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/dropped_weapons.h"
#include "engine/weapons/loadout_pick.h"
#include "engine/weapons/scope.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/bots/bots.h"
#include "game/client/benchmark.h"
#include "game/client/camera_feel.h"
#include "game/client/client_options.h"
#include "game/client/console_window.h"
#include "game/client/effects.h"
#include "game/client/game_audio.h"
#include "game/client/grenades.h"
#include "game/client/loadout.h"
#include "game/client/main_menu.h"
#include "game/client/meshes.h"
#include "game/client/perf_overlay.h"
#include "game/client/settings_screen.h"
#include "game/client/widgets.h"
#include "game/maps/animation_state_machine.h"
#include "game/maps/gltf_loader.h"
#include "game/maps/map_geometry.h"
#include "game/maps/omap.h"
#include "game/maps/player_model.h"
#include "game/maps/ragdoll.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/viewmodel_animator.h"
#include "game/maps/wmap_loader.h"
#include "game/ui/front_end.h"
#include "game/viewmodel/viewmodel_controller.h"
#include "server/simulation/listen_server.h"
#include "server/simulation/server_cfg.h"

#include "game/ui/hud.h"
#include "game/ui/training.h"
#include <cctype>
#include <cmath>

#include "engine/renderer/icons.h"
#include "engine/renderer/material_layers.h"
#include "engine/weapons/weapon_catalog.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace {

using namespace ose::client;

using namespace ose;

constexpr double kMaxFrameTime = 0.1;   // seconds; clamp long stalls
constexpr double kTitleInterval = 0.25; // seconds

[[nodiscard]] bool has_viewmodel_arms(const maps::SkinnedModel& model) {
    const auto has_joint = [&](std::string_view name) {
        return maps::find_joint(model, name) >= 0;
    };
    const auto has_forearm = [&](std::string_view side) {
        return has_joint(std::string{"forearm_"} + std::string{side}) ||
               has_joint(std::string{"lowerarm_"} + std::string{side});
    };
    return has_joint("upperarm_l") && has_forearm("l") && has_joint("hand_l") &&
           has_joint("upperarm_r") && has_forearm("r") && has_joint("hand_r");
}

ose::Platform* g_binding_platform = nullptr;
ose::Console* g_binding_console = nullptr;
int g_binding_action = -1;

void save_bindings_now() {
    if (g_binding_console == nullptr) {
        return;
    }
    std::string error;
    if (!g_binding_console->save_config(error)) {
        ose::log::warn("Could not save key bindings: {}", error);
    }
}

void forward_sdl_event(const void* event) {
    ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event));
    const auto* sdl_event = static_cast<const SDL_Event*>(event);
    if (g_binding_platform != nullptr && g_binding_action >= 0 &&
        sdl_event->type == SDL_EVENT_KEY_DOWN && !sdl_event->key.repeat) {
        if (sdl_event->key.scancode != SDL_SCANCODE_ESCAPE) {
            g_binding_platform->set_binding(static_cast<ose::InputAction>(g_binding_action),
                                            static_cast<int>(sdl_event->key.scancode));
            save_bindings_now();
        }
        g_binding_action = -1;
    }
}

} // namespace

int main(int argc, char** argv) {
    using namespace ose;

    Console console;
    g_binding_console = &console;
    log::set_sink([&console](log::Level level, std::string_view message) {
        ConsoleColor color = ConsoleColor::normal;
        if (level == log::Level::warn) {
            color = ConsoleColor::warning;
        } else if (level == log::Level::error) {
            color = ConsoleColor::error;
        } else if (level == log::Level::trace || level == log::Level::debug) {
            color = ConsoleColor::info;
        }
        console.print(std::string{message}, color);
    });

    const client::ClientOptions options = client::parse_client_options(argc, argv);
    if (options.config_directory && options.config_directory->empty()) {
        log::error("--config-dir requires a directory path");
        return 1;
    }
    if (options.show_help) {
        log::info(
            "usage: openstrike [--frames N] [--connect IP:PORT] [--map PATH] "
            "[--buy-menu] [--width N] [--height N] [--sensitivity reference_VALUE] [--m-yaw N] "
            "[--m-pitch N] [--dpi N] "
            "[--windowed|--fullscreen|--fullscreen-windowed] [--console] [--exec COMMAND] "
            "[--benchmark [--benchmark-warmup N] [--benchmark-out PATH]] "
            "[--screenshot PATH] [--config-dir PATH]");
        return 0;
    }
    // The benchmark is a fixed scene with frozen input so two runs are comparable.
    const bool benchmark_mode = options.benchmark;
    int max_frames = options.max_frames;
    if (benchmark_mode && max_frames == 0) {
        // 20 s at 60 fps after the warm-up when the caller gives no frame budget.
        max_frames = options.benchmark_warmup + 1200;
    } else if (!options.screenshot_path.empty() && max_frames == 0) {
        // Let the swap chain and initial world draw settle for a few frames before capture.
        max_frames = 5;
    }
    int window_width = options.window_width;
    int window_height = options.window_height;
    float mouse_sensitivity = options.mouse_sensitivity;
    float mouse_yaw = options.mouse_yaw;
    float mouse_pitch = options.mouse_pitch;
    int mouse_dpi = options.mouse_dpi;
    DisplayMode initial_display_mode = options.initial_display_mode;
    std::string connect_address = options.connect_address;
    std::string player_name = options.player_name;
    std::string map_path = benchmark_mode && !options.explicit_map ? "assets/maps/render_bench.omap"
                                                                   : options.map_path;
    int control_port = options.control_port;
    std::set<std::string> console_held, console_held_last; // console "+attack" etc.
    DroppedWeapons dropped_weapons;
    bool drop_requested = false;
    bool throw_requested = false; // console/automation `throw` (online: sent on the next frame)
    std::vector<bool>
        bot_was_alive; // per bot, last frame // "drop" console command, handled with the G key
    const bool force_buy_menu = options.force_buy_menu;
    const bool start_console = options.start_console;
    const bool explicit_map = options.explicit_map;
    const std::vector<std::string>& startup_commands = options.startup_commands;

    const bool quick_start =
        !connect_address.empty() || explicit_map || max_frames > 0 || benchmark_mode;
    bool main_menu_open = !quick_start;
    int menu_tab = 0;
    std::array<int, 4> menu_card{};
    int menu_map = 0;
    int settings_category = 3; // opens on Game, like reference
    std::string settings_feedback;
    char menu_address[128]{"127.0.0.1:27015"};
    std::string menu_status;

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

    const bool isolated_config = options.config_directory.has_value();
    const std::filesystem::path config_directory =
        isolated_config ? *options.config_directory : client::user_config_directory();
    if (isolated_config) {
        std::error_code directory_error;
        std::filesystem::create_directories(config_directory, directory_error);
        if (directory_error) {
            log::error("Cannot create config directory {}: {}", config_directory.string(),
                       directory_error.message());
            return 1;
        }
    }
    const std::filesystem::path config_path = config_directory / "openstrike.cfg";
    const std::filesystem::path autoexec_path = config_directory / "autoexec.cfg";
    std::filesystem::path load_config_path = config_path;
    if (!isolated_config) {
        std::error_code config_error;
        const std::filesystem::path legacy_path =
            std::filesystem::current_path() / "openstrike.cfg";
        if (!std::filesystem::exists(config_path, config_error) &&
            std::filesystem::exists(legacy_path, config_error) && legacy_path != config_path) {
            load_config_path = legacy_path;
            log::info("Migrating config from {}", legacy_path.string());
        }
    }
    log::info("User config: {} (autoexec: {})", config_path.string(), autoexec_path.string());

    Renderer renderer;
    std::string renderer_error;
    if (!renderer.init(platform, renderer_error)) {
        log::error("Renderer init failed: {}", renderer_error);
        platform.destroy();
        return 1;
    }
    ImGui::GetIO().ConfigWindowsMoveFromTitleBarOnly = true;
    ImGuiStyle& ui_style = ImGui::GetStyle();
    ui_style.WindowPadding = {18.0f, 18.0f};
    ui_style.FramePadding = {12.0f, 8.0f};
    ui_style.CellPadding = {10.0f, 8.0f};
    ui_style.ItemSpacing = {12.0f, 10.0f};
    ui_style.ItemInnerSpacing = {8.0f, 6.0f};
    ui_style.ScrollbarSize = 13.0f;
    ui_style.GrabMinSize = 12.0f;
    ui_style.WindowRounding = 10.0f;
    ui_style.ChildRounding = 10.0f;
    ui_style.FrameRounding = 8.0f;
    ui_style.PopupRounding = 10.0f;
    ui_style.ScrollbarRounding = 8.0f;
    ui_style.GrabRounding = 6.0f;
    ui_style.TabRounding = 6.0f;
    platform.set_relative_mouse(true);
    log::info("Mouse: sensitivity {:.2f}, m_yaw {:.3f}, m_pitch {:.3f}, raw relative input",
              mouse_sensitivity, mouse_yaw, mouse_pitch);

    MovementRules rules = make_movement_rules();
    rules.fixed_dt = 1.0 / 128.0;
    Movement movement{rules};

    maps::RuntimeMap runtime_map;
    bool has_map = false;
    // Baked visibility, navigation graph and per-chunk bounds (chunk order = renderer order).
    maps::Pvs runtime_pvs;
    int visibility_cell = -2; // -1 is outside the grid
    std::vector<bots::NavNode> runtime_navmesh;
    std::vector<Aabb> chunk_bounds;
    std::string current_map_path;
    Vec3 map_center{};
    float map_radius = 1024.0f;
    CollisionWorld world;
    world.set_walkable_normal_z(rules.walkable_normal_z);
    MovementState state;
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;
    bool nav_dirty = true;

    // Loads a map into collision + renderer. Safe to call mid-session (map changes).
    const auto load_map = [&](const std::string& path) -> bool {
        maps::CompiledMap loaded;
        std::string map_error;
        if (!maps::load_compiled_map(path, loaded, map_error)) {
            log::error("Map load failed: {}", map_error);
            return false;
        }
        if (!maps::build_compiled_collision(loaded, world, map_error)) {
            log::error("Map collision failed: {}", map_error);
            return false;
        }
        runtime_map = std::move(loaded.map);
        runtime_pvs = std::move(loaded.baked.pvs);
        runtime_navmesh = std::move(loaded.baked.navmesh);
        has_map = true;
        current_map_path = path;
        nav_dirty = true;
        log::info("Loaded map '{}' ({} brushes, {} T spawns, {} CT spawns, "
                  "{} bombsites, {} props, {} lights)",
                  runtime_map.name, runtime_map.brushes.size(), runtime_map.terrorist_spawns.size(),
                  runtime_map.counter_terrorist_spawns.size(), runtime_map.bombsites.size(),
                  runtime_map.props.size(), runtime_map.lights.size());
        for (const std::string& issue : maps::validate_runtime_map(runtime_map)) {
            log::warn("Map validation: {}", issue);
        }
        Aabb bounds{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
        for (const maps::MapBrush& brush : runtime_map.brushes) {
            bounds.min = {std::min(bounds.min.x, brush.box.min.x),
                          std::min(bounds.min.y, brush.box.min.y),
                          std::min(bounds.min.z, brush.box.min.z)};
            bounds.max = {std::max(bounds.max.x, brush.box.max.x),
                          std::max(bounds.max.y, brush.box.max.y),
                          std::max(bounds.max.z, brush.box.max.z)};
        }
        if (bounds.min.x <= bounds.max.x) {
            map_center = (bounds.min + bounds.max) * 0.5f;
            map_radius = std::max(256.0f, length_2d(bounds.max - bounds.min) * 0.5f);
        }
        const std::vector<maps::GeometryChunk>& chunks = loaded.chunks;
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
        visibility_cell = -2;
        chunk_bounds.clear();
        for (const maps::GeometryChunk& chunk : chunks) {
            chunk_bounds.push_back(chunk.bounds);
        }
        // runtime_map has taken the compiled lights (loaded.map was moved from above).
        std::vector<RenderLight> render_lights;
        render_lights.reserve(runtime_map.lights.size());
        for (const maps::MapLight& light : runtime_map.lights) {
            RenderLight out;
            out.position = light.position;
            out.color = light.color;
            out.intensity = light.intensity;
            out.radius = light.radius;
            out.spot = light.spot;
            out.dynamic = light.dynamic;
            out.direction = light.direction;
            out.cone_degrees = light.cone_degrees;
            render_lights.push_back(out);
        }
        renderer.set_world_lights(render_lights);
        renderer.set_world_lightmap(loaded.baked.lightmap.width, loaded.baked.lightmap.height,
                                    loaded.baked.lightmap.rgb);
        log::info("World geometry: {} culling chunks", render_chunks.size());
        return true;
    };
    if (!map_path.empty()) {
        // "--map default" = assets/maps/default.omap (same as the console "map").
        if (map_path.find_first_of("/\\") == std::string::npos &&
            !std::filesystem::path(map_path).has_extension()) {
            map_path = "assets/maps/" + map_path + ".omap";
        }
        (void)load_map(map_path);
    }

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
    std::unique_ptr<server::ListenServer> listen;
    const auto stop_listen = [&]() {
        if (listen) {
            listen->stop();
            listen.reset();
        }
    };
    // Assigned after start_network exists. Empty until then; only competitive uses it.
    std::function<bool(std::string&)> host_competitive;
    if (!connect_address.empty()) {
        network = std::make_unique<net::NetworkClient>(
            rules, world, client::parse_endpoint(connect_address), rules.fixed_dt);
        (void)network->set_player_name(player_name);
        network->set_expected_catalog_hash(weapon_catalog_hash());
        network->set_expected_map_hash(collision_fingerprint(world));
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
    bool inventory_open = false;
    bool settings_open = false;
    bool console_open = start_console;
    bool chat_open = false;
    std::string pending_key_up; // key_tap releases a few frames later
    int pending_key_frames = 0;
    bool chat_team = false;
    bool chat_fresh = false;
    std::string chat_text;
    bool console_focus = start_console;
    bool console_scroll_to_bottom = start_console;
    bool console_window_placed = false;
    char console_input[512]{};
    std::vector<std::string> console_history;
    int console_history_index = -1;
    std::string console_last_input;
    int console_suggestion_index = -1;
    std::vector<Tracer> tracers;
    std::vector<Particle> particles;
    DecalBuffer bullet_decals;
    std::vector<MuzzleFlash> muzzle_flashes;
    GrenadeSystem grenades;
    int last_flash_serial = -1;  // online: server flash counter last applied (-1 = none seen)
    int last_damage_serial = -1; // online: server damage counter last seen
    // `rebuy`: purchases made this round, and the previous round's list to repeat.
    std::vector<uint8_t> buys_this_round;
    std::vector<uint8_t> buys_last_round;
    uint8_t buy_round_seen = 0;
    struct ChatDisplay {
        std::string text;
        bool team_only = false;
        double until = 0.0;
    };
    std::vector<ChatDisplay> chat_display;
    std::array<uint16_t, 16> chat_seen{}; // ids already shown (the server repeats lines)
    std::size_t chat_seen_next = 0;
    struct DamageArrowState {
        float world_yaw = 0.0f;
        double until = 0.0;
    };
    std::array<DamageArrowState, 4> damage_arrows{};
    std::size_t next_damage_arrow = 0;
    struct KillFeedDisplay {
        std::string killer;
        std::string victim;
        double expires = 0.0;
    };
    std::vector<KillFeedDisplay> kill_feed;
    std::unordered_map<uint32_t, bool> previous_alive;
    std::unordered_map<uint32_t, std::string> previous_names;
    DisplayMode current_display_mode = platform.display_mode();
    std::vector<DisplayResolution> resolutions = platform.available_resolutions();
    int settings_width = window_width;
    int settings_height = window_height;
    int settings_refresh_hz = 0;

    client::LocalLoadout loadout;
    // HUD feedback: hit markers, damage flash and practice stats.
    double damage_flash_until = 0.0;
    float last_network_health = 100.0f;
    int practice_shots = 0;
    int practice_hits = 0;
    int practice_headshots = 0;

    // Per-weapon models: first-person mesh cached per catalog id, world mesh uploaded to
    // renderer slot id + 1. Lengths are in engine units (inches) by weapon class.
    const auto weapon_length = [](const WeaponDef& def, bool viewmodel) {
        float length = 32.0f;
        switch (def.category) {
        case WeaponCategory::melee:
            length = 12.0f;
            break;
        case WeaponCategory::pistol:
            length = 10.0f;
            break;
        case WeaponCategory::smg:
            length = 22.0f;
            break;
        case WeaponCategory::sniper:
            length = 44.0f;
            break;
        case WeaponCategory::shotgun:
        case WeaponCategory::heavy:
            length = 38.0f;
            break;
        default:
            break;
        }
        return viewmodel ? length * 0.85f : length;
    };
    std::vector<RenderMesh> viewmodel_meshes(weapon_catalog().size());
    std::vector<bool> viewmodel_authored(weapon_catalog().size(), false);
    ose::viewmodel::ViewmodelController viewmodel_controller;
    viewmodel_controller.set_classic_preset();
    // Animated viewmodels: a skinned assets/models/viewmodels/<id>.glb (arms + weapon rig).
    std::vector<maps::SkinnedModel> viewmodel_rigs(weapon_catalog().size());
    std::vector<maps::ViewmodelClips> viewmodel_rig_clips(weapon_catalog().size());
    {
        std::size_t loaded = 0;
        for (std::size_t id = 0; id < weapon_catalog().size(); ++id) {
            const WeaponDef& def = weapon_catalog()[id];
            maps::GeometryMesh source;
            std::string model_error;
            if (def.viewmodel.empty() ||
                !maps::load_gltf_mesh(def.viewmodel, source, model_error)) {
                log::warn("Weapon model for {} unavailable: {}", def.id, model_error);
                continue;
            }
            // Authored first-person rigs (arms + weapon, posed in Blender in view space, metres)
            // take priority over the auto-framed bare weapon.
            maps::GeometryMesh authored;
            std::string authored_error;
            const std::string authored_path = "assets/models/viewmodels/" + def.model + ".glb";
            maps::SkinnedModel rig;
            const bool loaded_rig = maps::load_skinned_gltf(authored_path, rig, authored_error);
            if (loaded_rig && !rig.joints.empty() && has_viewmodel_arms(rig)) {
                maps::configure_viewmodel_grips(rig);
                viewmodel_rig_clips[id] = maps::find_viewmodel_clips(rig, def.id);
                viewmodel_rigs[id] = std::move(rig);
                viewmodel_authored[id] = true;
            } else {
                if (loaded_rig) {
                    authored_error = "viewmodel rig is missing a complete arm and hand chain";
                }
                if (maps::load_gltf_mesh(authored_path, authored, authored_error)) {
                    // This is still the authored first-person mesh, not the character mannequin.
                    viewmodel_meshes[id] = to_authored_viewmodel_render_mesh(authored);
                    viewmodel_authored[id] = true;
                } else {
                    viewmodel_meshes[id] =
                        to_viewmodel_weapon_render_mesh(source, weapon_length(def, true));
                    log::warn("Viewmodel {} unavailable ({}), using weapon-only fallback", def.id,
                              authored_error);
                }
            }
            renderer.set_world_weapon_model(
                static_cast<int>(id) + 1,
                to_world_weapon_render_mesh(source, weapon_length(def, false)));
            ++loaded;
        }
        log::info("Weapon models loaded: {}/{}", loaded, weapon_catalog().size());
    }
    WeaponId shown_viewmodel = kNoWeapon;
    double viewmodel_draw_started = -10.0; // weapon raise animation
    double viewmodel_last_fire = -10.0;    // recoil kick
    double viewmodel_fire_seen = -10.0;    // last shot already sent to the viewmodel animator
    bool viewmodel_was_reloading = false;
    std::string viewmodel_pending_play; // set by the viewmodel_play console command
    CameraShake camera_shake;           // explosions
    float viewmodel_sway_x = 0.0f;      // lags behind mouse look
    float viewmodel_sway_y = 0.0f;
    maps::ViewmodelAnimator viewmodel_animator;
    Vec3 viewmodel_muzzle_local{}; // barrel tip of a static viewmodel, in its mesh space
    // Rigged viewmodels: the gun's own vertices (not arms), posed each frame to find the tip.
    std::vector<RenderSkinnedVertex> viewmodel_weapon_vertices;
    std::vector<std::array<float, 16>> viewmodel_last_palette;
    const auto viewmodel_rig = [&]() -> const maps::SkinnedModel* {
        return shown_viewmodel < viewmodel_rigs.size() && !viewmodel_rigs[shown_viewmodel].empty()
                   ? &viewmodel_rigs[shown_viewmodel]
                   : nullptr;
    };
    const auto sync_viewmodel_team = [&]() {
        viewmodel::Team team = viewmodel_controller.team;
        if (network) {
            if (network->team() == 1) {
                team = viewmodel::Team::t;
            } else if (network->team() == 2) {
                team = viewmodel::Team::ct;
            } else {
                return;
            }
        }
        if (team == viewmodel_controller.team) {
            return;
        }
        viewmodel_controller.set_team(team);
        if (const maps::SkinnedModel* rig = viewmodel_rig()) {
            renderer.set_viewmodel_skinned(to_authored_viewmodel_skinned_model(*rig, team));
        }
    };
    double viewmodel_rig_checked = 0.0;
    std::filesystem::file_time_type viewmodel_rig_stamp{};
    const auto update_viewmodel = [&]() {
        sync_viewmodel_team();
        // Hot reload: re-exporting the held weapon's viewmodel (e.g. from Blender) swaps it in.
        if (const double now = now_seconds();
            now - viewmodel_rig_checked > 1.0 && shown_viewmodel < viewmodel_rigs.size()) {
            viewmodel_rig_checked = now;
            const WeaponId held = shown_viewmodel;
            const std::string path =
                "assets/models/viewmodels/" + weapon_catalog()[held].model + ".glb";
            std::error_code ec;
            const auto stamp = std::filesystem::last_write_time(path, ec);
            if (!ec && viewmodel_rig_stamp != std::filesystem::file_time_type{} &&
                stamp != viewmodel_rig_stamp) {
                maps::SkinnedModel rig;
                std::string reload_error;
                if (maps::load_skinned_gltf(path, rig, reload_error) && !rig.joints.empty() &&
                    has_viewmodel_arms(rig)) {
                    maps::configure_viewmodel_grips(rig);
                    viewmodel_rig_clips[held] =
                        maps::find_viewmodel_clips(rig, weapon_catalog()[held].id);
                    viewmodel_rigs[held] = std::move(rig);
                    shown_viewmodel = kNoWeapon; // re-show below
                    log::info("Reloaded viewmodel {}", path);
                } else {
                    if (reload_error.empty()) {
                        reload_error = "viewmodel rig is missing a complete arm and hand chain";
                    }
                    log::warn("Viewmodel reload failed for {}: {}", path, reload_error);
                }
            }
            if (!ec) {
                viewmodel_rig_stamp = stamp;
            }
        }
        const WeaponId id = loadout.active_id();
        if (id == shown_viewmodel) {
            return;
        }
        if (shown_viewmodel != kNoWeapon) {
            viewmodel_rig_stamp = {}; // different weapon: start watching its file fresh
        }
        shown_viewmodel = id;
        viewmodel_draw_started = now_seconds();
        viewmodel_animator = maps::ViewmodelAnimator{};
        std::vector<Vec3> muzzle_points;
        if (const maps::SkinnedModel* rig = viewmodel_rig()) {
            RenderSkinnedModel skinned =
                to_authored_viewmodel_skinned_model(*rig, viewmodel_controller.team);
            viewmodel_weapon_vertices.clear();
            for (const RenderSkinnedVertex& v : skinned.vertices) {
                const std::size_t strongest = static_cast<std::size_t>(
                    std::max_element(v.weights.begin(), v.weights.end()) - v.weights.begin());
                const std::uint32_t joint = v.joints[strongest];
                const std::string_view name =
                    joint < rig->joints.size() ? std::string_view{rig->joints[joint].name} : "";
                // Arm and finger bones end in _l/_r; everything else belongs to the gun.
                if (!name.ends_with("_l") && !name.ends_with("_r")) {
                    viewmodel_weapon_vertices.push_back(v);
                }
            }
            renderer.set_viewmodel_skinned(skinned);
            viewmodel_animator.play(maps::ViewmodelAction::draw, viewmodel_rig_clips[id], *rig);
        } else {
            renderer.set_viewmodel_skinned({});
            renderer.set_viewmodel_mesh(viewmodel_meshes[id]);
            for (const RenderVertex& v : viewmodel_meshes[id].vertices) {
                muzzle_points.push_back(v.position);
            }
        }
        viewmodel_muzzle_local = viewmodel_muzzle(muzzle_points);
    };
    update_viewmodel();
    struct RemoteAnimation {
        maps::AnimationStateMachine machine;
        maps::RemoteWeaponActivity activity;
        float run_weight = 0.0f;
    };
    std::unordered_map<uint32_t, RemoteAnimation> remote_anims;
    ViewmodelBob viewmodel_bob;

    // Faction character models (slot 0 attackers, 1 defenders). Authored glTF characters are in
    // metres; the procedural blockout is the fallback and is already in inches.
    struct CharacterAsset {
        maps::SkinnedModel model;
        int idle_clip = -1;
        int run_clip = -1;
        int socket = -1;
        float scale = 1.0f;
        std::vector<bool> upper_mask; // bones driven by the upper-body (weapon action) layer
        // walk / run / crouch_walk clips for moving forward, left, back and right.
        std::array<std::array<int, 4>, 3> directional{};
        // Upper-body clips per hold type (rifle, shotgun, sniper, pistol, knife): hold, fire,
        // reload, switching; -1 when the model lacks one.
        std::array<std::array<int, 4>, 5> held{};
        // Clip per maps::AnimationState (falls back to idle when the model lacks one).
        std::array<int, 14> clips{};
    };
    std::array<CharacterAsset, 2> characters;
    for (std::size_t slot = 0; slot < characters.size(); ++slot) {
        CharacterAsset& character = characters[slot];
        // Per-team model if one exists, else the default mannequin (like an engine starter kit).
        std::string path = slot == 0 ? "assets/models/characters/attacker.glb"
                                     : "assets/models/characters/defender.glb";
        if (std::error_code exists_error; !std::filesystem::exists(path, exists_error)) {
            path = "assets/models/characters/default.glb";
        }
        std::string character_error;
        if (maps::load_skinned_gltf(path, character.model, character_error) &&
            character.model.joints.size() <= 64) {
            character.scale = 39.37f;
        } else {
            log::warn("Character {} unavailable ({}), using blockout", path, character_error);
            character.model = maps::make_blockout_player_model();
            character.scale = 1.0f;
        }
        character.idle_clip = find_clip(character.model, "idle");
        character.run_clip = find_clip(character.model, "run");
        character.socket = maps::find_joint(character.model, "weapon_socket");
        character.upper_mask = maps::upper_body_mask(character.model);
        for (std::size_t state_index = 0; state_index < character.clips.size(); ++state_index) {
            const auto anim_state = static_cast<maps::AnimationState>(state_index);
            int clip = find_clip(character.model, maps::animation_state_name(anim_state));
            if (clip < 0 && anim_state == maps::AnimationState::fall) {
                clip = find_clip(character.model, "jump");
            }
            character.clips[state_index] = clip >= 0 ? clip : character.idle_clip;
        }
        constexpr std::array<const char*, 5> kHolds{"rifle", "shotgun", "sniper", "pistol",
                                                    "knife"};
        constexpr std::array<const char*, 4> kHoldClips{"hold_", "fire_", "reload_", "switching_"};
        for (std::size_t h = 0; h < kHolds.size(); ++h) {
            for (std::size_t c = 0; c < kHoldClips.size(); ++c) {
                character.held[h][c] =
                    find_clip(character.model, std::string{kHoldClips[c]} + kHolds[h]);
            }
        }
        constexpr std::array<maps::AnimationState, 3> kGaits{maps::AnimationState::walk,
                                                             maps::AnimationState::run,
                                                             maps::AnimationState::crouch_walk};
        for (std::size_t g = 0; g < kGaits.size(); ++g) {
            const int forward = character.clips[static_cast<std::size_t>(kGaits[g])];
            const std::string base = maps::animation_state_name(kGaits[g]);
            const std::array<std::string, 4> names{base, base + "_left", base + "_back",
                                                   base + "_right"};
            for (std::size_t d = 0; d < names.size(); ++d) {
                const int clip = find_clip(character.model, names[d]);
                character.directional[g][d] = clip >= 0 ? clip : forward;
            }
        }
        renderer.set_skinned_model(to_render_skinned_model(character.model),
                                   static_cast<int>(slot));
        log::info("Character slot {}: {} vertices, {} joints, {} clips", slot,
                  character.model.vertices.size(), character.model.joints.size(),
                  character.model.clips.size());
    }

    // Poses a faction character for one frame: state machine -> clip crossfade -> palette, plus
    // the weapon attached to the hand socket.
    // Death ragdolls, one per animated character (keyed by its state machine).
    std::unordered_map<const maps::AnimationStateMachine*, maps::Ragdoll> ragdolls;
    const auto pose_character = [&](std::size_t slot, maps::AnimationStateMachine& machine,
                                    const maps::AnimationContext& context, float dt,
                                    const Vec3& position, float yaw, WeaponId weapon,
                                    float time_offset) {
        const CharacterAsset& character = characters[slot];
        // Stride matching: play walk/run/crouch_walk at the speed their clips were authored for
        // (reference speeds from gait() in tools/blender/build_defaults.py, in units/s; side and
        // back steps are shorter).
        maps::AnimationContext animation = context;
        animation.facing_yaw_degrees = yaw;
        {
            const float a = machine.move_angle() * (kPi / 180.0f);
            const float along = std::abs(std::cos(a));
            const float across = std::abs(std::sin(a));
            const float direction_scale =
                (along * (std::cos(a) >= 0.0f ? 1.0f : 0.8f) + across * 0.55f) /
                std::max(along + across, 1e-3f);
            const float reference = animation.ducking > 0.5f              ? 59.0f
                                    : animation.horizontal_speed > 160.0f ? 162.0f
                                                                          : 80.0f;
            animation.locomotion_rate = animation.horizontal_speed / (reference * direction_scale);
        }
        machine.update(animation, dt);
        const auto clip_time = [&](maps::AnimationState anim_state, float t) {
            const int clip = character.clips[static_cast<std::size_t>(anim_state)];
            if (clip >= 0 && clip < static_cast<int>(character.model.clips.size())) {
                const float duration =
                    character.model.clips[static_cast<std::size_t>(clip)].duration;
                const bool once = anim_state == maps::AnimationState::death ||
                                  anim_state == maps::AnimationState::land;
                if (once) {
                    t = std::min(t, std::max(0.0f, duration - 0.02f));
                } else {
                    t += time_offset;
                }
            }
            return std::pair{clip, t};
        };
        const auto [clip, time] = clip_time(machine.state(), machine.state_time());
        // Upper body: the weapon type's hold, replaced by its fire/reload/switch clip while one
        // plays (those are authored from the hold, so they take over without a pop). Models
        // without hold clips layer the generic action over the movement clip instead.
        maps::ClipLayer upper;
        const std::array<int, 4>* held = nullptr;
        if (is_valid_weapon(weapon) && machine.state() != maps::AnimationState::death) {
            const WeaponDef& def = weapon_def(weapon);
            const std::size_t kind = def.melee                                ? 4
                                     : def.category == WeaponCategory::pistol ? 3
                                     : def.pellets > 1                        ? 1
                                     : def.zoom_fov > 0.0f                    ? 2
                                                                              : 0;
            held = character.held[kind][0] >= 0 ? &character.held[kind] : nullptr;
        }
        if (machine.upper_weight() > 0.0f) {
            const int action = held == nullptr                                         ? -1
                               : machine.upper_state() == maps::AnimationState::fire   ? (*held)[1]
                               : machine.upper_state() == maps::AnimationState::reload ? (*held)[2]
                                                                                       : (*held)[3];
            if (action >= 0) {
                const float end =
                    character.model.clips[static_cast<std::size_t>(action)].duration - 0.02f;
                upper = {action, std::clamp(machine.upper_time(), 0.0f, std::max(0.0f, end)), 1.0f,
                         &character.upper_mask};
            } else {
                const auto [upper_clip, upper_time] =
                    clip_time(machine.upper_state(), machine.upper_time());
                upper = {upper_clip, upper_time, machine.upper_weight(), &character.upper_mask};
            }
        } else if (held != nullptr) {
            upper = {(*held)[0], 0.0f, 1.0f, &character.upper_mask};
        }
        // A hit knocks the chest back and a little sideways.
        maps::BodyPose body;
        body.pitch_degrees = machine.aim_pitch() + 14.0f * machine.flinch();
        body.twist_degrees = machine.aim_twist() - 8.0f * machine.flinch();
        body.lean_degrees = machine.lean();
        // Plant the feet on stairs/slopes: probe the floor under each foot (model space in,
        // model-space height relative to the character's origin out).
        if (context.grounded && !context.dead && character.scale > 1.0f) {
            const float body_yaw = machine.body_yaw() * (kPi / 180.0f);
            const float c = std::cos(body_yaw);
            const float s = std::sin(body_yaw);
            body.ground = [&, c, s](const std::array<float, 3>& foot) {
                const float lx = foot[0] * character.scale;
                const float ly = -foot[2] * character.scale;
                const float x = position.x + lx * c - ly * s;
                const float y = position.y + lx * s + ly * c;
                return (world.floor_height(x, y, position.z + 24.0f) - position.z) /
                       character.scale;
            };
        }
        // Locomotion blends the two direction clips around the movement angle (0 forward, 90 left,
        // 180 back, 270 right); all directions of a gait share one cycle length.
        const auto sample = [&](maps::AnimationState anim_state, int base_clip, float t,
                                auto&& sampler) {
            const std::array<int, 4>* directions =
                anim_state == maps::AnimationState::walk          ? &character.directional[0]
                : anim_state == maps::AnimationState::run         ? &character.directional[1]
                : anim_state == maps::AnimationState::crouch_walk ? &character.directional[2]
                                                                  : nullptr;
            if (directions == nullptr) {
                // Turning in place: shuffle with the side-step walk (left = index 1, right = 3).
                if (machine.turning() != 0 && (anim_state == maps::AnimationState::idle ||
                                               anim_state == maps::AnimationState::crouch_idle)) {
                    const std::size_t gait = anim_state == maps::AnimationState::idle ? 0 : 2;
                    const int step = character.directional[gait][machine.turning() > 0 ? 1 : 3];
                    return maps::blend_skin_palettes(sampler(base_clip, t), sampler(step, t * 1.5f),
                                                     0.8f);
                }
                return sampler(base_clip, t);
            }
            const float sector = std::fmod(machine.move_angle() + 360.0f, 360.0f) / 90.0f;
            const auto index = static_cast<std::size_t>(sector) % 4;
            const float weight = sector - std::floor(sector);
            const int a = (*directions)[index];
            const int b = (*directions)[(index + 1) % 4];
            auto pose = sampler(a, t);
            return a == b || weight < 0.01f
                       ? pose
                       : maps::blend_skin_palettes(pose, sampler(b, t), weight);
        };
        const auto skin = [&](int c, float t) {
            return maps::sample_skin_palette_layered(character.model, c, t, upper, body);
        };
        std::vector<std::array<float, 16>> palette = sample(machine.state(), clip, time, skin);
        if (machine.blend() < 0.999f) {
            const auto [previous_clip, previous_time] =
                clip_time(machine.previous_state(), machine.previous_time());
            palette = maps::blend_skin_palettes(
                sample(machine.previous_state(), previous_clip, previous_time, skin), palette,
                machine.blend());
        }
        // Death: a ragdoll takes over from the last living pose and falls onto the real floor.
        if (machine.state() == maps::AnimationState::death && character.scale > 1.0f) {
            maps::Ragdoll& ragdoll = ragdolls[&machine];
            const float body_yaw = machine.body_yaw() * (kPi / 180.0f);
            const float c = std::cos(body_yaw);
            const float s = std::sin(body_yaw);
            if (!ragdoll.active()) {
                const auto [previous_clip, previous_time] =
                    clip_time(machine.previous_state(), machine.previous_time());
                const auto living = sample(machine.previous_state(), previous_clip, previous_time,
                                           [&](int c2, float t2) {
                                               return maps::sample_bone_world_matrices_layered(
                                                   character.model, c2, t2, upper, body);
                                           });
                // Falls backwards (away from where it faced), with some sideways variety.
                const float side = std::sin(time_offset * 12.9898f) * 1.2f;
                const float move = std::min(animation.horizontal_speed, 250.0f) / character.scale;
                const float move_angle = machine.move_angle() * (kPi / 180.0f);
                ragdoll.start(
                    character.model, living,
                    {std::cos(move_angle) * move * 0.6f, std::sin(move_angle) * move * 0.6f, 0.0f},
                    {-2.6f, side, 0.6f});
            }
            ragdoll.step(dt, [&](const std::array<float, 3>& p) {
                const float lx = p[0] * character.scale;
                const float ly = p[1] * character.scale;
                const float x = position.x + lx * c - ly * s;
                const float y = position.y + lx * s + ly * c;
                return (world.floor_height(x, y, position.z + p[2] * character.scale + 8.0f) -
                        position.z) /
                       character.scale;
            });
            palette = maps::skin_palette_from_world(character.model, ragdoll.world_matrices());
        } else {
            ragdolls.erase(&machine);
        }
        RenderSkinnedPlayer render_player;
        render_player.position = position;
        render_player.yaw_degrees = machine.body_yaw();
        render_player.tint = character.scale > 1.0f ? Vec3{1.0f, 1.0f, 1.0f}
                             : slot == 1            ? Vec3{0.20f, 0.55f, 1.0f}
                                                    : Vec3{0.95f, 0.55f, 0.15f};
        render_player.model = static_cast<int>(slot);
        render_player.scale = character.scale;
        render_player.joints = std::move(palette);
        if (character.socket >= 0 && is_valid_weapon(weapon) &&
            machine.state() != maps::AnimationState::death) {
            const auto socket_world = sample(machine.state(), clip, time, [&](int c, float t) {
                return maps::sample_bone_world_matrices_layered(character.model, c, t, upper, body);
            });
            if (character.socket < static_cast<int>(socket_world.size())) {
                glm::mat4 player_model =
                    glm::translate(glm::mat4(1.0f), glm::vec3{position.x, position.y, position.z});
                player_model = glm::rotate(player_model, glm::radians(machine.body_yaw()),
                                           glm::vec3{0.0f, 0.0f, 1.0f});
                const glm::mat4 model_scale =
                    glm::scale(glm::mat4(1.0f), glm::vec3{character.scale});
                const glm::mat4 socket =
                    model_scale *
                    matrix_from_array(socket_world[static_cast<std::size_t>(character.socket)]) *
                    glm::inverse(model_scale);
                // Weapons are authored barrel -X, top +Z, grip at the origin. In the aim pose the
                // mannequin's socket frame is X->+Y, Y->-Z, Z->-X (pinned by the
                // MannequinGaitsAndWeaponSocket test), so this fixed turn points the barrel
                // forward, the top up, and puts the grip in the hand.
                const glm::mat4 kWeaponInSocket{{0.0f, 0.0f, 1.0f, 0.0f},
                                                {-1.0f, 0.0f, 0.0f, 0.0f},
                                                {0.0f, -1.0f, 0.0f, 0.0f},
                                                {0.0f, 0.0f, 0.0f, 1.0f}};
                const glm::mat4 weapon_local =
                    character.scale > 1.0f
                        ? kWeaponInSocket
                        : glm::translate(glm::mat4(1.0f), glm::vec3{10.0f, 0.0f, 0.0f});
                render_player.weapon_transform =
                    array_from_matrix(player_model * socket * weapon_local);
                render_player.weapon_slot = static_cast<int>(weapon) + 1;
            }
        }
        return render_player;
    };

    CombatWorld combat_world;
    combat_world.targets.push_back(make_local_target());
    std::string last_shot_status = "ready";

    // --- Offline sessions -------------------------------------------------------------------
    const auto session_name = [](SessionMode mode) {
        switch (mode) {
        case SessionMode::practice:
            return "AIM RANGE";
        case SessionMode::deathmatch:
            return "DEATHMATCH";
        case SessionMode::team_deathmatch:
            return "TEAM DEATHMATCH";
        case SessionMode::duel:
            return "BOT DUEL";
        case SessionMode::freeplay:
            return "FREE ROAM";
        case SessionMode::competitive:
            return "COMPETITIVE";
        case SessionMode::none:
            break;
        }
        return "MENU";
    };
    SessionMode session = SessionMode::none;
    bool practice_mode = false; // offline session with bots (targets or combat)
    bool training_open = false; // aim training panel (T)
    bots::BotManager bot_manager;
    std::vector<bots::Shot> bot_shots;
    std::vector<maps::AnimationStateMachine> bot_animations;
    std::vector<Vec3> pending_noises;
    const Movement base_movement{rules};
    int practice_bot_kills = 0;
    // Aim training stats (aim_botz-style practice).
    double practice_first_shot = 0.0;
    double practice_ttk_sum = 0.0;
    int practice_ttk_count = 0;
    int challenge_goal = 0; // kills to reach; 0 = no challenge
    int challenge_kills = 0;
    double challenge_start = 0.0; // set by the first shot
    double challenge_end = 0.0;
    std::map<int, double> challenge_best;
    int applied_bot_count = -1;
    float local_health = 100.0f;
    float local_armor = 0.0f;
    bool local_alive = true;
    int spec_mode = 0; // 0 first person, 1 free camera, 2 overview
    bool spec_free_ready = false;
    Vec3 spec_free{};
    Vec3 spec_wish{};
    bool scoped = false;
    WeaponId scoped_weapon = kNoWeapon;
    // First input tick that carried the zoom; kNoScopeTick = not scoped (scope_settled is false).
    constexpr uint32_t kNoScopeTick = UINT32_MAX;
    uint32_t scope_start_tick = kNoScopeTick;
    bool was_grounded = true;
    double last_land_time = -1.0;
    double local_respawn_at = 0.0;
    int local_kills = 0;
    int local_deaths = 0;
    bool pause_open = false;
    bool noclip = false;
    Vec3 lobby_anchor{};
    float lobby_yaw = 0.0f;
    float pause_appear = 0.0f;
    const auto session_has_combat = [&]() {
        return session == SessionMode::deathmatch || session == SessionMode::team_deathmatch ||
               session == SessionMode::duel;
    };
    const auto all_spawns = [&]() {
        std::vector<const maps::MapSpawn*> spawns;
        for (const maps::MapSpawn& spawn : runtime_map.terrorist_spawns) {
            spawns.push_back(&spawn);
        }
        for (const maps::MapSpawn& spawn : runtime_map.counter_terrorist_spawns) {
            spawns.push_back(&spawn);
        }
        return spawns;
    };
    const auto place_local_player = [&]() {
        state = MovementState{};
        state.grounded = true;
        if (!has_map) {
            return;
        }
        const maps::MapSpawn* spawn = nullptr;
        if (session == SessionMode::deathmatch || session == SessionMode::duel) {
            // Furthest spawn from the nearest living bot.
            float best = -1.0f;
            for (const maps::MapSpawn* candidate : all_spawns()) {
                float nearest = 1e9f;
                for (const bots::Bot& bot : bot_manager.bots()) {
                    if (bot.alive) {
                        nearest =
                            std::min(nearest, length(bot.move.position - candidate->position));
                    }
                }
                if (nearest > best) {
                    best = nearest;
                    spawn = candidate;
                }
            }
        }
        if (spawn == nullptr) {
            if (!runtime_map.terrorist_spawns.empty()) {
                spawn = &runtime_map.terrorist_spawns.front();
            } else if (!runtime_map.counter_terrorist_spawns.empty()) {
                spawn = &runtime_map.counter_terrorist_spawns.front();
            }
        }
        if (spawn != nullptr) {
            state.position = spawn->position;
            yaw_degrees = spawn->angle;
            pitch_degrees = 0.0f;
        }
    };
    const auto reset_local_player = [&]() {
        place_local_player();
        loadout.reset_defaults(1);
        dropped_weapons.clear();
        local_health = 100.0f;
        local_armor = session_has_combat() ? 100.0f : 0.0f;
        local_alive = true;
    };
    const auto random_bot_weapon = [&](std::size_t index) {
        static const std::array<const char*, 4> pool{"rifle", "glock17", "shotgun", "awp"};
        const auto id = find_weapon(pool[(index * 5 + 3) % pool.size()]);
        return id ? *id : default_pistol(2);
    };
    const auto configure_bots = [&]() {
        bot_manager.clear();
        bot_animations.clear();
        practice_bot_kills = 0;
        practice_shots = 0;
        practice_hits = 0;
        practice_headshots = 0;
        practice_first_shot = 0.0;
        practice_ttk_sum = 0.0;
        practice_ttk_count = 0;
        local_kills = 0;
        local_deaths = 0;
        bot_manager.set_difficulty(
            static_cast<bots::Difficulty>(std::clamp(console.get_int("bot_difficulty", 1), 0, 3)));
        if (session == SessionMode::practice) {
            applied_bot_count = console.get_int("aim_bot_count", 0);
            if (!runtime_map.bot_spawns.empty()) {
                // aim_bot_count limits how many of the map's targets are used (0 = all).
                const int wanted = console.get_int("aim_bot_count", 0);
                applied_bot_count = wanted;
                const std::size_t count =
                    wanted > 0 ? std::min<std::size_t>(static_cast<std::size_t>(wanted),
                                                       runtime_map.bot_spawns.size())
                               : runtime_map.bot_spawns.size();
                for (std::size_t i = 0; i < count; ++i) {
                    const maps::MapBotSpawn& spawn = runtime_map.bot_spawns[i];
                    (void)bot_manager.add_target_bot(spawn.position, spawn.angle,
                                                     spawn.motion == "strafe");
                }
                bot_manager.reset_targets(now_seconds());
            } else {
                const float yaw_rad = yaw_degrees * (kPi / 180.0f);
                const Vec3 forward{std::cos(yaw_rad), std::sin(yaw_rad), 0.0f};
                const Vec3 right{forward.y, -forward.x, 0.0f};
                for (int i = 0; i < 5; ++i) {
                    const float spread = (static_cast<float>(i) - 2.0f) * 36.0f;
                    (void)bot_manager.add_target_bot(state.position + forward * 110.0f +
                                                         right * spread,
                                                     yaw_degrees + 180.0f, true);
                }
            }
        } else if (session_has_combat()) {
            if (nav_dirty) {
                // The baked graph is the same one the runtime build makes; fall back if absent.
                if (runtime_navmesh.empty() || !bot_manager.use_baked_navigation(runtime_navmesh)) {
                    bot_manager.build_navigation(world, base_movement);
                }
                nav_dirty = false;
                log::info("Bot navigation: {} nodes", bot_manager.nav().nodes().size());
            }
            std::vector<Vec3> shared;
            std::vector<float> shared_yaw;
            std::vector<Vec3> team_t;
            std::vector<float> team_t_yaw;
            std::vector<Vec3> team_ct;
            std::vector<float> team_ct_yaw;
            for (const maps::MapSpawn& spawn : runtime_map.terrorist_spawns) {
                team_t.push_back(spawn.position);
                team_t_yaw.push_back(spawn.angle);
            }
            for (const maps::MapSpawn& spawn : runtime_map.counter_terrorist_spawns) {
                team_ct.push_back(spawn.position);
                team_ct_yaw.push_back(spawn.angle);
            }
            shared = team_t;
            shared.insert(shared.end(), team_ct.begin(), team_ct.end());
            shared_yaw = team_t_yaw;
            shared_yaw.insert(shared_yaw.end(), team_ct_yaw.begin(), team_ct_yaw.end());
            bot_manager.set_spawns(0, shared, shared_yaw);
            const bool teams = session == SessionMode::team_deathmatch;
            bot_manager.set_spawns(1, teams ? team_t : std::vector<Vec3>{},
                                   teams ? team_t_yaw : std::vector<float>{});
            bot_manager.set_spawns(2, teams ? team_ct : std::vector<Vec3>{},
                                   teams ? team_ct_yaw : std::vector<float>{});
            bot_manager.set_respawn(true, teams ? 4.0f : 2.5f);
            const auto& names = bots::bot_names();
            if (session == SessionMode::duel) {
                (void)bot_manager.add_combat_bot(names[0], 2, random_bot_weapon(0));
            } else if (teams) {
                for (std::size_t i = 0; i < 4; ++i) {
                    (void)bot_manager.add_combat_bot(names[i], 1, random_bot_weapon(i));
                }
                for (std::size_t i = 0; i < 5; ++i) {
                    (void)bot_manager.add_combat_bot(names[4 + i], 2, random_bot_weapon(4 + i));
                }
            } else {
                // Free-for-all: everyone on team 0 (bots fight each other too).
                const int quota = std::clamp(console.get_int("bot_quota", 7), 1, 24);
                for (int i = 0; i < quota; ++i) {
                    (void)bot_manager.add_combat_bot(
                        names[static_cast<std::size_t>(i) % names.size()], 0,
                        random_bot_weapon(static_cast<std::size_t>(i)));
                }
            }
        }
        bot_animations.assign(bot_manager.bots().size(), maps::AnimationStateMachine(0.15f));
    };
    const auto start_session = [&](SessionMode mode, std::string path) -> bool {
        grenades.clear();
        last_flash_serial = -1;
        last_damage_serial = -1;
        if (network) {
            (void)network->send_disconnect();
            network->close();
            network.reset();
        }
        stop_listen();
        if (path.empty()) {
            path = "assets/maps/default.omap";
        }
        if (path != current_map_path && !load_map(path)) {
            return false;
        }
        session = mode;
        (void)console.set_cvar("sv_airaccelerate", "12", true);
        practice_mode = mode == SessionMode::practice || session_has_combat();
        main_menu_open = false;
        settings_open = false;
        console_open = false;
        buy_menu_open = false;
        training_open = false;
        pause_open = false;
        kill_feed.clear();
        bot_manager.clear();
        bot_animations.clear();
        reset_local_player();
        configure_bots();
        if (mode == SessionMode::competitive) {
            std::string start_error;
            if (!host_competitive || !host_competitive(start_error)) {
                log::error("Competitive: {}", start_error.empty() ? "not ready" : start_error);
                stop_listen();
                session = SessionMode::none;
                main_menu_open = true;
                return false;
            }
        }
        log::info("Session: {} on {}", session_name(mode), runtime_map.name);
        return true;
    };
    const auto start_local = [&](bool bots) {
        (void)start_session(bots ? SessionMode::practice : SessionMode::freeplay, current_map_path);
    };
    const auto leave_to_menu = [&]() {
        grenades.clear();
        last_flash_serial = -1;
        last_damage_serial = -1;
        if (network) {
            (void)network->send_disconnect();
            network->close();
            network.reset();
        }
        stop_listen();
        session = SessionMode::none;
        practice_mode = false;
        bot_manager.clear();
        bot_animations.clear();
        kill_feed.clear();
        movement = base_movement;
        main_menu_open = true;
        pause_open = false;
        settings_open = false;
        buy_menu_open = false;
        training_open = false;
        console_open = false;
        place_local_player();
    };
    // Launching straight into an aim/training map (e.g. --map aim_range) starts practice.
    if (!network && has_map && main_menu_open == false) {
        if (!runtime_map.bot_spawns.empty()) {
            start_local(true);
        } else {
            (void)start_session(SessionMode::freeplay, current_map_path);
        }
        buy_menu_open = force_buy_menu;
        training_open = false;
    }
    const auto start_network = [&](const std::string& address, std::string& error_out) {
        stop_listen();
        if (network) {
            (void)network->send_disconnect();
            network->close();
            network.reset();
        }
        network = std::make_unique<net::NetworkClient>(
            rules, world, client::parse_endpoint(address), rules.fixed_dt);
        (void)network->set_player_name(player_name);
        network->set_expected_catalog_hash(weapon_catalog_hash());
        network->set_expected_map_hash(collision_fingerprint(world));
        if (!network->open(error_out)) {
            network.reset();
            return false;
        }
        logged_welcome = false;
        previous_alive.clear();
        previous_names.clear();
        kill_feed.clear();
        practice_mode = false;
        session = SessionMode::none;
        bot_manager.clear();
        bot_animations.clear();
        movement = base_movement;
        buy_menu_open = false;
        training_open = false;
        main_menu_open = false;
        pause_open = false;
        return true;
    };
    host_competitive = [&](std::string& server_error) {
        server::GameServerConfig server_config;
        const int quota = std::clamp(console.get_int("bot_quota", 7), 2, 10);
        server_config.max_clients = static_cast<uint32_t>(quota) + 1;
        server_config.tick_seconds = static_cast<double>(rules.fixed_dt);
        // mp_freezetime, mp_roundtime, mp_buytime, mp_maxrounds ... as on the dedicated server.
        server_config.match_config =
            server::match_config_from_cvars(console, server_config.match_config);
        server_config.client_timeout_seconds = 10.0;
        server_config.history_ticks =
            static_cast<std::size_t>(std::lround(1.0 / server_config.tick_seconds)) * 2;
        for (const maps::MapSpawn& spawn : runtime_map.terrorist_spawns) {
            server_config.terrorist_spawns.push_back({spawn.position, spawn.angle});
        }
        for (const maps::MapSpawn& spawn : runtime_map.counter_terrorist_spawns) {
            server_config.counter_terrorist_spawns.push_back({spawn.position, spawn.angle});
        }
        if (!server_config.terrorist_spawns.empty()) {
            server_config.terrorist_spawn = server_config.terrorist_spawns.front().position;
        }
        if (!server_config.counter_terrorist_spawns.empty()) {
            server_config.counter_terrorist_spawn =
                server_config.counter_terrorist_spawns.front().position;
        }
        for (const maps::MapZone& site : runtime_map.bombsites) {
            server_config.bombsites.push_back(
                {site.box, site.name.empty() ? site.property : site.name});
        }
        if (!server_config.bombsites.empty()) {
            server_config.bombsite = server_config.bombsites.front().box;
        }
        for (const maps::MapZone& zone : runtime_map.buyzones) {
            std::string team_name = zone.property;
            for (char& character : team_name) {
                character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
            }
            server::BuyZone buyzone;
            buyzone.box = zone.box;
            buyzone.team = team_name == "t" || team_name == "terrorist" || team_name == "terrorists"
                               ? game::Team::terrorists
                           : team_name == "ct" || team_name == "counter-terrorist" ||
                                   team_name == "counter_terrorists"
                               ? game::Team::counter_terrorists
                               : game::Team::none;
            server_config.buyzones.push_back(std::move(buyzone));
        }
        for (const maps::MapBrush& brush : runtime_map.brushes) {
            server_config.combat_walls.push_back(maps::combat_wall(brush));
        }

        listen = std::make_unique<server::ListenServer>(std::move(server_config), rules, world);
        const auto& names = bots::bot_names();
        const int defenders = quota / 2;
        const int attackers = quota - defenders;
        for (int i = 0; i < attackers; ++i) {
            (void)listen->add_bot(game::Team::terrorists,
                                  names[static_cast<std::size_t>(i) % names.size()], true, true);
        }
        for (int i = 0; i < defenders; ++i) {
            (void)listen->add_bot(game::Team::counter_terrorists,
                                  names[static_cast<std::size_t>(attackers + i) % names.size()],
                                  true, true);
        }
        if (!listen->start(server_error)) {
            listen.reset();
            return false;
        }
        network = std::make_unique<net::NetworkClient>(
            rules, world, client::parse_endpoint("127.0.0.1:" + std::to_string(listen->port())),
            rules.fixed_dt);
        (void)network->set_player_name(player_name);
        network->set_expected_catalog_hash(weapon_catalog_hash());
        network->set_expected_map_hash(collision_fingerprint(world));
        if (!network->open(server_error)) {
            network.reset();
            stop_listen();
            return false;
        }
        logged_welcome = false;
        previous_alive.clear();
        previous_names.clear();
        kill_feed.clear();
        practice_mode = false;
        bot_manager.clear();
        bot_animations.clear();
        movement = base_movement;
        session = SessionMode::competitive;
        return true;
    };

    double accumulator = 0.0;
    double last_time = now_seconds();
    double title_timer = 0.0;
    int frames_since_title = 0;
    int title_ticks = 0;
    float smoothed_fps = -1.0f;
    int showfps_low = -1;
    int showfps_high = -1;
    uint64_t sim_tick = 0;
    bool jump_pending = false;
    MovementStep debug_step;
    FrameStats frame_stats;
    FrameStats cpu_stats;
    FrameStats gpu_stats;
    BenchmarkRun benchmark_run(options.benchmark_warmup,
                               benchmark_mode ? static_cast<std::size_t>(std::max(
                                                    0, max_frames - options.benchmark_warmup))
                                              : 0);

    log::info("Client started. Simulation rate: {:.0f} Hz.", 1.0 / rules.fixed_dt);

    bool running = true;
    console.set_config_path(config_path.string());
    console.register_default_commands();
    console.print("Open-Strike console. Type help, cvarlist or find <text>.", ConsoleColor::info);

    console.register_cvar(
        "sensitivity", std::format("{:.2f}", mouse_sensitivity), "reference sensitivity multiplier",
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

    // reference locks the world FOV at 90 for players; changing it is a cheat (fov_cs_debug there).
    console.register_cvar("fov", "90",
                          "World FOV: horizontal degrees on 4:3, wider screens see more (cheat)",
                          CvarFlags::cheat, {}, CvarRange{true, 60.0f, true, 120.0f});
    console.register_cvar(
        "view_recoil_tracking", "0.45",
        "How much of the recoil the view follows (rest lands above the crosshair)",
        CvarFlags::cheat, {}, CvarRange{true, 0.0f, true, 1.0f});
    console.register_cvar("zoom_sensitivity_ratio", "1.0",
                          "Scoped mouse sensitivity multiplier (reference default 1.0)",
                          CvarFlags::archive, {}, CvarRange{true, 0.001f, true, 10.0f});
    // reference defaults and player ranges (no sv_cheats needed): fov 54-68, x -2.5..2.5, y/z
    // -2..2.
    console.register_cvar("viewmodel_fov", "60", "Viewmodel FOV (54-68, same 4:3 rule as fov)",
                          CvarFlags::archive, {}, CvarRange{true, 54.0f, true, 68.0f});
    console.register_cvar("viewmodel_offset_x", "1", "Viewmodel offset right (-2.5..2.5)",
                          CvarFlags::archive, {}, CvarRange{true, -2.5f, true, 2.5f});
    console.register_cvar("viewmodel_offset_y", "1", "Viewmodel offset forward (-2..2)",
                          CvarFlags::archive, {}, CvarRange{true, -2.0f, true, 2.0f});
    console.register_cvar("viewmodel_offset_z", "-1", "Viewmodel offset up (-2..2)",
                          CvarFlags::archive, {}, CvarRange{true, -2.0f, true, 2.0f});
    console.register_cvar("viewmodel_rot_x", "0", "Viewmodel X rotation", CvarFlags::archive);
    console.register_cvar("viewmodel_rot_y", "0", "Viewmodel Y rotation", CvarFlags::archive);
    console.register_cvar("viewmodel_rot_z", "0", "Viewmodel Z rotation", CvarFlags::archive);
    console.register_cvar("viewmodel_scale", "1.0", "Viewmodel scale", CvarFlags::archive);
    console.register_cvar("viewmodel_anim_rate", "1",
                          "Viewmodel animation playback speed (preview only, 0.05-2)");
    // One setting under both names (reference cl_prefer_lefthanded, the reference game
    // cl_righthand); right-handed by default. Each keeps the other in step so a saved config can
    // never disagree.
    const auto truthy = [](std::string_view v) { return std::atof(std::string{v}.c_str()) != 0.0; };
    console.register_cvar("cl_prefer_lefthanded", "0", "Left-handed viewmodel (0 = right hand)",
                          CvarFlags::archive, [&, truthy](std::string_view value) {
                              const bool right = !truthy(value);
                              if (console.get_bool("cl_righthand", true) != right) {
                                  (void)console.set_cvar("cl_righthand", right ? "1" : "0");
                              }
                          });
    console.register_cvar("cl_righthand", "1", "Right-handed viewmodel (the reference game name)",
                          CvarFlags::archive, [&, truthy](std::string_view value) {
                              const bool left = !truthy(value);
                              if (console.get_bool("cl_prefer_lefthanded", false) != left) {
                                  (void)console.set_cvar("cl_prefer_lefthanded", left ? "1" : "0");
                              }
                          });
    console.register_cvar("r_drawviewmodel", "1", "Draw the first-person viewmodel",
                          CvarFlags::archive);
    console.register_cvar("r_drawhitboxes", "0", "Draw remote-player hitboxes", CvarFlags::archive);
    console.register_cvar("cl_bob", "1", "Enable viewmodel bob", CvarFlags::archive);
    console.register_cvar("cl_bobcycle", "0.98", "Viewmodel bob cycle", CvarFlags::archive);
    console.register_cvar("cl_bobup", "0.5", "Viewmodel bob up fraction", CvarFlags::archive);
    console.register_cvar("cl_bobamt_vert", "0.25", "Vertical bob amount", CvarFlags::archive);
    console.register_cvar("cl_bobamt_lat", "0.4", "Lateral bob amount", CvarFlags::archive);
    console.register_cvar("cl_viewmodel_shift_left_amt", "1.5",
                          "How far the viewmodel slides left as accuracy recovers",
                          CvarFlags::archive);
    console.register_cvar("cl_viewmodel_shift_right_amt", "0.75",
                          "How far the viewmodel slides right as accuracy drops",
                          CvarFlags::archive);
    console.register_cvar("cl_bob_lower_amt", "21", "Viewmodel lowering when moving",
                          CvarFlags::archive);
    // Not archived: the offsets it writes are, so a saved custom setup is never overwritten.
    console.register_cvar(
        "viewmodel_presetpos", "1", "Viewmodel preset (1 Desktop, 2 Couch, 3 Classic)",
        CvarFlags::none,
        [&](std::string_view value) {
            struct Preset {
                const char* fov;
                const char* x;
                const char* y;
                const char* z;
            };
            constexpr std::array<Preset, 3> kPresets{
                {{"60", "1", "1", "-1"}, {"54", "0", "0", "-1.5"}, {"68", "2.5", "0", "-1.5"}}};
            const int index = std::clamp(std::atoi(std::string{value}.c_str()), 1, 3) - 1;
            const Preset& preset = kPresets[static_cast<std::size_t>(index)];
            (void)console.set_cvar("viewmodel_fov", preset.fov);
            (void)console.set_cvar("viewmodel_offset_x", preset.x);
            (void)console.set_cvar("viewmodel_offset_y", preset.y);
            (void)console.set_cvar("viewmodel_offset_z", preset.z);
        },
        CvarRange{true, 1.0f, true, 3.0f});
    console.register_cvar("fps_max", "400", "Frame limit (0 = uncapped, max 1000)",
                          CvarFlags::archive | CvarFlags::not_connected, {},
                          CvarRange{true, 0.0f, true, 1000.0f});
    console.register_cvar("fps_max_ui", "60", "Menu/UI frame limit (capped at 240)",
                          CvarFlags::archive, {}, CvarRange{true, 0.0f, true, 1000.0f});
    console.register_cvar("vsync", "0", "Vertical sync", CvarFlags::archive);
    console.register_cvar("r_player_contrast", "1", "Boost player contrast: 0 off, 1 on",
                          CvarFlags::archive);
    console.register_cvar("r_vrr", "0",
                          "G-Sync / FreeSync. VSync off still presents with tearing so the "
                          "frame rate can pass the refresh rate",
                          CvarFlags::archive);
    console.register_cvar("r_low_latency", "1",
                          "0 off (3 queued frames), 1 one queued frame, 2 one frame plus high "
                          "GPU priority",
                          CvarFlags::archive);
    console.register_cvar("r_anti_aliasing", "1", "0 none, 1 2x MSAA, 2 4x MSAA, 3 8x MSAA",
                          CvarFlags::archive);
    console.register_cvar("r_shadow_quality", "2", "0 low, 1 medium, 2 high, 3 ultra",
                          CvarFlags::archive);
    console.register_cvar("r_dynamic_shadows", "1", "Dynamic shadows: 0 off, 1 all",
                          CvarFlags::archive);
    console.register_cvar("r_shadows", "1", "Directional shadow enable", CvarFlags::archive);
    console.register_cvar("r_sun_intensity", "1.15", "Sun intensity", CvarFlags::archive);
    console.register_cvar("r_sun_azimuth", "-128", "Sun azimuth degrees", CvarFlags::archive);
    console.register_cvar("r_sun_elevation", "55", "Sun elevation degrees", CvarFlags::archive);
    console.register_cvar("r_shadow_softness", "1.25", "Shadow PCF softness", CvarFlags::archive);
    console.register_cvar("r_shadow_strength", "0.72", "Shadow strength", CvarFlags::archive);
    console.register_cvar("r_texture_filtering", "4",
                          "0 bilinear, 1 trilinear, 2-5 anisotropic 2x/4x/8x/16x",
                          CvarFlags::archive);
    console.register_cvar("r_particle_detail", "2", "0 low, 1 medium, 2 high", CvarFlags::archive);
    console.register_cvar("r_model_detail", "2", "Texture detail: 0 low, 1 medium, 2 high",
                          CvarFlags::archive);
    console.register_cvar("r_shader_detail", "1", "0 low, 1 high (image-based specular)",
                          CvarFlags::archive);
    console.register_cvar("r_ambient_occlusion", "2", "0 off, 1 medium, 2 high",
                          CvarFlags::archive);
    console.register_cvar("r_parallax", "0", "Parallax from the normal map: 0 off, 1 on",
                          CvarFlags::archive);
    console.register_cvar("r_hdr", "1", "0 performance, 1 quality", CvarFlags::archive);
    console.register_cvar("r_exposure", "2.3", "ACES exposure applied in the post tone-map",
                          CvarFlags::archive, {}, CvarRange{true, 0.1f, true, 8.0f});
    console.register_cvar("r_perf_overlay", "0",
                          "Performance overlay: 0 off, 1 CPU/GPU times, 2 adds passes, draws and "
                          "texture memory");
    console.register_cvar("r_hero_textures", "1",
                          "1024 px hero material layers for listed sources: 0 off, 1 on",
                          CvarFlags::archive, {}, CvarRange{true, 0, true, 1});
    console.register_cvar("r_hero_budget_mb", "64", "Hero texture memory cap in MiB (0-512)",
                          CvarFlags::archive, {}, CvarRange{true, 0, true, 512});
    console.register_cvar("r_fsr", "0",
                          "0 native, 1 ultra quality, 2 quality, 3 balanced, 4 performance",
                          CvarFlags::archive);
    console.register_cvar("volume", "1.0", "Master volume", CvarFlags::archive);
    console.register_cvar("snd_mute", "0", "Mute all audio", CvarFlags::archive);
    GameAudio game_audio;
    game_audio.init();
    double next_bomb_beep = 0.0;
    console.register_cvar("net_graph", "0",
                          "Network readout at the bottom of the screen (0 off, 1 on)",
                          CvarFlags::archive);
    console.register_cvar("net_graphpos", "1",
                          "Net graph place: 0 left, 1 right, 2 center, 3+ pixels from the left",
                          CvarFlags::archive);
    console.register_cvar("net_graphheight", "64",
                          "Pixels from the bottom of the screen to the bottom of the net graph",
                          CvarFlags::archive);
    // reference names are the real settings. The underscored names are old Open-Strike spellings
    // kept hidden so existing configs still load; they are moved to the reference names after
    // loading.
    console.register_cvar("cl_crosshairsize", "5", "Crosshair line length", CvarFlags::archive);
    console.register_cvar("cl_crosshairgap", "0", "Crosshair gap", CvarFlags::archive);
    console.register_cvar("cl_crosshairthickness", "0.5", "Crosshair thickness",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshair_length", "5", "Old name of cl_crosshairsize",
                          CvarFlags::hidden);
    console.register_cvar("cl_crosshair_gap", "0", "Old name of cl_crosshairgap",
                          CvarFlags::hidden);
    console.register_cvar("cl_crosshair_thickness", "0.5", "Old name of cl_crosshairthickness",
                          CvarFlags::hidden);
    console.register_cvar("cl_crosshaircolor_a", "200", "Old name of cl_crosshairalpha",
                          CvarFlags::hidden);
    console.register_cvar("hud_scaling", "1.0", "HUD scale", CvarFlags::archive, {},
                          CvarRange{true, 0.5f, true, 1.5f});
    console.register_cvar("r_drawtracers_firstperson", "1", "Draw first-person tracers",
                          CvarFlags::archive);
    console.register_cvar(
        "r_decals", "256", "Maximum bullet holes kept in the world (0 = none)", CvarFlags::archive,
        [&](std::string_view value) {
            bullet_decals.set_capacity(static_cast<std::size_t>(
                std::clamp(std::atoi(std::string{value}.c_str()), 0, 4096)));
        },
        CvarRange{true, 0.0f, true, 4096.0f});
    console.register_cvar("r_muzzleflash", "1", "Draw muzzle flashes", CvarFlags::archive);
    console.register_command(
        "r_cleardecals", "Remove every bullet hole",
        [&](Console&, const std::vector<std::string>&) { bullet_decals.clear(); });
    const auto print_report = [](Console& c, const std::string& text) {
        std::size_t start = 0;
        while (start < text.size()) {
            const std::size_t end = text.find('\n', start);
            const std::string line =
                text.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!line.empty()) {
                c.print(line);
            }
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
    };
    console.register_command("r_texmem", "Print renderer texture and mesh memory",
                             [&](Console& c, const std::vector<std::string>&) {
                                 print_report(c, renderer.texture_memory_report());
                             });
    console.register_command("r_materials", "Print the material layer table (512/1024, hero)",
                             [&](Console& c, const std::vector<std::string>&) {
                                 print_report(c, renderer.material_table());
                             });
    console.register_cvar("cl_crosshairstyle", "4", "Crosshair style", CvarFlags::archive);
    console.register_cvar("cl_crosshair_t", "0", "T-style crosshair (hide top bar)",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairdot", "0", "Crosshair centre dot", CvarFlags::archive);
    console.register_cvar("cl_crosshair_drawoutline", "1", "Crosshair outline", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor_r", "80", "Crosshair red", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor_g", "255", "Crosshair green", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor_b", "120", "Crosshair blue", CvarFlags::archive);
    console.register_cvar("cl_crosshairalpha", "200", "Crosshair alpha (0-255)", CvarFlags::archive,
                          {}, CvarRange{true, 0.0f, true, 255.0f});
    console.register_cvar("cl_crosshairoutline_r", "0", "Crosshair outline red",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairoutline_g", "0", "Crosshair outline green",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairoutline_b", "0", "Crosshair outline blue",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairoutline_a", "180", "Crosshair outline alpha",
                          CvarFlags::archive);
    console.register_cvar("safezonex", "1.0", "HUD horizontal safe zone", CvarFlags::archive, {},
                          CvarRange{true, 0.5f, true, 1.0f});
    console.register_cvar("safezoney", "1.0", "HUD vertical safe zone", CvarFlags::archive, {},
                          CvarRange{true, 0.5f, true, 1.0f});
    console.register_cvar("cl_radar_scale", "0.7", "Radar map zoom (larger shows more of the map)",
                          CvarFlags::archive, {}, CvarRange{true, 0.25f, true, 1.0f});

    const auto add_cvar = [&](std::string name, std::string value, std::string help,
                              CvarFlags flags = CvarFlags::archive) {
        console.register_cvar(std::move(name), std::move(value), std::move(help), flags);
    };
    add_cvar("sv_gravity", "800", "World gravity", CvarFlags::cheat);
    add_cvar("sv_accelerate", "5.5", "Ground acceleration", CvarFlags::cheat);
    add_cvar("sv_friction", "5.2", "Ground friction", CvarFlags::cheat);
    add_cvar("sv_maxspeed", "320", "Maximum player speed (caps every weapon's speed)",
             CvarFlags::cheat);
    add_cvar("sv_infinite_ammo", "0", "Infinite ammunition", CvarFlags::cheat);
    add_cvar("mp_freezetime", "15", "Freeze time in seconds");
    add_cvar("mp_roundtime", "1.92", "Round time in minutes");
    add_cvar("mp_buytime", "20", "Buy time in seconds");
    add_cvar("mp_startmoney", "800", "Starting money");
    add_cvar("mp_maxrounds", "24", "Maximum regulation rounds");

    const auto open_console = [&]() {
        console_open = true;
        console_focus = true;
        console_scroll_to_bottom = true;
        settings_open = false;
        buy_menu_open = false;
        training_open = false;
        platform.set_relative_mouse(false);
    };
    const auto close_console = [&]() {
        console_open = false;
        console_focus = false;
        platform.set_relative_mouse(true);
    };
    console.register_command("showconsole", "Open the developer console",
                             [&](Console&, const std::vector<std::string>&) { open_console(); });
    console.register_command("hideconsole", "Close the developer console",
                             [&](Console&, const std::vector<std::string>&) { close_console(); });
    console.register_command("toggleconsole", "Toggle the developer console",
                             [&](Console&, const std::vector<std::string>&) {
                                 if (console_open) {
                                     close_console();
                                 } else {
                                     open_console();
                                 }
                             });

    console.register_command("quit", "Exit the game",
                             [&](Console& c, const std::vector<std::string>&) {
                                 c.print("Quitting.");
                                 running = false;
                             });
    // Set by the `screenshot` command; the next drawn frame is written here, then cleared.
    std::string console_capture_path;
    console.register_command("screenshot", "Save the next frame: screenshot [PATH]",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 console_capture_path =
                                     args.size() > 1 ? args[1] : "screenshot.png";
                                 c.print("capturing next frame to " + console_capture_path);
                             });
    console.register_command("give", "Practice: give a weapon by id (e.g. give rifle)",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (network) {
                                     c.print("give only works offline; use the buy menu online.");
                                     return;
                                 }
                                 if (args.size() < 2) {
                                     std::string ids;
                                     for (const WeaponDef& def : weapon_catalog()) {
                                         ids += def.id + " ";
                                     }
                                     c.print("usage: give <weapon>  — " + ids);
                                     return;
                                 }
                                 const auto id = find_weapon(args[1]);
                                 if (!id) {
                                     c.print("unknown weapon: " + args[1]);
                                     return;
                                 }
                                 loadout.give(*id, true);
                                 c.print("gave " + weapon_def(*id).name);
                             });
    console.register_command(
        "viewmodel_play",
        "Preview a viewmodel animation: viewmodel_play "
        "<idle|draw|fire|reload|reload_empty|inspect>",
        [&](Console& c, const std::vector<std::string>& args) {
            const std::string name = args.size() > 1 ? args[1] : "";
            if (std::ranges::find(maps::kViewmodelClipNames, name) ==
                maps::kViewmodelClipNames.end()) {
                c.print("usage: viewmodel_play <idle|draw|fire|reload|reload_empty|inspect>");
                return;
            }
            viewmodel_pending_play = name; // applied next frame, after weapon switches
        });
    console.register_command("disconnect", "Disconnect and return to the main menu",
                             [&](Console& c, const std::vector<std::string>&) {
                                 leave_to_menu();
                                 c.print("Disconnected.");
                             });
    console.register_command(
        "status", "Show local/server status", [&](Console& c, const std::vector<std::string>&) {
            c.print(std::format("map: {}", has_map ? runtime_map.name : "none"));
            c.print(std::format(
                "player: {}  hp: {:.0f}  sens: {:.2f}  m_yaw: {:.3f}  m_pitch: {:.3f}",
                network ? network->player_id() : 0, network ? network->health() : 100.0f,
                mouse_sensitivity, mouse_yaw, mouse_pitch));
            c.print(std::format("display: {}x{}  sv_cheats: {}", settings_width, settings_height,
                                console.cheats_enabled() ? 1 : 0));
            if (network) {
                c.print(std::format("server: {}  snapshots: {}  phase: {}  alive: {}",
                                    network->server().to_string(), network->snapshots_received(),
                                    network->round_phase(), network->alive() ? "yes" : "no"));
                c.print(std::format("users: {}", network->latest_players().size()));
            }
        });
    console.register_command(
        "users", "List connected players", [&](Console& c, const std::vector<std::string>&) {
            if (!network) {
                c.print("Not connected.");
                return;
            }
            for (const net::PlayerSnapshot& player : network->latest_players()) {
                c.print(std::format("#{} {:<24} {} K{} D{} {}ms {}", player.player_id, player.name,
                                    player.team == 1.0 ? "T" : "CT", player.kills, player.deaths,
                                    player.ping_ms, player.alive ? "alive" : "dead"));
            }
        });
    console.register_command("cmdlist", "List console commands",
                             [&](Console& c, const std::vector<std::string>&) {
                                 for (const auto& [name, command] : c.commands()) {
                                     c.print(name + " - " + command.help);
                                 }
                             });
    console.register_command("connect", "Connect to a server: connect IP:PORT",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (args.size() < 2) {
                                     c.print("usage: connect <ip:port>");
                                     return;
                                 }
                                 std::string connect_error;
                                 if (!start_network(args[1], connect_error)) {
                                     c.print("Connection failed: " + connect_error,
                                             ConsoleColor::error);
                                 } else {
                                     c.print("Connecting to " + args[1] + "...");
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
            if (!platform.set_display_mode(current_display_mode, width, height, settings_refresh_hz,
                                           display_error)) {
                c.print("Display change failed: " + display_error);
            } else {
                c.print(std::format("Display {}x{} mode {}", width, height, mode));
            }
        });
    const auto list_bindings = [&platform](Console& c) {
        for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
            const auto action = static_cast<InputAction>(i);
            const int scancode = platform.binding(action);
            if (action == InputAction::fire && scancode < 0) {
                c.print("+attack = Mouse1 (fixed)");
                continue;
            }
            c.print(std::format("{} = {}", input_action_config_name(action),
                                platform.scancode_display_name(scancode)));
        }
    };
    console.register_command(
        "key_listboundkeys", "List the active key bindings",
        [&](Console& c, const std::vector<std::string>&) { list_bindings(c); });
    console.register_command(
        "bind", "Bind a key to a Source-style action: bind <key> <action>",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() == 1) {
                list_bindings(c);
                return;
            }
            if (args.size() == 2) {
                const int scancode =
                    platform.scancode_from_name(args[1], console.get_bool("cl_bind_layout"));
                if (scancode < 0) {
                    c.print("Unknown key: " + args[1]);
                    return;
                }
                for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
                    const auto action = static_cast<InputAction>(i);
                    if (platform.binding(action) == scancode) {
                        c.print(std::format("{} = {}", args[1], input_action_config_name(action)));
                        return;
                    }
                }
                c.print(args[1] + " = Unbound");
                return;
            }
            const int scancode =
                platform.scancode_from_name(args[1], console.get_bool("cl_bind_layout"));
            if (scancode < 0) {
                c.print("Unknown key: " + args[1]);
                return;
            }
            std::string command = args[2];
            for (std::size_t i = 3; i < args.size(); ++i) {
                command.push_back(' ');
                command += args[i];
            }
            const std::optional<InputAction> action = input_action_from_config_name(command);
            if (!action.has_value()) {
                c.print("Unsupported bind action: " + command);
                c.print("Try +forward, +back, +moveleft, +moveright, +jump, +duck, +speed, "
                        "+attack, +reload, +use, +buy, +scoreboard or toggleconsole.");
                return;
            }
            platform.set_binding(*action, scancode);
        });
    console.register_command("unbind", "Unbind a key: unbind <key>",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (args.size() < 2) {
                                     c.print("usage: unbind <key>");
                                     return;
                                 }
                                 const int scancode = platform.scancode_from_name(
                                     args[1], console.get_bool("cl_bind_layout"));
                                 if (scancode < 0) {
                                     c.print("Unknown key: " + args[1]);
                                     return;
                                 }
                                 platform.unbind(scancode);
                             });
    console.register_command(
        "unbindall", "Unbind every key",
        [&](Console&, const std::vector<std::string>&) { platform.clear_bindings(); });
    console.register_command(
        "binddefaults", "Bind all keys to their default values",
        [&](Console&, const std::vector<std::string>&) { platform.reset_bindings(); });
    console.register_command(
        "key_findbinding", "Find the key bound to an action",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 2) {
                c.print("usage: key_findbinding <action>");
                return;
            }
            const std::optional<InputAction> action = input_action_from_config_name(args[1]);
            if (!action.has_value()) {
                c.print("Unknown action: " + args[1]);
                return;
            }
            c.print(std::format("{} = {}", input_action_config_name(*action),
                                platform.scancode_display_name(platform.binding(*action))));
        });
    // Saved configs hold physical key names; typed binds use the keyboard layout's letters.
    console.register_cvar("cl_bind_layout", "0", "bind reads layout key names (set after config)",
                          CvarFlags::hidden);
    console.set_config_writer([&platform]() {
        std::string text = "cl_bind_layout 0\nunbindall\n";
        for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
            const auto action = static_cast<InputAction>(i);
            const int scancode = platform.binding(action);
            if (scancode < 0) {
                continue;
            }
            text += std::format("bind \"{}\" \"{}\"\n", platform.scancode_name(scancode),
                                input_action_config_name(action));
        }
        return text;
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

    // --- CS-style gameplay commands -------------------------------------------------------
    add_cvar("sv_airaccelerate", "12", "Air acceleration", CvarFlags::cheat);
    add_cvar("bot_quota", "7", "Bots in deathmatch");
    add_cvar("aim_bot_motion", "0", "Practice targets: 0 map, 1 still, 2 strafe (A/D), 3 run");
    add_cvar("aim_bot_speed", "1", "Practice target movement speed scale (0.25-2)");
    add_cvar("aim_bot_crouch", "0", "Practice targets crouch: 0 never, 1 always, 2 random");
    add_cvar("aim_bot_face", "1", "Practice targets turn to face you");
    add_cvar("aim_bot_respawn", "1", "Seconds before a killed practice target respawns");
    add_cvar("aim_bot_health", "100", "Practice target health (1 = one-tap)");
    add_cvar("aim_bot_armor", "0", "Practice target armor: 0 none, 1 kevlar, 2 kevlar + helmet");
    add_cvar("aim_bot_spread", "0", "Random spawn offset radius for practice targets (units)");
    add_cvar("aim_bot_count", "0", "Number of practice targets (0 = all on the map)");
    add_cvar("aim_headshot_only", "0", "Only headshots damage practice targets");
    add_cvar("bot_difficulty", "1", "Bot skill: 0 easy, 1 normal, 2 hard, 3 expert");
    add_cvar("bot_stop", "0", "Freeze all bot thinking and movement", CvarFlags::cheat);
    add_cvar("bot_freeze", "0", "Bots stand still (they still turn)", CvarFlags::cheat);
    add_cvar("bot_ignore_players", "0", "Bots ignore human players", CvarFlags::cheat);
    add_cvar("god", "0", "Take no damage", CvarFlags::cheat);
    add_cvar("buddha", "0", "Take damage but never die", CvarFlags::cheat);
    add_cvar("cl_showpos", "0", "Show position, angles and velocity");
    add_cvar("cl_drawhud", "1", "Draw the HUD");
    console.register_cvar("loadout_pistol", "usp_s",
                          "Defender pistol the armory sells: usp_s or p2000", CvarFlags::archive);
    console.register_cvar("loadout_rifle", "rifle",
                          "Defender rifle the armory sells: rifle (M4A4) or m4a1s",
                          CvarFlags::archive);
    console.register_cvar("loadout_heavy", "deagle", "Heavy pistol the armory sells: deagle or r8",
                          CvarFlags::archive);
    add_cvar("r_drawtracers", "1", "Draw bullet tracers from other players");

    const auto need_cheats = [&](Console& c) {
        if (!c.cheats_enabled()) {
            c.print("Can't use cheat command unless sv_cheats is 1.", ConsoleColor::warning);
            return false;
        }
        return true;
    };
    const auto map_path_for = [](const std::string& name) {
        if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
            return name;
        }
        return "assets/maps/" + name + ".omap";
    };
    console.register_command(
        "start_mode",
        "Start a mode: start_mode <competitive|deathmatch|tdm|duel|practice|freeplay> [map]",
        [&, map_path_for](Console& c, const std::vector<std::string>& args) {
            static const std::map<std::string, SessionMode> kModes{
                {"competitive", SessionMode::competitive}, {"deathmatch", SessionMode::deathmatch},
                {"tdm", SessionMode::team_deathmatch},     {"duel", SessionMode::duel},
                {"practice", SessionMode::practice},       {"freeplay", SessionMode::freeplay}};
            const auto it = args.size() > 1 ? kModes.find(args[1]) : kModes.end();
            if (it == kModes.end()) {
                c.print("usage: start_mode "
                        "<competitive|deathmatch|tdm|duel|practice|freeplay> [map]");
                return;
            }
            const std::string path = args.size() > 2 ? map_path_for(args[2]) : current_map_path;
            c.print(start_session(it->second, path) ? "Started " + args[1]
                                                    : "Could not start " + args[1]);
        });
    const auto session_for_map = [&](const std::string& name) {
        const std::string base = std::filesystem::path{name}.stem().string();
        if (base.starts_with("aim_") || base.starts_with("training_")) {
            return SessionMode::practice;
        }
        return console.get_int("bot_quota", 7) > 0 ? SessionMode::deathmatch
                                                   : SessionMode::freeplay;
    };
    const auto change_map = [&](Console& c, const std::vector<std::string>& args) {
        if (args.size() < 2) {
            c.print("usage: map <name>   (see: maps *)");
            return;
        }
        const std::string path = map_path_for(args[1]);
        if (!std::filesystem::exists(path)) {
            c.print("map load failed: " + args[1] + " not found", ConsoleColor::error);
            return;
        }
        if (!start_session(session_for_map(path), path)) {
            c.print("map load failed: " + path, ConsoleColor::error);
        }
    };
    console.register_command("map", "Start a local game on a map: map <name>", change_map);
    console.register_command("changelevel", "Change the map: changelevel <name>", change_map);
    console.register_command(
        "maps", "List maps: maps <filter|*>", [](Console& c, const std::vector<std::string>& args) {
            const std::string filter = args.size() > 1 && args[1] != "*" ? args[1] : "";
            std::error_code fs_error;
            for (const auto& entry : std::filesystem::directory_iterator{"assets/maps", fs_error}) {
                const std::string ext = entry.path().extension().string();
                const std::string name = entry.path().stem().string();
                if (ext == ".omap" && name.find(filter) != std::string::npos) {
                    c.print(name + ext);
                }
            }
        });
    console.register_command("retry", "Reconnect / restart the current map",
                             [&](Console& c, const std::vector<std::string>&) {
                                 if (session != SessionMode::none) {
                                     (void)start_session(session, current_map_path);
                                 } else {
                                     c.print("Nothing to retry.");
                                 }
                             });
    console.register_command("mp_restartgame", "Restart the game: mp_restartgame <seconds>",
                             [&](Console&, const std::vector<std::string>&) {
                                 if (session != SessionMode::none) {
                                     (void)start_session(session, current_map_path);
                                 }
                             });
    console.register_command(
        "mp_warmup_end", "End warmup",
        [](Console& c, const std::vector<std::string>&) { c.print("Warmup ended."); });
    console.register_command(
        "mp_warmup_start", "Start warmup",
        [](Console& c, const std::vector<std::string>&) { c.print("Warmup started."); });
    console.register_command(
        "endround", "End the current round", [&](Console& c, const std::vector<std::string>&) {
            if (need_cheats(c)) {
                for (std::size_t i = 0; i < bot_manager.bots().size(); ++i) {
                    (void)bot_manager.damage_bot(i, 1000.0f, now_seconds(), {});
                }
            }
        });

    // Bots.
    const auto add_bot = [&](Console& c, uint8_t team) {
        if (!session_has_combat()) {
            c.print("Bots need a deathmatch / team deathmatch / duel session (map default).",
                    ConsoleColor::warning);
            return;
        }
        const std::size_t index = bot_manager.bots().size();
        const auto& names = bots::bot_names();
        bots::Bot& bot = bot_manager.add_combat_bot(
            names[index % names.size()], session == SessionMode::team_deathmatch ? team : 0,
            random_bot_weapon(index));
        bot_animations.emplace_back(0.15f);
        c.print("Added BOT " + bot.name);
    };
    console.register_command("bot_add", "Add a bot: bot_add [t|ct]",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 add_bot(c, args.size() > 1 && args[1] == "t" ? 1 : 2);
                             });
    console.register_command("bot_add_t", "Add an attacker bot",
                             [&](Console& c, const std::vector<std::string>&) { add_bot(c, 1); });
    console.register_command("bot_add_ct", "Add a defender bot",
                             [&](Console& c, const std::vector<std::string>&) { add_bot(c, 2); });
    console.register_command(
        "bot_kick", "Kick bots: bot_kick [name|all]",
        [&](Console& c, const std::vector<std::string>& args) {
            auto& list = bot_manager.bots();
            const std::string who = args.size() > 1 ? args[1] : "all";
            const std::size_t before = list.size();
            if (who == "all") {
                bot_manager.clear();
                bot_animations.clear();
            } else {
                // Kicking one bot rebuilds the roster without it.
                std::vector<std::pair<std::string, uint8_t>> keep;
                std::vector<WeaponId> weapons;
                for (const bots::Bot& bot : list) {
                    if (bot.mode == bots::Mode::combat && bot.name != who) {
                        keep.emplace_back(bot.name, bot.team);
                        weapons.push_back(bot.weapon_id);
                    }
                }
                bot_manager.clear();
                for (std::size_t i = 0; i < keep.size(); ++i) {
                    (void)bot_manager.add_combat_bot(keep[i].first, keep[i].second, weapons[i]);
                }
                bot_animations.assign(bot_manager.bots().size(),
                                      maps::AnimationStateMachine(0.15f));
            }
            c.print(std::format("Kicked {} bot(s).", before - bot_manager.bots().size()));
        });
    console.register_command("bot_kill", "Kill bots: bot_kill [name|all]",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (!need_cheats(c)) {
                                     return;
                                 }
                                 const std::string who = args.size() > 1 ? args[1] : "all";
                                 for (std::size_t i = 0; i < bot_manager.bots().size(); ++i) {
                                     if (who == "all" || bot_manager.bots()[i].name == who) {
                                         (void)bot_manager.damage_bot(i, 1000.0f, now_seconds(),
                                                                      {});
                                     }
                                 }
                             });
    console.register_command(
        "aim_reset", "Reset aim training stats", [&](Console& c, const std::vector<std::string>&) {
            practice_bot_kills = practice_shots = practice_hits = practice_headshots = 0;
            practice_first_shot = practice_ttk_sum = 0.0;
            practice_ttk_count = 0;
            c.print("Aim stats reset.");
        });
    console.register_command("aim_respawn", "Respawn every practice target now",
                             [&](Console&, const std::vector<std::string>&) {
                                 bot_manager.reset_targets(now_seconds());
                             });
    console.register_command(
        "aim_challenge", "Timed challenge: aim_challenge <kills> (0 = stop)",
        [&](Console& c, const std::vector<std::string>& args) {
            challenge_goal = args.size() > 1 ? std::clamp(std::atoi(args[1].c_str()), 0, 1000) : 50;
            challenge_kills = 0;
            challenge_start = challenge_end = 0.0;
            bot_manager.reset_targets(now_seconds());
            if (challenge_goal > 0) {
                c.print(std::format("Challenge: kill {} targets. Timer starts on your first shot.",
                                    challenge_goal));
            }
        });
    console.register_command("bot_place", "Place a bot where you are looking",
                             [&](Console& c, const std::vector<std::string>&) {
                                 if (!need_cheats(c) || bot_manager.bots().empty()) {
                                     return;
                                 }
                                 const float yaw_rad = yaw_degrees * (kPi / 180.0f);
                                 bots::Bot& bot = bot_manager.bots().front();
                                 bot.move.position =
                                     state.position +
                                     Vec3{std::cos(yaw_rad), std::sin(yaw_rad), 0.0f} * 200.0f;
                                 bot.move.velocity = {};
                                 bot.yaw = yaw_degrees + 180.0f;
                             });

    // Player cheats.
    console.register_command("noclip", "Fly through walls",
                             [&](Console& c, const std::vector<std::string>&) {
                                 if (!need_cheats(c) || network) {
                                     return;
                                 }
                                 noclip = !noclip;
                                 c.print(noclip ? "noclip ON" : "noclip OFF");
                             });
    console.register_command("kill", "Suicide", [&](Console&, const std::vector<std::string>&) {
        if (!network && session != SessionMode::none && local_alive) {
            local_health = 0.0f;
            local_alive = false;
            local_respawn_at = now_seconds() + 2.0;
            ++local_deaths;
            kill_feed.push_back({player_name, player_name, now_seconds() + 6.0});
        }
    });
    console.register_command("explode", "Suicide (explosive)",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 (void)c.execute("kill");
                                 (void)args;
                             });
    console.register_command("setpos", "Teleport: setpos <x> <y> <z>",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (!need_cheats(c) || network || args.size() < 4) {
                                     return;
                                 }
                                 state.position = {std::strtof(args[1].c_str(), nullptr),
                                                   std::strtof(args[2].c_str(), nullptr),
                                                   std::strtof(args[3].c_str(), nullptr)};
                                 state.velocity = {};
                             });
    console.register_command("setang", "Set view angles: setang <pitch> <yaw> [roll]",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (!need_cheats(c) || args.size() < 3) {
                                     return;
                                 }
                                 // Source pitch is positive looking down.
                                 pitch_degrees = std::clamp(-std::strtof(args[1].c_str(), nullptr),
                                                            -89.0f, 89.0f);
                                 yaw_degrees = std::strtof(args[2].c_str(), nullptr);
                             });
    console.register_command(
        "lookat_dropped", "Frame the first dropped weapon: lookat_dropped [distance]",
        [&](Console& c, const std::vector<std::string>& args) {
            if (!need_cheats(c) || dropped_weapons.items().empty()) {
                return;
            }
            const auto& d = dropped_weapons.items().front().position;
            const float dist = args.size() > 1 ? std::strtof(args[1].c_str(), nullptr) : 60.0f;
            // Stand `dist` units behind the item on -X and look along +X at it, slightly down.
            state.position = {d[0] - dist, d[1], d[2] + 40.0f};
            state.velocity = {};
            yaw_degrees = 0.0f;
            pitch_degrees = -20.0f;
        });
    console.register_command(
        "getpos", "Print a setpos/setang line for your position",
        [&](Console& c, const std::vector<std::string>&) {
            c.print(std::format("setpos {:.6f} {:.6f} {:.6f};setang {:.6f} {:.6f} 0.000000",
                                state.position.x, state.position.y,
                                state.position.z + movement.eye_height(state), -pitch_degrees,
                                yaw_degrees));
        });
    console.register_command("impulse", "impulse 101: refill ammo and health",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (args.size() > 1 && args[1] == "101" && need_cheats(c)) {
                                     loadout.weapon().reset(loadout.state());
                                     local_health = 100.0f;
                                     local_armor = 100.0f;
                                 }
                             });
    const auto select_slot = [&](WeaponSlot slot) {
        if (network) {
            (void)network->send_select_weapon(static_cast<uint8_t>(slot));
        } else {
            (void)loadout.select(slot);
        }
    };
    console.register_command(
        "slot1", "Primary weapon",
        [&](Console&, const std::vector<std::string>&) { select_slot(WeaponSlot::primary); });
    console.register_command(
        "slot2", "Secondary weapon",
        [&](Console&, const std::vector<std::string>&) { select_slot(WeaponSlot::secondary); });
    console.register_command("lastinv", "Switch to the previously held weapon (quick switch)",
                             [&](Console&, const std::vector<std::string>&) {
                                 WeaponSlot slot = loadout.active_slot();
                                 // Holding a grenade: back to the gun in hand, as in CS.
                                 if (grenades.equipped || loadout.last_slot(slot)) {
                                     grenades.equipped = false;
                                     select_slot(slot);
                                 }
                             });
    console.register_command(
        "throw", "Throw a grenade: throw <he|flash|smoke|molotov|incendiary|decoy>",
        [&](Console& c, const std::vector<std::string>& args) {
            if (!local_alive) {
                c.print("throw: dead");
                return;
            }
            const std::string kind = args.size() < 2 ? "he" : args[1];
            grenades.selected = kind == "smoke"        ? GrenadeType::smoke
                                : kind == "flash"      ? GrenadeType::flash
                                : kind == "molotov"    ? GrenadeType::molotov
                                : kind == "incendiary" ? GrenadeType::incendiary
                                : kind == "decoy"      ? GrenadeType::decoy
                                                       : GrenadeType::he;
            grenades.equipped = true;
            if (network) {
                throw_requested = true; // the frame loop sends it with the current input tick
                return;
            }
            const float yaw = yaw_degrees * (kPi / 180.0f);
            const float pitch = pitch_degrees * (kPi / 180.0f);
            (void)grenades.try_throw(
                now_seconds(), state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)},
                {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)},
                state.velocity, game_audio);
        });
    console.register_command("slot3", "Knife", [&](Console&, const std::vector<std::string>&) {
        select_slot(WeaponSlot::melee);
    });
    console.register_command("slot5", "Equipment", [&](Console&, const std::vector<std::string>&) {
        select_slot(WeaponSlot::equipment);
    });
    console.register_command("use", "Equip a weapon by id: use <weapon>",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (args.size() < 2) {
                                     return;
                                 }
                                 std::string id = args[1];
                                 if (id.starts_with("weapon_")) {
                                     id = id.substr(7);
                                 }
                                 if (id == "knife") {
                                     select_slot(WeaponSlot::melee);
                                     return;
                                 }
                                 const auto weapon = find_weapon(id);
                                 if (!weapon) {
                                     c.print("Unknown weapon " + args[1], ConsoleColor::warning);
                                     return;
                                 }
                                 select_slot(weapon_def(*weapon).slot);
                             });
    console.register_command(
        "drop", "Drop the current weapon",
        [&](Console&, const std::vector<std::string>&) { drop_requested = true; });
    console.register_command(
        "team", "Online: team <t|ct|spec>", [&](Console& c, const std::vector<std::string>& args) {
            if (!network || args.size() < 2) {
                c.print("team: online only (t, ct or spec)");
                return;
            }
            const std::string& name = args[1];
            const int code = name == "t" || name == "terrorist"      ? net::kTeamTerrorist
                             : name == "ct" || name == "counter"     ? net::kTeamCounterTerrorist
                             : name == "spec" || name == "spectator" ? net::kTeamSpectate
                                                                     : -1;
            if (code < 0) {
                c.print("team: t, ct or spec", ConsoleColor::warning);
                return;
            }
            (void)network->send_team(static_cast<uint8_t>(code));
        });
    console.register_command(
        "buy",
        "Buy online: buy <weapon id|armor|helmet|kit|he|flash|smoke|molotov|incendiary|decoy>",
        [&](Console& c, const std::vector<std::string>& args) {
            if (!network || args.size() < 2) {
                c.print("buy: online only (offline use give)");
                return;
            }
            const std::string& item = args[1];
            int code = item == "armor"        ? net::kBuyBodyArmor
                       : item == "helmet"     ? net::kBuyKevlarHelmet
                       : item == "kit"        ? net::kBuyDefuseKit
                       : item == "he"         ? grenade_buy_code(GrenadeType::he)
                       : item == "flash"      ? grenade_buy_code(GrenadeType::flash)
                       : item == "smoke"      ? grenade_buy_code(GrenadeType::smoke)
                       : item == "molotov"    ? grenade_buy_code(GrenadeType::molotov)
                       : item == "incendiary" ? grenade_buy_code(GrenadeType::incendiary)
                       : item == "decoy"      ? grenade_buy_code(GrenadeType::decoy)
                                              : -1;
            if (code < 0) {
                const auto weapon = find_weapon(item);
                if (!weapon) {
                    c.print("Unknown item " + item, ConsoleColor::warning);
                    return;
                }
                code = static_cast<int>(*weapon);
                const std::string pistol = c.get_cvar("loadout_pistol");
                const std::string rifle = c.get_cvar("loadout_rifle");
                const std::string heavy = c.get_cvar("loadout_heavy");
                const LoadoutPicks picks{pistol, rifle, heavy};
                if (!weapon_in_loadout(weapon_def(*weapon).id, network->team(), picks)) {
                    c.print(weapon_def(*weapon).name + " is not in your loadout",
                            ConsoleColor::warning);
                    return;
                }
            }
            (void)network->send_buy(static_cast<uint8_t>(code));
            buys_this_round.push_back(static_cast<uint8_t>(code));
        });
    console.register_command("rebuy", "Buy the same items as last round",
                             [&](Console& c, const std::vector<std::string>&) {
                                 if (!network) {
                                     c.print("rebuy: online only");
                                     return;
                                 }
                                 for (const uint8_t code : buys_last_round) {
                                     (void)network->send_buy(code);
                                 }
                                 c.print(std::format("Rebought {} items", buys_last_round.size()));
                             });
    console.register_command("buymenu", "Open the buy menu",
                             [&](Console&, const std::vector<std::string>&) {
                                 buy_menu_open = !buy_menu_open;
                                 console_open = false;
                             });
    console.register_command("say", "Send a chat message",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 std::string message;
                                 for (std::size_t i = 1; i < args.size(); ++i) {
                                     message += (i > 1 ? " " : "") + args[i];
                                 }
                                 if (network) {
                                     if (network->send_chat(message, false) == 0) {
                                         c.print("chat: message not sent (1-80 plain characters)");
                                     }
                                     return;
                                 }
                                 c.print(player_name + " : " + message);
                             });
    console.register_command("say_team", "Send a chat message to your team",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 std::string message;
                                 for (std::size_t i = 1; i < args.size(); ++i) {
                                     message += (i > 1 ? " " : "") + args[i];
                                 }
                                 if (!network || network->send_chat(message, true) == 0) {
                                     c.print("say_team: online only, 1-80 plain characters");
                                 }
                             });
    // Automation (cheats): sv_debug <tp|hurt|killbots|info ...> acts on the listen server;
    // key_tap/key_down/key_up <SDL name> and type <text> synthesize input.
    console.register_command("sv_debug", "Listen-server test hook",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (!need_cheats(c) || !listen) {
                                     return;
                                 }
                                 std::string line;
                                 for (std::size_t i = 1; i < args.size(); ++i) {
                                     line += (i > 1 ? " " : "") + args[i];
                                 }
                                 c.print(listen->debug(line));
                             });
    console.register_command(
        "key_tap", "Synthesize a key press", [&](Console& c, const std::vector<std::string>& args) {
            if (!need_cheats(c) || args.size() < 2 || !platform.inject_key(args[1], true)) {
                return;
            }
            pending_key_up = args[1];
            pending_key_frames = 4;
        });
    console.register_command("type", "Synthesize typed text",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (!need_cheats(c)) {
                                     return;
                                 }
                                 std::string text;
                                 for (std::size_t i = 1; i < args.size(); ++i) {
                                     text += (i > 1 ? " " : "") + args[i];
                                 }
                                 platform.inject_text(text);
                             });
    console.register_command("exit", "Exit the game",
                             [&](Console&, const std::vector<std::string>&) { running = false; });
    console.register_command("menu", "Leave the match and return to the main menu",
                             [&](Console&, const std::vector<std::string>&) { leave_to_menu(); });

    std::string config_error;
    if (!console.exec_file(load_config_path.string(), config_error, true) &&
        !config_error.empty()) {
        log::warn("Config load failed: {}", config_error);
    }
    // Configs saved before sv_cheats stopped being archived carry `sv_cheats 1`; like CS, the
    // saved config never turns cheats on. autoexec.cfg (written by the player) still may.
    (void)console.set_cvar("sv_cheats", "0", true);
    platform.bind_default_if_missing(InputAction::chat);
    (void)console.set_cvar("cl_bind_layout", "1", true); // from here, binds are layout names
    std::string autoexec_error;
    if (!console.exec_file(autoexec_path.string(), autoexec_error, true) &&
        !autoexec_error.empty()) {
        log::warn("Autoexec load failed: {}", autoexec_error);
    }
    const auto migrate_crosshair = [&](std::string_view legacy, std::string_view current,
                                       std::string_view default_value) {
        if (console.get_cvar(current) == default_value) {
            const std::string legacy_value = console.get_cvar(legacy);
            if (!legacy_value.empty() && legacy_value != default_value) {
                (void)console.set_cvar(current, legacy_value, true);
            }
        }
    };
    migrate_crosshair("cl_crosshair_length", "cl_crosshairsize", "5");
    migrate_crosshair("cl_crosshair_gap", "cl_crosshairgap", "0");
    migrate_crosshair("cl_crosshair_thickness", "cl_crosshairthickness", "0.5");
    migrate_crosshair("cl_crosshaircolor_a", "cl_crosshairalpha", "200");
    if (benchmark_mode) {
        // Pin the complete renderer workload after the user's config and autoexec so a benchmark
        // is comparable between machines/profiles. Explicit --exec commands below still run last
        // and may override any of these values on purpose.
        (void)console.set_cvar("fps_max", "0", true);
        (void)console.set_cvar("vsync", "0", true);
        (void)console.set_cvar("r_perf_overlay", "0", true);
        (void)console.set_cvar("r_anti_aliasing", "2", true);  // 4x
        (void)console.set_cvar("r_shadow_quality", "3", true); // 4096
        (void)console.set_cvar("r_dynamic_shadows", "1", true);
        (void)console.set_cvar("r_model_detail", "2", true);
        (void)console.set_cvar("r_texture_filtering", "4", true); // 8x AF
        (void)console.set_cvar("r_shader_detail", "1", true);
        (void)console.set_cvar("r_ambient_occlusion", "2", true);
        (void)console.set_cvar("r_parallax", "0", true);
        (void)console.set_cvar("r_hdr", "1", true);
        (void)console.set_cvar("r_exposure", "2.3", true);
        (void)console.set_cvar("r_fsr", "0", true); // native resolution
        (void)console.set_cvar("r_hero_textures", "1", true);
        (void)console.set_cvar("r_hero_budget_mb", "64", true);
    }
    for (const std::string& command : startup_commands) {
        console.print("] " + command, ConsoleColor::command);
        (void)console.execute(command);
    }

    for (const char* name : {"attack", "attack2", "forward", "back", "moveleft", "moveright",
                             "jump", "duck", "walk", "reload", "use", "inspect", "drop"}) {
        const std::string button{name};
        console.register_command("+" + button, "Hold " + button + " (until -" + button + ")",
                                 [&, button](Console&, const std::vector<std::string>&) {
                                     console_held.insert(button);
                                 });
        console.register_command(
            "-" + button, "Release " + button,
            [&, button](Console&, const std::vector<std::string>&) { console_held.erase(button); });
    }
    net::ControlServer control;
    if (std::string control_error;
        control_port != 0 &&
        !control.listen(static_cast<std::uint16_t>(control_port), control_error)) {
        log::warn("Control server: {}", control_error);
    } else if (control_port != 0) {
        log::info("Control server on 127.0.0.1:{}", control_port);
    }
    const auto dropped_json = [&] {
        std::string out;
        if (network) {
            for (const net::DroppedWeaponSnapshot& d : network->latest_dropped()) {
                out += std::format(
                    R"({}{{"weapon":{},"pos":[{:.1f},{:.1f},{:.1f}]}})", out.empty() ? "" : ",",
                    net::json_quote(is_valid_weapon(d.weapon) ? weapon_def(d.weapon).id : "?"),
                    d.position.x, d.position.y, d.position.z);
            }
            return out;
        }
        for (const DroppedWeapon& d : dropped_weapons.items()) {
            out += std::format(
                R"({}{{"weapon":{},"ammo":{},"pos":[{:.1f},{:.1f},{:.1f}],"resting":{}}})",
                out.empty() ? "" : ",", net::json_quote(weapon_def(d.weapon).id), d.ammo_in_mag,
                d.position[0], d.position[1], d.position[2], d.resting ? "true" : "false");
        }
        return out;
    };
    // "state" -> JSON snapshot; anything else is a console line, replied with its output.
    const auto control_handler = [&](const std::string& line) -> std::string {
        if (line == "state") {
            const WeaponState& w = loadout.state();
            const net::PlayerSnapshot* me = network ? network->local_player() : nullptr;
            const maps::SkinnedModel* rig = viewmodel_rig();
            const int clip = viewmodel_animator.clip();
            const std::string clip_name =
                rig != nullptr && clip >= 0 && static_cast<std::size_t>(clip) < rig->clips.size()
                    ? rig->clips[static_cast<std::size_t>(clip)].name
                    : "";
            return std::format(
                R"({{"ok":true,"map":{},"pos":[{:.2f},{:.2f},{:.2f}],"vel":[{:.2f},{:.2f},{:.2f}],"grounded":{},"yaw":{:.2f},"pitch":{:.2f},"health":{:.0f},"weapon":{},"ammo":{},"reserve":{},"viewmodel_clip":{},"viewmodel_time":{:.3f},"dropped":[{}],"grenades":[{},{},{},{},{},{}],"server_grenades":{},"flash":{:.2f},"armor":{:.0f},"money":{},"net_health":{:.0f},"net_alive":{},"net_stamina":{:.1f},"net_damage_serial":{},"chat_open":{},"chat_team":{},"arrows":{}}})",
                net::json_quote(map_path), state.position.x, state.position.y, state.position.z,
                state.velocity.x, state.velocity.y, state.velocity.z,
                state.grounded ? "true" : "false", yaw_degrees, pitch_degrees, local_health,
                net::json_quote(weapon_def(loadout.active_id()).id), w.ammo_in_mag, w.reserve_ammo,
                net::json_quote(clip_name), viewmodel_animator.time(), dropped_json(),
                me != nullptr ? me->grenades[0] : 0, me != nullptr ? me->grenades[1] : 0,
                me != nullptr ? me->grenades[2] : 0, me != nullptr ? me->grenades[3] : 0,
                me != nullptr ? me->grenades[4] : 0, me != nullptr ? me->grenades[5] : 0,
                network ? network->latest_grenades().size() : 0, grenades.flash,
                network ? network->armor() : 0.0f, network ? network->money() : 0,
                me != nullptr ? me->health : -1.0f, me != nullptr && me->alive ? "true" : "false",
                me != nullptr ? me->stamina : 0.0f, me != nullptr ? me->damage_serial : 0,
                chat_open ? "true" : "false", chat_team ? "true" : "false",
                std::ranges::count_if(damage_arrows,
                                      [](const auto& a) { return a.until > now_seconds(); }));
        }
        std::size_t before = console.output().size();
        const bool ok = console.execute(line);
        if (console.output().size() < before) {
            before = before > 200 ? before - 200 : 0; // console trimmed its oldest 200 lines
        }
        std::string out = std::format(R"({{"ok":{},"output":[)", ok ? "true" : "false");
        for (std::size_t i = before; i < console.output().size(); ++i) {
            out += (i > before ? "," : "") + net::json_quote(console.output()[i]);
        }
        return out + "]}";
    };
    int frame_count = 0;
    double next_frame_time = now_seconds();
    while (running) {
        control.poll(control_handler);
        if (!pending_key_up.empty() && --pending_key_frames <= 0) {
            (void)platform.inject_key(pending_key_up, false);
            pending_key_up.clear();
        }
        const bool ui_frame =
            settings_open || console_open || main_menu_open || pause_open || chat_open;
        float fps_limit = console.get_float("fps_max", 400.0f);
        if (ui_frame) {
            fps_limit = menu_frame_limit(fps_limit, console.get_float("fps_max_ui", 60.0f));
        }
        if (!platform.foreground() && max_frames == 0) {
            fps_limit = fps_limit > 0.0f ? std::min(fps_limit, 30.0f) : 30.0f;
        }
        const double frame_start = now_seconds();
        if (fps_limit > 0.0f) {
            const double target = 1.0 / std::clamp(fps_limit, 1.0f, 1000.0f);
            constexpr double kSpinSeconds = 0.00015;
            const double sleep_until = next_frame_time - kSpinSeconds;
            if (sleep_until > frame_start) {
                SDL_DelayPrecise(
                    static_cast<Uint64>((sleep_until - frame_start) * 1'000'000'000.0));
            }
            while (now_seconds() < next_frame_time) {
                std::this_thread::yield();
            }
            next_frame_time += target;
            const double after_sleep = now_seconds();
            if (next_frame_time < after_sleep) {
                next_frame_time = after_sleep;
            }
        } else {
            next_frame_time = frame_start;
        }
        // CPU time starts after the frame limiter. The limiter sleep is not CPU work.
        const bool perf_overlay = console.get_int("r_perf_overlay", 0) > 0;
        const bool timing_enabled = perf_overlay || benchmark_mode;
        const double cpu_work_start = timing_enabled ? now_seconds() : 0.0;
        InputFrame frame;
        if (!platform.poll(frame)) {
            break;
        }
        if (benchmark_mode) {
            // Before the console and Esc handling below, so a keypress cannot open an overlay and
            // change the measured workload.
            frame = InputFrame{};
        }
        // Buttons held from the console/automation ("+attack" ... "-attack").
        for (const std::string& name : console_held) {
            if (ButtonState* b = button_by_name(frame, name)) {
                b->pressed |= !console_held_last.contains(name);
                b->down = true;
            }
        }
        for (const std::string& name : console_held_last) {
            if (ButtonState* b = button_by_name(frame, name);
                b != nullptr && !console_held.contains(name)) {
                b->released = true;
            }
        }
        console_held_last = console_held;
        if (frame.console.pressed) {
            console_open = !console_open;
            console_focus = console_open;
            console_scroll_to_bottom = console_open;
            if (console_open) {
                settings_open = false;
                buy_menu_open = false;
                training_open = false;
            }
        }
        if (frame.chat.pressed && !chat_open && network && !console_open && !settings_open &&
            !main_menu_open && !pause_open) {
            chat_open = true;
            chat_fresh = true;
            chat_team = false;
            chat_text.clear();
        }
        if (frame.quit) {
            // Esc closes the top-most layer: buy menu > chat > console > settings > pause menu.
            if (chat_open) {
                chat_open = false;
            } else if (buy_menu_open || training_open) {
                buy_menu_open = false;
                training_open = false;
            } else if (console_open) {
                console_open = false;
            } else if (settings_open) {
                settings_open = false;
            } else if (!main_menu_open) {
                pause_open = !pause_open;
                pause_appear = 0.0f;
            }
            console_focus = console_open;
        }
        const bool menu_layer =
            settings_open || console_open || main_menu_open || pause_open || chat_open;
        platform.set_relative_mouse(!(menu_layer || buy_menu_open || training_open));
        platform.set_text_input(console_open || main_menu_open || chat_open);
        if (menu_layer) {
            frame = InputFrame{};
        }
        if (!local_alive && !network) {
            // Dead offline: spectate until respawn.
            frame.fire = {};
            frame.jump = {};
            frame.mouse_dx = frame.mouse_dy = 0.0f;
            frame.forward = frame.back = frame.left = frame.right = {};
        }
        if (buy_menu_open || training_open) {
            // Cursor is free to click items; keep keyboard movement but no look or fire.
            frame.mouse_dx = 0.0f;
            frame.mouse_dy = 0.0f;
            frame.fire = {};
        }
        if (benchmark_mode) {
            // Frozen camera, no movement and no firing: two runs see the same frame.
            frame = InputFrame{};
            frame.quit = false;
        }
        const float zoom_fov = weapon_def(loadout.active_id()).zoom_fov;
        scoped = next_scoped(scoped, {zoom_fov, frame.zoom.pressed, false,
                                      !local_alive || loadout.state().reloading || buy_menu_open ||
                                          main_menu_open || scoped_weapon != loadout.active_id()});
        scoped_weapon = loadout.active_id();
        if (!scoped) {
            scope_start_tick = kNoScopeTick;
        }
        const float zoom_scale =
            scoped_sensitivity_scale(scoped, zoom_fov,
                                     std::clamp(console.get_float("fov", 90.0f), 60.0f, 120.0f)) *
            (scoped ? console.get_float("zoom_sensitivity_ratio", 1.0f) : 1.0f);
        const float yaw_start = yaw_degrees;
        const LookDelta look =
            look_delta_from_mouse(frame.mouse_dx * zoom_scale, frame.mouse_dy * zoom_scale,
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
        // Online, predict at the server's rate (from its welcome); offline at 128 Hz.
        rules.fixed_dt =
            network ? static_cast<float>(network->server_tick_seconds()) : 1.0f / 128.0f;

        if (!network) {
            MovementRules wanted = rules;
            wanted.gravity = console.get_float("sv_gravity", rules.gravity);
            wanted.accelerate = console.get_float("sv_accelerate", rules.accelerate);
            wanted.friction = console.get_float("sv_friction", rules.friction);
            wanted.air_accelerate = console.get_float("sv_airaccelerate", rules.air_accelerate);
            const MovementRules& current = movement.rules();
            if (wanted.gravity != current.gravity || wanted.accelerate != current.accelerate ||
                wanted.friction != current.friction ||
                wanted.air_accelerate != current.air_accelerate) {
                movement = Movement{wanted};
            }
        }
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
            // CS: the held weapon's speed, capped by sv_maxspeed (320 by default, so no cap).
            input.max_speed = std::min(weapon_def(loadout.active_id()).move_speed,
                                       console.get_float("sv_maxspeed", 320.0f));

            spec_wish = input.wish_dir;
            if (network && (network->round_phase() != 2 || !network->alive())) {
                // Freeze time / round end / dead: do not predict movement.
                input = MovementInput{};
            }

            if (network) {
                const net::InputCommand command = network->send_input(
                    input, wish_yaw, pitch_degrees, now, scoped, frame.use.down);
                last_client_tick = command.client_tick;
                if (scoped && scope_start_tick == kNoScopeTick) {
                    scope_start_tick = command.client_tick;
                }
                state = network->predicted_state();
                if (!was_grounded && state.grounded) {
                    last_land_time = now;
                }
                was_grounded = state.grounded;
                debug_step.stuck = false;
                debug_step.ground_normal =
                    state.grounded ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 0.0f, 0.0f};
            } else {
                if (noclip) {
                    const float yaw_rad = wish_yaw * (kPi / 180.0f);
                    const float pitch_rad = pitch_degrees * (kPi / 180.0f);
                    const Vec3 forward{std::cos(pitch_rad) * std::cos(yaw_rad),
                                       std::cos(pitch_rad) * std::sin(yaw_rad),
                                       std::sin(pitch_rad)};
                    const Vec3 right{std::sin(yaw_rad), -std::cos(yaw_rad), 0.0f};
                    Vec3 fly = forward * frame.move_axis_y() + right * frame.move_axis_x();
                    fly.z += (frame.jump.down ? 1.0f : 0.0f) - (frame.crouch.down ? 1.0f : 0.0f);
                    const float speed = frame.walk.down ? 300.0f : 1000.0f;
                    state.velocity = length(fly) > 0.01f ? normalized(fly) * speed : Vec3{};
                    state.position += state.velocity * rules.fixed_dt;
                    state.grounded = false;
                } else {
                    const MovementStep step = movement.step(state, input, world);
                    state = step.state;
                    debug_step = step;
                }
                if (!was_grounded && state.grounded) {
                    last_land_time = now;
                }
                was_grounded = state.grounded;
                if (practice_mode && !main_menu_open && !pause_open &&
                    !console.get_bool("bot_stop")) {
                    bots::TickContext bot_context;
                    bot_context.world = &world;
                    bot_context.movement = &base_movement;
                    bot_context.now = now;
                    bot_context.dt = rules.fixed_dt;
                    if (session == SessionMode::practice) {
                        bots::TargetSettings t;
                        t.motion = static_cast<bots::TargetSettings::Motion>(
                            std::clamp(console.get_int("aim_bot_motion", 0), 0, 3));
                        t.speed = std::clamp(console.get_float("aim_bot_speed", 1.0f), 0.25f, 2.0f);
                        t.crouch = std::clamp(console.get_int("aim_bot_crouch", 0), 0, 2);
                        t.face_player = console.get_bool("aim_bot_face", true);
                        t.respawn_delay =
                            std::clamp(console.get_float("aim_bot_respawn", 1.0f), 0.0f, 10.0f);
                        t.health =
                            std::clamp(console.get_float("aim_bot_health", 100.0f), 1.0f, 100.0f);
                        const int armor = std::clamp(console.get_int("aim_bot_armor", 0), 0, 2);
                        t.armor = armor > 0 ? 100.0f : 0.0f;
                        t.helmet = armor == 2;
                        t.spread =
                            std::clamp(console.get_float("aim_bot_spread", 0.0f), 0.0f, 400.0f);
                        bot_manager.set_target_settings(t);
                        if (console.get_int("aim_bot_count", 0) != applied_bot_count) {
                            configure_bots();
                        }
                        bot_context.external.push_back(
                            {-1, 0, state.position, state.ducking, local_alive});
                    } else if (local_alive && session_has_combat() &&
                               !console.get_bool("bot_ignore_players")) {
                        bot_context.external.push_back(
                            {-1,
                             static_cast<uint8_t>(session == SessionMode::team_deathmatch ? 1 : 0),
                             state.position, state.ducking, true});
                    }
                    bot_context.smokes = grenades.smoke_centres();
                    bot_context.noises = std::move(pending_noises);
                    pending_noises.clear();
                    bot_manager.set_frozen(console.get_bool("bot_freeze"));
                    bot_shots.clear();
                    bot_manager.tick(bot_context, bot_shots);
                    for (const bots::Shot& shot : bot_shots) {
                        if (shot.shooter >= 0 &&
                            shot.shooter < static_cast<int>(bot_manager.bots().size())) {
                            const WeaponId bot_weapon =
                                bot_manager.bots()[static_cast<std::size_t>(shot.shooter)]
                                    .weapon_id;
                            game_audio.shot(is_valid_weapon(bot_weapon)
                                                ? weapon_def(bot_weapon)
                                                : weapon_def(*find_weapon("rifle")),
                                            shot.origin, false);
                        }
                        if (shot.victim == -1 && local_alive) {
                            game_audio.play("hit_body", 0.45f); // we were hit
                        }
                        if (console.get_bool("r_drawtracers", true)) {
                            tracers.push_back(
                                {shot.origin + normalized(shot.end - shot.origin) * 24.0f, shot.end,
                                 0.08f, 0.08f});
                        }
                        const std::string shooter_name =
                            shot.shooter >= 0 &&
                                    shot.shooter < static_cast<int>(bot_manager.bots().size())
                                ? bot_manager.bots()[static_cast<std::size_t>(shot.shooter)].name
                                : std::string{"World"};
                        if (shot.victim == -1 && local_alive && !console.get_bool("god")) {
                            float damage = shot.damage;
                            if (local_armor > 0.0f) {
                                const float absorbed = std::min(local_armor, damage * 0.5f);
                                local_armor -= absorbed;
                                damage -= absorbed;
                            }
                            local_health -= damage;
                            damage_flash_until = now + 0.35;
                            if (local_health <= 0.0f && !console.get_bool("buddha")) {
                                local_health = 0.0f;
                                local_alive = false;
                                local_respawn_at = now + 3.0;
                                ++local_deaths;
                                ++bot_manager.bots()[static_cast<std::size_t>(shot.shooter)].kills;
                                kill_feed.push_back({shooter_name, player_name, now + 6.0});
                            } else if (local_health <= 0.0f) {
                                local_health = 1.0f;
                            }
                        } else if (shot.killed && shot.victim >= 0) {
                            kill_feed.push_back(
                                {shooter_name,
                                 bot_manager.bots()[static_cast<std::size_t>(shot.victim)].name,
                                 now + 6.0});
                        }
                    }
                }
            }

            jump_pending = false;
            ++tick_in_frame;
            accumulator -= rules.fixed_dt;
            ++sim_tick;
            if (!network && scoped && scope_start_tick == kNoScopeTick) {
                scope_start_tick = static_cast<uint32_t>(sim_tick);
            }
            ++title_ticks;
        }

        if (!network && session != SessionMode::none) {
            if (!local_alive && now >= local_respawn_at) {
                reset_local_player();
            }
            kill_feed.erase(std::remove_if(kill_feed.begin(), kill_feed.end(),
                                           [now](const KillFeedDisplay& entry) {
                                               return entry.expires <= now;
                                           }),
                            kill_feed.end());
            while (kill_feed.size() > 6) {
                kill_feed.erase(kill_feed.begin());
            }
        }

        if (network) {
            network->receive(now);
            console.set_connected(network->welcome_received());
            grenades.sync_network(network->latest_grenades(), game_audio,
                                  network->latest_smoke_holes());
            if (const net::PlayerSnapshot* me = network->local_player()) {
                if (last_flash_serial >= 0 && me->flash_serial != last_flash_serial) {
                    grenades.blind(static_cast<float>(me->flash_amount) / 255.0f);
                }
                last_flash_serial = me->flash_serial;
                if (last_damage_serial >= 0 && me->damage_serial != last_damage_serial) {
                    // A hit from about the same direction refreshes its arrow instead of adding
                    // one.
                    const float world_yaw = static_cast<float>(me->damage_yaw) * (360.0f / 256.0f);
                    DamageArrowState* slot = nullptr;
                    for (DamageArrowState& arrow : damage_arrows) {
                        const float diff =
                            std::abs(std::remainder(arrow.world_yaw - world_yaw, 360.0f));
                        if (arrow.until > now && diff < 25.0f) {
                            slot = &arrow;
                            break;
                        }
                    }
                    if (slot == nullptr) {
                        slot = &damage_arrows[next_damage_arrow];
                        next_damage_arrow = (next_damage_arrow + 1) % damage_arrows.size();
                    }
                    *slot = {world_yaw, now + 1.2};
                }
                last_damage_serial = me->damage_serial;
            }
            state = network->predicted_state();
            const auto players = network->latest_players();
            std::unordered_map<uint32_t, std::string> current_names;
            for (const net::PlayerSnapshot& player : players) {
                current_names[player.player_id] = player.name;
            }
            for (const net::PlayerSnapshot& player : players) {
                const auto previous = previous_alive.find(player.player_id);
                if (previous != previous_alive.end() && previous->second && !player.alive) {
                    std::string killer = "World";
                    if (player.last_killer_id != 0) {
                        const auto current = current_names.find(player.last_killer_id);
                        if (current != current_names.end()) {
                            killer = current->second;
                        } else {
                            const auto old = previous_names.find(player.last_killer_id);
                            if (old != previous_names.end()) {
                                killer = old->second;
                            }
                        }
                    }
                    kill_feed.push_back({killer, player.name, now + 6.0});
                }
                previous_alive[player.player_id] = player.alive;
                previous_names[player.player_id] = player.name;
            }
            kill_feed.erase(std::remove_if(kill_feed.begin(), kill_feed.end(),
                                           [now](const KillFeedDisplay& entry) {
                                               return entry.expires <= now;
                                           }),
                            kill_feed.end());
            while (kill_feed.size() > 6) {
                kill_feed.erase(kill_feed.begin());
            }
            if (!logged_welcome && network->incompatible()) {
                log::error("Cannot join {}: {}", network->server().to_string(),
                           network->last_error());
                logged_welcome = true;
            }
            if (!logged_welcome && network->welcome_received()) {
                log::info("Server assigned player {} ({}, hp {:.0f})", network->player_id(),
                          network->team() == 1 ? "T" : "CT", network->health());
                logged_welcome = true;
            }

            if (frame.buy.pressed) {
                buy_menu_open = !buy_menu_open;
            }
            if (frame.reload.pressed) {
                (void)network->send_reload();
            }
            if (frame.slot_primary.pressed) {
                (void)network->send_select_weapon(0);
            }
            if (frame.slot_secondary.pressed) {
                (void)network->send_select_weapon(1);
            }
            if (frame.slot_melee.pressed) {
                (void)network->send_select_weapon(2);
            }
            if (frame.quick_switch.pressed) {
                (void)console.execute("lastinv");
            }
            loadout.sync_from_server(network->active_weapon(), network->primary_weapon(),
                                     network->secondary_weapon(), network->equipment_weapon());
            for (const net::ChatSnapshot& line : network->latest_chat()) {
                if (std::ranges::find(chat_seen, line.id) != chat_seen.end()) {
                    continue;
                }
                chat_seen[chat_seen_next] = line.id;
                chat_seen_next = (chat_seen_next + 1) % chat_seen.size();
                std::string who = "Player";
                for (const net::PlayerSnapshot& player : network->latest_players()) {
                    if (player.player_id == line.sender) {
                        who = player.name;
                    }
                }
                chat_display.push_back(
                    {std::format("{}{}: {}", line.team_only ? "(Team) " : "", who, line.text),
                     line.team_only, now + 8.0});
                if (chat_display.size() > 6) {
                    chat_display.erase(chat_display.begin());
                }
            }
            if (const uint8_t round_now = static_cast<uint8_t>(network->round_number());
                round_now != buy_round_seen) {
                // A new round: what was bought during the last one is what `rebuy` repeats.
                if (!buys_this_round.empty()) {
                    buys_last_round = std::move(buys_this_round);
                    buys_this_round.clear();
                }
                buy_round_seen = round_now;
            }
            const float health_now = network->health();
            if (health_now < last_network_health - 0.5f) {
                damage_flash_until = now + 0.45;
            }
            last_network_health = health_now;
        } else if (!main_menu_open) {
            if (frame.buy.pressed && practice_mode) {
                buy_menu_open = !buy_menu_open;
                training_open = false;
            }
            if (frame.training.pressed && session == SessionMode::practice) {
                training_open = !training_open;
                buy_menu_open = false;
                training_open = false;
            }
            if (frame.slot_primary.pressed) {
                grenades.equipped = false;
                (void)loadout.select(WeaponSlot::primary);
            }
            if (frame.slot_secondary.pressed) {
                grenades.equipped = false;
                (void)loadout.select(WeaponSlot::secondary);
            }
            if (frame.slot_melee.pressed) {
                grenades.equipped = false;
                (void)loadout.select(WeaponSlot::melee);
            }
            if (frame.quick_switch.pressed) {
                (void)console.execute("lastinv");
            }
            if (frame.slot_grenade.pressed && session_has_combat()) {
                grenades.press_slot();
            }
        }

        combat_world.targets.clear();
        if (!network && practice_mode) {
            for (std::size_t i = 0; i < bot_manager.bots().size(); ++i) {
                const bots::Bot& bot = bot_manager.bots()[i];
                if (!bot.alive || (session == SessionMode::team_deathmatch && bot.team == 1)) {
                    continue;
                }
                CombatTarget target;
                target.id = 1000 + static_cast<int>(i);
                target.health = bot.health;
                target.armor = bot.armor;
                target.helmet = bot.helmet;
                target.alive = true;
                target.hitboxes = make_player_hitboxes(bot.move.position, bot.move.ducking);
                combat_world.targets.push_back(std::move(target));
            }
        } else {
            combat_world.targets.push_back(make_local_target());
        }

        // Weapon state, reload and hitscan firing.
        update_viewmodel();
        Weapon& weapon = loadout.weapon();
        WeaponState& weapon_state = loadout.state();
        loadout.tick(now);
        if (frame.reload.pressed && weapon.start_reload(weapon_state, now)) {
            game_audio.play("reload_out", 0.6f);
        }
        const bool server_playing = !network || (network->alive() && network->team() != 0);
        if (network && frame.fire.pressed && !server_playing) {
            (void)network->send_team(net::kTeamSpectateNext);
        }
        if (network && frame.zoom.pressed && !server_playing) {
            spec_mode = (spec_mode + 1) % 3;
            spec_free_ready = false;
        }
        if (grenades.equipped && !buy_menu_open) {
            if ((frame.fire.pressed || std::exchange(throw_requested, false)) && local_alive &&
                server_playing && !main_menu_open) {
                const float yaw_rad = yaw_degrees * (kPi / 180.0f);
                const float pitch_rad = pitch_degrees * (kPi / 180.0f);
                const Vec3 forward{std::cos(pitch_rad) * std::cos(yaw_rad),
                                   std::cos(pitch_rad) * std::sin(yaw_rad), std::sin(pitch_rad)};
                if (network) {
                    // The server throws from its own eye; we only send the aim and our input tick.
                    const auto type = static_cast<uint8_t>(grenades.selected);
                    const net::PlayerSnapshot* me = network->local_player();
                    if (me != nullptr && me->grenades[type] > 0 && last_client_tick > 0 &&
                        grenades.start_network_throw(now, game_audio)) {
                        (void)network->send_throw(type, forward, last_client_tick, false);
                        grenades.equipped = false; // back to the gun
                    }
                } else {
                    (void)grenades.try_throw(
                        now, state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)}, forward,
                        state.velocity, game_audio);
                }
            }
        } else if (!buy_menu_open && server_playing && frame.fire.down &&
                   grenades.attack_ready(now)) {
            const float yaw_rad = yaw_degrees * (kPi / 180.0f);
            const float pitch_rad = pitch_degrees * (kPi / 180.0f);
            const float cp = std::cos(pitch_rad);

            FireContext fire;
            fire.origin = state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)};
            fire.direction = {cp * std::cos(yaw_rad), cp * std::sin(yaw_rad), std::sin(pitch_rad)};
            fire.horizontal_speed = length_2d(state.velocity);
            fire.grounded = state.grounded;
            fire.crouched = state.ducking > 0.5f;
            if (state.grounded && last_land_time >= 0.0 &&
                now - last_land_time < static_cast<double>(kLandingPenaltySeconds)) {
                fire.seconds_since_land = static_cast<float>(now - last_land_time);
            }
            // Same rule as the server: scoped accuracy only after kScopeInSeconds in the scope.
            const uint32_t input_tick =
                network ? last_client_tick : static_cast<uint32_t>(sim_tick);
            fire.scoped = scope_settled(scoped, scope_start_tick, input_tick, rules.fixed_dt);
            // Cosmetic local spread (tracer, impact). Online the server rolls its own secret spread
            // and its damage result wins; see AGENTS.md.
            fire.rng_seed =
                static_cast<uint64_t>(now * 1000.0) ^ (sim_tick * 0x9E3779B97F4A7C15ULL);
            fire.trigger_pressed = frame.fire.pressed;

            bool shot_fired = false;
            ShotEvent shot;
            if (weapon.try_fire(weapon_state, now, fire, shot)) {
                shot_fired = true;
                scoped = false; // the bolt cycles after every shot: drop out of the scope
                scope_start_tick = kNoScopeTick;
                if (network) {
                    // Server-authoritative hit registration with lag compensation.
                    if (last_client_tick > 0) {
                        network->send_shot(fire.origin, fire.direction, last_client_tick,
                                           static_cast<uint8_t>(loadout.active_id()));
                    }
                    last_shot_status = "sent";
                } else {
                    ++practice_shots;
                    if (practice_first_shot <= 0.0) {
                        practice_first_shot = now;
                    }
                    if (challenge_goal > 0 && challenge_start <= 0.0) {
                        challenge_start = now;
                    }
                    bool any_hit = false;
                    for (const Vec3& pellet_dir : weapon.pellet_directions(shot)) {
                        ShotEvent pellet = shot;
                        pellet.direction = pellet_dir;
                        ResolvedShot hit = resolve_shot(pellet, weapon.def(), combat_world);
                        if (hit.hit_target && !bots::line_of_sight(world, fire.origin, hit.point)) {
                            hit.hit_target = false; // wall in the way
                        }
                        if (hit.hit_target) {
                            any_hit = true;
                            game_audio.play(hit.group == HitGroup::head ? "hit_head" : "hit_body",
                                            0.7f);
                            last_shot_status =
                                std::format("{} {:.0f}", hit_group_name(hit.group), hit.damage);
                            const bool damages = session != SessionMode::practice ||
                                                 !console.get_bool("aim_headshot_only") ||
                                                 hit.group == HitGroup::head;
                            if (hit.target_id >= 1000 && damages) {
                                const std::size_t bot_index =
                                    static_cast<std::size_t>(hit.target_id - 1000);
                                const double spawned_at =
                                    bot_index < bot_manager.bots().size()
                                        ? bot_manager.bots()[bot_index].spawned_at
                                        : 0.0;
                                if (bot_index < bot_manager.bots().size() &&
                                    bot_manager.damage_bot(bot_index, hit.damage, now,
                                                           state.position)) {
                                    ++practice_bot_kills;
                                    if (spawned_at > 0.0 && now - spawned_at < 30.0) {
                                        practice_ttk_sum += now - spawned_at;
                                        ++practice_ttk_count;
                                    }
                                    if (challenge_goal > 0 && challenge_end <= 0.0 &&
                                        ++challenge_kills >= challenge_goal) {
                                        challenge_end = now;
                                        const double time = challenge_end - challenge_start;
                                        double& best = challenge_best[challenge_goal];
                                        if (best <= 0.0 || time < best) {
                                            best = time;
                                        }
                                        console.print(std::format(
                                            "Challenge {} kills: {:.2f}s (best {:.2f}s)",
                                            challenge_goal, time, best));
                                    }
                                    ++local_kills;
                                    game_audio.play("kill", 0.6f);
                                    if (hit.group == HitGroup::head) {
                                        ++practice_headshots;
                                    }
                                    if (session_has_combat()) {
                                        kill_feed.push_back({player_name,
                                                             bot_manager.bots()[bot_index].name,
                                                             now + 6.0});
                                    }
                                    // Dead bots stop absorbing the remaining pellets.
                                    for (CombatTarget& t : combat_world.targets) {
                                        if (t.id == hit.target_id) {
                                            t.alive = false;
                                        }
                                    }
                                }
                            }
                        } else if (!any_hit) {
                            last_shot_status = "miss";
                        }
                    }
                    if (any_hit) {
                        ++practice_hits;
                    }
                    pending_noises.push_back(fire.origin);
                    if (console.get_bool("sv_infinite_ammo")) {
                        weapon_state.ammo_in_mag =
                            std::max(weapon_state.ammo_in_mag, weapon.def().magazine);
                    }
                }
            }
            if (shot_fired) {
                viewmodel_last_fire = now;
                if (!weapon.def().melee && console.get_bool("r_drawviewmodel", true)) {
                    // Spent case flies out to the right of the gun (render only).
                    const float y = yaw_degrees * (kPi / 180.0f);
                    const float p = pitch_degrees * (kPi / 180.0f);
                    const Vec3 fwd{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y),
                                   std::sin(p)};
                    const Vec3 right{std::sin(y), -std::cos(y), 0.0f};
                    const float jitter =
                        static_cast<float>(weapon_state.shots_fired % 7) / 7.0f - 0.5f;
                    const ShellLaunch launch = shell_casing(fire.origin, fwd, right, jitter);
                    Particle shell;
                    shell.position = launch.position;
                    shell.velocity = launch.velocity;
                    shell.color = {0.85f, 0.62f, 0.25f}; // brass
                    shell.life = shell.max_life = 0.7f;
                    shell.size = 0.22f;
                    particles.push_back(shell);
                }
                game_audio.shot(weapon.def(), fire.origin, true);
                // Draw effects along the spread/recoil-adjusted direction, not the raw view ray.
                fire.direction = shot.direction;
                const SurfaceHit surface =
                    trace_surface(world, fire.origin, fire.direction, 3000.0f);
                const Vec3 effect_end = surface.position;
                const Vec3 effect_normal = surface.normal;
                if (surface.hit && !weapon.def().melee) {
                    bullet_decals.add(surface, decal_radius_for_damage(weapon.def().damage), now);
                    game_audio.play_at("impact", effect_end, 0.55f, 1800.0f);
                }
                if (!weapon.def().melee && console.get_bool("r_muzzleflash", true)) {
                    const Vec3 shot_right = normalized(cross(fire.direction, {0.0f, 0.0f, 1.0f}));
                    const Vec3 shot_up = normalized(cross(shot_right, fire.direction));
                    MuzzleFlash flash;
                    flash.position =
                        first_person_muzzle(fire.origin, fire.direction, shot_right, shot_up);
                    flash.forward = fire.direction;
                    flash.size = weapon.def().category == WeaponCategory::pistol ? 1.6f : 2.4f;
                    flash.spin = static_cast<float>(sim_tick % 7u) * 0.9f;
                    flash.time = now;
                    flash.first_person = true;
                    muzzle_flashes.push_back(flash);
                }
                if (console.get_bool("r_drawtracers_firstperson", true)) {
                    tracers.push_back(
                        {fire.origin + fire.direction * 24.0f, effect_end, 0.10f, 0.10f});
                }
                std::uint32_t spark_seed = static_cast<std::uint32_t>(sim_tick * 747796405u) ^
                                           static_cast<std::uint32_t>(tracers.size() * 2891336453u);
                // r_particle_detail 0/1/2: 3/5/8 sparks per impact.
                const int spark_count =
                    std::array{3, 5, 8}[std::clamp(console.get_int("r_particle_detail", 2), 0, 2)];
                for (int i = 0; i < spark_count; ++i) {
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

        RenderCamera camera;
        camera.position = state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)};
        camera.yaw_degrees = yaw_degrees;
        camera.pitch_degrees = pitch_degrees;
        {
            // Render-only feel: aim punch, shot kick and explosion shake. Aim stays yaw/pitch.
            const WeaponState& feel_state = loadout.state();
            const ViewOffset punch = aim_punch(feel_state.recoil_yaw, feel_state.recoil_pitch,
                                               console.get_float("view_recoil_tracking", 0.45f));
            camera_shake.update(static_cast<float>(frame_time));
            const ViewOffset shake = camera_shake.offset();
            camera.yaw_degrees += punch.yaw_degrees + shake.yaw_degrees;
            camera.pitch_degrees +=
                punch.pitch_degrees + shake.pitch_degrees +
                shot_kick_degrees(loadout.weapon().def().category,
                                  static_cast<float>(now - viewmodel_last_fire));
        }
        camera.fov_degrees =
            source_vertical_fov(std::clamp(console.get_float("fov", 90.0f), 60.0f, 120.0f));
        if (scoped) {
            camera.fov_degrees = source_vertical_fov(weapon_def(loadout.active_id()).zoom_fov);
        }
        if (main_menu_open && has_map) {
            // Lobby panorama: agents stand at a spawn; the camera frames them with a slow drift.
            const maps::MapSpawn* spawn = !runtime_map.counter_terrorist_spawns.empty()
                                              ? &runtime_map.counter_terrorist_spawns.front()
                                          : !runtime_map.terrorist_spawns.empty()
                                              ? &runtime_map.terrorist_spawns.front()
                                              : nullptr;
            lobby_anchor = spawn != nullptr ? spawn->position : map_center;
            lobby_yaw = spawn != nullptr ? spawn->angle : 0.0f;
            const float t = static_cast<float>(now);
            const float yaw_rad = lobby_yaw * (kPi / 180.0f);
            const Vec3 forward{std::cos(yaw_rad), std::sin(yaw_rad), 0.0f};
            const Vec3 right{forward.y, -forward.x, 0.0f};
            camera.position = lobby_anchor + forward * 150.0f +
                              right * (-26.0f + std::sin(t * 0.21f) * 8.0f) +
                              Vec3{0.0f, 0.0f, 50.0f + std::sin(t * 0.17f) * 3.0f};
            camera.yaw_degrees = lobby_yaw + 180.0f - 9.0f + std::sin(t * 0.13f) * 1.5f;
            camera.pitch_degrees = -4.0f;
            camera.fov_degrees = 62.0f;
        } else if (!local_alive && !network) {
            // Death cam: pull back and look down at where we died.
            camera.position = camera.position + Vec3{0.0f, 0.0f, 48.0f};
            camera.pitch_degrees = -35.0f;
        } else if (network && (!network->alive() || network->team() == 0)) {
            const net::PlayerSnapshot* watched = nullptr;
            for (const net::PlayerSnapshot& player : network->latest_players()) {
                if (player.player_id == network->spectate_target()) {
                    watched = &player;
                    break;
                }
            }
            if (spec_mode == 0 && watched != nullptr) {
                const float eye = 64.0f - 18.0f * watched->ducking;
                camera.position = watched->position + Vec3{0.0f, 0.0f, eye};
                camera.yaw_degrees = watched->yaw_degrees;
                camera.pitch_degrees = watched->pitch_degrees;
            } else if (spec_mode == 2) {
                const Vec3 focus = watched != nullptr ? watched->position : state.position;
                camera.position = focus + Vec3{0.0f, 0.0f, 900.0f};
                camera.yaw_degrees = 0.0f;
                camera.pitch_degrees = -89.0f;
                camera.fov_degrees = source_vertical_fov(90.0f);
            } else {
                if (!spec_free_ready) {
                    spec_free = camera.position;
                    spec_free_ready = true;
                }
                const float speed = 320.0f * static_cast<float>(frame_time);
                spec_free = spec_free + spec_wish * speed;
                if (frame.jump.down) {
                    spec_free.z += speed;
                }
                if (frame.crouch.down) {
                    spec_free.z -= speed;
                }
                camera.position = spec_free;
                camera.yaw_degrees = yaw_degrees;
                camera.pitch_degrees = pitch_degrees;
            }
        }
        renderer.set_camera(camera);
        if (has_map) {
            const int cell = runtime_pvs.cell_at(camera.position);
            if (cell != visibility_cell) {
                renderer.set_world_visibility(
                    maps::pvs_chunk_visibility(runtime_pvs, camera.position, chunk_bounds));
                visibility_cell = cell;
            }
        }
        game_audio.set_volume(console.get_float("volume", 1.0f), console.get_bool("snd_mute"));
        game_audio.set_listener(camera.position, camera.yaw_degrees);
        if (!main_menu_open && local_alive && (!network || network->alive())) {
            game_audio.movement(GameAudio::kLocalId, state.position, state.velocity, state.grounded,
                                state.ducking > 0.5f, static_cast<float>(frame_time));
        }
        if (network && network->bomb().planted && !main_menu_open) {
            // Beeps speed up as the timer runs out (1 s -> 0.1 s), like a real countdown.
            const double interval = std::clamp(network->bomb().timer / 40.0, 0.1, 1.0);
            if (now >= next_bomb_beep) {
                game_audio.play_at("bomb_beep", network->bomb().position, 0.8f, 2500.0f);
                next_bomb_beep = now + interval;
            }
        }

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
        renderer.set_scene_visible(has_map);
        {
            // Frosted glass: blur the live scene under full-screen menus.
            const bool in_game_overlay = !main_menu_open && (pause_open || settings_open);
            const float blur_target =
                in_game_overlay ? 1.0f : (main_menu_open ? (settings_open ? 0.85f : 0.55f) : 0.0f);
            static float blur_amount = 0.0f;
            blur_amount += (blur_target - blur_amount) *
                           std::min(1.0f, static_cast<float>(frame_time) * 10.0f);
            renderer.set_backdrop_blur(blur_amount, 0.25f * blur_amount);
        }
        renderer.set_sun(sun);
        renderer.set_shadow_quality(console.get_int("r_shadow_quality", 2));
        ose::VideoQuality quality;
        quality.anti_aliasing = console.get_int("r_anti_aliasing", 1);
        quality.shadow_quality = console.get_int("r_shadow_quality", 2);
        quality.dynamic_shadows = console.get_int("r_dynamic_shadows", 1) > 0 ? 1 : 0;
        quality.model_detail = console.get_int("r_model_detail", 2);
        quality.texture_filtering = console.get_int("r_texture_filtering", 4);
        quality.shader_detail = console.get_int("r_shader_detail", 1);
        quality.particle_detail = console.get_int("r_particle_detail", 2);
        quality.ambient_occlusion = console.get_int("r_ambient_occlusion", 2);
        quality.parallax = console.get_int("r_parallax", 0);
        quality.hdr = console.get_int("r_hdr", 1);
        quality.fsr = console.get_int("r_fsr", 0);
        renderer.set_video_quality(main_menu_open ? lobby_quality(quality) : quality);
        renderer.set_hero_textures(console.get_int("r_hero_textures", 1) > 0,
                                   console.get_int("r_hero_budget_mb", 64));
        renderer.set_player_contrast(console.get_bool("r_player_contrast", true));
        renderer.set_exposure(console.get_float("r_exposure", 2.3f));
        renderer.set_vrr(console.get_bool("r_vrr"));
        renderer.set_low_latency(console.get_int("r_low_latency", 1));
        renderer.set_vsync(console.get_bool("vsync"));
        RenderViewmodel viewmodel_render;
        viewmodel_controller.fov =
            std::clamp(console.get_float("viewmodel_fov", viewmodel_controller.fov), 54.0f, 68.0f);
        viewmodel_controller.offsets = {
            std::clamp(console.get_float("viewmodel_offset_x", viewmodel_controller.offsets.x),
                       -2.5f, 2.5f),
            std::clamp(console.get_float("viewmodel_offset_y", viewmodel_controller.offsets.y),
                       -2.0f, 2.0f),
            std::clamp(console.get_float("viewmodel_offset_z", viewmodel_controller.offsets.z),
                       -2.0f, 2.0f)};
        viewmodel_controller.rot_x = console.get_float("viewmodel_rot_x", 0.0f);
        viewmodel_controller.rot_y = console.get_float("viewmodel_rot_y", 0.0f);
        viewmodel_controller.rot_z = console.get_float("viewmodel_rot_z", 0.0f);
        viewmodel_controller.scale =
            std::clamp(console.get_float("viewmodel_scale", 1.0f), 0.1f, 4.0f);
        const bool left_handed = console.get_bool("cl_prefer_lefthanded", false);
        const float offset_x = viewmodel_controller.offsets.x;
        const float offset_y = viewmodel_controller.offsets.y;
        const float offset_z = viewmodel_controller.offsets.z;
        viewmodel_render.fov_degrees = source_vertical_fov(viewmodel_controller.fov);
        viewmodel_render.mirrored = left_handed;
        const bool authored_viewmodel = viewmodel_authored[loadout.active_id()];
        if (authored_viewmodel) {
            // Placement is authored per weapon (WeaponDef::viewmodel_origin, Source-style
            // +x right, +y forward, +z up). Offsets move it from the Classic anchor
            // (2.5 / 0 / -1.5), and kViewmodelPullIn brings the hold closer to the eye.
            // Eye space: +x is screen-right (tests/game/impact_tests.cpp checks every muzzle).
            viewmodel_render.position = viewmodel::authored_viewmodel_position(
                loadout.weapon().def().viewmodel_origin, viewmodel_controller.offsets, left_handed);
        } else {
            viewmodel_render.position =
                // Deeper than before: the Source-style lens is narrower (fov 60 -> 46.8 vertical).
                left_handed ? Vec3{-7.0f - offset_x, -7.0f + offset_z, -21.0f - offset_y}
                            : Vec3{7.0f + offset_x, -7.0f + offset_z, -21.0f - offset_y};
        }
        viewmodel_render.rotation_degrees = {viewmodel_controller.rot_x, viewmodel_controller.rot_y,
                                             viewmodel_controller.rot_z};
        viewmodel_render.scale = viewmodel_controller.scale;

        if (frame_time > 0.0) {
            // The gun slides right as accuracy drops (shots) and left as it recovers.
            const WeaponDef& shifted = loadout.weapon().def();
            const float dt = static_cast<float>(frame_time);
            const float ratio = std::clamp(
                loadout.state().current_spread / std::max(shifted.max_spread, 0.01f), 0.0f, 1.0f);
            const float rate = (ratio - viewmodel_bob.last_spread_ratio) / dt;
            viewmodel_bob.last_spread_ratio = ratio;
            const float target = rate > 0.0f
                                     ? std::min(rate, 1.0f) *
                                           console.get_float("cl_viewmodel_shift_right_amt", 0.75f)
                                     : -std::min(-rate, 1.0f) *
                                           console.get_float("cl_viewmodel_shift_left_amt", 1.5f);
            viewmodel_bob.accuracy_shift +=
                (target - viewmodel_bob.accuracy_shift) * std::min(1.0f, dt * 10.0f);
            viewmodel_render.position.x += viewmodel_bob.accuracy_shift * 0.4f;
        }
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

        {
            // Per-class hold pose (pistols closer and more central, long guns further out),
            // then draw / recoil / reload / sway motion layered on top.
            const WeaponDef& held = loadout.weapon().def();
            Vec3 pose{0.0f, 0.0f, 0.0f};
            switch (held.category) {
            case WeaponCategory::melee:
                pose = {1.5f, -1.0f, 3.0f};
                break;
            case WeaponCategory::pistol:
                pose = {-1.0f, 0.5f, 4.0f};
                break;
            case WeaponCategory::smg:
                pose = {0.0f, 0.0f, 1.5f};
                break;
            case WeaponCategory::sniper:
                pose = {0.5f, 0.0f, -4.0f};
                break;
            case WeaponCategory::shotgun:
            case WeaponCategory::heavy:
                pose = {0.5f, -0.5f, -2.0f};
                break;
            default:
                break;
            }
            const float side = left_handed ? -1.0f : 1.0f;
            if (authored_viewmodel) {
                pose = {};
            }
            viewmodel_render.position.x += pose.x * side;
            viewmodel_render.position.y += pose.y;
            viewmodel_render.position.z += pose.z;

            // Animated rigs author their own draw/fire/reload motion; the procedural fallback
            // below is only for static viewmodels.
            const bool rigged = viewmodel_rig() != nullptr;
            const float draw_t =
                rigged ? 1.0f
                       : std::clamp(static_cast<float>(now - viewmodel_draw_started) / 0.45f, 0.0f,
                                    1.0f);
            const float draw_ease = 1.0f - (1.0f - draw_t) * (1.0f - draw_t) * (1.0f - draw_t);
            viewmodel_render.position.y -= (1.0f - draw_ease) * 10.0f;
            viewmodel_render.rotation_degrees.x -= (1.0f - draw_ease) * 35.0f;

            const float since_fire = static_cast<float>(now - viewmodel_last_fire);
            if (since_fire < 0.2f && !held.melee && !rigged) {
                const float kick = std::exp(-since_fire * 28.0f);
                const float strength = held.category == WeaponCategory::sniper    ? 2.2f
                                       : held.category == WeaponCategory::shotgun ? 1.8f
                                       : held.category == WeaponCategory::pistol  ? 1.2f
                                                                                  : 0.9f;
                viewmodel_render.position.z += kick * 1.6f * strength;
                viewmodel_render.rotation_degrees.x += kick * 4.0f * strength;
            }
            if (loadout.state().reloading && !rigged) {
                const float wave = std::sin(static_cast<float>(now) * 3.0f) * 0.5f + 0.5f;
                viewmodel_render.position.y -= 3.0f + wave * 0.5f;
                viewmodel_render.rotation_degrees.z += 18.0f * side;
                viewmodel_render.rotation_degrees.x -= 8.0f;
            }

            // Sway: the weapon trails mouse movement and springs back.
            const float dt = static_cast<float>(std::min(frame_time, 0.05));
            const float yaw_moved = std::clamp(yaw_degrees - yaw_start, -15.0f, 15.0f);
            viewmodel_sway_x += yaw_moved * 0.06f;
            viewmodel_sway_x -= viewmodel_sway_x * std::min(1.0f, dt * 10.0f);
            viewmodel_sway_y -= viewmodel_sway_y * std::min(1.0f, dt * 10.0f);
            viewmodel_render.position.x += std::clamp(viewmodel_sway_x, -1.5f, 1.5f);
            viewmodel_render.position.y += std::clamp(viewmodel_sway_y, -1.5f, 1.5f);
        }
        if (const maps::SkinnedModel* rig = viewmodel_rig()) {
            const maps::ViewmodelClips& clips = viewmodel_rig_clips[shown_viewmodel];
            const WeaponState& held_state = loadout.state();
            if (held_state.reloading && !viewmodel_was_reloading) {
                // Stretch the clip to the gameplay reload time (the server's timing is the truth).
                const float seconds = static_cast<float>(held_state.reload_end_time - now);
                viewmodel_animator.play(held_state.ammo_in_mag == 0
                                            ? maps::ViewmodelAction::reload_empty
                                            : maps::ViewmodelAction::reload,
                                        clips, *rig, seconds);
            } else if (viewmodel_last_fire != viewmodel_fire_seen) {
                viewmodel_animator.play(maps::ViewmodelAction::fire, clips, *rig);
            } else if (!viewmodel_pending_play.empty()) {
                for (std::size_t i = 0; i < maps::kViewmodelClipNames.size(); ++i) {
                    if (viewmodel_pending_play == maps::kViewmodelClipNames[i]) {
                        viewmodel_animator.play(static_cast<maps::ViewmodelAction>(i), clips, *rig);
                    }
                }
                viewmodel_pending_play.clear();
            } else if (frame.inspect.pressed && !held_state.reloading &&
                       viewmodel_animator.action() == maps::ViewmodelAction::idle) {
                viewmodel_animator.play(maps::ViewmodelAction::inspect, clips, *rig);
            }
            const float anim_rate =
                std::clamp(console.get_float("viewmodel_anim_rate", 1.0f), 0.05f, 2.0f);
            viewmodel_animator.update(static_cast<float>(std::min(frame_time, 0.1)) * anim_rate,
                                      clips, *rig);
            viewmodel_last_palette = viewmodel_palette(*rig, viewmodel_animator);
            renderer.set_viewmodel_joints(viewmodel_last_palette);
        }
        viewmodel_was_reloading = loadout.state().reloading;
        viewmodel_fire_seen = viewmodel_last_fire;
        renderer.set_viewmodel(viewmodel_render);
        renderer.set_viewmodel_visible(console.get_bool("r_drawviewmodel", true) &&
                                       !main_menu_open && !grenades.equipped && !scoped);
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
        for (const Detonation& blast :
             grenades.update(static_cast<float>(frame_time), world, game_audio)) {
            const Vec3 centre = blast.position + Vec3{0.0f, 0.0f, 8.0f};
            pending_noises.push_back(blast.position); // bots turn towards the bang
            if (blast.type == GrenadeType::he) {
                camera_shake.add(explosion_shake_degrees(length(camera.position - centre)), 0.7f);
                for (std::size_t i = 0; i < bot_manager.bots().size(); ++i) {
                    const bots::Bot& bot = bot_manager.bots()[i];
                    const Vec3 chest = bot.move.position + Vec3{0.0f, 0.0f, 40.0f};
                    const float damage = he_damage(length(chest - centre));
                    if (bot.alive && damage > 0.0f && bots::line_of_sight(world, centre, chest) &&
                        bot_manager.damage_bot(i, damage, now, blast.position)) {
                        ++local_kills;
                        game_audio.play("kill", 0.6f);
                        kill_feed.push_back({player_name, bot.name, now + 6.0});
                    }
                }
                const Vec3 chest = state.position + Vec3{0.0f, 0.0f, 40.0f};
                float damage = he_damage(length(chest - centre));
                if (local_alive && damage > 0.0f && !console.get_bool("god") &&
                    bots::line_of_sight(world, centre, chest)) {
                    const float absorbed = std::min(local_armor, damage * 0.5f);
                    local_armor -= absorbed;
                    damage -= absorbed;
                    local_health =
                        std::max(local_health - damage, console.get_bool("buddha") ? 1.0f : 0.0f);
                    damage_flash_until = now + 0.35;
                    if (local_health <= 0.0f) {
                        local_alive = false;
                        local_respawn_at = now + 3.0;
                        ++local_deaths;
                        kill_feed.push_back({player_name, player_name, now + 6.0});
                    }
                }
            } else if (blast.type == GrenadeType::flash) {
                const Vec3 eye = state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)};
                if (local_alive) {
                    grenades.blind(flash_strength(eye, camera_forward, centre,
                                                  bots::line_of_sight(world, eye, centre)));
                }
                for (bots::Bot& bot : bot_manager.bots()) {
                    const Vec3 bot_eye = bot.move.position + Vec3{0.0f, 0.0f, 64.0f};
                    const float yaw = bot.yaw * (kPi / 180.0f);
                    const float strength =
                        flash_strength(bot_eye, {std::cos(yaw), std::sin(yaw), 0.0f}, centre,
                                       bots::line_of_sight(world, bot_eye, centre));
                    if (bot.alive && strength > 0.05f) {
                        bot.blind_until = std::max(bot.blind_until, now + 3.5 * strength);
                    }
                }
            }
        }
        const Vec3 camera_right = normalized(cross(camera_forward, {0.0f, 0.0f, 1.0f}));
        const Vec3 camera_up = normalized(cross(camera_right, camera_forward));
        RenderMesh effect_mesh;
        for (const Tracer& tracer : tracers) {
            append_tracer(effect_mesh, tracer, camera_forward, camera_right, camera_up);
        }
        grenades.append_render(effect_mesh, camera_right, camera_up);
        for (const BulletDecal& decal : bullet_decals.decals()) {
            append_decal(effect_mesh, decal);
        }
        std::erase_if(muzzle_flashes, [&](const MuzzleFlash& flash) {
            return now - flash.time > kMuzzleFlashSeconds;
        });
        for (MuzzleFlash flash : muzzle_flashes) {
            if (flash.first_person) {
                // Follow the gun's barrel tip (it kicks while the flash is alive). The gun is
                // drawn with viewmodel_fov, so map its tip to the world pixel it covers.
                if (scoped || !console.get_bool("r_drawviewmodel", true)) {
                    continue;
                }
                Vec3 tip = viewmodel_muzzle_local;
                if (viewmodel_rig() != nullptr && !viewmodel_last_palette.empty()) {
                    std::vector<Vec3> posed;
                    posed.reserve(viewmodel_weapon_vertices.size());
                    for (const RenderSkinnedVertex& v : viewmodel_weapon_vertices) {
                        posed.push_back(skin_point(v, viewmodel_last_palette));
                    }
                    tip = viewmodel_muzzle(posed);
                }
                float scale = 1.0f;
                const Vec3 eye = viewmodel_to_world_eye(viewmodel_point(viewmodel_render, tip),
                                                        viewmodel_render.fov_degrees,
                                                        camera.fov_degrees, &scale);
                flash.position = camera.position + camera_right * eye.x + camera_up * eye.y -
                                 camera_forward * eye.z;
                flash.size *= scale;
            }
            append_muzzle_flash(effect_mesh, flash, static_cast<float>(now - flash.time),
                                camera_right, camera_up);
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
                    (void)game_audio.remote_ammo(player.player_id, 0xFF, 0, {}, false);
                    continue;
                }
                const Vec3 sound_position =
                    player.position_known ? interpolated.position : player.position;
                const Vec3 sound_velocity =
                    player.position_known ? interpolated.velocity : player.velocity;
                const bool sound_grounded =
                    player.position_known ? interpolated.grounded : player.grounded;
                const bool sound_ducking =
                    player.position_known ? interpolated.ducking > 0.5f : player.ducking > 0.5f;
                if (interpolated.audible) {
                    game_audio.movement(player.player_id, sound_position, sound_velocity,
                                        sound_grounded, sound_ducking,
                                        static_cast<float>(frame_time));
                }
                const bool fired =
                    game_audio.remote_ammo(player.player_id, player.active_weapon, player.ammo,
                                           sound_position, interpolated.audible);
                if (!player.position_known || !interpolated.position_known) {
                    continue;
                }
                if (fired && !weapon_def(player.active_weapon).melee) {
                    // Their shot: flash at the gun, a tracer and a hole where it lands. Cosmetic
                    // only (the server decides hits); spread is not known, so this is the aim line.
                    const float yaw = interpolated.yaw_degrees * (kPi / 180.0f);
                    const float pitch = interpolated.pitch_degrees * (kPi / 180.0f);
                    const Vec3 aim{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                                   std::sin(pitch)};
                    const float eye = 64.0f - 18.0f * interpolated.ducking;
                    const Vec3 muzzle =
                        interpolated.position + Vec3{0.0f, 0.0f, eye - 6.0f} + aim * 26.0f;
                    if (console.get_bool("r_muzzleflash", true)) {
                        muzzle_flashes.push_back({muzzle, aim, 7.0f,
                                                  static_cast<float>(player.ammo % 7u) * 0.9f, now,
                                                  false});
                    }
                    const SurfaceHit surface = trace_surface(world, muzzle, aim, 4000.0f);
                    tracers.push_back({muzzle, surface.position, 0.10f, 0.10f});
                    if (surface.hit) {
                        bullet_decals.add(
                            surface,
                            decal_radius_for_damage(weapon_def(player.active_weapon).damage), now);
                        game_audio.play_at("impact", surface.position, 0.45f, 1800.0f);
                    }
                }
                RemoteAnimation& animation = remote_anims[player.player_id];
                maps::AnimationContext animation_context;
                animation_context.horizontal_speed = length_2d(interpolated.velocity);
                animation_context.vertical_speed = interpolated.velocity.z;
                animation_context.move_angle_degrees =
                    std::atan2(interpolated.velocity.y, interpolated.velocity.x) * (180.0f / kPi) -
                    interpolated.yaw_degrees;
                animation_context.aim_pitch_degrees = interpolated.pitch_degrees;
                animation.activity.observe(player.active_weapon, player.ammo, now);
                animation_context.firing = animation.activity.firing(now);
                animation_context.switching = animation.activity.switching(now);
                animation_context.reloading = player.reloading;
                animation_context.ducking = interpolated.ducking;
                animation_context.grounded = interpolated.grounded;
                animation_context.health = player.health;
                if (network && spec_mode == 0 && player.player_id == network->spectate_target() &&
                    (!network->alive() || network->team() == 0)) {
                    continue; // first-person spectate sits in their eyes
                }
                const std::size_t character_slot = player.team == 2 ? 1 : 0;
                const uint8_t held = player.active_weapon;
                RenderSkinnedPlayer render_player = pose_character(
                    character_slot, animation.machine, animation_context,
                    static_cast<float>(frame_time), interpolated.position, interpolated.yaw_degrees,
                    is_valid_weapon(held) ? held : kNoWeapon,
                    static_cast<float>(player.player_id) * 0.37f);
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
        if (!network && practice_mode && !main_menu_open) {
            if (bot_animations.size() != bot_manager.bots().size()) {
                bot_animations.assign(bot_manager.bots().size(),
                                      maps::AnimationStateMachine(0.15f));
            }
            const bool draw_bot_hitboxes = console.get_bool("r_drawhitboxes", false);
            for (std::size_t i = 0; i < bot_manager.bots().size(); ++i) {
                const bots::Bot& bot = bot_manager.bots()[i];
                // Corpses stay for a few seconds (death animation), then disappear.
                if (!bot.alive && (bot.mode == bots::Mode::target || now - bot.died_at > 3.0)) {
                    continue;
                }
                const float speed = length_2d(bot.move.velocity);
                if (bot.alive) {
                    game_audio.movement(GameAudio::kBotIdBase + static_cast<std::uint32_t>(i),
                                        bot.move.position, bot.move.velocity, bot.move.grounded,
                                        bot.move.ducking > 0.5f, static_cast<float>(frame_time));
                }
                maps::AnimationContext context;
                context.horizontal_speed = speed;
                context.vertical_speed = bot.move.velocity.z;
                context.move_angle_degrees =
                    std::atan2(bot.move.velocity.y, bot.move.velocity.x) * (180.0f / kPi) - bot.yaw;
                context.aim_pitch_degrees = bot.pitch;
                context.ducking = bot.move.ducking;
                context.grounded = bot.move.grounded || bot.mode == bots::Mode::target;
                context.firing = bot.firing_recently(now);
                context.reloading = bot.weapon.reloading;
                context.dead = !bot.alive;
                context.health = bot.health;
                // TDM: teammates wear the attacker kit, enemies the defender kit.
                const std::size_t slot =
                    session == SessionMode::team_deathmatch && bot.team == 1 ? 0 : 1;
                remote_players.push_back(
                    pose_character(slot, bot_animations[i], context, static_cast<float>(frame_time),
                                   bot.move.position, bot.yaw, bot.weapon_id, bot.phase));
                if (draw_bot_hitboxes && bot.alive) {
                    const HitboxSet hitboxes =
                        make_player_hitboxes(bot.move.position, bot.move.ducking);
                    for (std::size_t group = 0; group < hitboxes.boxes.size(); ++group) {
                        append_effect_wire_box(effect_mesh, hitboxes.boxes[group],
                                               {1.0f, 0.4f, 0.2f}, camera_forward, camera_right);
                    }
                }
            }
        }
        if (main_menu_open && has_map) {
            // Lobby panorama: the two faction agents standing in the map, facing the camera.
            static std::array<maps::AnimationStateMachine, 2> lobby_anims{
                maps::AnimationStateMachine(0.15f), maps::AnimationStateMachine(0.15f)};
            const float base_yaw = lobby_yaw;
            const Vec3 forward{std::cos(base_yaw * (kPi / 180.0f)),
                               std::sin(base_yaw * (kPi / 180.0f)), 0.0f};
            const Vec3 right{forward.y, -forward.x, 0.0f};
            for (std::size_t slot = 0; slot < 2; ++slot) {
                const Vec3 position = lobby_anchor + right * (slot == 0 ? -34.0f : 34.0f) +
                                      forward * (slot == 0 ? 0.0f : 10.0f);
                maps::AnimationContext context;
                const WeaponId agent_weapon = slot == 0 ? find_weapon("rifle").value_or(kNoWeapon)
                                                        : find_weapon("rifle").value_or(kNoWeapon);
                remote_players.push_back(
                    pose_character(slot, lobby_anims[slot], context, static_cast<float>(frame_time),
                                   position, base_yaw + 180.0f + (slot == 0 ? 12.0f : -12.0f),
                                   agent_weapon, static_cast<float>(slot) * 0.8f));
            }
        }
        // Dropped weapons: G (or "drop") throws the held gun; walking over one with a free slot
        // picks it up. Online the server does both and sends the list; offline we simulate here.
        // With the knife out, that same drop drops the bomb when this player is carrying it.
        const bool want_drop =
            (frame.drop.pressed || std::exchange(drop_requested, false)) && local_alive;
        const auto draw_dropped = [&](WeaponId item_weapon, float x, float y, float z,
                                      float item_yaw) {
            if (!is_valid_weapon(item_weapon)) {
                return;
            }
            RenderSkinnedPlayer item; // no joints: the renderer draws only the weapon
            item.weapon_slot = static_cast<int>(item_weapon) + 1;
            const float yaw = item_yaw * (kPi / 180.0f);
            const float c = std::cos(yaw), s = std::sin(yaw);
            // Weapon space: barrel +X, top +Z, side Y. Yaw about Z, then a 90 degree roll about the
            // barrel so it lies on its side.
            item.weapon_transform = {c, s, 0, 0, 0, 0, 1, 0, s, -c, 0, 0, x, y, z + 1.5f, 1};
            remote_players.push_back(std::move(item));
        };
        if (network) {
            if (want_drop) {
                (void)network->send_drop();
            }
            for (const net::DroppedWeaponSnapshot& d : network->latest_dropped()) {
                draw_dropped(d.weapon, d.position.x, d.position.y, d.position.z, d.yaw_degrees);
            }
        } else {
            if (want_drop) {
                WeaponState dropped_state;
                if (const WeaponId id = loadout.drop_active(dropped_state); id != kNoWeapon) {
                    dropped_weapons.drop(
                        id, dropped_state.ammo_in_mag, dropped_state.reserve_ammo,
                        {state.position.x, state.position.y, state.position.z + 56.0f}, yaw_degrees,
                        {state.velocity.x, state.velocity.y, state.velocity.z});
                }
            }
            // Bots that just died drop their gun (not knives), with a full magazine.
            const auto& bots_now = bot_manager.bots();
            bot_was_alive.resize(bots_now.size(), false);
            for (std::size_t b = 0; b < bots_now.size(); ++b) {
                const bots::Bot& bot = bots_now[b];
                if (bot_was_alive[b] && !bot.alive && is_valid_weapon(bot.weapon_id) &&
                    weapon_def(bot.weapon_id).slot != WeaponSlot::melee &&
                    weapon_def(bot.weapon_id).slot != WeaponSlot::equipment) {
                    const WeaponDef& def = weapon_def(bot.weapon_id);
                    const Vec3& p = bot.move.position;
                    dropped_weapons.drop(bot.weapon_id, def.magazine, def.reserve,
                                         {p.x, p.y, p.z + 40.0f}, bot.yaw,
                                         {bot.move.velocity.x, bot.move.velocity.y, 0.0f});
                }
                bot_was_alive[b] = bot.alive;
            }
            dropped_weapons.step(static_cast<float>(frame_time), [&](float x, float y, float z) {
                return world.floor_height(x, y, z);
            });
            if (local_alive) {
                if (const auto taken = dropped_weapons.take_near(
                        {state.position.x, state.position.y, state.position.z},
                        [&](WeaponId id) { return !loadout.has(weapon_def(id).slot); })) {
                    loadout.pick_up(taken->weapon, taken->ammo_in_mag, taken->reserve_ammo);
                }
            }
            for (const DroppedWeapon& d : dropped_weapons.items()) {
                draw_dropped(d.weapon, d.position[0], d.position[1], d.position[2], d.yaw_degrees);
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
                hud.round_end_reason = network->round_end_reason();
                hud.round_number = network->round_number();
                hud.score_t = network->score_terrorists();
                hud.score_ct = network->score_counter_terrorists();
                hud.alive_t = network->alive_terrorists();
                hud.alive_ct = network->alive_counter_terrorists();
                hud.phase_time_left = network->phase_time_left();
                hud.bomb_planted = network->bomb().planted;
                hud.bomb_dropped = network->bomb().dropped;
                hud.bomb_timer = network->bomb().timer;
                hud.plant_progress = network->bomb().plant_progress;
                hud.defuse_progress = network->bomb().defuse_progress;
                hud.bomb_x = network->bomb().position.x;
                hud.bomb_y = network->bomb().position.y;
                if (const net::PlayerSnapshot* local = network->local_player()) {
                    hud.carrying_bomb = local->has_bomb;
                    hud.has_defuse_kit = local->has_defuse_kit;
                    hud.helmet = local->helmet;
                    hud.spec_mode = spec_mode;
                    hud.spectate_name.clear();
                    for (const net::PlayerSnapshot& player : network->latest_players()) {
                        if (player.player_id == local->spectate_target) {
                            hud.spectate_name = player.name;
                            break;
                        }
                    }
                }
                hud.team = network->team();
                hud.alive = network->alive();
                hud.reloading = network->reloading();
                for (const net::PlayerSnapshot& player : network->latest_players()) {
                    if (player.player_id == network->player_id() ||
                        player.team != network->team()) {
                        continue; // radar shows teammates only
                    }
                    hud.radar_blips.push_back({player.position.x, player.position.y, player.team,
                                               player.alive, player.has_bomb});
                }
                hud.show_scoreboard = frame.scoreboard.down;
                for (const net::PlayerSnapshot& player : network->latest_players()) {
                    ui::ScoreboardPlayer row;
                    row.name = player.name;
                    row.team = player.team;
                    row.kills = player.kills;
                    row.deaths = player.deaths;
                    row.ping_ms = player.ping_ms;
                    row.money = player.money;
                    row.alive = player.alive;
                    row.local = player.player_id == network->player_id();
                    hud.scoreboard.push_back(std::move(row));
                }
                std::sort(hud.scoreboard.begin(), hud.scoreboard.end(),
                          [](const ui::ScoreboardPlayer& a, const ui::ScoreboardPlayer& b) {
                              if (a.team != b.team) {
                                  return a.team < b.team;
                              }
                              if (a.kills != b.kills) {
                                  return a.kills > b.kills;
                              }
                              return a.name < b.name;
                          });
                for (const KillFeedDisplay& entry : kill_feed) {
                    hud.kill_feed.push_back({entry.killer, entry.victim,
                                             entry.killer == player_name,
                                             static_cast<float>(entry.expires - now)});
                }
            } else {
                hud.health = static_cast<int>(std::ceil(local_health));
                hud.armor = static_cast<int>(local_armor);
                hud.money = 16000;
                hud.team = session == SessionMode::team_deathmatch ? 1 : 1;
                hud.alive = local_alive;
                hud.reloading = loadout.state().reloading;
                hud.practice = session == SessionMode::practice;
                hud.free_buy = true;
                hud.practice_kills = practice_bot_kills;
                hud.practice_shots = practice_shots;
                hud.practice_hits = practice_hits;
                hud.practice_headshots = practice_headshots;
                hud.practice_ttk = practice_ttk_count > 0
                                       ? static_cast<float>(practice_ttk_sum / practice_ttk_count)
                                       : 0.0f;
                const double minutes =
                    practice_first_shot > 0.0 ? (now - practice_first_shot) / 60.0 : 0.0;
                hud.practice_kpm =
                    minutes > 0.05 ? static_cast<float>(practice_bot_kills / minutes) : 0.0f;
                hud.challenge_goal = challenge_goal;
                hud.challenge_kills = challenge_kills;
                hud.challenge_time =
                    challenge_start > 0.0
                        ? static_cast<float>((challenge_end > 0.0 ? challenge_end : now) -
                                             challenge_start)
                        : 0.0f;
                hud.challenge_done = challenge_end > 0.0;
                {
                    const auto best = challenge_best.find(challenge_goal);
                    hud.challenge_best =
                        best != challenge_best.end() ? static_cast<float>(best->second) : 0.0f;
                }
                for (const bots::Bot& bot : bot_manager.bots()) {
                    const bool teammate = session == SessionMode::team_deathmatch && bot.team == 1;
                    hud.radar_blips.push_back({bot.move.position.x, bot.move.position.y,
                                               static_cast<uint8_t>(teammate ? 1 : 0), bot.alive});
                }
                for (const KillFeedDisplay& entry : kill_feed) {
                    hud.kill_feed.push_back({entry.killer, entry.victim,
                                             entry.killer == player_name,
                                             static_cast<float>(entry.expires - now)});
                }
                if (session_has_combat()) {
                    hud.show_scoreboard = frame.scoreboard.down || !local_alive;
                    ui::ScoreboardPlayer me;
                    me.name = player_name;
                    me.team = session == SessionMode::team_deathmatch ? 1 : 2;
                    me.kills = static_cast<uint16_t>(local_kills);
                    me.deaths = static_cast<uint16_t>(local_deaths);
                    me.alive = local_alive;
                    me.local = true;
                    hud.scoreboard.push_back(me);
                    for (const bots::Bot& bot : bot_manager.bots()) {
                        ui::ScoreboardPlayer row;
                        row.name = "BOT " + bot.name;
                        row.team = session == SessionMode::team_deathmatch ? bot.team : 2;
                        row.kills = static_cast<uint16_t>(bot.kills);
                        row.deaths = static_cast<uint16_t>(bot.deaths);
                        row.alive = bot.alive;
                        hud.scoreboard.push_back(std::move(row));
                    }
                    std::sort(hud.scoreboard.begin(), hud.scoreboard.end(),
                              [](const ui::ScoreboardPlayer& a, const ui::ScoreboardPlayer& b) {
                                  if (a.team != b.team) {
                                      return a.team < b.team;
                                  }
                                  return a.kills > b.kills;
                              });
                }
            }
            hud.ammo = loadout.state().ammo_in_mag;
            hud.reserve = loadout.state().reserve_ammo;
            if (network) {
                hud.ammo = network->ammo();
                hud.reserve = network->reserve();
            }
            hud.loadout = {loadout.in(WeaponSlot::primary), loadout.in(WeaponSlot::secondary),
                           loadout.in(WeaponSlot::melee), loadout.in(WeaponSlot::equipment)};
            hud.active_slot = static_cast<uint8_t>(loadout.active_slot());
            hud.player_x = state.position.x;
            hud.player_y = state.position.y;
            hud.player_yaw = yaw_degrees;
            hud.radar_scale = console.get_float("cl_radar_scale", 0.7f);
            std::vector<ui::RadarRect> radar_geometry;
            radar_geometry.reserve(world.boxes().size());
            for (const Aabb& box : world.boxes()) {
                ui::RadarRect rect{box.min.x, box.min.y, box.max.x, box.max.y};
                const bool floor = box.max.z <= state.position.z + 4.0f &&
                                   (box.max.x - box.min.x) * (box.max.y - box.min.y) > 16384.0f;
                rect.kind = floor ? ui::RadarRect::Kind::floor : ui::RadarRect::Kind::obstacle;
                radar_geometry.push_back(rect);
            }
            for (const maps::MapZone& zone : runtime_map.bombsites) {
                radar_geometry.push_back({zone.box.min.x, zone.box.min.y, zone.box.max.x,
                                          zone.box.max.y, ui::RadarRect::Kind::bombsite});
            }
            // Floors first so walls and sites draw on top.
            std::stable_partition(
                radar_geometry.begin(), radar_geometry.end(),
                [](const ui::RadarRect& r) { return r.kind == ui::RadarRect::Kind::floor; });
            hud.radar_geometry = &radar_geometry;
            hud.damage_flash = static_cast<float>(std::max(0.0, damage_flash_until - now) / 0.45);
            std::erase_if(chat_display,
                          [now](const ChatDisplay& line) { return line.until <= now; });
            hud.chat.clear();
            for (const ChatDisplay& line : chat_display) {
                hud.chat.push_back({line.text, line.team_only,
                                    static_cast<float>(std::min(1.0, (line.until - now) / 1.5))});
            }
            for (std::size_t i = 0; i < damage_arrows.size(); ++i) {
                const double left = damage_arrows[i].until - now;
                hud.damage_arrows[i] = {
                    std::remainder(damage_arrows[i].world_yaw - camera.yaw_degrees, 360.0f),
                    left > 0.0 ? static_cast<float>(std::min(1.0, left / 0.6)) : 0.0f};
            }
            hud.grenade = grenades.equipped ? grenade_name(grenades.selected) : nullptr;
            hud.buy_grenades = network != nullptr;
            hud.grenades = {};
            if (network) {
                if (const net::PlayerSnapshot* me = network->local_player()) {
                    hud.grenades = me->grenades;
                }
            }
            hud.flash = grenades.flash;
            if (!buy_menu_open) {
                inventory_open = false;
            }
            hud.buy_menu_open = buy_menu_open;
            hud.inventory_open = inventory_open;
            hud.loadout_pistol = console.get_cvar("loadout_pistol");
            hud.loadout_rifle = console.get_cvar("loadout_rifle");
            hud.loadout_heavy = console.get_cvar("loadout_heavy");
            hud.safezone_x = console.get_float("safezonex", 1.0f);
            hud.safezone_y = console.get_float("safezoney", 1.0f);
            hud.hud_scale = console.get_float("hud_scaling", 1.0f);
            hud.scoped = scoped;
            hud.crosshair.style = console.get_int("cl_crosshairstyle", 2);
            hud.crosshair.size = console.get_float("cl_crosshairsize", 5.0f);
            hud.crosshair.gap = console.get_float("cl_crosshairgap", 0.0f);
            hud.crosshair.thickness = console.get_float("cl_crosshairthickness", 0.5f);
            hud.crosshair.t_style = console.get_bool("cl_crosshair_t");
            hud.crosshair.dot = console.get_bool("cl_crosshairdot");
            hud.crosshair.outline = console.get_bool("cl_crosshair_drawoutline", true);
            hud.crosshair.red = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshaircolor_r", 80), 0, 255));
            hud.crosshair.green = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshaircolor_g", 255), 0, 255));
            hud.crosshair.blue = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshaircolor_b", 120), 0, 255));
            hud.crosshair.alpha =
                static_cast<uint8_t>(std::clamp(console.get_int("cl_crosshairalpha", 200), 0, 255));
            hud.crosshair.outline_red = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_r", 0), 0, 255));
            hud.crosshair.outline_green = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_g", 0), 0, 255));
            hud.crosshair.outline_blue = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_b", 0), 0, 255));
            hud.crosshair.outline_alpha = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_a", 180), 0, 255));
            hud.crosshair.dynamic_spread =
                loadout.state().current_spread * 4.0f +
                (state.grounded ? 0.0f : std::min(length_2d(state.velocity) * 0.03f, 12.0f));
            if (!settings_open && !console_open && !main_menu_open && !pause_open &&
                console.get_bool("cl_drawhud", true)) {
                const ui::HudActions actions = ui::draw_hud(hud);
                if (actions.close_buy_menu) {
                    buy_menu_open = false;
                    inventory_open = false;
                    training_open = false;
                }
                if (actions.toggle_inventory) {
                    inventory_open = !inventory_open;
                }
                if (actions.equip_loadout != nullptr) {
                    if (const char* cvar = loadout_cvar_for(actions.equip_loadout)) {
                        (void)console.set_cvar(cvar, actions.equip_loadout);
                    }
                }
                if (actions.buy_item >= 0) {
                    if (network) {
                        (void)network->send_buy(static_cast<uint8_t>(actions.buy_item));
                        buys_this_round.push_back(static_cast<uint8_t>(actions.buy_item));
                    } else if (actions.buy_item < ui::kHudBuyDecoy) {
                        loadout.give(static_cast<WeaponId>(actions.buy_item), true);
                    }
                }
            }

            if (training_open && session == SessionMode::practice && !network && !main_menu_open) {
                ui::draw_training_panel(console);
            }

            if (main_menu_open) {
                MainMenuContext menu_context{
                    console,
                    now,
                    has_map,
                    running,
                    settings_open,
                    menu_tab,
                    menu_card,
                    menu_map,
                    menu_address,
                    menu_status,
                    player_name,
                    start_session,
                    start_network,
                    platform.scancode_display_name(platform.binding(InputAction::console))};
                draw_main_menu(menu_context);
            }

            if (pause_open && !main_menu_open && !settings_open) {
                pause_appear = std::min(1.0f, pause_appear + static_cast<float>(frame_time) * 4.0f);
                switch (ui::fe::pause_menu(session_name(session),
                                           has_map ? runtime_map.name.c_str() : "", pause_appear)) {
                case ui::fe::PauseAction::resume:
                    pause_open = false;
                    break;
                case ui::fe::PauseAction::settings:
                    settings_open = true;
                    break;
                case ui::fe::PauseAction::leave:
                    leave_to_menu();
                    break;
                case ui::fe::PauseAction::quit:
                    running = false;
                    break;
                case ui::fe::PauseAction::none:
                    break;
                }
            }

            if (console.get_bool("cl_showpos") && !main_menu_open) {
                const std::string text = std::format(
                    "name: {}\npos:  {:.2f} {:.2f} {:.2f}\nang:  {:.2f} {:.2f} 0.00\nvel:  {:.2f}",
                    player_name, state.position.x, state.position.y, state.position.z,
                    -pitch_degrees, yaw_degrees, length(state.velocity));
                ImGui::GetForegroundDrawList()->AddText(
                    {ImGui::GetIO().DisplaySize.x - 260.0f, 120.0f}, IM_COL32(255, 255, 255, 230),
                    text.c_str());
            }

            if (settings_open) {
                SettingsContext settings_context{console,
                                                 platform,
                                                 network,
                                                 settings_open,
                                                 main_menu_open,
                                                 settings_category,
                                                 settings_feedback,
                                                 settings_width,
                                                 settings_height,
                                                 settings_refresh_hz,
                                                 current_display_mode,
                                                 resolutions,
                                                 mouse_dpi,
                                                 g_binding_action,
                                                 &save_bindings_now};
                draw_settings_screen(settings_context);
            }

            if (chat_open) {
                const ImVec2 display = ImGui::GetIO().DisplaySize;
                ImGui::SetNextWindowPos(ImVec2(display.x * 0.02f, display.y * 0.55f));
                ImGui::SetNextWindowSize(ImVec2(display.x * 0.35f, 0.0f));
                ImGui::Begin("##chat", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings);
                if (!chat_fresh && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
                    chat_team = !chat_team;
                }
                ImGui::TextUnformatted(chat_team ? "[TEAM] Tab: all chat" : "[ALL] Tab: team chat");
                ImGui::SetKeyboardFocusHere();
                ImGui::SetNextItemWidth(-1.0f);
                char buffer[96]{};
                std::snprintf(buffer, sizeof(buffer), "%s", chat_text.c_str());
                const bool entered = ImGui::InputText("##chat_text", buffer, sizeof(buffer),
                                                      ImGuiInputTextFlags_EnterReturnsTrue);
                chat_text = buffer;
                if (entered && !chat_fresh) {
                    if (!chat_text.empty() && network) {
                        network->send_chat(chat_text, chat_team);
                    }
                    chat_open = false;
                }
                chat_fresh = false;
                ImGui::End();
            }

            if (console_open) {
                ConsoleWindowContext console_context{console,
                                                     platform,
                                                     console_open,
                                                     console_focus,
                                                     console_scroll_to_bottom,
                                                     console_window_placed,
                                                     console_input,
                                                     console_history,
                                                     console_history_index,
                                                     console_last_input,
                                                     console_suggestion_index};
                draw_console_window(console_context);
            }

            if (console.get_bool("cl_showmovement") && !main_menu_open) {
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

            const int showfps = console.get_int("cl_showfps", 0);
            if (showfps > 0 && !main_menu_open) {
                const int instant_fps =
                    raw_frame_time > 0.0 ? static_cast<int>(1.0 / raw_frame_time) : 0;
                const std::string level = showfps_level_name(current_map_path);
                std::string line;
                int shown = instant_fps;
                if (showfps == 2) {
                    const float sample = static_cast<float>(instant_fps);
                    smoothed_fps =
                        smoothed_fps < 0.0f ? sample : smoothed_fps * 0.9f + sample * 0.1f;
                    shown = static_cast<int>(smoothed_fps);
                    if (showfps_low < 0 || instant_fps < showfps_low) {
                        showfps_low = instant_fps;
                    }
                    if (showfps_high < 0 || instant_fps > showfps_high) {
                        showfps_high = instant_fps;
                    }
                    line = showfps_text_smooth(shown, showfps_low, showfps_high, level);
                } else {
                    smoothed_fps = -1.0f;
                    showfps_low = -1;
                    showfps_high = -1;
                    line = showfps_text(shown, level);
                }
                const FpsColor color = showfps_color(shown);
                ImGui::SetNextWindowPos({2.0f, 2.0f}, ImGuiCond_Always);
                ImGui::SetNextWindowBgAlpha(0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{color.r / 255.0f, color.g / 255.0f,
                                                            color.b / 255.0f, 1.0f});
                ImGui::Begin("##fps_counter", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                 ImGuiWindowFlags_NoInputs);
                ImGui::TextUnformatted(line.c_str());
                ImGui::End();
                ImGui::PopStyleColor();
                ImGui::PopStyleVar(2);
            } else {
                smoothed_fps = -1.0f;
                showfps_low = -1;
                showfps_high = -1;
            }

            if (perf_overlay) {
                const int fps_now =
                    raw_frame_time > 0.0 ? static_cast<int>(1.0 / raw_frame_time) : 0;
                const PerfOverlayLines lines = perf_overlay_lines(
                    fps_now, frame_stats.one_percent_low_fps(), cpu_stats.average_ms(),
                    cpu_stats.percentile_ms(0.99), gpu_stats.count() > 0, gpu_stats.average_ms(),
                    gpu_stats.percentile_ms(0.99));
                const float perf_y = (showfps > 0 && !main_menu_open) ? 20.0f : 2.0f;
                ImGui::SetNextWindowPos({2.0f, perf_y}, ImGuiCond_Always);
                ImGui::SetNextWindowBgAlpha(0.45f);
                ImGui::Begin("##perf_overlay", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                                 ImGuiWindowFlags_NoInputs);
                ImGui::TextUnformatted(lines.fps.c_str());
                ImGui::TextUnformatted(lines.cpu.c_str());
                ImGui::TextUnformatted(lines.gpu.c_str());
                if (console.get_int("r_perf_overlay", 0) >= 2) {
                    // These describe the previous submitted frame: UI is built before draw().
                    const std::string passes = perf_pass_line(renderer.last_gpu_passes());
                    const std::string memory =
                        perf_draw_line(renderer.last_frame_stats(), renderer.texture_memory_bytes(),
                                       renderer.mesh_memory_bytes());
                    ImGui::TextUnformatted(passes.c_str());
                    ImGui::TextUnformatted(memory.c_str());
                }
                ImGui::End();
            }

            const int net_graph = console.get_int("net_graph", 0);
            if (net_graph > 0 && !main_menu_open) {
                const ImVec2 display = ImGui::GetIO().DisplaySize;
                const OverlayAnchor anchor =
                    net_graph_anchor(display.x, display.y, console.get_int("net_graphpos", 1),
                                     console.get_int("net_graphheight", 64));
                ImGui::SetNextWindowPos({anchor.x, anchor.y}, ImGuiCond_Always,
                                        ImVec2{anchor.pivot_x, anchor.pivot_y});
                ImGui::SetNextWindowBgAlpha(0.45f);
                ImGui::Begin("##net_graph", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
                ImGui::Text("fps %.0f  frame %.2f ms", ImGui::GetIO().Framerate,
                            1000.0f / std::max(ImGui::GetIO().Framerate, 1.0f));
                ImGui::Text("tick %llu  sim %.0f Hz", static_cast<unsigned long long>(sim_tick),
                            1.0 / rules.fixed_dt);
                if (network) {
                    ImGui::Text("ping %.0f ms  snapshots %llu", network->rtt_seconds() * 1000.0,
                                static_cast<unsigned long long>(network->snapshots_received()));
                    ImGui::Text("pred err %.2f  ack %u", network->last_prediction_error(),
                                network->last_acknowledged());
                } else {
                    ImGui::Text("local  bots %zu  kills %d", bot_manager.bots().size(),
                                practice_bot_kills);
                }
                ImGui::End();
            }
        }

        // Draw the first shader-driven geometry. The clear colour still reflects
        // horizontal speed for quick visual feedback.
        const float speed = length_2d(state.velocity);
        const float tint = std::min(speed / 1000.0f, 1.0f);
        const bool capture_this_frame =
            (!options.screenshot_path.empty() && max_frames > 0 && frame_count + 1 == max_frames) ||
            !console_capture_path.empty();
        if (capture_this_frame) {
            renderer.request_backbuffer_capture();
        }
        renderer.set_gpu_timing(timing_enabled);
        const double before_draw = timing_enabled ? now_seconds() : 0.0;
        if (!renderer.draw(0.04f + tint * 0.10f, 0.05f, 0.08f)) {
            log::error("Renderer draw failed; exiting.");
            break;
        }
        if (capture_this_frame) {
            const std::filesystem::path screenshot_out{
                console_capture_path.empty() ? options.screenshot_path : console_capture_path};
            console_capture_path.clear();
            std::error_code dir_error;
            if (screenshot_out.has_parent_path()) {
                std::filesystem::create_directories(screenshot_out.parent_path(), dir_error);
            }
            std::string capture_error;
            if (renderer.capture_backbuffer(screenshot_out.string(), capture_error)) {
                log::info("Screenshot written to {}", screenshot_out.string());
            } else {
                log::warn("Screenshot failed ({}): {}", screenshot_out.string(), capture_error);
            }
        }
        if (timing_enabled) {
            const double cpu_ms =
                (before_draw - cpu_work_start) * 1000.0 + renderer.last_submit_cpu_ms();
            const double gpu_ms = renderer.last_gpu_ms();
            if (!benchmark_mode) {
                cpu_stats.add(cpu_ms);
                if (gpu_ms >= 0.0) {
                    gpu_stats.add(gpu_ms);
                }
            }
            if (benchmark_mode) {
                benchmark_run.add(raw_frame_time * 1000.0, cpu_ms, gpu_ms,
                                  renderer.last_gpu_passes(), renderer.last_frame_stats(),
                                  renderer.gpu_sample_serial());
            }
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
                const char* weapon_name = loadout.weapon().def().name.c_str();
                const std::string buy_hint = buy_menu_open ? " BUY" : "";
                match_status =
                    std::format("{} r{} {} {}:{} {:.0f}s ${} {} | {} {}/{}{}{}{}", team,
                                network->round_number(), phase, network->score_terrorists(),
                                network->score_counter_terrorists(), network->phase_time_left(),
                                network->money(), network->alive() ? "alive" : "dead", weapon_name,
                                network->ammo(), network->reserve(),
                                network->reloading() ? " R" : "", bomb, buy_hint);
            }

            if (main_menu_open) {
                platform.set_title("Open-Strike");
            } else {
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
                    state.ducking, loadout.state().ammo_in_mag, loadout.state().reserve_ammo,
                    last_shot_status));
            }
            title_timer = 0.0;
            frames_since_title = 0;
            title_ticks = 0;
        }

        // Allow Alt+F4 / window close to be handled promptly next iteration.
        running = running && platform.valid(); // keep a quit requested this frame
        ++frame_count;
        if (max_frames > 0 && frame_count >= max_frames) {
            log::info("Smoke frame limit reached ({}).", max_frames);
            running = false;
        }
    }

    if (benchmark_mode) {
        BenchmarkMeta meta;
        const std::time_t now =
            std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &now);
#else
        gmtime_r(&now, &utc);
#endif
        char stamp[32]{};
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &utc);
        meta.timestamp = stamp;
        meta.gpu = renderer.gpu_name();
        meta.preset =
#ifdef NDEBUG
            "release";
#else
            "debug";
#endif
        meta.map = map_path;
        meta.width = window_width;
        meta.height = window_height;
        meta.render_scale = fsr_render_scale(console.get_int("r_fsr", 0));
        meta.msaa = renderer.msaa_samples();
        meta.shadow_size = 1 << (9 + std::clamp(console.get_int("r_shadow_quality", 2), 0, 3));
        meta.texture_bytes = renderer.texture_memory_bytes();
        meta.mesh_bytes = renderer.mesh_memory_bytes();
        meta.material_layers = static_cast<std::uint32_t>(material_layer_names().size());
        meta.hero_layers = renderer.hero_layer_count();
        meta.hero_enabled = renderer.hero_textures_enabled();
        meta.warmup_frames = options.benchmark_warmup;
        if (benchmark_run.samples() == 0) {
            log::warn("Benchmark produced no samples (warm-up {} of {} frames).",
                      options.benchmark_warmup, benchmark_run.frames_seen());
        } else {
            const std::string summary = benchmark_summary(meta, benchmark_run);
            log::info("{}", summary);
            console.print(summary, ConsoleColor::info);
        }
        const std::filesystem::path out = options.benchmark_out.empty()
                                              ? std::filesystem::path{"render_bench.json"}
                                              : std::filesystem::path{options.benchmark_out};
        std::error_code directory_error;
        if (out.has_parent_path()) {
            std::filesystem::create_directories(out.parent_path(), directory_error);
        }
        std::ofstream stream(out, std::ios::binary);
        stream << benchmark_json(meta, benchmark_run);
        if (!stream) {
            log::warn("Could not write benchmark report to {}", out.string());
        } else {
            log::info("Benchmark report written to {}", out.string());
        }
    }

    log::info("Main loop ended; shutting down");
    std::string config_save_error;
    if (!benchmark_mode && !console.save_config(config_save_error)) {
        log::warn("Could not save config: {}", config_save_error);
    }

    platform.set_relative_mouse(false);
    if (network) {
        (void)network->send_disconnect();
        network->close();
    }
    stop_listen();
    game_audio.shutdown();
    renderer.shutdown();
    platform.destroy();
    log::info("Client exited after {} simulation ticks and {} shots; frames {} "
              "(avg {:.2f} ms, p99 {:.2f} ms, 1% low {:.0f} FPS).",
              sim_tick, loadout.state().shots_fired, frame_stats.count(), frame_stats.average_ms(),
              frame_stats.percentile_ms(0.99), frame_stats.one_percent_low_fps());
    if (network) {
        log::info("Network: player {} | snapshots {} | avg correction {:.2f} | hp {:.0f}",
                  network->player_id(), network->snapshots_received(),
                  network->average_prediction_error(), network->health());
    }
    return 0;
}
