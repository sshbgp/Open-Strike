// Open-Strike Wrench — editor foundation.
//
// A 2D brush/entity map editor plus a data-driven weapon maker. This is the first
// Wrench slice: brush/room blockouts, spawns, bombsites, buy zones, lights, and
// weapon stats, saved as Open-Strike JSON documents.

#include "editor/wrench/assets.h"
#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/recent.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/platform/platform.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/maps/bsp.h"
#include "game/maps/map_geometry.h"
#include "game/maps/wmap_loader.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

using namespace ose;

enum class Tool {
    select,
    brush,
    terrorist_spawn,
    counter_spawn,
    bombsite_a,
    bombsite_b,
    buyzone,
    light,
    prop,
};

constexpr const char* kMapPath = "assets/maps/wrench_map.wmap";
constexpr const char* kAutosavePath = "assets/maps/wrench_autosave.wmap";
constexpr const char* kWeaponPath = "assets/weapons/custom_rifle.osweapon";

void ensure_repository_root() {
    std::error_code ec;
    if (std::filesystem::exists("assets", ec)) {
        return;
    }
    std::filesystem::path current = std::filesystem::current_path(ec);
    if (ec) {
        return;
    }
    while (current.has_parent_path()) {
        if (std::filesystem::exists(current / "assets", ec)) {
            std::filesystem::current_path(current, ec);
            return;
        }
        const std::filesystem::path parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = parent;
    }
}

void configure_wrench_style() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 8.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 4.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;
    style.WindowBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.WindowPadding = {12.0f, 10.0f};
    style.FramePadding = {8.0f, 5.0f};
    style.ItemSpacing = {8.0f, 6.0f};
    style.Colors[ImGuiCol_WindowBg] = {0.055f, 0.065f, 0.082f, 0.98f};
    style.Colors[ImGuiCol_ChildBg] = {0.045f, 0.053f, 0.067f, 0.98f};
    style.Colors[ImGuiCol_PopupBg] = {0.065f, 0.075f, 0.095f, 0.99f};
    style.Colors[ImGuiCol_Border] = {0.16f, 0.19f, 0.24f, 1.0f};
    style.Colors[ImGuiCol_FrameBg] = {0.10f, 0.12f, 0.15f, 1.0f};
    style.Colors[ImGuiCol_FrameBgHovered] = {0.14f, 0.17f, 0.21f, 1.0f};
    style.Colors[ImGuiCol_FrameBgActive] = {0.17f, 0.21f, 0.27f, 1.0f};
    style.Colors[ImGuiCol_TitleBg] = {0.04f, 0.05f, 0.065f, 1.0f};
    style.Colors[ImGuiCol_TitleBgActive] = {0.07f, 0.09f, 0.12f, 1.0f};
    style.Colors[ImGuiCol_Header] = {0.12f, 0.20f, 0.30f, 1.0f};
    style.Colors[ImGuiCol_HeaderHovered] = {0.16f, 0.28f, 0.42f, 1.0f};
    style.Colors[ImGuiCol_HeaderActive] = {0.20f, 0.36f, 0.54f, 1.0f};
    style.Colors[ImGuiCol_Button] = {0.12f, 0.16f, 0.21f, 1.0f};
    style.Colors[ImGuiCol_ButtonHovered] = {0.18f, 0.28f, 0.40f, 1.0f};
    style.Colors[ImGuiCol_ButtonActive] = {0.22f, 0.38f, 0.56f, 1.0f};
    style.Colors[ImGuiCol_CheckMark] = {0.40f, 0.72f, 1.0f, 1.0f};
    style.Colors[ImGuiCol_SliderGrab] = {0.30f, 0.56f, 0.82f, 1.0f};
    style.Colors[ImGuiCol_SliderGrabActive] = {0.42f, 0.70f, 1.0f, 1.0f};
    style.Colors[ImGuiCol_Separator] = {0.16f, 0.19f, 0.24f, 1.0f};
    style.Colors[ImGuiCol_Tab] = {0.08f, 0.10f, 0.13f, 1.0f};
    style.Colors[ImGuiCol_TabHovered] = {0.18f, 0.28f, 0.40f, 1.0f};
    style.Colors[ImGuiCol_TabSelected] = {0.14f, 0.22f, 0.32f, 1.0f};
}

void forward_sdl_event(const void* event) {
    ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event));
}

struct FileDialogResult {
    std::mutex mutex;
    std::string path;
    bool canceled = false;
    bool failed = false;
    std::atomic<bool> complete{false};
};

void SDLCALL file_dialog_callback(void* userdata, const char* const* filelist, int) {
    auto* result = static_cast<FileDialogResult*>(userdata);
    std::lock_guard lock(result->mutex);
    if (filelist == nullptr) {
        result->failed = true;
    } else if (*filelist == nullptr) {
        result->canceled = true;
    } else {
        result->path = *filelist;
    }
    result->complete.store(true, std::memory_order_release);
}

[[nodiscard]] bool is_volume(editor::ObjectKind kind) {
    return kind == editor::ObjectKind::brush || kind == editor::ObjectKind::bombsite_a ||
           kind == editor::ObjectKind::bombsite_b || kind == editor::ObjectKind::buyzone;
}

[[nodiscard]] bool is_point(editor::ObjectKind kind) {
    return !is_volume(kind);
}

[[nodiscard]] ImU32 kind_color(editor::ObjectKind kind, bool selected) {
    ImU32 color = IM_COL32(130, 135, 145, 150);
    switch (kind) {
    case editor::ObjectKind::brush:
        color = IM_COL32(120, 126, 138, 150);
        break;
    case editor::ObjectKind::terrorist_spawn:
        color = IM_COL32(235, 160, 45, 235);
        break;
    case editor::ObjectKind::counter_terrorist_spawn:
        color = IM_COL32(80, 150, 240, 235);
        break;
    case editor::ObjectKind::bombsite_a:
    case editor::ObjectKind::bombsite_b:
        color = IM_COL32(235, 70, 70, 110);
        break;
    case editor::ObjectKind::buyzone:
        color = IM_COL32(80, 150, 240, 90);
        break;
    case editor::ObjectKind::light:
        color = IM_COL32(255, 230, 120, 235);
        break;
    case editor::ObjectKind::prop_static:
        color = IM_COL32(120, 210, 160, 235);
        break;
    }
    return selected ? IM_COL32(255, 255, 255, 235) : color;
}

[[nodiscard]] const char* kind_label(editor::ObjectKind kind) {
    switch (kind) {
    case editor::ObjectKind::brush:
        return "Brush";
    case editor::ObjectKind::terrorist_spawn:
        return "Attacker Spawn";
    case editor::ObjectKind::counter_terrorist_spawn:
        return "Defender Spawn";
    case editor::ObjectKind::bombsite_a:
        return "Bombsite A";
    case editor::ObjectKind::bombsite_b:
        return "Bombsite B";
    case editor::ObjectKind::buyzone:
        return "Buy Zone";
    case editor::ObjectKind::light:
        return "Light";
    case editor::ObjectKind::prop_static:
        return "Prop";
    }
    return "?";
}

[[nodiscard]] editor::MapObject make_object(Tool tool, float x, float y) {
    editor::MapObject object;
    object.id = editor::generate_id();
    object.x = x;
    object.y = y;
    switch (tool) {
    case Tool::terrorist_spawn:
        object.kind = editor::ObjectKind::terrorist_spawn;
        object.name = "t_spawn";
        break;
    case Tool::counter_spawn:
        object.kind = editor::ObjectKind::counter_terrorist_spawn;
        object.name = "ct_spawn";
        break;
    case Tool::bombsite_a:
        object.kind = editor::ObjectKind::bombsite_a;
        object.name = "bombsite_a";
        object.w = 256.0f;
        object.d = 256.0f;
        object.h = 128.0f;
        object.property = "A";
        break;
    case Tool::bombsite_b:
        object.kind = editor::ObjectKind::bombsite_b;
        object.name = "bombsite_b";
        object.w = 256.0f;
        object.d = 256.0f;
        object.h = 128.0f;
        object.property = "B";
        break;
    case Tool::buyzone:
        object.kind = editor::ObjectKind::buyzone;
        object.name = "buyzone";
        object.w = 256.0f;
        object.d = 256.0f;
        object.h = 128.0f;
        object.property = "both";
        break;
    case Tool::light:
        object.kind = editor::ObjectKind::light;
        object.name = "light";
        object.z = 128.0f;
        object.property = "300";
        break;
    case Tool::prop:
        object.kind = editor::ObjectKind::prop_static;
        object.name = "prop";
        object.z = 0.0f;
        break;
    default:
        object.kind = editor::ObjectKind::brush;
        object.name = "brush";
        object.w = 256.0f;
        object.d = 256.0f;
        object.h = 128.0f;
        break;
    }
    return object;
}

[[nodiscard]] bool hit_test(const editor::MapObject& object, float x, float y) {
    if (is_volume(object.kind)) {
        return x >= object.x && x <= object.x + object.w && y >= object.y &&
               y <= object.y + object.d;
    }
    return std::abs(x - object.x) < 16.0f && std::abs(y - object.y) < 16.0f;
}

void copy_text(char* buffer, std::size_t size, const std::string& value) {
    std::snprintf(buffer, size, "%s", value.c_str());
}

[[nodiscard]] std::vector<std::string> validate_map(const editor::WrenchMap& map) {
    std::vector<std::string> issues;
    int t_spawns = 0;
    int ct_spawns = 0;
    int site_a = 0;
    int site_b = 0;
    int buy_zones = 0;

    for (const editor::MapObject& object : map.objects) {
        switch (object.kind) {
        case editor::ObjectKind::terrorist_spawn:
            ++t_spawns;
            break;
        case editor::ObjectKind::counter_terrorist_spawn:
            ++ct_spawns;
            break;
        case editor::ObjectKind::bombsite_a:
            ++site_a;
            break;
        case editor::ObjectKind::bombsite_b:
            ++site_b;
            break;
        case editor::ObjectKind::buyzone:
            ++buy_zones;
            break;
        default:
            break;
        }
        if (is_volume(object.kind) && (object.w <= 0.0f || object.d <= 0.0f || object.h <= 0.0f)) {
            issues.push_back("Volume '" + object.name + "' has a non-positive size.");
        }
        if (object.name.empty()) {
            issues.push_back(std::string{"Unnamed "} + kind_label(object.kind) + ".");
        }
    }

    if (t_spawns == 0) {
        issues.push_back("Missing terrorist spawn point.");
    }
    if (ct_spawns == 0) {
        issues.push_back("Missing counter-terrorist spawn point.");
    }
    if (site_a == 0 || site_b == 0) {
        issues.push_back("Both bombsites A and B need at least one volume.");
    }
    if (buy_zones == 0) {
        issues.push_back("No buy zone volume.");
    }
    if (map.name.empty()) {
        issues.push_back("Map name is empty.");
    }
    return issues;
}

[[nodiscard]] editor::WrenchMap make_blockout_template() {
    editor::WrenchMap map;
    map.name = "os_blockout";
    map.author = "Open-Strike Wrench";

    auto volume = [](editor::ObjectKind kind, const char* name, float x, float y, float z, float w,
                     float d, float h, const char* texture_or_property) {
        editor::MapObject object;
        object.kind = kind;
        object.name = name;
        object.x = x;
        object.y = y;
        object.z = z;
        object.w = w;
        object.d = d;
        object.h = h;
        if (kind == editor::ObjectKind::brush) {
            object.material = texture_or_property;
        } else {
            object.property = texture_or_property;
            object.material = "dev_orange";
        }
        return object;
    };
    auto point = [](editor::ObjectKind kind, const char* name, float x, float y, float z,
                    float angle) {
        editor::MapObject object;
        object.kind = kind;
        object.name = name;
        object.x = x;
        object.y = y;
        object.z = z;
        object.angle = angle;
        return object;
    };

    // Original two-bombsite blockout shell.
    map.objects.push_back(volume(editor::ObjectKind::brush, "floor", -1024.0f, -768.0f, -16.0f,
                                 2048.0f, 1536.0f, 16.0f, "dev_grey"));
    map.objects.push_back(volume(editor::ObjectKind::brush, "wall_north", -1024.0f, -768.0f, 0.0f,
                                 2048.0f, 32.0f, 256.0f, "dev_orange"));
    map.objects.push_back(volume(editor::ObjectKind::brush, "wall_south", -1024.0f, 736.0f, 0.0f,
                                 2048.0f, 32.0f, 256.0f, "dev_orange"));
    map.objects.push_back(volume(editor::ObjectKind::brush, "wall_west", -1024.0f, -768.0f, 0.0f,
                                 32.0f, 1536.0f, 256.0f, "dev_orange"));
    map.objects.push_back(volume(editor::ObjectKind::brush, "wall_east", 992.0f, -768.0f, 0.0f,
                                 32.0f, 1536.0f, 256.0f, "dev_orange"));
    map.objects.push_back(volume(editor::ObjectKind::brush, "mid_wall", -32.0f, -200.0f, 0.0f,
                                 64.0f, 600.0f, 256.0f, "dev_grey"));
    map.objects.push_back(volume(editor::ObjectKind::brush, "a_cover", -800.0f, 120.0f, 0.0f, 96.0f,
                                 96.0f, 96.0f, "dev_orange"));
    map.objects.push_back(volume(editor::ObjectKind::brush, "b_cover", 500.0f, 120.0f, 0.0f, 96.0f,
                                 96.0f, 96.0f, "dev_orange"));

    map.objects.push_back(volume(editor::ObjectKind::bombsite_a, "bombsite_a", -700.0f, 260.0f,
                                 0.0f, 280.0f, 280.0f, 128.0f, "A"));
    map.objects.push_back(volume(editor::ObjectKind::bombsite_b, "bombsite_b", 420.0f, 260.0f, 0.0f,
                                 280.0f, 280.0f, 128.0f, "B"));
    map.objects.push_back(volume(editor::ObjectKind::buyzone, "buyzone_t", -320.0f, -720.0f, 0.0f,
                                 640.0f, 220.0f, 128.0f, "T"));
    map.objects.push_back(volume(editor::ObjectKind::buyzone, "buyzone_ct", -320.0f, 500.0f, 0.0f,
                                 640.0f, 220.0f, 128.0f, "CT"));

    map.objects.push_back(
        point(editor::ObjectKind::terrorist_spawn, "t_spawn_1", -200.0f, -620.0f, 0.0f, 90.0f));
    map.objects.push_back(
        point(editor::ObjectKind::terrorist_spawn, "t_spawn_2", 0.0f, -620.0f, 0.0f, 90.0f));
    map.objects.push_back(
        point(editor::ObjectKind::terrorist_spawn, "t_spawn_3", 200.0f, -620.0f, 0.0f, 90.0f));
    map.objects.push_back(point(editor::ObjectKind::counter_terrorist_spawn, "ct_spawn_1", -200.0f,
                                620.0f, 0.0f, -90.0f));
    map.objects.push_back(point(editor::ObjectKind::counter_terrorist_spawn, "ct_spawn_2", 0.0f,
                                620.0f, 0.0f, -90.0f));
    map.objects.push_back(point(editor::ObjectKind::counter_terrorist_spawn, "ct_spawn_3", 200.0f,
                                620.0f, 0.0f, -90.0f));
    editor::MapObject ramp;
    ramp.kind = editor::ObjectKind::brush;
    ramp.name = "ramp_east";
    ramp.x = 600.0f;
    ramp.y = -240.0f;
    ramp.z = 0.0f;
    ramp.w = 256.0f;
    ramp.d = 128.0f;
    ramp.h = 16.0f;
    ramp.slope_height = 64.0f;
    ramp.material = "dev_grey";
    map.objects.push_back(std::move(ramp));

    // Dev-textured staircase on the west side.
    for (int step = 0; step < 8; ++step) {
        map.objects.push_back(volume(
            editor::ObjectKind::brush, ("stairs_" + std::to_string(step + 1)).c_str(),
            -900.0f + step * 32.0f, -240.0f, 0.0f, 32.0f, 128.0f, (step + 1) * 16.0f, "dev_grey"));
    }

    auto prop = [](const char* name, const char* model, float x, float y, float z, float angle) {
        editor::MapObject object;
        object.kind = editor::ObjectKind::prop_static;
        object.name = name;
        object.model = model;
        object.x = x;
        object.y = y;
        object.z = z;
        object.angle = angle;
        return object;
    };
    map.objects.push_back(prop("round_pillar_a", "assets/models/blockout/cylinder_pillar.glb",
                               300.0f, -100.0f, 0.0f, 0.0f));
    map.objects.push_back(prop("round_pillar_b", "assets/models/blockout/cylinder_pillar.glb",
                               -300.0f, -100.0f, 0.0f, 0.0f));
    map.objects.push_back(
        prop("barrel_a", "assets/models/blockout/barrel.glb", 180.0f, 400.0f, 0.0f, 30.0f));

    map.objects.push_back(
        point(editor::ObjectKind::light, "light_a", -600.0f, 400.0f, 192.0f, 0.0f));
    map.objects.back().property = "300";
    map.objects.push_back(
        point(editor::ObjectKind::light, "light_b", 560.0f, 400.0f, 192.0f, 0.0f));
    map.objects.back().property = "300";

    editor::MapObject crate;
    crate.kind = editor::ObjectKind::prop_static;
    crate.name = "crate_a";
    crate.x = -160.0f;
    crate.y = -120.0f;
    crate.z = 0.0f;
    crate.angle = 15.0f;
    crate.model = "assets/props/crate.gltf";
    map.objects.push_back(std::move(crate));
    editor::ensure_document_ids(map);
    return map;
}

#ifdef _WIN32
[[nodiscard]] std::wstring widen(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                        size);
    return result;
}

[[nodiscard]] bool start_process(const std::string& executable,
                                 const std::vector<std::string>& arguments, bool new_console,
                                 std::string& error) {
    const std::wstring executable_wide = widen(executable);
    if (executable_wide.empty()) {
        error = "invalid executable path";
        return false;
    }
    std::wstring command_line = L"\"" + executable_wide + L"\"";
    for (const std::string& argument : arguments) {
        if (argument.find('"') != std::string::npos) {
            error = "invalid quote in process argument";
            return false;
        }
        command_line += L" \"" + widen(argument) + L"\"";
    }
    std::vector<wchar_t> buffer(command_line.begin(), command_line.end());
    buffer.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const DWORD flags = new_console ? CREATE_NEW_CONSOLE : 0;
    if (CreateProcessW(executable_wide.c_str(), buffer.data(), nullptr, nullptr, FALSE, flags,
                       nullptr, nullptr, &startup, &process) == 0) {
        error = "CreateProcessW failed: " + std::to_string(GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
#endif

[[nodiscard]] bool launch_playtest(const std::string& map_path, std::string& error) {
#ifdef _WIN32
    const std::array<const char*, 3> client_candidates{
        "build/windows-gcc-debug/game/client/openstrike.exe",
        "build/windows-gcc-release/game/client/openstrike.exe", "game/client/openstrike.exe"};
    const std::array<const char*, 2> server_candidates{
        "build/windows-gcc-debug/server/dedicated/openstrike_server.exe",
        "build/windows-gcc-release/server/dedicated/openstrike_server.exe"};

    std::string client_path;
    for (const char* candidate : client_candidates) {
        if (std::filesystem::exists(candidate)) {
            client_path = std::filesystem::absolute(candidate).string();
            break;
        }
    }
    if (client_path.empty()) {
        error = "client executable not found (build it first)";
        return false;
    }

    std::string server_path;
    for (const char* candidate : server_candidates) {
        if (std::filesystem::exists(candidate)) {
            server_path = std::filesystem::absolute(candidate).string();
            break;
        }
    }

    const std::string map = std::filesystem::absolute(map_path).string();
    if (!server_path.empty()) {
        if (!start_process(server_path, {"--port", "27015", "--map", map}, true, error)) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        if (!start_process(client_path, {"--connect", "127.0.0.1:27015", "--map", map}, false,
                           error)) {
            return false;
        }
        return true;
    }

    if (!start_process(client_path, {"--map", map}, false, error)) {
        return false;
    }
    return true;
#else
    (void)map_path;
    error = "Playtest launch is Windows-only in this build";
    return false;
#endif
}

[[nodiscard]] bool ray_box_intersect(const Vec3& origin, const Vec3& direction, const Aabb& box,
                                     float& distance) {
    float tmin = 0.0f;
    float tmax = 1.0e30f;
    for (int axis = 0; axis < 3; ++axis) {
        const float o = origin[axis];
        const float d = direction[axis];
        const float lo = box.min[axis];
        const float hi = box.max[axis];
        if (std::abs(d) < 1.0e-7f) {
            if (o < lo || o > hi) {
                return false;
            }
            continue;
        }
        float t1 = (lo - o) / d;
        float t2 = (hi - o) / d;
        if (t1 > t2) {
            std::swap(t1, t2);
        }
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
        if (tmin > tmax) {
            return false;
        }
    }
    distance = tmin;
    return true;
}

[[nodiscard]] Aabb object_bounds(const editor::MapObject& object) {
    if (is_volume(object.kind)) {
        return {{object.x, object.y, object.z},
                {object.x + object.w, object.y + object.d, object.z + object.h}};
    }
    const float radius = object.kind == editor::ObjectKind::light ? 16.0f : 32.0f;
    const float height = object.kind == editor::ObjectKind::prop_static ? 64.0f : 72.0f;
    return {{object.x - radius, object.y - radius, object.z},
            {object.x + radius, object.y + radius, object.z + height}};
}

[[nodiscard]] int pick_object(const editor::WrenchMap& map, const Vec3& origin,
                              const Vec3& direction,
                              const std::function<bool(const editor::MapObject&)>& filter = {}) {
    int best = -1;
    float best_distance = 1.0e30f;
    for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
        const editor::MapObject& object = map.objects[static_cast<std::size_t>(i)];
        if (filter && !filter(object)) {
            continue;
        }
        float distance = 0.0f;
        if (ray_box_intersect(origin, direction,
                              object_bounds(map.objects[static_cast<std::size_t>(i)]), distance) &&
            distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

[[nodiscard]] maps::RuntimeMap runtime_map_from_editor(const editor::WrenchMap& source) {
    maps::RuntimeMap map;
    map.name = source.name;
    map.author = source.author;
    for (const editor::MapObject& object : source.objects) {
        switch (object.kind) {
        case editor::ObjectKind::brush: {
            maps::MapBrush brush;
            brush.box = {{object.x, object.y, object.z},
                         {object.x + object.w, object.y + object.d, object.z + object.h}};
            brush.slope_height = object.slope_height;
            brush.planes = object.planes;
            brush.material = object.material;
            brush.name = object.name;
            map.brushes.push_back(std::move(brush));
            break;
        }
        case editor::ObjectKind::terrorist_spawn:
        case editor::ObjectKind::counter_terrorist_spawn: {
            maps::MapSpawn spawn;
            spawn.position = {object.x, object.y, object.z};
            spawn.angle = object.angle;
            spawn.terrorist = object.kind == editor::ObjectKind::terrorist_spawn;
            if (spawn.terrorist) {
                map.terrorist_spawns.push_back(spawn);
            } else {
                map.counter_terrorist_spawns.push_back(spawn);
            }
            break;
        }
        case editor::ObjectKind::bombsite_a:
        case editor::ObjectKind::bombsite_b:
        case editor::ObjectKind::buyzone: {
            maps::MapZone zone;
            zone.box = {{object.x, object.y, object.z},
                        {object.x + object.w, object.y + object.d, object.z + object.h}};
            zone.property =
                object.property.empty()
                    ? (object.kind == editor::ObjectKind::buyzone
                           ? "both"
                           : (object.kind == editor::ObjectKind::bombsite_a ? "A" : "B"))
                    : object.property;
            zone.name = object.name;
            if (object.kind == editor::ObjectKind::buyzone) {
                map.buyzones.push_back(std::move(zone));
            } else {
                map.bombsites.push_back(std::move(zone));
            }
            break;
        }
        case editor::ObjectKind::light: {
            maps::MapLight light;
            light.position = {object.x, object.y, object.z};
            try {
                light.radius = std::stof(object.property);
            } catch (...) {
                light.radius = 512.0f;
            }
            map.lights.push_back(light);
            break;
        }
        case editor::ObjectKind::prop_static: {
            maps::MapProp prop;
            prop.model = object.model;
            prop.position = {object.x, object.y, object.z};
            prop.angle = object.angle;
            prop.scale = object.scale;
            prop.name = object.name;
            map.props.push_back(std::move(prop));
            break;
        }
        }
    }
    return map;
}

void upload_editor_map(Renderer& renderer, const editor::WrenchMap& source) {
    const maps::RuntimeMap runtime = runtime_map_from_editor(source);
    const std::vector<maps::GeometryChunk> chunks = maps::build_map_chunks(runtime);
    std::vector<RenderChunk> render_chunks;
    render_chunks.reserve(chunks.size());
    for (const maps::GeometryChunk& chunk : chunks) {
        RenderChunk render_chunk;
        render_chunk.mesh.vertices.reserve(chunk.mesh.vertices.size());
        for (const maps::GeometryVertex& vertex : chunk.mesh.vertices) {
            render_chunk.mesh.vertices.push_back({vertex.position, vertex.normal, vertex.color,
                                                  vertex.u, vertex.v, vertex.material});
        }
        render_chunk.mesh.indices = chunk.mesh.indices;
        render_chunk.bounds_min = chunk.bounds.min;
        render_chunk.bounds_max = chunk.bounds.max;
        render_chunks.push_back(std::move(render_chunk));
    }
    renderer.set_world_chunks(render_chunks);
}

void editor_map_bounds(const editor::WrenchMap& map, Vec3& center, float& radius) {
    Vec3 min{};
    Vec3 max{};
    bool any = false;
    for (const editor::MapObject& object : map.objects) {
        Vec3 object_min{object.x, object.y, object.z};
        Vec3 object_max{object.x, object.y, object.z};
        if (is_volume(object.kind) || object.kind == editor::ObjectKind::prop_static) {
            object_max = {object.x + object.w, object.y + object.d, object.z + object.h};
            if (!is_volume(object.kind)) {
                object_min = {object.x - 32.0f, object.y - 32.0f, object.z};
                object_max = {object.x + 32.0f, object.y + 32.0f, object.z + 64.0f};
            }
        }
        if (!any) {
            min = object_min;
            max = object_max;
            any = true;
        } else {
            min = {std::min(min.x, object_min.x), std::min(min.y, object_min.y),
                   std::min(min.z, object_min.z)};
            max = {std::max(max.x, object_max.x), std::max(max.y, object_max.y),
                   std::max(max.z, object_max.z)};
        }
    }
    center = any ? (min + max) * 0.5f : Vec3{};
    radius = any ? std::max(length(max - min), 256.0f) : 1024.0f;
}

[[nodiscard]] std::size_t editor_map_hash(const editor::WrenchMap& map) {
    std::size_t hash = 1469598103934665603ull;
    const auto mix = [&](std::size_t value) {
        hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    };
    mix(std::hash<std::string>{}(map.name));
    mix(map.layers.size());
    for (const editor::MapLayer& layer : map.layers) {
        mix(std::hash<std::string>{}(layer.id));
        mix(layer.visible ? 1 : 0);
    }
    mix(map.objects.size());
    for (const editor::MapObject& object : map.objects) {
        mix(static_cast<std::size_t>(object.kind));
        mix(std::hash<std::string>{}(object.name));
        mix(std::hash<std::string>{}(object.layer));
        mix(object.hidden ? 1 : 0);
        mix(std::hash<std::string>{}(object.material));
        mix(std::hash<std::string>{}(object.property));
        mix(std::hash<std::string>{}(object.model));
        mix(std::hash<float>{}(object.x));
        mix(std::hash<float>{}(object.y));
        mix(std::hash<float>{}(object.z));
        mix(std::hash<float>{}(object.w));
        mix(std::hash<float>{}(object.d));
        mix(std::hash<float>{}(object.h));
        mix(std::hash<float>{}(object.angle));
        mix(std::hash<float>{}(object.scale));
    }
    return hash;
}
} // namespace

int main(int argc, char** argv) {
    using namespace ose;

    ensure_repository_root();

    bool start_template = false;
    bool export_template = false;
    bool start_3d = true;
    std::string compile_input;
    std::string compile_output;
    std::string validate_input;
    std::string startup_map;
    std::string startup_weapon;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view{argv[i]} == "--export-template") {
            export_template = true;
        } else if (std::string_view{argv[i]} == "--template") {
            start_template = true;
        } else if (std::string_view{argv[i]} == "--3d") {
            start_3d = true;
        } else if (std::string_view{argv[i]} == "--2d") {
            start_3d = false;
        } else if (std::string_view{argv[i]} == "--compile" && i + 2 < argc) {
            compile_input = argv[++i];
            compile_output = argv[++i];
        } else if (std::string_view{argv[i]} == "--validate" && i + 1 < argc) {
            validate_input = argv[++i];
        } else if (std::string_view{argv[i]} == "--map" && i + 1 < argc) {
            startup_map = argv[++i];
        } else if (std::string_view{argv[i]} == "--weapon" && i + 1 < argc) {
            startup_weapon = argv[++i];
        }
    }

    if (!compile_input.empty() || !validate_input.empty()) {
        const std::string input = !compile_input.empty() ? compile_input : validate_input;
        editor::WrenchMap map;
        std::string load_error;
        if (!editor::load_map(input, map, load_error)) {
            std::fprintf(stderr, "Could not load %s: %s\n", input.c_str(), load_error.c_str());
            return 1;
        }
        const editor::CompileResult result = editor::compile_document(map);
        for (const std::string& issue : result.issues) {
            std::fprintf(stderr, "error: %s\n", issue.c_str());
        }
        std::printf("brushes=%zu spawns=%zu zones=%zu lights=%zu props=%zu checksum=%016llx\n",
                    result.stats.brushes, result.stats.spawns, result.stats.zones,
                    result.stats.lights, result.stats.props,
                    static_cast<unsigned long long>(result.checksum));
        if (!compile_input.empty()) {
            if (!result.ok) {
                return 2;
            }
            std::string write_error;
            if (!editor::write_compiled_document(compile_output, map, write_error)) {
                std::fprintf(stderr, "Compile failed: %s\n", write_error.c_str());
                return 1;
            }
            std::printf("Wrote %s\n", compile_output.c_str());
        }
        return result.ok ? 0 : 2;
    }

    if (export_template) {
        const editor::WrenchMap sample = make_blockout_template();
        std::string save_error;
        if (!editor::save_map("assets/maps/os_blockout.wmap", sample, save_error)) {
            log::error("Could not export template: {}", save_error);
            return 1;
        }
        log::info("Exported assets/maps/os_blockout.wmap");
        return 0;
    }

    PlatformConfig config;
    config.title = "Open-Strike Wrench — Map & Weapon Editor";
    config.width = 1600;
    config.height = 900;
    config.display_mode = DisplayMode::windowed;

    Platform platform;
    std::string error;
    if (!platform.create(config, error)) {
        log::error("{}", error);
        return 1;
    }
    platform.set_event_callback(forward_sdl_event);
    platform.set_relative_mouse(false);

    Renderer renderer;
    if (!renderer.init(platform, error)) {
        log::error("Renderer init failed: {}", error);
        platform.destroy();
        return 1;
    }
    renderer.set_scene_visible(false);
    renderer.set_viewmodel_visible(false);
    configure_wrench_style();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::LoadIniSettingsFromDisk("wrench_layout.ini");

    editor::WrenchMap map;
    if (start_template) {
        map = make_blockout_template();
    } else if (std::filesystem::exists(kMapPath)) {
        std::string load_error;
        if (!editor::load_map(kMapPath, map, load_error)) {
            log::warn("Could not load {}: {}", kMapPath, load_error);
        }
    } else if (std::filesystem::exists(kAutosavePath)) {
        std::string load_error;
        if (editor::load_map(kAutosavePath, map, load_error)) {
            log::info("Recovered autosave {}", kAutosavePath);
        }
    }
    if (!startup_map.empty()) {
        std::string load_error;
        if (!editor::load_map(startup_map, map, load_error)) {
            log::warn("Could not load {}: {}", startup_map, load_error);
        }
    }
    editor::ensure_document_ids(map);
    WeaponDef weapon = make_default_rifle();
    if (!startup_weapon.empty()) {
        std::string load_error;
        if (!editor::load_weapon(startup_weapon, weapon, load_error)) {
            log::warn("Could not load {}: {}", startup_weapon, load_error);
        }
    } else if (std::filesystem::exists(kWeaponPath)) {
        std::string load_error;
        if (!editor::load_weapon(kWeaponPath, weapon, load_error)) {
            log::warn("Could not load {}: {}", kWeaponPath, load_error);
        }
    }

    Tool tool = Tool::select;
    int selected = -1;
    std::vector<int> selection;
    std::array<bool, 8> kind_visible{true, true, true, true, true, true, true, true};
    char outliner_filter[128]{};
    char new_layer_name[64]{};
    char layer_rename[64]{};
    std::string active_layer = "default";
    bool show_outliner = true;
    double autosave_timer = 0.0;
    bool show_weapon_editor = !startup_weapon.empty();
    bool running = true;
    float pixels_per_unit = 0.55f;
    ImVec2 pan{120.0f, 120.0f};
    bool center_pending = true;
    bool dragging = false;
    float drag_start_x = 0.0f;
    float drag_start_y = 0.0f;
    float drag_end_x = 0.0f;
    float drag_end_y = 0.0f;
    std::string status = "Ready. Select or Block tool; drag to create.";
    float mouse_world_x = 0.0f;
    float mouse_world_y = 0.0f;

    struct UndoEntry {
        editor::WrenchMap map;
        std::vector<std::string> selection;
        std::string label;
    };
    enum class FileAction {
        none,
        open_map,
        save_map_as,
        open_weapon,
        save_weapon_as,
        import_asset,
    };
    std::vector<UndoEntry> undo_stack;
    std::vector<UndoEntry> redo_stack;
    std::vector<editor::MapObject> clipboard;
    bool has_clipboard = false;
    bool move_dragging = false;
    bool drag_select_additive = false;
    float selection_offset[3] = {0.0f, 0.0f, 0.0f};
    char bulk_material[128] = {};
    int gizmo_axis = 0;
    bool gizmo_dragging = false;
    float gizmo_start_object[3] = {0.0f, 0.0f, 0.0f};
    ImVec2 gizmo_drag_mouse{};
    ImVec2 gizmo_drag_axis_screen{};
    bool move_undo_pushed = false;
    float move_start_mouse_x = 0.0f;
    float move_start_mouse_y = 0.0f;
    std::vector<float> move_start_x;
    std::vector<float> move_start_y;
    bool snap_enabled = true;
    float snap_size = 32.0f;
    std::vector<std::string> validation_issues;
    bool show_validation = false;
    bool show_help = false;
    bool show_asset_browser = true;
    editor::AssetDatabase asset_database;
    asset_database.refresh();
    std::unordered_map<std::string, Renderer::UiTextureHandle> asset_thumbnails;
    std::string selected_asset_path;
    char asset_filter[128]{};
    int asset_category_filter = 0;
    bool show_3d_preview = start_3d;
    Vec3 fly_position{};
    float fly_yaw = 45.0f;
    float fly_pitch = -20.0f;
    float fly_speed = 900.0f;
    bool fly_initialized = false;
    bool fly_navigating = false;
    bool first_person_view = true;
    bool first_person_mouse_captured = false;
    bool first_person_escape_released = false;
    bool relative_mouse_active = false;
    MovementRules first_person_rules;
    Movement first_person_movement{first_person_rules};
    CollisionWorld first_person_world;
    MovementState first_person_state;
    float first_person_yaw = 0.0f;
    float first_person_pitch = 0.0f;
    double first_person_accumulator = 0.0;
    bool first_person_initialized = false;
    bool first_person_world_dirty = true;
    std::size_t uploaded_map_hash = 0;
    bool map_preview_dirty = true;
    std::string current_map_path = startup_map.empty() ? kMapPath : startup_map;
    std::string current_weapon_path = startup_weapon.empty() ? kWeaponPath : startup_weapon;
    editor::RecentFiles recent_files;
    recent_files.load();
    editor::HubState hub_state;
    hub_state.open = !start_template && startup_map.empty() && startup_weapon.empty();
    if (!startup_map.empty()) {
        recent_files.add(startup_map);
    }
    bool dirty = false;
    std::string last_window_title;
    std::unique_ptr<FileDialogResult> file_dialog;
    FileAction pending_file_action = FileAction::none;

    const auto capture_selection = [&] {
        std::vector<std::string> ids;
        ids.reserve(selection.size());
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                ids.push_back(map.objects[static_cast<std::size_t>(index)].id);
            }
        }
        return ids;
    };
    const auto restore_selection = [&](const std::vector<std::string>& ids) {
        selection.clear();
        selected = -1;
        for (const std::string& id : ids) {
            const auto it =
                std::find_if(map.objects.begin(), map.objects.end(),
                             [&](const editor::MapObject& object) { return object.id == id; });
            if (it != map.objects.end()) {
                const int index = static_cast<int>(std::distance(map.objects.begin(), it));
                selection.push_back(index);
                selected = index;
            }
        }
    };
    const auto find_layer = [&](const std::string& id) -> editor::MapLayer* {
        const auto it = std::find_if(map.layers.begin(), map.layers.end(),
                                     [&](const editor::MapLayer& layer) { return layer.id == id; });
        return it == map.layers.end() ? nullptr : &*it;
    };
    const auto object_visible = [&](const editor::MapObject& object) {
        if (object.hidden || !kind_visible[static_cast<std::size_t>(object.kind)]) {
            return false;
        }
        const editor::MapLayer* layer = find_layer(object.layer);
        return layer == nullptr || layer->visible;
    };
    const auto object_locked = [&](const editor::MapObject& object) {
        if (object.locked) {
            return true;
        }
        const editor::MapLayer* layer = find_layer(object.layer);
        return layer != nullptr && layer->locked;
    };
    auto push_undo_state = [&](const editor::WrenchMap& state, std::string label) {
        undo_stack.push_back(UndoEntry{state, capture_selection(), std::move(label)});
        if (undo_stack.size() > 128) {
            undo_stack.erase(undo_stack.begin());
        }
        redo_stack.clear();
        dirty = true;
        map_preview_dirty = true;
        first_person_world_dirty = true;
    };
    auto push_undo = [&](std::string label = "Edit") { push_undo_state(map, std::move(label)); };
    auto undo = [&] {
        if (undo_stack.empty()) {
            return;
        }
        const UndoEntry entry = std::move(undo_stack.back());
        undo_stack.pop_back();
        redo_stack.push_back(UndoEntry{map, capture_selection(), entry.label});
        map = entry.map;
        restore_selection(entry.selection);
        dirty = true;
        map_preview_dirty = true;
        first_person_world_dirty = true;
        status = "Undo: " + entry.label;
    };
    auto redo = [&] {
        if (redo_stack.empty()) {
            return;
        }
        const UndoEntry entry = std::move(redo_stack.back());
        redo_stack.pop_back();
        undo_stack.push_back(UndoEntry{map, capture_selection(), entry.label});
        map = entry.map;
        restore_selection(entry.selection);
        dirty = true;
        map_preview_dirty = true;
        first_person_world_dirty = true;
        status = "Redo: " + entry.label;
    };
    auto set_relative_mouse = [&](bool enabled) {
        if (relative_mouse_active == enabled) {
            return;
        }
        platform.set_relative_mouse(enabled);
        relative_mouse_active = enabled;
    };
    auto save_to = [&](const std::string& path) {
        std::string save_error;
        if (editor::save_map(path, map, save_error)) {
            current_map_path = path;
            recent_files.add(path);
            dirty = false;
            status = std::string{"Saved "} + path;
        } else {
            status = "Save failed: " + save_error;
        }
    };
    auto save_current = [&] { save_to(current_map_path); };
    auto load_from = [&](const std::string& path) {
        std::string load_error;
        if (editor::load_map(path, map, load_error)) {
            current_map_path = path;
            recent_files.add(path);
            dirty = false;
            hub_state.open = false;
            selection.clear();
            selected = -1;
            status = std::string{"Loaded "} + path;
            center_pending = true;
            map_preview_dirty = true;
            fly_initialized = false;
            first_person_initialized = false;
            first_person_world_dirty = true;
        } else {
            status = "Load failed: " + load_error;
        }
    };
    auto load_current = [&] { load_from(current_map_path); };
    auto begin_file_dialog = [&](FileAction action) {
        if (file_dialog) {
            return;
        }
        auto result = std::make_unique<FileDialogResult>();
        SDL_Window* window = static_cast<SDL_Window*>(platform.native_window());
        static const SDL_DialogFileFilter map_filters[] = {{"Wrench map", "wmap"},
                                                           {"All files", "*"}};
        static const SDL_DialogFileFilter weapon_filters[] = {{"Open-Strike weapon", "osweapon"},
                                                              {"All files", "*"}};
        const bool saving =
            action == FileAction::save_map_as || action == FileAction::save_weapon_as;
        const bool map_dialog = action == FileAction::open_map || action == FileAction::save_map_as;
        const SDL_DialogFileFilter* filters = map_dialog ? map_filters : weapon_filters;
        const int filter_count = 2;
        const std::string& default_path = map_dialog ? current_map_path : current_weapon_path;
        if (saving) {
            if (map_dialog) {
                SDL_ShowSaveFileDialog(file_dialog_callback, result.get(), window, filters,
                                       filter_count, default_path.c_str());
            } else {
                SDL_ShowSaveFileDialog(file_dialog_callback, result.get(), window, filters,
                                       filter_count, default_path.c_str());
            }
        } else if (map_dialog) {
            SDL_ShowOpenFileDialog(file_dialog_callback, result.get(), window, filters,
                                   filter_count, "assets/maps/", false);
        } else {
            SDL_ShowOpenFileDialog(file_dialog_callback, result.get(), window, filters,
                                   filter_count, "assets/weapons/", false);
        }
        file_dialog = std::move(result);
        pending_file_action = action;
    };
    auto delete_selected = [&] {
        if (selection.empty()) {
            return;
        }
        push_undo("Delete");
        std::sort(selection.begin(), selection.end(), std::greater<int>());
        std::size_t count = 0;
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size()) &&
                !object_locked(map.objects[static_cast<std::size_t>(index)])) {
                map.objects.erase(map.objects.begin() + index);
                ++count;
            }
        }
        selection.clear();
        selected = -1;
        status = count > 0 ? "Deleted " + std::to_string(count) + " object(s)."
                           : "No unlocked objects to delete.";
    };
    auto copy_selected = [&] {
        clipboard.clear();
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                clipboard.push_back(map.objects[static_cast<std::size_t>(index)]);
            }
        }
        has_clipboard = !clipboard.empty();
        status = has_clipboard ? std::to_string(clipboard.size()) + " object(s) copied."
                               : "Nothing to copy.";
    };
    auto paste_clipboard = [&] {
        if (!has_clipboard) {
            return;
        }
        push_undo();
        const int first = static_cast<int>(map.objects.size());
        for (editor::MapObject copy : clipboard) {
            copy.id = editor::generate_id();
            copy.x += snap_size;
            copy.y += snap_size;
            map.objects.push_back(std::move(copy));
        }
        selection.clear();
        for (int i = first; i < static_cast<int>(map.objects.size()); ++i) {
            selection.push_back(i);
        }
        selected = selection.empty() ? -1 : selection.back();
        status = std::to_string(clipboard.size()) + " object(s) pasted.";
    };
    auto duplicate_selected = [&] {
        copy_selected();
        paste_clipboard();
    };
    auto hollow_selected = [&] {
        const auto selected_brush = [&](int index) {
            return index >= 0 && index < static_cast<int>(map.objects.size()) &&
                   map.objects[static_cast<std::size_t>(index)].kind == editor::ObjectKind::brush &&
                   std::find(selection.begin(), selection.end(), index) != selection.end();
        };
        if (std::none_of(selection.begin(), selection.end(), selected_brush)) {
            status = "Select at least one brush to hollow.";
            return;
        }
        push_undo("Hollow brushes");
        std::vector<editor::MapObject> result;
        std::vector<std::string> generated_ids;
        result.reserve(map.objects.size() + selection.size() * 6);
        for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
            const editor::MapObject& object = map.objects[static_cast<std::size_t>(i)];
            if (selected_brush(i)) {
                const auto parts = editor::hollow_brush(object, std::max(1.0f, snap_size * 0.5f));
                for (const editor::MapObject& part : parts) {
                    generated_ids.push_back(part.id);
                    result.push_back(part);
                }
            } else {
                result.push_back(object);
            }
        }
        map.objects = std::move(result);
        selection.clear();
        selected = -1;
        for (const std::string& id : generated_ids) {
            const auto it =
                std::find_if(map.objects.begin(), map.objects.end(),
                             [&](const editor::MapObject& object) { return object.id == id; });
            if (it != map.objects.end()) {
                const int index = static_cast<int>(std::distance(map.objects.begin(), it));
                selection.push_back(index);
                selected = index;
            }
        }
        map_preview_dirty = true;
        status = "Hollowed selected brush(es).";
    };
    auto subtract_selected = [&] {
        if (selection.size() < 2) {
            status = "Select a target brush and at least one cutter.";
            return;
        }
        const int target_index = selection.front();
        if (target_index < 0 || target_index >= static_cast<int>(map.objects.size()) ||
            map.objects[static_cast<std::size_t>(target_index)].kind != editor::ObjectKind::brush) {
            status = "The first selected object must be a brush target.";
            return;
        }
        std::vector<editor::MapObject> cutters;
        for (std::size_t i = 1; i < selection.size(); ++i) {
            const int index = selection[i];
            if (index >= 0 && index < static_cast<int>(map.objects.size()) &&
                map.objects[static_cast<std::size_t>(index)].kind == editor::ObjectKind::brush) {
                cutters.push_back(map.objects[static_cast<std::size_t>(index)]);
            }
        }
        if (cutters.empty()) {
            status = "No brush cutters selected.";
            return;
        }
        push_undo("Subtract brushes");
        std::vector<editor::MapObject> pieces{map.objects[static_cast<std::size_t>(target_index)]};
        for (const editor::MapObject& cutter : cutters) {
            std::vector<editor::MapObject> next;
            for (const editor::MapObject& piece : pieces) {
                const auto split = editor::subtract_brush(piece, cutter);
                next.insert(next.end(), split.begin(), split.end());
            }
            pieces = std::move(next);
        }
        std::vector<int> erase_indices = selection;
        std::sort(erase_indices.begin(), erase_indices.end(), std::greater<int>());
        for (const int index : erase_indices) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                map.objects.erase(map.objects.begin() + index);
            }
        }
        const int first_new = static_cast<int>(map.objects.size());
        for (editor::MapObject& piece : pieces) {
            piece.id = editor::generate_id();
            map.objects.push_back(std::move(piece));
        }
        selection.clear();
        for (int i = first_new; i < static_cast<int>(map.objects.size()); ++i) {
            selection.push_back(i);
        }
        selected = selection.empty() ? -1 : selection.back();
        map_preview_dirty = true;
        status = "Subtracted cutters from target brush.";
    };
    auto create_prefab_from_selection = [&] {
        if (selection.empty()) {
            status = "Select objects before creating a prefab.";
            return;
        }
        editor::WrenchMap prefab;
        prefab.name = "wrench_prefab";
        prefab.author = map.author;
        prefab.layers = map.layers;
        for (const int index : selection) {
            if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                prefab.objects.push_back(map.objects[static_cast<std::size_t>(index)]);
            }
        }
        std::error_code ec;
        std::filesystem::create_directories("assets/prefabs", ec);
        int suffix = static_cast<int>(prefab.objects.size());
        std::string path;
        do {
            path = "assets/prefabs/prefab_" + std::to_string(suffix++) + ".wprefab";
        } while (std::filesystem::exists(path, ec));
        std::string save_error;
        if (!editor::save_map(path, prefab, save_error)) {
            status = "Prefab save failed: " + save_error;
            return;
        }
        asset_database.refresh();
        status = "Created " + path;
    };
    auto is_selected = [&](int index) {
        return std::find(selection.begin(), selection.end(), index) != selection.end();
    };
    auto clear_selection = [&] {
        selection.clear();
        selected = -1;
    };
    auto select_only = [&](int index) {
        selection.clear();
        if (index >= 0 && index < static_cast<int>(map.objects.size())) {
            selection.push_back(index);
            selected = index;
        } else {
            selected = -1;
        }
    };
    auto toggle_selection = [&](int index, bool additive, bool toggle) {
        if (index < 0 || index >= static_cast<int>(map.objects.size())) {
            return;
        }
        if (!additive) {
            select_only(index);
            return;
        }
        const auto it = std::find(selection.begin(), selection.end(), index);
        if (it != selection.end()) {
            if (toggle) {
                selection.erase(it);
                selected = selection.empty() ? -1 : selection.back();
            } else {
                selected = index;
            }
            return;
        }
        selection.push_back(index);
        selected = index;
    };
    auto snap_value = [&](float value) {
        return snap_enabled ? std::round(value / snap_size) * snap_size : value;
    };
    auto handle_asset = [&](const editor::AssetEntry& asset) {
        switch (asset.kind) {
        case editor::AssetKind::model: {
            editor::MapObject object =
                make_object(Tool::prop, snap_value(mouse_world_x), snap_value(mouse_world_y));
            object.layer = active_layer;
            object.model = asset.relative_path;
            object.name = std::filesystem::path(asset.relative_path).stem().string();
            push_undo("Place model asset");
            map.objects.push_back(std::move(object));
            select_only(static_cast<int>(map.objects.size()) - 1);
            map_preview_dirty = true;
            status = "Placed " + asset.relative_path;
            break;
        }
        case editor::AssetKind::texture:
        case editor::AssetKind::material:
            if (selection.empty()) {
                status = "Select a brush before applying a material.";
                break;
            }
            push_undo("Apply material asset");
            for (const int index : selection) {
                if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                    editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                    if (is_volume(object.kind)) {
                        object.material = asset.relative_path;
                    }
                }
            }
            map_preview_dirty = true;
            status = "Applied " + asset.relative_path + " to selection.";
            break;
        case editor::AssetKind::map:
            load_from(asset.relative_path);
            break;
        case editor::AssetKind::weapon: {
            std::string load_error;
            if (editor::load_weapon(asset.relative_path, weapon, load_error)) {
                current_weapon_path = asset.relative_path;
                status = "Loaded " + asset.relative_path;
            } else {
                status = "Weapon load failed: " + load_error;
            }
            break;
        }
        case editor::AssetKind::audio:
            status = "Audio assets can be imported, but the audio backend is not connected yet.";
            break;
        case editor::AssetKind::prefab: {
            editor::WrenchMap prefab;
            std::string load_error;
            if (!editor::load_map(asset.relative_path, prefab, load_error)) {
                status = "Prefab load failed: " + load_error;
                break;
            }
            push_undo("Instantiate prefab");
            const int first = static_cast<int>(map.objects.size());
            for (editor::MapObject object : prefab.objects) {
                object.id = editor::generate_id();
                object.x += snap_value(mouse_world_x);
                object.y += snap_value(mouse_world_y);
                object.layer = active_layer;
                map.objects.push_back(std::move(object));
            }
            selection.clear();
            for (int i = first; i < static_cast<int>(map.objects.size()); ++i) {
                selection.push_back(i);
            }
            selected = selection.empty() ? -1 : selection.back();
            map_preview_dirty = true;
            status = "Instantiated prefab " + asset.relative_path;
            break;
        }
        case editor::AssetKind::other:
            status = "Asset has no editor handler yet.";
            break;
        }
    };
    auto validate_current = [&] {
        validation_issues = validate_map(map);
        show_validation = true;
        status = validation_issues.empty()
                     ? "Map validation passed."
                     : std::to_string(validation_issues.size()) + " validation issue(s).";
    };
    auto playtest_current = [&] {
        save_current();
        std::filesystem::path bsp_path{current_map_path};
        bsp_path.replace_extension(".bsp");
        std::string launch_error;
        if (!maps::compile_bsp_file(current_map_path, bsp_path.string(), launch_error)) {
            status = "BSP compile failed: " + launch_error;
            return;
        }
        if (launch_playtest(bsp_path.string(), launch_error)) {
            status = "Playtest launched from " + bsp_path.filename().string();
        } else {
            status = "Playtest failed: " + launch_error;
        }
    };

    const auto start_new_map = [&](bool template_map) {
        map = template_map ? make_blockout_template() : editor::WrenchMap{};
        editor::ensure_document_ids(map);
        current_map_path = template_map ? kMapPath : "assets/maps/untitled.wmap";
        selection.clear();
        selected = -1;
        dirty = true;
        center_pending = true;
        map_preview_dirty = true;
        fly_initialized = false;
        first_person_initialized = false;
        first_person_world_dirty = true;
        hub_state.open = false;
        status = template_map ? "Created blockout map." : "Created empty map.";
    };
    const auto handle_hub_result = [&](const editor::HubResult& result) {
        switch (result.action) {
        case editor::HubAction::none:
            break;
        case editor::HubAction::new_empty_map:
            start_new_map(false);
            break;
        case editor::HubAction::new_template_map:
            start_new_map(true);
            break;
        case editor::HubAction::open_map:
            if (result.path.empty()) {
                begin_file_dialog(FileAction::open_map);
            } else {
                load_from(result.path);
            }
            break;
        case editor::HubAction::new_weapon:
            weapon = make_default_rifle();
            current_weapon_path = kWeaponPath;
            show_weapon_editor = true;
            hub_state.open = false;
            status = "Created a new weapon.";
            break;
        case editor::HubAction::open_weapon:
            begin_file_dialog(FileAction::open_weapon);
            break;
        case editor::HubAction::import_asset:
            begin_file_dialog(FileAction::import_asset);
            break;
        case editor::HubAction::open_assets_folder: {
            std::string folder_error;
            if (editor::reveal_in_file_manager("assets", folder_error)) {
                status = "Opened assets folder.";
            } else {
                status = folder_error;
            }
            break;
        }
        case editor::HubAction::open_project_folder: {
            std::string folder_error;
            if (editor::reveal_in_file_manager(".", folder_error)) {
                status = "Opened project folder.";
            } else {
                status = folder_error;
            }
            break;
        }
        }
    };

    log::info("Open-Strike Wrench started. Map objects: {}", map.objects.size());

    while (running) {
        InputFrame frame;
        if (!platform.poll(frame)) {
            break;
        }

        if (!renderer.begin_ui_frame()) {
            (void)renderer.draw(0.05f, 0.06f, 0.08f);
            continue;
        }

        ImGuiIO& io = ImGui::GetIO();
        if (file_dialog && file_dialog->complete.load(std::memory_order_acquire)) {
            std::string selected_path;
            bool canceled = false;
            bool failed = false;
            {
                std::lock_guard lock(file_dialog->mutex);
                selected_path = file_dialog->path;
                canceled = file_dialog->canceled;
                failed = file_dialog->failed;
            }
            if (!selected_path.empty()) {
                switch (pending_file_action) {
                case FileAction::open_map:
                    load_from(selected_path);
                    break;
                case FileAction::save_map_as:
                    save_to(selected_path);
                    break;
                case FileAction::open_weapon: {
                    std::string load_error;
                    if (editor::load_weapon(selected_path, weapon, load_error)) {
                        current_weapon_path = selected_path;
                        hub_state.open = false;
                        status = "Loaded " + selected_path;
                    } else {
                        status = "Weapon load failed: " + load_error;
                    }
                    break;
                }
                case FileAction::save_weapon_as: {
                    std::string save_error;
                    if (editor::save_weapon(selected_path, weapon, save_error)) {
                        current_weapon_path = selected_path;
                        status = "Saved " + selected_path;
                    } else {
                        status = "Weapon save failed: " + save_error;
                    }
                    break;
                }
                case FileAction::import_asset: {
                    std::string imported_path;
                    std::string import_error;
                    if (editor::import_asset(selected_path, "assets/imported", imported_path,
                                             import_error)) {
                        asset_database.refresh();
                        status = "Imported " + imported_path;
                        hub_state.open = false;
                    } else {
                        status = "Import failed: " + import_error;
                    }
                    break;
                }
                case FileAction::none:
                    break;
                }
            } else if (failed) {
                status = std::string{"File dialog failed: "} + SDL_GetError();
            } else if (canceled) {
                status = "File dialog canceled.";
            }
            file_dialog.reset();
            pending_file_action = FileAction::none;
        }

        const std::string window_title =
            std::string{"Open-Strike Wrench — "} + (dirty ? "*" : "") + current_map_path;
        if (window_title != last_window_title) {
            platform.set_title(window_title);
            last_window_title = window_title;
        }

        autosave_timer += static_cast<double>(io.DeltaTime);
        if (autosave_timer >= 60.0 && dirty && !map.objects.empty()) {
            std::string autosave_error;
            if (editor::save_map(kAutosavePath, map, autosave_error)) {
                log::info("Autosaved {}", kAutosavePath);
            } else {
                log::warn("Autosave failed: {}", autosave_error);
            }
            autosave_timer = 0.0;
        }
        if (!io.WantTextInput) {
            const bool ctrl = io.KeyCtrl;
            const bool shift = io.KeyShift;
            if (ImGui::IsKeyPressed(ImGuiKey_F3)) {
                show_3d_preview = !show_3d_preview;
                map_preview_dirty = true;
                gizmo_axis = 0;
                gizmo_dragging = false;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F4)) {
                show_3d_preview = true;
                first_person_view = true;
                first_person_escape_released = false;
                map_preview_dirty = true;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F5)) {
                show_3d_preview = true;
                first_person_view = false;
                first_person_mouse_captured = false;
                set_relative_mouse(false);
                map_preview_dirty = true;
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N)) {
                push_undo("New map");
                map = editor::WrenchMap{};
                editor::ensure_document_ids(map);
                current_map_path = "assets/maps/untitled.wmap";
                selection.clear();
                selected = -1;
                dirty = true;
                status = "New empty map.";
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S)) {
                if (shift) {
                    begin_file_dialog(FileAction::save_map_as);
                } else {
                    save_current();
                }
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_O)) {
                if (shift) {
                    begin_file_dialog(FileAction::open_map);
                } else {
                    load_current();
                }
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
                if (shift) {
                    redo();
                } else {
                    undo();
                }
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y)) {
                redo();
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
                copy_selected();
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
                paste_clipboard();
            }
            if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D)) {
                duplicate_selected();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                delete_selected();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_G)) {
                snap_enabled = !snap_enabled;
                status = snap_enabled ? "Grid snap on." : "Grid snap off.";
            }
            if (ImGui::IsKeyPressed(ImGuiKey_1)) {
                tool = Tool::select;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_2)) {
                tool = Tool::brush;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_3)) {
                tool = Tool::terrorist_spawn;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_4)) {
                tool = Tool::counter_spawn;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_5)) {
                tool = Tool::bombsite_a;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_6)) {
                tool = Tool::bombsite_b;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_7)) {
                tool = Tool::buyzone;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_8)) {
                tool = Tool::light;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_9)) {
                tool = Tool::prop;
            }
        }

        ImGui::SetNextWindowPos({0.0f, 0.0f});
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("##wrench_root", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                         ImGuiWindowFlags_NoBackground);

        const ImVec2 display = ImGui::GetIO().DisplaySize;
        if (hub_state.open) {
            first_person_mouse_captured = false;
            set_relative_mouse(false);
        }

        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("New Map", "Ctrl+N")) {
                    push_undo("New map");
                    map = editor::WrenchMap{};
                    editor::ensure_document_ids(map);
                    current_map_path = "assets/maps/untitled.wmap";
                    selection.clear();
                    selected = -1;
                    dirty = true;
                    status = "New empty map.";
                    center_pending = true;
                }
                if (ImGui::MenuItem("Open Map...", "Ctrl+Shift+O")) {
                    begin_file_dialog(FileAction::open_map);
                }
                if (ImGui::MenuItem("Open Map", "Ctrl+O")) {
                    load_current();
                }
                if (ImGui::MenuItem("Save Map", "Ctrl+S")) {
                    save_current();
                }
                if (ImGui::MenuItem("Save Map As...", "Ctrl+Shift+S")) {
                    begin_file_dialog(FileAction::save_map_as);
                }
                if (ImGui::MenuItem("Import Asset...")) {
                    begin_file_dialog(FileAction::import_asset);
                }
                if (ImGui::MenuItem("Project Hub...")) {
                    hub_state.open = true;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit")) {
                    running = false;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit")) {
                if (ImGui::MenuItem("Undo", "Ctrl+Z")) {
                    undo();
                }
                if (ImGui::MenuItem("Redo", "Ctrl+Y")) {
                    redo();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Copy", "Ctrl+C")) {
                    copy_selected();
                }
                if (ImGui::MenuItem("Paste", "Ctrl+V")) {
                    paste_clipboard();
                }
                if (ImGui::MenuItem("Duplicate", "Ctrl+D")) {
                    duplicate_selected();
                }
                if (ImGui::MenuItem("Delete", "Del")) {
                    delete_selected();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("View")) {
                if (ImGui::MenuItem("First Person View", "F4",
                                    show_3d_preview && first_person_view)) {
                    show_3d_preview = true;
                    first_person_view = true;
                    map_preview_dirty = true;
                }
                if (ImGui::MenuItem("3D Fly View", "F5", show_3d_preview && !first_person_view)) {
                    show_3d_preview = true;
                    first_person_view = false;
                    map_preview_dirty = true;
                }
                if (ImGui::MenuItem("2D Top View", "F3", !show_3d_preview)) {
                    show_3d_preview = false;
                    set_relative_mouse(false);
                }
                if (ImGui::MenuItem("Grid Snap", "G", snap_enabled)) {
                    snap_enabled = !snap_enabled;
                }
                if (ImGui::MenuItem("Outliner", nullptr, show_outliner)) {
                    show_outliner = !show_outliner;
                }
                if (ImGui::MenuItem("Asset Browser", nullptr, show_asset_browser)) {
                    show_asset_browser = !show_asset_browser;
                }
                if (ImGui::MenuItem("Zoom In")) {
                    pixels_per_unit = std::clamp(pixels_per_unit * 1.2f, 0.15f, 4.0f);
                }
                if (ImGui::MenuItem("Zoom Out")) {
                    pixels_per_unit = std::clamp(pixels_per_unit * 0.8f, 0.15f, 4.0f);
                }
                if (ImGui::MenuItem("Center View")) {
                    center_pending = true;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Map")) {
                if (ImGui::MenuItem("New Blockout Template")) {
                    push_undo("New blockout template");
                    map = make_blockout_template();
                    editor::ensure_document_ids(map);
                    current_map_path = kMapPath;
                    selection.clear();
                    selected = -1;
                    dirty = true;
                    status = "Created a two-bombsite blockout template.";
                    center_pending = true;
                }
                if (ImGui::MenuItem("Validate Map")) {
                    validate_current();
                }
                if (ImGui::MenuItem("Playtest Map")) {
                    playtest_current();
                }
                if (ImGui::MenuItem("Compile Map")) {
                    save_current();
                    std::filesystem::path compiled_path{current_map_path};
                    compiled_path.replace_extension(".osmap");
                    std::string compile_error;
                    if (editor::write_compiled_document(compiled_path.string(), map,
                                                        compile_error)) {
                        status = "Compiled " + compiled_path.string();
                    } else {
                        status = "Compile failed: " + compile_error;
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Hollow Selected Brushes")) {
                    hollow_selected();
                }
                if (ImGui::MenuItem("Subtract Selected Brushes")) {
                    subtract_selected();
                }
                if (ImGui::MenuItem("Create Prefab from Selection")) {
                    create_prefab_from_selection();
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Tools")) {
                if (ImGui::MenuItem("Weapon Maker", nullptr, show_weapon_editor)) {
                    show_weapon_editor = !show_weapon_editor;
                }
                if (ImGui::MenuItem("Save Weapon")) {
                    std::string save_error;
                    if (editor::save_weapon(current_weapon_path, weapon, save_error)) {
                        status = std::string{"Saved "} + current_weapon_path;
                    } else {
                        status = "Weapon save failed: " + save_error;
                    }
                }
                if (ImGui::MenuItem("Save Weapon As...")) {
                    begin_file_dialog(FileAction::save_weapon_as);
                }
                if (ImGui::MenuItem("Open Weapon...")) {
                    begin_file_dialog(FileAction::open_weapon);
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Help")) {
                if (ImGui::MenuItem("Shortcuts")) {
                    show_help = true;
                }
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }

        const float menu_height = ImGui::GetFrameHeight();
        const float status_height = ImGui::GetTextLineHeightWithSpacing() + 8.0f;
        const float left_width = 250.0f;
        const float right_width = 340.0f;
        const float assets_panel_height = show_asset_browser ? 300.0f : 0.0f;
        const float inspector_height = display.y - menu_height - status_height -
                                       (show_asset_browser ? assets_panel_height + 8.0f : 0.0f);
        const bool ui_locked = show_3d_preview && first_person_view && first_person_mouse_captured;

        // Left tools.
        ImGui::BeginDisabled(ui_locked);
        ImGui::SetNextWindowPos({0.0f, menu_height});
        ImGui::SetNextWindowSize({left_width, display.y - menu_height - status_height});
        ImGui::Begin("Tools", nullptr,
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoCollapse);
        auto tool_button = [&](const char* label, Tool value, const char* shortcut) {
            if (ImGui::Selectable(label, tool == value)) {
                tool = value;
            }
            if (shortcut != nullptr) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", shortcut);
            }
        };

        ImGui::TextUnformatted("SELECTION");
        ImGui::Separator();
        tool_button("Select", Tool::select, "1");

        ImGui::Spacing();
        ImGui::TextUnformatted("BLOCK");
        ImGui::Separator();
        tool_button("Block (brush)", Tool::brush, "2");

        ImGui::Spacing();
        ImGui::TextUnformatted("ENTITY");
        ImGui::Separator();
        tool_button("Attacker Spawn", Tool::terrorist_spawn, "3");
        tool_button("Defender Spawn", Tool::counter_spawn, "4");
        tool_button("Bombsite A", Tool::bombsite_a, "5");
        tool_button("Bombsite B", Tool::bombsite_b, "6");
        tool_button("Buy Zone", Tool::buyzone, "7");
        tool_button("Light", Tool::light, "8");
        tool_button("Prop", Tool::prop, "9");

        ImGui::Spacing();
        ImGui::TextUnformatted("GRID");
        ImGui::Separator();
        if (ImGui::Checkbox("3D Preview (F3)", &show_3d_preview)) {
            map_preview_dirty = true;
        }
        ImGui::Checkbox("Snap to grid (G)", &snap_enabled);
        ImGui::DragFloat("Grid size", &snap_size, 1.0f, 1.0f, 256.0f);
        ImGui::SliderFloat("Zoom", &pixels_per_unit, 0.15f, 4.0f, "%.2f px/u");
        if (ImGui::Button("Center View")) {
            center_pending = true;
        }
        ImGui::TextUnformatted("MAP");
        ImGui::Separator();
        if (ImGui::Button("New Blockout Template", {-1, 0})) {
            push_undo();
            map = make_blockout_template();
            selection.clear();
            selected = -1;
            status = "Created a two-bombsite blockout template.";
            center_pending = true;
        }
        if (ImGui::Button("Validate Map", {-1, 0})) {
            validate_current();
        }
        if (ImGui::Button("Save Map (Ctrl+S)", {-1, 0})) {
            save_current();
        }
        if (ImGui::Button("Playtest Map", {-1, 0})) {
            playtest_current();
        }
        if (ImGui::Button("Load Map (Ctrl+O)", {-1, 0})) {
            load_current();
        }
        if (ImGui::Button("Weapon Maker", {-1, 0})) {
            show_weapon_editor = !show_weapon_editor;
        }
        ImGui::Spacing();
        ImGui::TextWrapped("%s", status.c_str());
        ImGui::End();
        ImGui::EndDisabled();

        // Center canvas.
        ImGui::SetNextWindowPos({left_width, menu_height});
        ImGui::SetNextWindowSize(
            {display.x - left_width - right_width, display.y - menu_height - status_height});
        ImGuiWindowFlags viewport_flags =
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        if (show_3d_preview) {
            viewport_flags |= ImGuiWindowFlags_NoBackground;
        }
        const char* viewport_title =
            !show_3d_preview
                ? "Viewport — 2D Top (XY)"
                : (first_person_view ? "Viewport — First Person" : "Viewport — 3D Fly");
        ImGui::Begin(viewport_title, nullptr, viewport_flags);
        if (show_3d_preview) {
            const ImVec2 viewport_origin = ImGui::GetCursorScreenPos();
            const ImVec2 viewport_size = ImGui::GetContentRegionAvail();
            const bool viewport_hovered = ImGui::IsWindowHovered();
            if (gizmo_axis != 0 && (selection.size() != 1 || selected < 0 ||
                                    selected >= static_cast<int>(map.objects.size()))) {
                gizmo_axis = 0;
                gizmo_dragging = false;
            }
            Vec3 center{};
            float radius = 1024.0f;
            editor_map_bounds(map, center, radius);

            if (first_person_view && (map_preview_dirty || !first_person_initialized)) {
                const maps::RuntimeMap runtime = runtime_map_from_editor(map);
                first_person_world.clear_boxes();
                for (const maps::MapBrush& brush : runtime.brushes) {
                    maps::add_brush_to_collision(first_person_world, brush);
                }
                if (!first_person_initialized) {
                    const maps::MapSpawn* spawn = nullptr;
                    if (!runtime.terrorist_spawns.empty()) {
                        spawn = &runtime.terrorist_spawns.front();
                    } else if (!runtime.counter_terrorist_spawns.empty()) {
                        spawn = &runtime.counter_terrorist_spawns.front();
                    }
                    first_person_state = MovementState{};
                    if (spawn != nullptr) {
                        first_person_state.position = spawn->position;
                        first_person_yaw = spawn->angle;
                    } else {
                        first_person_state.position = {center.x, center.y, center.z + 64.0f};
                        first_person_yaw = 0.0f;
                    }
                    first_person_state.grounded = false;
                    first_person_pitch = 0.0f;
                    first_person_accumulator = 0.0;
                    first_person_initialized = true;
                    log::info("First-person spawn: ({:.1f}, {:.1f}, {:.1f}), yaw {:.1f}",
                              first_person_state.position.x, first_person_state.position.y,
                              first_person_state.position.z, first_person_yaw);
                }
                first_person_world_dirty = false;
            }

            if (map_preview_dirty) {
                std::size_t map_hash = editor_map_hash(map);
                for (std::size_t i = 0; i < kind_visible.size(); ++i) {
                    if (!kind_visible[i]) {
                        map_hash ^= 0x9e3779b97f4a7c15ull * (i + 1);
                    }
                }
                if (map_hash != uploaded_map_hash) {
                    editor::WrenchMap visible_map = map;
                    visible_map.objects.erase(std::remove_if(visible_map.objects.begin(),
                                                             visible_map.objects.end(),
                                                             [&](const editor::MapObject& object) {
                                                                 return !object_visible(object);
                                                             }),
                                              visible_map.objects.end());
                    upload_editor_map(renderer, visible_map);
                    uploaded_map_hash = map_hash;
                }
                map_preview_dirty = false;
            }

            Vec3 eye{};
            float camera_yaw = 0.0f;
            float camera_pitch = 0.0f;
            bool capture_started_this_frame = false;
            if (first_person_view) {
                if (hub_state.open || file_dialog) {
                    first_person_mouse_captured = false;
                } else if (!first_person_mouse_captured && !first_person_escape_released) {
                    first_person_mouse_captured = true;
                    status = "Mouse captured. Press Esc to release.";
                }
                if (first_person_mouse_captured && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    first_person_mouse_captured = false;
                    first_person_escape_released = true;
                    status = "Mouse released. Right-click the viewport to capture again.";
                }
                if (!first_person_mouse_captured && viewport_hovered &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    first_person_mouse_captured = true;
                    first_person_escape_released = false;
                    capture_started_this_frame = true;
                    status = "Mouse captured. Press Esc to release.";
                }
                if (first_person_mouse_captured && !relative_mouse_active) {
                    if (auto* window = static_cast<SDL_Window*>(platform.native_window())) {
                        int window_width = 0;
                        int window_height = 0;
                        SDL_GetWindowSize(window, &window_width, &window_height);
                        SDL_WarpMouseInWindow(window, static_cast<float>(window_width) * 0.5f,
                                              static_cast<float>(window_height) * 0.5f);
                    }
                }
                set_relative_mouse(first_person_mouse_captured);
                if (first_person_mouse_captured) {
                    constexpr float look_sensitivity = 0.14f;
                    first_person_yaw -= frame.mouse_dx * look_sensitivity;
                    first_person_pitch = std::clamp(
                        first_person_pitch - frame.mouse_dy * look_sensitivity, -89.0f, 89.0f);
                }
                const bool can_move = !hub_state.open && !io.WantTextInput &&
                                      (viewport_hovered || first_person_mouse_captured);
                first_person_accumulator += std::min(static_cast<double>(io.DeltaTime), 0.1);
                const float dt = first_person_movement.rules().fixed_dt;
                int steps = 0;
                while (first_person_accumulator >= dt && steps < 8) {
                    MovementInput input;
                    if (can_move) {
                        input.wish_dir = wish_dir_from_input(frame, first_person_yaw);
                        input.jump = frame.jump.down;
                        input.crouch = frame.crouch.down;
                        input.walk = frame.walk.down;
                    }
                    first_person_state =
                        first_person_movement.step(first_person_state, input, first_person_world)
                            .state;
                    first_person_accumulator -= dt;
                    ++steps;
                }
                eye = first_person_state.position;
                eye.z += first_person_movement.eye_height(first_person_state);
                camera_yaw = first_person_yaw;
                camera_pitch = first_person_pitch;
            } else {
                if (!fly_initialized) {
                    fly_position = center + Vec3{-radius * 0.85f, -radius * 1.05f, radius * 0.65f};
                    const Vec3 look = normalized(center - fly_position);
                    fly_yaw = std::atan2(look.y, look.x) * 180.0f / kPi;
                    fly_pitch = std::asin(std::clamp(look.z, -1.0f, 1.0f)) * 180.0f / kPi;
                    fly_initialized = true;
                }
                if (!hub_state.open && viewport_hovered &&
                    ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    fly_navigating = true;
                }
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                    fly_navigating = false;
                }
                set_relative_mouse(fly_navigating);
                if (fly_navigating) {
                    constexpr float look_sensitivity = 0.14f;
                    fly_yaw -= frame.mouse_dx * look_sensitivity;
                    fly_pitch =
                        std::clamp(fly_pitch - frame.mouse_dy * look_sensitivity, -89.0f, 89.0f);
                }
                if (viewport_hovered && io.MouseWheel != 0.0f) {
                    fly_speed = std::clamp(fly_speed * (io.MouseWheel > 0.0f ? 1.15f : 0.87f),
                                           50.0f, 20000.0f);
                }
                const float yaw = fly_yaw * kPi / 180.0f;
                const float pitch = fly_pitch * kPi / 180.0f;
                const Vec3 forward{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                                   std::sin(pitch)};
                const Vec3 right = normalized(cross(forward, {0.0f, 0.0f, 1.0f}));
                if (ImGui::IsKeyPressed(ImGuiKey_F) && selected >= 0 &&
                    selected < static_cast<int>(map.objects.size())) {
                    const editor::MapObject& object =
                        map.objects[static_cast<std::size_t>(selected)];
                    const Aabb bounds = object_bounds(object);
                    const Vec3 target = (bounds.min + bounds.max) * 0.5f;
                    const float focus_radius = std::max(length(bounds.max - bounds.min), 128.0f);
                    fly_position = target - forward * focus_radius * 2.0f;
                }
                if (fly_navigating && !io.WantTextInput) {
                    const float boost = io.KeyShift ? 4.0f : (io.KeyCtrl ? 0.25f : 1.0f);
                    const float distance = fly_speed * boost * static_cast<float>(io.DeltaTime);
                    if (ImGui::IsKeyDown(ImGuiKey_W)) {
                        fly_position += forward * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_S)) {
                        fly_position -= forward * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_D)) {
                        fly_position += right * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_A)) {
                        fly_position -= right * distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_E)) {
                        fly_position.z += distance;
                    }
                    if (ImGui::IsKeyDown(ImGuiKey_Q)) {
                        fly_position.z -= distance;
                    }
                }
                eye = fly_position;
                camera_yaw = fly_yaw;
                camera_pitch = fly_pitch;
            }

            const float yaw = camera_yaw * kPi / 180.0f;
            const float pitch = camera_pitch * kPi / 180.0f;
            const Vec3 direction{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw),
                                 std::sin(pitch)};
            const Vec3 right = normalized(cross(direction, {0.0f, 0.0f, 1.0f}));
            const Vec3 up = normalized(cross(right, direction));
            RenderCamera camera;
            camera.position = eye;
            camera.yaw_degrees = camera_yaw;
            camera.pitch_degrees = camera_pitch;
            camera.fov_degrees = 90.0f;
            renderer.set_camera(camera);
            renderer.set_scene_visible(true);
            renderer.set_viewmodel_visible(false);

            const float aspect = viewport_size.x / std::max(1.0f, viewport_size.y);
            const float tan_half = std::tan(45.0f * kPi / 180.0f);
            const auto project = [&](const Vec3& point) {
                const Vec3 rel = point - eye;
                const float depth = dot(rel, direction);
                if (depth <= 0.01f) {
                    return ImVec2{-10000.0f, -10000.0f};
                }
                const float ndc_x = dot(rel, right) / (depth * tan_half * aspect);
                const float ndc_y = dot(rel, up) / (depth * tan_half);
                return ImVec2{viewport_origin.x + (ndc_x * 0.5f + 0.5f) * viewport_size.x,
                              viewport_origin.y + (0.5f - ndc_y * 0.5f) * viewport_size.y};
            };
            const auto distance_to_segment = [](ImVec2 point, ImVec2 a, ImVec2 b) {
                const ImVec2 ab{b.x - a.x, b.y - a.y};
                const ImVec2 ap{point.x - a.x, point.y - a.y};
                const float length_sq = ab.x * ab.x + ab.y * ab.y;
                if (length_sq <= 0.0001f) {
                    return std::hypot(ap.x, ap.y);
                }
                const float t = std::clamp((ap.x * ab.x + ap.y * ab.y) / length_sq, 0.0f, 1.0f);
                return std::hypot(ap.x - ab.x * t, ap.y - ab.y * t);
            };

            const bool can_gizmo =
                selection.size() == 1 && selected >= 0 &&
                selected < static_cast<int>(map.objects.size()) &&
                object_visible(map.objects[static_cast<std::size_t>(selected)]) &&
                !object_locked(map.objects[static_cast<std::size_t>(selected)]);
            ImVec2 gizmo_origin_screen{};
            ImVec2 gizmo_axis_screen[3]{};
            if (can_gizmo) {
                const editor::MapObject& object = map.objects[static_cast<std::size_t>(selected)];
                const Vec3 origin{object.x, object.y, object.z};
                gizmo_origin_screen = project(origin);
                const Vec3 axes[3] = {
                    {64.0f, 0.0f, 0.0f}, {0.0f, 64.0f, 0.0f}, {0.0f, 0.0f, 64.0f}};
                const ImU32 colors[3] = {IM_COL32(235, 90, 90, 255), IM_COL32(100, 220, 120, 255),
                                         IM_COL32(90, 150, 255, 255)};
                ImDrawList* draw = ImGui::GetWindowDrawList();
                for (int axis = 0; axis < 3; ++axis) {
                    gizmo_axis_screen[axis] = project(origin + axes[axis]);
                    if (gizmo_axis_screen[axis].x < -9000.0f) {
                        continue;
                    }
                    draw->AddLine(gizmo_origin_screen, gizmo_axis_screen[axis], colors[axis], 3.0f);
                    draw->AddCircleFilled(gizmo_axis_screen[axis], 4.0f, colors[axis]);
                }
            }

            if (gizmo_dragging && gizmo_axis != 0) {
                const float axis_pixels =
                    std::hypot(gizmo_drag_axis_screen.x, gizmo_drag_axis_screen.y);
                if (axis_pixels > 0.5f) {
                    const ImVec2 mouse_delta{io.MousePos.x - gizmo_drag_mouse.x,
                                             io.MousePos.y - gizmo_drag_mouse.y};
                    const float along = (mouse_delta.x * gizmo_drag_axis_screen.x +
                                         mouse_delta.y * gizmo_drag_axis_screen.y) /
                                        axis_pixels;
                    const float world_delta = along * (64.0f / axis_pixels);
                    editor::MapObject& object = map.objects[static_cast<std::size_t>(selected)];
                    float x = gizmo_start_object[0];
                    float y = gizmo_start_object[1];
                    float z = gizmo_start_object[2];
                    if (gizmo_axis == 1) {
                        x += world_delta;
                    } else if (gizmo_axis == 2) {
                        y += world_delta;
                    } else {
                        z += world_delta;
                    }
                    object.x = snap_enabled ? snap_value(x) : x;
                    object.y = snap_enabled ? snap_value(y) : y;
                    object.z = snap_enabled ? snap_value(z) : z;
                    status = "Moved object on " +
                             std::string(gizmo_axis == 1   ? "X"
                                         : gizmo_axis == 2 ? "Y"
                                                           : "Z") +
                             " axis.";
                }
                if (!io.MouseDown[0]) {
                    gizmo_dragging = false;
                    gizmo_axis = 0;
                }
            } else if (!capture_started_this_frame &&
                       !(first_person_view && first_person_mouse_captured) && viewport_hovered &&
                       ImGui::IsMouseClicked(ImGuiMouseButton_Left) && viewport_size.x > 1.0f &&
                       viewport_size.y > 1.0f) {
                int hit_axis = 0;
                if (can_gizmo) {
                    float best_distance = 8.0f;
                    for (int axis = 0; axis < 3; ++axis) {
                        if (gizmo_axis_screen[axis].x < -9000.0f) {
                            continue;
                        }
                        const float distance = distance_to_segment(io.MousePos, gizmo_origin_screen,
                                                                   gizmo_axis_screen[axis]);
                        if (distance < best_distance) {
                            best_distance = distance;
                            hit_axis = axis + 1;
                        }
                    }
                }
                if (hit_axis != 0) {
                    const editor::MapObject& object =
                        map.objects[static_cast<std::size_t>(selected)];
                    push_undo();
                    gizmo_axis = hit_axis;
                    gizmo_dragging = true;
                    gizmo_start_object[0] = object.x;
                    gizmo_start_object[1] = object.y;
                    gizmo_start_object[2] = object.z;
                    gizmo_drag_mouse = io.MousePos;
                    gizmo_drag_axis_screen = {
                        gizmo_axis_screen[hit_axis - 1].x - gizmo_origin_screen.x,
                        gizmo_axis_screen[hit_axis - 1].y - gizmo_origin_screen.y};
                    status = "Dragging transform axis.";
                } else {
                    const float ndc_x =
                        ((io.MousePos.x - viewport_origin.x) / viewport_size.x) * 2.0f - 1.0f;
                    const float ndc_y =
                        1.0f - ((io.MousePos.y - viewport_origin.y) / viewport_size.y) * 2.0f;
                    const Vec3 ray_direction = normalized(
                        direction + right * (ndc_x * tan_half * aspect) + up * (ndc_y * tan_half));
                    const int hit =
                        pick_object(map, eye, ray_direction, [&](const editor::MapObject& object) {
                            return object_visible(object) && !object_locked(object);
                        });
                    const bool additive = io.KeyShift || io.KeyCtrl;
                    if (hit >= 0) {
                        toggle_selection(hit, additive, io.KeyCtrl);
                    } else if (!additive) {
                        clear_selection();
                    }
                    status = selection.empty()
                                 ? "3D selection cleared."
                                 : std::to_string(selection.size()) + " object(s) selected in 3D.";
                }
            }

            ImGui::SetCursorPos({12.0f, 28.0f});
            if (first_person_view) {
                ImGui::TextColored({0.65f, 0.95f, 0.75f, 1.0f},
                                   first_person_mouse_captured
                                       ? "First Person — mouse captured, Esc releases; WASD move, "
                                         "Space jump, Ctrl crouch, Shift walk"
                                       : "First Person — left-click viewport to capture mouse; "
                                         "Esc releases");
                ImGui::Text("Objects: %d | Spawn X %.0f Y %.0f Z %.0f",
                            static_cast<int>(map.objects.size()), first_person_state.position.x,
                            first_person_state.position.y, first_person_state.position.z);
                if (!hub_state.open) {
                    ImDrawList* draw = ImGui::GetWindowDrawList();
                    const ImVec2 crosshair{viewport_origin.x + viewport_size.x * 0.5f,
                                           viewport_origin.y + viewport_size.y * 0.5f};
                    draw->AddLine({crosshair.x - 7.0f, crosshair.y},
                                  {crosshair.x + 7.0f, crosshair.y}, IM_COL32(220, 255, 230, 190),
                                  1.5f);
                    draw->AddLine({crosshair.x, crosshair.y - 7.0f},
                                  {crosshair.x, crosshair.y + 7.0f}, IM_COL32(220, 255, 230, 190),
                                  1.5f);
                }
            } else {
                ImGui::TextColored({0.65f, 0.85f, 1.0f, 1.0f},
                                   "3D Fly — RMB look + WASD, Q/E down/up, Shift boost, wheel "
                                   "speed, F focus");
                ImGui::Text("Objects: %d | Speed: %.0f | LMB select / gizmo",
                            static_cast<int>(map.objects.size()), fly_speed);
            }
        } else {
            first_person_mouse_captured = false;
            set_relative_mouse(false);
            renderer.set_scene_visible(false);
            const ImVec2 canvas_origin = ImGui::GetCursorScreenPos();

            const ImVec2 canvas_size = ImGui::GetContentRegionAvail();
            if (center_pending) {
                pan = {canvas_size.x * 0.5f, canvas_size.y * 0.5f};
                pixels_per_unit = std::min(canvas_size.x / 2300.0f, canvas_size.y / 1800.0f);
                center_pending = false;
            }
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(canvas_origin,
                                {canvas_origin.x + canvas_size.x, canvas_origin.y + canvas_size.y},
                                IM_COL32(18, 21, 26, 255));
            draw->PushClipRect(canvas_origin,
                               {canvas_origin.x + canvas_size.x, canvas_origin.y + canvas_size.y},
                               true);

            const bool canvas_hovered = ImGui::IsWindowHovered();
            if (canvas_hovered &&
                (io.MouseDown[2] || (ImGui::IsKeyDown(ImGuiKey_Space) && io.MouseDown[0]))) {
                pan.x += io.MouseDelta.x;
                pan.y += io.MouseDelta.y;
            }
            if (canvas_hovered && io.MouseWheel != 0.0f) {
                const float old_scale = pixels_per_unit;
                pixels_per_unit = std::clamp(
                    pixels_per_unit * (io.MouseWheel > 0.0f ? 1.15f : 0.87f), 0.15f, 4.0f);
                const float world_x = (io.MousePos.x - canvas_origin.x - pan.x) / old_scale;
                const float world_y = (io.MousePos.y - canvas_origin.y - pan.y) / old_scale;
                pan.x = io.MousePos.x - canvas_origin.x - world_x * pixels_per_unit;
                pan.y = io.MousePos.y - canvas_origin.y - world_y * pixels_per_unit;
            }

            const auto world_to_screen = [&](float x, float y) {
                return ImVec2{canvas_origin.x + pan.x + x * pixels_per_unit,
                              canvas_origin.y + pan.y + y * pixels_per_unit};
            };
            const auto screen_to_world = [&](ImVec2 p) {
                return ImVec2{(p.x - canvas_origin.x - pan.x) / pixels_per_unit,
                              (p.y - canvas_origin.y - pan.y) / pixels_per_unit};
            };

            const ImVec2 mouse_world = screen_to_world(io.MousePos);
            mouse_world_x = mouse_world.x;
            mouse_world_y = mouse_world.y;

            if (ImGui::BeginDragDropTargetCustom(
                    ImRect(canvas_origin, ImVec2{canvas_origin.x + canvas_size.x,
                                                 canvas_origin.y + canvas_size.y}),
                    ImGui::GetID("wrench_2d_canvas"))) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("OS_ASSET_PATH")) {
                    const std::string dropped_path(static_cast<const char*>(payload->Data));
                    const auto it = std::find_if(asset_database.entries().begin(),
                                                 asset_database.entries().end(),
                                                 [&](const editor::AssetEntry& asset) {
                                                     return asset.relative_path == dropped_path;
                                                 });
                    if (it != asset_database.entries().end()) {
                        handle_asset(*it);
                    } else {
                        editor::AssetEntry asset;
                        asset.relative_path = dropped_path;
                        asset.path = dropped_path;
                        asset.kind = editor::AssetDatabase::classify(dropped_path);
                        handle_asset(asset);
                    }
                }
                ImGui::EndDragDropTarget();
            }

            // Grid.
            const float grid = snap_size > 0.0f ? snap_size : 64.0f;
            const ImVec2 world_tl = screen_to_world(canvas_origin);
            const ImVec2 world_br =
                screen_to_world({canvas_origin.x + canvas_size.x, canvas_origin.y + canvas_size.y});
            const int min_x = static_cast<int>(std::floor(world_tl.x / grid));
            const int max_x = static_cast<int>(std::ceil(world_br.x / grid));
            const int min_y = static_cast<int>(std::floor(world_tl.y / grid));
            const int max_y = static_cast<int>(std::ceil(world_br.y / grid));
            for (int i = min_x; i <= max_x; ++i) {
                const ImVec2 a = world_to_screen(i * grid, min_y * grid);
                const ImVec2 b = world_to_screen(i * grid, max_y * grid);
                draw->AddLine(a, b, IM_COL32(40, 46, 54, 255));
            }
            for (int i = min_y; i <= max_y; ++i) {
                const ImVec2 a = world_to_screen(min_x * grid, i * grid);
                const ImVec2 b = world_to_screen(max_x * grid, i * grid);
                draw->AddLine(a, b, IM_COL32(40, 46, 54, 255));
            }
            draw->AddLine(world_to_screen(0, min_y * grid), world_to_screen(0, max_y * grid),
                          IM_COL32(80, 90, 105, 255), 2.0f);
            draw->AddLine(world_to_screen(min_x * grid, 0), world_to_screen(max_x * grid, 0),
                          IM_COL32(80, 90, 105, 255), 2.0f);

            // Objects.
            for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
                const editor::MapObject& object = map.objects[static_cast<std::size_t>(i)];
                if (!object_visible(object)) {
                    continue;
                }
                const bool selected_now = is_selected(i);
                const ImU32 color = kind_color(object.kind, selected_now);
                if (is_volume(object.kind)) {
                    const ImVec2 a = world_to_screen(object.x, object.y);
                    const ImVec2 b = world_to_screen(object.x + object.w, object.y + object.d);
                    draw->AddRectFilled(a, b, color);
                    draw->AddRect(a, b,
                                  selected_now ? IM_COL32(255, 255, 255, 255)
                                               : IM_COL32(180, 190, 200, 180),
                                  0.0f, 0, selected_now ? 2.5f : 1.0f);
                } else {
                    const ImVec2 p = world_to_screen(object.x, object.y);
                    const float radius = (object.kind == editor::ObjectKind::light) ? 6.0f : 10.0f;
                    draw->AddCircleFilled(p, radius, color);
                    draw->AddCircle(p, radius,
                                    selected_now ? IM_COL32(255, 255, 255, 255)
                                                 : IM_COL32(20, 24, 30, 255),
                                    0, 2.0f);
                }
                const ImVec2 label_pos = is_volume(object.kind)
                                             ? ImVec2{world_to_screen(object.x, object.y).x + 4.0f,
                                                      world_to_screen(object.x, object.y).y + 4.0f}
                                             : ImVec2{world_to_screen(object.x, object.y).x + 12.0f,
                                                      world_to_screen(object.x, object.y).y - 7.0f};
                draw->AddText(label_pos, IM_COL32(235, 238, 240, 230), kind_label(object.kind));
            }

            // Drag preview.
            if (dragging) {
                const ImVec2 a = world_to_screen(std::min(drag_start_x, drag_end_x),
                                                 std::min(drag_start_y, drag_end_y));
                const ImVec2 b = world_to_screen(std::max(drag_start_x, drag_end_x),
                                                 std::max(drag_start_y, drag_end_y));
                draw->AddRect(a, b, IM_COL32(120, 220, 255, 220), 0.0f, 0, 2.0f);
            }

            if (canvas_hovered && !io.WantTextInput) {
                if (tool == Tool::brush) {
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        dragging = true;
                        drag_start_x = snap_value(mouse_world.x);
                        drag_start_y = snap_value(mouse_world.y);
                        drag_end_x = drag_start_x;
                        drag_end_y = drag_start_y;
                    }
                    if (dragging) {
                        drag_end_x = snap_value(mouse_world.x);
                        drag_end_y = snap_value(mouse_world.y);
                    }
                    if (dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        editor::MapObject object = make_object(Tool::brush, 0.0f, 0.0f);
                        object.layer = active_layer;
                        object.x = std::min(drag_start_x, drag_end_x);
                        object.y = std::min(drag_start_y, drag_end_y);
                        object.w = std::abs(drag_end_x - drag_start_x);
                        object.d = std::abs(drag_end_y - drag_start_y);
                        if (object.w >= std::max(8.0f, snap_size * 0.5f) &&
                            object.d >= std::max(8.0f, snap_size * 0.5f)) {
                            push_undo("Create brush");
                            object.name = "brush_" + std::to_string(map.objects.size());
                            map.objects.push_back(std::move(object));
                            select_only(static_cast<int>(map.objects.size()) - 1);
                            status = "Created block.";
                        }
                        dragging = false;
                    }
                } else if (tool == Tool::select) {
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        const bool additive = io.KeyShift || io.KeyCtrl;
                        const bool toggle = io.KeyCtrl;
                        int hit = -1;
                        for (int i = static_cast<int>(map.objects.size()) - 1; i >= 0; --i) {
                            const editor::MapObject& object =
                                map.objects[static_cast<std::size_t>(i)];
                            if (!object_visible(object) || object_locked(object)) {
                                continue;
                            }
                            if (hit_test(object, mouse_world.x, mouse_world.y)) {
                                hit = i;
                                break;
                            }
                        }
                        if (hit >= 0) {
                            toggle_selection(hit, additive, toggle);
                            if (!selection.empty()) {
                                move_dragging = true;
                                move_undo_pushed = false;
                                move_start_mouse_x = mouse_world.x;
                                move_start_mouse_y = mouse_world.y;
                                move_start_x.clear();
                                move_start_y.clear();
                                for (const int index : selection) {
                                    if (index >= 0 &&
                                        index < static_cast<int>(map.objects.size())) {
                                        move_start_x.push_back(
                                            map.objects[static_cast<std::size_t>(index)].x);
                                        move_start_y.push_back(
                                            map.objects[static_cast<std::size_t>(index)].y);
                                    }
                                }
                                status = std::to_string(selection.size()) + " object(s) selected.";
                            }
                        } else {
                            dragging = true;
                            drag_select_additive = additive;
                            drag_start_x = mouse_world.x;
                            drag_start_y = mouse_world.y;
                            drag_end_x = drag_start_x;
                            drag_end_y = drag_start_y;
                        }
                    }
                    if (dragging && io.MouseDown[0]) {
                        drag_end_x = mouse_world.x;
                        drag_end_y = mouse_world.y;
                    }
                    if (dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        const float box_x0 = std::min(drag_start_x, drag_end_x);
                        const float box_y0 = std::min(drag_start_y, drag_end_y);
                        const float box_x1 = std::max(drag_start_x, drag_end_x);
                        const float box_y1 = std::max(drag_start_y, drag_end_y);
                        if (std::abs(drag_end_x - drag_start_x) < 1.0f &&
                            std::abs(drag_end_y - drag_start_y) < 1.0f) {
                            if (!drag_select_additive) {
                                clear_selection();
                                status = "Selection cleared.";
                            }
                        } else {
                            if (!drag_select_additive) {
                                clear_selection();
                            }
                            for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
                                const editor::MapObject& object =
                                    map.objects[static_cast<std::size_t>(i)];
                                if (!object_visible(object) || object_locked(object)) {
                                    continue;
                                }
                                const float x0 = object.x;
                                const float y0 = object.y;
                                const float x1 =
                                    is_volume(object.kind) ? object.x + object.w : object.x;
                                const float y1 =
                                    is_volume(object.kind) ? object.y + object.d : object.y;
                                if (x1 >= box_x0 && x0 <= box_x1 && y1 >= box_y0 && y0 <= box_y1 &&
                                    !is_selected(i)) {
                                    selection.push_back(i);
                                    selected = i;
                                }
                            }
                            status = std::to_string(selection.size()) + " object(s) selected.";
                        }
                        dragging = false;
                    }
                    if (move_dragging && io.MouseDown[0] && !selection.empty()) {
                        const float delta_x = mouse_world.x - move_start_mouse_x;
                        const float delta_y = mouse_world.y - move_start_mouse_y;
                        bool changed = false;
                        if (!move_undo_pushed &&
                            (std::abs(delta_x) > 0.01f || std::abs(delta_y) > 0.01f)) {
                            push_undo();
                            move_undo_pushed = true;
                        }
                        for (std::size_t i = 0; i < selection.size() && i < move_start_x.size() &&
                                                i < move_start_y.size();
                             ++i) {
                            const int index = selection[i];
                            if (index < 0 || index >= static_cast<int>(map.objects.size())) {
                                continue;
                            }
                            editor::MapObject& object =
                                map.objects[static_cast<std::size_t>(index)];
                            if (object_locked(object)) {
                                continue;
                            }
                            object.x = snap_value(move_start_x[i] + delta_x);
                            object.y = snap_value(move_start_y[i] + delta_y);
                            changed = true;
                            map_preview_dirty = true;
                        }
                        if (changed) {
                            status = std::to_string(selection.size()) + " object(s) moved.";
                        }
                    }
                    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        move_dragging = false;
                    }
                } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    editor::MapObject object =
                        make_object(tool, snap_value(mouse_world.x), snap_value(mouse_world.y));
                    object.layer = active_layer;
                    push_undo("Place object");
                    object.name = std::string{kind_label(object.kind)} + "_" +
                                  std::to_string(map.objects.size());
                    map.objects.push_back(std::move(object));
                    select_only(static_cast<int>(map.objects.size()) - 1);
                    status = std::string{"Placed "} + kind_label(map.objects.back().kind);
                }
            }

            draw->PopClipRect();
        }
        ImGui::End();

        // Right inspector.
        ImGui::BeginDisabled(ui_locked);
        ImGui::SetNextWindowPos({display.x - right_width, menu_height});
        ImGui::SetNextWindowSize({right_width, inspector_height});
        ImGui::Begin("Inspector", nullptr,
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoCollapse);
        if (selection.size() > 1) {
            ImGui::Text("%d objects selected", static_cast<int>(selection.size()));
            ImGui::Separator();
            ImGui::DragFloat3("Nudge", selection_offset, 1.0f, -4096.0f, 4096.0f);
            if (ImGui::Button("Apply Nudge")) {
                push_undo();
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                        object.x += selection_offset[0];
                        object.y += selection_offset[1];
                        object.z += selection_offset[2];
                    }
                }
                status = "Nudged selection.";
            }
            ImGui::SameLine();
            if (ImGui::Button("Snap to Grid")) {
                push_undo();
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                        object.x = snap_value(object.x);
                        object.y = snap_value(object.y);
                    }
                }
                status = "Snapped selection to grid.";
            }
            ImGui::InputTextWithHint("##bulk_material", "Material for selected brushes...",
                                     bulk_material, sizeof(bulk_material));
            ImGui::SameLine();
            if (ImGui::Button("Apply Material") && bulk_material[0] != '\0') {
                push_undo();
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        editor::MapObject& object = map.objects[static_cast<std::size_t>(index)];
                        if (is_volume(object.kind)) {
                            object.material = bulk_material;
                        }
                    }
                }
                status = "Applied material to selected volumes.";
            }
            ImGui::Separator();
            if (ImGui::Button("Align X")) {
                push_undo();
                float sum = 0.0f;
                int count = 0;
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        sum += map.objects[static_cast<std::size_t>(index)].x;
                        ++count;
                    }
                }
                if (count > 0) {
                    const float value = sum / static_cast<float>(count);
                    for (const int index : selection) {
                        if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                            map.objects[static_cast<std::size_t>(index)].x = value;
                        }
                    }
                }
                status = "Aligned selection on X.";
            }
            ImGui::SameLine();
            if (ImGui::Button("Align Y")) {
                push_undo();
                float sum = 0.0f;
                int count = 0;
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        sum += map.objects[static_cast<std::size_t>(index)].y;
                        ++count;
                    }
                }
                if (count > 0) {
                    const float value = sum / static_cast<float>(count);
                    for (const int index : selection) {
                        if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                            map.objects[static_cast<std::size_t>(index)].y = value;
                        }
                    }
                }
                status = "Aligned selection on Y.";
            }
            ImGui::SameLine();
            if (ImGui::Button("Align Z")) {
                push_undo();
                float sum = 0.0f;
                int count = 0;
                for (const int index : selection) {
                    if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                        sum += map.objects[static_cast<std::size_t>(index)].z;
                        ++count;
                    }
                }
                if (count > 0) {
                    const float value = sum / static_cast<float>(count);
                    for (const int index : selection) {
                        if (index >= 0 && index < static_cast<int>(map.objects.size())) {
                            map.objects[static_cast<std::size_t>(index)].z = value;
                        }
                    }
                }
                status = "Aligned selection on Z.";
            }
            if (ImGui::Button("Distribute X")) {
                push_undo();
                std::vector<int> indices = selection;
                std::sort(indices.begin(), indices.end(), [&](int a, int b) {
                    return map.objects[static_cast<std::size_t>(a)].x <
                           map.objects[static_cast<std::size_t>(b)].x;
                });
                if (indices.size() >= 3) {
                    const float first = map.objects[static_cast<std::size_t>(indices.front())].x;
                    const float last = map.objects[static_cast<std::size_t>(indices.back())].x;
                    const float step = (last - first) / static_cast<float>(indices.size() - 1);
                    for (std::size_t i = 0; i < indices.size(); ++i) {
                        map.objects[static_cast<std::size_t>(indices[i])].x =
                            first + step * static_cast<float>(i);
                    }
                }
                status = "Distributed selection on X.";
            }
            ImGui::SameLine();
            if (ImGui::Button("Distribute Y")) {
                push_undo();
                std::vector<int> indices = selection;
                std::sort(indices.begin(), indices.end(), [&](int a, int b) {
                    return map.objects[static_cast<std::size_t>(a)].y <
                           map.objects[static_cast<std::size_t>(b)].y;
                });
                if (indices.size() >= 3) {
                    const float first = map.objects[static_cast<std::size_t>(indices.front())].y;
                    const float last = map.objects[static_cast<std::size_t>(indices.back())].y;
                    const float step = (last - first) / static_cast<float>(indices.size() - 1);
                    for (std::size_t i = 0; i < indices.size(); ++i) {
                        map.objects[static_cast<std::size_t>(indices[i])].y =
                            first + step * static_cast<float>(i);
                    }
                }
                status = "Distributed selection on Y.";
            }
            ImGui::Separator();
            if (ImGui::Button("Duplicate Selected")) {
                duplicate_selected();
            }
            ImGui::SameLine();
            if (ImGui::Button("Delete Selected")) {
                delete_selected();
            }
        } else if (selected >= 0 && selected < static_cast<int>(map.objects.size())) {
            editor::MapObject& object = map.objects[static_cast<std::size_t>(selected)];
            const editor::WrenchMap inspector_start = map;
            bool inspector_undo_pushed = false;
            const auto push_inspector_undo = [&](const char* label) {
                if (!inspector_undo_pushed) {
                    push_undo_state(inspector_start, label);
                    inspector_undo_pushed = true;
                }
            };
            const auto after_item = [&](const char* label) {
                if (ImGui::IsItemActivated()) {
                    push_inspector_undo(label);
                }
            };
            ImGui::Text("Selected: %s", kind_label(object.kind));
            ImGui::TextDisabled("ID: %s", object.id.c_str());
            ImGui::Separator();
            char name_buffer[128];
            copy_text(name_buffer, sizeof(name_buffer), object.name);
            if (ImGui::InputText("Name", name_buffer, sizeof(name_buffer))) {
                object.name = name_buffer;
                dirty = true;
            }
            after_item("Edit name");
            const editor::MapLayer* current_layer = find_layer(object.layer);
            const char* layer_name =
                current_layer != nullptr ? current_layer->name.c_str() : "Default";
            if (ImGui::BeginCombo("Layer", layer_name)) {
                for (const editor::MapLayer& layer : map.layers) {
                    const bool selected_layer = layer.id == object.layer;
                    if (ImGui::Selectable(layer.name.c_str(), selected_layer)) {
                        if (!selected_layer) {
                            push_undo("Change layer");
                            object.layer = layer.id;
                            dirty = true;
                        }
                    }
                    if (selected_layer) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            bool hidden = object.hidden;
            if (ImGui::Checkbox("Hidden", &hidden)) {
                push_undo("Toggle object visibility");
                object.hidden = hidden;
                dirty = true;
                map_preview_dirty = true;
            }
            ImGui::SameLine();
            bool locked = object.locked;
            if (ImGui::Checkbox("Locked", &locked)) {
                push_undo("Toggle object lock");
                object.locked = locked;
                dirty = true;
            }
            if (ImGui::DragFloat("X", &object.x, 1.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Move object");
            if (ImGui::DragFloat("Y", &object.y, 1.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Move object");
            if (ImGui::DragFloat("Z", &object.z, 1.0f)) {
                dirty = true;
                map_preview_dirty = true;
            }
            after_item("Move object");
            if (is_volume(object.kind)) {
                if (ImGui::DragFloat("Width", &object.w, 1.0f, 1.0f, 8192.0f)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Resize object");
                if (ImGui::DragFloat("Depth", &object.d, 1.0f, 1.0f, 8192.0f)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Resize object");
                if (ImGui::DragFloat("Height", &object.h, 1.0f, 1.0f, 4096.0f)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Resize object");
                if (object.kind == editor::ObjectKind::brush &&
                    ImGui::DragFloat("Slope height", &object.slope_height, 1.0f, -1024.0f,
                                     1024.0f)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Edit slope");
                static constexpr std::array<const char*, 10> material_presets{
                    "default", "concrete", "brick", "metal",    "wood",
                    "floor",   "trim",     "glass", "dev_grey", "dev_orange"};
                if (ImGui::BeginCombo("Material Preset", object.material.c_str())) {
                    for (const char* preset : material_presets) {
                        const bool selected_preset = object.material == preset;
                        if (ImGui::Selectable(preset, selected_preset)) {
                            if (!selected_preset) {
                                push_undo("Change material");
                                object.material = preset;
                                dirty = true;
                                map_preview_dirty = true;
                            }
                        }
                        if (selected_preset) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
                char material_buffer[128];
                copy_text(material_buffer, sizeof(material_buffer), object.material);
                if (ImGui::InputText("Material Path", material_buffer, sizeof(material_buffer))) {
                    object.material = material_buffer;
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Edit material");
            }
            if (is_point(object.kind) &&
                (object.kind == editor::ObjectKind::terrorist_spawn ||
                 object.kind == editor::ObjectKind::counter_terrorist_spawn ||
                 object.kind == editor::ObjectKind::prop_static)) {
                if (ImGui::DragFloat("Angle", &object.angle, 1.0f, -180.0f, 180.0f)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Rotate object");
            }
            if (object.kind == editor::ObjectKind::prop_static) {
                char model_buffer[256];
                copy_text(model_buffer, sizeof(model_buffer), object.model);
                if (ImGui::InputText("Model", model_buffer, sizeof(model_buffer))) {
                    object.model = model_buffer;
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Edit model");
                if (ImGui::DragFloat("Scale", &object.scale, 0.01f, 0.05f, 20.0f)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                after_item("Scale object");
            }
            if (object.kind == editor::ObjectKind::light ||
                object.kind == editor::ObjectKind::buyzone ||
                object.kind == editor::ObjectKind::bombsite_a ||
                object.kind == editor::ObjectKind::bombsite_b) {
                char property_buffer[128];
                copy_text(property_buffer, sizeof(property_buffer), object.property);
                if (ImGui::InputText("Property", property_buffer, sizeof(property_buffer))) {
                    object.property = property_buffer;
                    dirty = true;
                }
                after_item("Edit property");
            }
            ImGui::SeparatorText("Properties");
            int remove_property = -1;
            for (std::size_t i = 0; i < object.properties.size(); ++i) {
                editor::MapProperty& property = object.properties[i];
                ImGui::PushID(static_cast<int>(i));
                char key_buffer[64];
                char value_buffer[160];
                copy_text(key_buffer, sizeof(key_buffer), property.key);
                copy_text(value_buffer, sizeof(value_buffer), property.value);
                ImGui::SetNextItemWidth(120.0f);
                if (ImGui::InputText("##key", key_buffer, sizeof(key_buffer))) {
                    property.key = key_buffer;
                    dirty = true;
                }
                after_item("Edit property key");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(-62.0f);
                if (ImGui::InputText("##value", value_buffer, sizeof(value_buffer))) {
                    property.value = value_buffer;
                    dirty = true;
                }
                after_item("Edit property value");
                ImGui::SameLine();
                if (ImGui::SmallButton("X")) {
                    remove_property = static_cast<int>(i);
                }
                ImGui::PopID();
            }
            if (remove_property >= 0) {
                push_undo("Remove property");
                object.properties.erase(object.properties.begin() + remove_property);
                dirty = true;
            }
            if (ImGui::Button("Add Property")) {
                push_undo("Add property");
                object.properties.push_back({"key", "value"});
                dirty = true;
            }
            ImGui::Separator();
            if (ImGui::Button("Duplicate Selected")) {
                duplicate_selected();
            }
            ImGui::SameLine();
            if (ImGui::Button("Delete Selected")) {
                delete_selected();
            }
        } else {
            ImGui::TextUnformatted("No selection.");
            ImGui::TextWrapped("Choose a tool on the left, then draw/place in the level view. "
                               "Use Select to inspect and edit objects.");
        }

        ImGui::Separator();
        if (ImGui::CollapsingHeader("Map Properties", ImGuiTreeNodeFlags_DefaultOpen)) {
            char map_name_buffer[128];
            copy_text(map_name_buffer, sizeof(map_name_buffer), map.name);
            if (ImGui::InputText("Name", map_name_buffer, sizeof(map_name_buffer))) {
                map.name = map_name_buffer;
                dirty = true;
            }
            char map_author_buffer[128];
            copy_text(map_author_buffer, sizeof(map_author_buffer), map.author);
            if (ImGui::InputText("Author", map_author_buffer, sizeof(map_author_buffer))) {
                map.author = map_author_buffer;
                dirty = true;
            }
            ImGui::Text("Objects: %d", static_cast<int>(map.objects.size()));
            ImGui::Text("Grid: %.0f units (%s)", snap_size, snap_enabled ? "snap on" : "snap off");
            if (ImGui::Button("Validate Map", {-1, 0})) {
                validate_current();
            }
        }
        ImGui::Separator();
        if (show_outliner && ImGui::CollapsingHeader("Outliner")) {
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##outliner_filter", "Filter objects...", outliner_filter,
                                     sizeof(outliner_filter));
            ImGui::BeginChild("##outliner_list", {0.0f, 180.0f}, true);
            const std::string filter = outliner_filter;
            for (int i = 0; i < static_cast<int>(map.objects.size()); ++i) {
                const editor::MapObject& object = map.objects[static_cast<std::size_t>(i)];
                if (!filter.empty() && object.name.find(filter) == std::string::npos &&
                    std::string{kind_label(object.kind)}.find(filter) == std::string::npos) {
                    continue;
                }
                const editor::MapLayer* layer = find_layer(object.layer);
                const std::string state_tag =
                    std::string{object.hidden ? " hidden" : ""} + (object.locked ? " locked" : "") +
                    (layer != nullptr && !layer->visible ? " layer-hidden" : "");
                const std::string label = std::format("{}  [{}]{}##obj{}", object.name,
                                                      kind_label(object.kind), state_tag, i);
                if (ImGui::Selectable(label.c_str(), is_selected(i))) {
                    if (!object_locked(object)) {
                        toggle_selection(i, io.KeyShift || io.KeyCtrl, io.KeyCtrl);
                    } else {
                        status = "Object is locked.";
                    }
                }
            }
            ImGui::EndChild();
        }
        if (ImGui::CollapsingHeader("Visgroups")) {
            static constexpr std::array<const char*, 8> names{
                "Brushes",    "T Spawns",  "CT Spawns", "Bombsite A",
                "Bombsite B", "Buy Zones", "Lights",    "Props"};
            for (std::size_t i = 0; i < names.size(); ++i) {
                if (ImGui::Checkbox(names[i], &kind_visible[i])) {
                    map_preview_dirty = true;
                }
            }
        }
        if (ImGui::CollapsingHeader("Layers", ImGuiTreeNodeFlags_DefaultOpen)) {
            const editor::MapLayer* active = find_layer(active_layer);
            ImGui::Text("Active: %s", active != nullptr ? active->name.c_str() : "(none)");
            for (editor::MapLayer& layer : map.layers) {
                ImGui::PushID(layer.id.c_str());
                if (ImGui::Checkbox("##visible", &layer.visible)) {
                    dirty = true;
                    map_preview_dirty = true;
                }
                ImGui::SameLine();
                if (ImGui::Selectable(layer.name.c_str(), layer.id == active_layer,
                                      ImGuiSelectableFlags_AllowDoubleClick)) {
                    active_layer = layer.id;
                    copy_text(layer_rename, sizeof(layer_rename), layer.name);
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        ImGui::OpenPopup("RenameLayer");
                    }
                }
                ImGui::SameLine();
                if (ImGui::Checkbox("Lock", &layer.locked)) {
                    dirty = true;
                }
                if (layer.id != "default") {
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Remove")) {
                        push_undo("Remove layer");
                        for (editor::MapObject& object : map.objects) {
                            if (object.layer == layer.id) {
                                object.layer = "default";
                            }
                        }
                        map.layers.erase(std::remove_if(map.layers.begin(), map.layers.end(),
                                                        [&](const editor::MapLayer& candidate) {
                                                            return candidate.id == layer.id;
                                                        }),
                                         map.layers.end());
                        if (active_layer == layer.id) {
                            active_layer = "default";
                        }
                        map_preview_dirty = true;
                        ImGui::PopID();
                        break;
                    }
                }
                if (ImGui::BeginPopup("RenameLayer")) {
                    ImGui::SetNextItemWidth(180.0f);
                    ImGui::InputText("##layer_name", layer_rename, sizeof(layer_rename));
                    if (ImGui::Button("Rename")) {
                        if (layer_rename[0] != '\0') {
                            push_undo("Rename layer");
                            layer.name = layer_rename;
                            dirty = true;
                        }
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            ImGui::SetNextItemWidth(150.0f);
            ImGui::InputTextWithHint("##new_layer", "New layer name...", new_layer_name,
                                     sizeof(new_layer_name));
            ImGui::SameLine();
            if (ImGui::Button("Add Layer") && new_layer_name[0] != '\0') {
                push_undo("Add layer");
                editor::MapLayer layer;
                layer.id = editor::generate_id();
                layer.name = new_layer_name;
                map.layers.push_back(std::move(layer));
                active_layer = map.layers.back().id;
                new_layer_name[0] = '\0';
                dirty = true;
            }
        }
        ImGui::End();

        if (show_asset_browser) {
            ImGui::SetNextWindowPos(
                {display.x - right_width, menu_height + inspector_height + 8.0f});
            ImGui::SetNextWindowSize({right_width, assets_panel_height});
            ImGui::Begin("Assets", &show_asset_browser,
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoCollapse);
            if (ImGui::Button("Refresh")) {
                asset_database.refresh();
                status = "Asset index refreshed.";
            }
            ImGui::SameLine();
            if (ImGui::Button("Import Asset...")) {
                begin_file_dialog(FileAction::import_asset);
            }
            ImGui::SameLine();
            if (ImGui::Button("Open Assets Folder")) {
                std::string open_error;
                if (!editor::reveal_in_file_manager("assets", open_error)) {
                    status = open_error;
                }
            }
            ImGui::SameLine();
            ImGui::Text("%d assets", static_cast<int>(asset_database.entries().size()));
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##asset_filter", "Filter assets...", asset_filter,
                                     sizeof(asset_filter));
            static constexpr const char* asset_categories[] = {"All assets", "Models", "Textures",
                                                               "Materials",  "Maps",   "Weapons",
                                                               "Prefabs",    "Audio"};
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::Combo("##asset_category", &asset_category_filter, asset_categories,
                         static_cast<int>(std::size(asset_categories)));
            const auto category_matches = [&](const editor::AssetEntry& asset) {
                switch (asset_category_filter) {
                case 1:
                    return asset.kind == editor::AssetKind::model;
                case 2:
                    return asset.kind == editor::AssetKind::texture;
                case 3:
                    return asset.kind == editor::AssetKind::material ||
                           asset.kind == editor::AssetKind::texture;
                case 4:
                    return asset.kind == editor::AssetKind::map;
                case 5:
                    return asset.kind == editor::AssetKind::weapon;
                case 6:
                    return asset.kind == editor::AssetKind::prefab;
                case 7:
                    return asset.kind == editor::AssetKind::audio;
                default:
                    return asset.kind != editor::AssetKind::other;
                }
            };
            const auto texture_for_asset = [&](const editor::AssetEntry& asset) {
                if (asset.kind != editor::AssetKind::texture &&
                    asset.kind != editor::AssetKind::material) {
                    return Renderer::UiTextureHandle{0};
                }
                const auto existing = asset_thumbnails.find(asset.relative_path);
                if (existing != asset_thumbnails.end()) {
                    return existing->second;
                }
                std::string texture_error;
                const Renderer::UiTextureHandle handle =
                    renderer.create_ui_texture(asset.path.string(), texture_error);
                if (handle == 0) {
                    log::warn("Asset thumbnail unavailable for {}: {}", asset.relative_path,
                              texture_error);
                }
                asset_thumbnails.emplace(asset.relative_path, handle);
                return handle;
            };
            if (!selected_asset_path.empty()) {
                const auto selected_asset =
                    std::find_if(asset_database.entries().begin(), asset_database.entries().end(),
                                 [&](const editor::AssetEntry& asset) {
                                     return asset.relative_path == selected_asset_path;
                                 });
                if (selected_asset != asset_database.entries().end()) {
                    const std::uint64_t texture_id =
                        renderer.ui_texture_id(texture_for_asset(*selected_asset));
                    if (texture_id != 0) {
                        ImGui::Image(static_cast<ImTextureID>(texture_id), {96.0f, 96.0f});
                        ImGui::SameLine();
                    }
                    ImGui::BeginGroup();
                    ImGui::TextUnformatted(selected_asset->relative_path.c_str());
                    ImGui::TextDisabled("%s | %.1f KiB",
                                        editor::AssetDatabase::kind_name(selected_asset->kind),
                                        static_cast<double>(selected_asset->size) / 1024.0);
                    ImGui::TextWrapped("Double-click to place/apply. Right-click for external "
                                       "editing actions.");
                    ImGui::EndGroup();
                    ImGui::Separator();
                }
            }
            ImGui::BeginChild("##asset_list", {0.0f, 0.0f}, true);
            const std::string filter = asset_filter;
            for (const editor::AssetEntry& asset : asset_database.entries()) {
                if (!category_matches(asset) ||
                    (!filter.empty() && asset.relative_path.find(filter) == std::string::npos)) {
                    continue;
                }
                const std::uint64_t texture_id = renderer.ui_texture_id(texture_for_asset(asset));
                if (texture_id != 0) {
                    ImGui::Image(static_cast<ImTextureID>(texture_id), {40.0f, 40.0f});
                    ImGui::SameLine();
                } else {
                    ImGui::Dummy({40.0f, 40.0f});
                    ImGui::SameLine();
                }
                const double size_kb = static_cast<double>(asset.size) / 1024.0;
                const std::string label =
                    std::format("{}\n{}  {:.1f} KiB", asset.relative_path,
                                editor::AssetDatabase::kind_name(asset.kind), size_kb);
                const bool clicked =
                    ImGui::Selectable(label.c_str(), asset.relative_path == selected_asset_path,
                                      ImGuiSelectableFlags_AllowDoubleClick, {0.0f, 40.0f});
                if (clicked) {
                    selected_asset_path = asset.relative_path;
                }
                if (clicked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    handle_asset(asset);
                }
                if (ImGui::BeginDragDropSource()) {
                    ImGui::SetDragDropPayload("OS_ASSET_PATH", asset.relative_path.c_str(),
                                              asset.relative_path.size() + 1);
                    ImGui::TextUnformatted(asset.relative_path.c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::BeginPopupContextItem()) {
                    if (ImGui::MenuItem("Place / Apply")) {
                        handle_asset(asset);
                    }
                    if (ImGui::MenuItem("Open in default application")) {
                        std::string open_error;
                        if (!editor::open_external(std::filesystem::absolute(asset.path).string(),
                                                   editor::ExternalTool::default_application,
                                                   open_error)) {
                            status = open_error;
                        }
                    }
                    if (asset.kind == editor::AssetKind::model &&
                        ImGui::MenuItem("Open in Blender")) {
                        std::string open_error;
                        if (!editor::open_external(std::filesystem::absolute(asset.path).string(),
                                                   editor::ExternalTool::blender, open_error)) {
                            status = open_error;
                        }
                    }
                    if (ImGui::MenuItem("Reveal in Explorer")) {
                        std::string open_error;
                        if (!editor::reveal_in_file_manager(
                                std::filesystem::absolute(asset.path).string(), open_error)) {
                            status = open_error;
                        }
                    }
                    ImGui::EndPopup();
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s\nDouble-click to place/apply; right-click for actions",
                                      asset.path.generic_string().c_str());
                }
            }
            ImGui::EndChild();
            ImGui::End();
        }
        ImGui::EndDisabled();

        // Weapon maker window.
        if (show_weapon_editor) {
            ImGui::SetNextWindowSize({440.0f, 560.0f}, ImGuiCond_FirstUseEver);
            ImGui::Begin("Weapon Maker", &show_weapon_editor, ImGuiWindowFlags_NoCollapse);
            char id_buffer[128];
            copy_text(id_buffer, sizeof(id_buffer), weapon.id);
            if (ImGui::InputText("Weapon id", id_buffer, sizeof(id_buffer))) {
                weapon.id = id_buffer;
            }
            ImGui::InputInt("Damage", &weapon.damage);
            ImGui::DragFloat("RPM", &weapon.rpm, 1.0f, 30.0f, 2000.0f);
            ImGui::InputInt("Magazine", &weapon.magazine);
            ImGui::InputInt("Reserve", &weapon.reserve);
            ImGui::DragFloat("Reload (s)", &weapon.reload_seconds, 0.05f, 0.1f, 10.0f);
            ImGui::DragFloat("Armor penetration", &weapon.armor_penetration, 0.01f, 0.0f, 1.0f);
            ImGui::DragFloat("First-shot spread", &weapon.first_shot_spread, 0.01f, 0.0f, 20.0f);
            ImGui::DragFloat("Spread per shot", &weapon.spread_per_shot, 0.01f, 0.0f, 20.0f);
            ImGui::DragFloat("Max spread", &weapon.max_spread, 0.01f, 0.0f, 30.0f);
            ImGui::DragFloat("Moving inaccuracy", &weapon.moving_inaccuracy, 0.01f, 0.0f, 30.0f);
            ImGui::DragFloat("Jumping inaccuracy", &weapon.jumping_inaccuracy, 0.01f, 0.0f, 40.0f);
            ImGui::DragFloat("Recoil recovery", &weapon.recoil_recovery_per_second, 0.1f, 0.0f,
                             60.0f);
            ImGui::DragFloat("Penetration power", &weapon.penetration_power, 0.01f, 0.0f, 2.0f);
            ImGui::InputInt("Pellets", &weapon.pellets);
            ImGui::SeparatorText("Presentation");
            char viewmodel_buffer[256];
            copy_text(viewmodel_buffer, sizeof(viewmodel_buffer), weapon.viewmodel);
            if (ImGui::InputText("Viewmodel", viewmodel_buffer, sizeof(viewmodel_buffer))) {
                weapon.viewmodel = viewmodel_buffer;
            }
            char skin_name_buffer[128];
            copy_text(skin_name_buffer, sizeof(skin_name_buffer), weapon.skin_name);
            if (ImGui::InputText("Skin Name", skin_name_buffer, sizeof(skin_name_buffer))) {
                weapon.skin_name = skin_name_buffer;
            }
            char skin_texture_buffer[256];
            copy_text(skin_texture_buffer, sizeof(skin_texture_buffer), weapon.skin_texture);
            if (ImGui::InputText("Skin Texture", skin_texture_buffer,
                                 sizeof(skin_texture_buffer))) {
                weapon.skin_texture = skin_texture_buffer;
            }
            ImGui::Separator();
            ImGui::TextUnformatted("Hit multipliers");
            const char* hit_names[] = {"Head", "Chest", "Stomach", "Legs"};
            for (int i = 0; i < 4; ++i) {
                ImGui::DragFloat(hit_names[i], &weapon.hit_multipliers[static_cast<std::size_t>(i)],
                                 0.01f, 0.0f, 10.0f);
            }
            ImGui::Separator();
            ImGui::TextUnformatted("Recoil pattern");
            int remove_index = -1;
            for (int i = 0; i < static_cast<int>(weapon.recoil_pattern.size()); ++i) {
                ImGui::PushID(i);
                ImGui::DragFloat("Yaw",
                                 &weapon.recoil_pattern[static_cast<std::size_t>(i)].yaw_degrees,
                                 0.01f, -20.0f, 20.0f);
                ImGui::SameLine();
                ImGui::DragFloat("Pitch",
                                 &weapon.recoil_pattern[static_cast<std::size_t>(i)].pitch_degrees,
                                 0.01f, -20.0f, 20.0f);
                ImGui::SameLine();
                if (ImGui::Button("Remove")) {
                    remove_index = i;
                }
                ImGui::PopID();
            }
            if (remove_index >= 0) {
                weapon.recoil_pattern.erase(weapon.recoil_pattern.begin() + remove_index);
            }
            if (ImGui::Button("Add recoil sample")) {
                weapon.recoil_pattern.push_back(
                    {0.0f, 0.1f + 0.05f * static_cast<float>(weapon.recoil_pattern.size())});
            }
            ImGui::SameLine();
            if (ImGui::Button("Clear pattern")) {
                weapon.recoil_pattern.clear();
            }
            if (!weapon.recoil_pattern.empty()) {
                const ImVec2 plot_origin = ImGui::GetCursorScreenPos();
                const ImVec2 plot_size{360.0f, 110.0f};
                ImGui::InvisibleButton("##recoil_plot", plot_size);
                ImDrawList* plot = ImGui::GetWindowDrawList();
                plot->AddRectFilled(plot_origin,
                                    {plot_origin.x + plot_size.x, plot_origin.y + plot_size.y},
                                    IM_COL32(18, 21, 26, 255));
                plot->AddRect(plot_origin,
                              {plot_origin.x + plot_size.x, plot_origin.y + plot_size.y},
                              IM_COL32(80, 90, 105, 255));
                const ImVec2 center{plot_origin.x + plot_size.x * 0.5f,
                                    plot_origin.y + plot_size.y * 0.5f};
                plot->AddLine({center.x, plot_origin.y}, {center.x, plot_origin.y + plot_size.y},
                              IM_COL32(60, 68, 78, 255));
                plot->AddLine({plot_origin.x, center.y}, {plot_origin.x + plot_size.x, center.y},
                              IM_COL32(60, 68, 78, 255));
                ImVec2 previous = center;
                for (const RecoilSample& sample : weapon.recoil_pattern) {
                    const ImVec2 point{center.x + sample.yaw_degrees * 8.0f,
                                       center.y + sample.pitch_degrees * 8.0f};
                    plot->AddLine(previous, point, IM_COL32(235, 160, 45, 220));
                    plot->AddCircleFilled(point, 3.0f, IM_COL32(235, 160, 45, 255));
                    previous = point;
                }
            }
            ImGui::Separator();
            if (ImGui::Button("Save Weapon")) {
                std::string save_error;
                if (editor::save_weapon(kWeaponPath, weapon, save_error)) {
                    status = std::string{"Saved "} + kWeaponPath;
                } else {
                    status = "Weapon save failed: " + save_error;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload Weapon")) {
                std::string load_error;
                if (editor::load_weapon(kWeaponPath, weapon, load_error)) {
                    status = std::string{"Loaded "} + kWeaponPath;
                } else {
                    status = "Weapon load failed: " + load_error;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset to Rifle")) {
                weapon = make_default_rifle();
                status = "Weapon reset to default rifle.";
            }
            ImGui::End();
        }

        if (show_validation) {
            ImGui::SetNextWindowSize({460.0f, 320.0f}, ImGuiCond_FirstUseEver);
            ImGui::Begin("Map Validation", &show_validation, ImGuiWindowFlags_NoCollapse);
            if (validation_issues.empty()) {
                ImGui::TextColored({0.4f, 0.9f, 0.5f, 1.0f}, "Map validation passed.");
            } else {
                for (const std::string& issue : validation_issues) {
                    ImGui::BulletText("%s", issue.c_str());
                }
            }
            ImGui::End();
        }

        if (show_help) {
            ImGui::SetNextWindowSize({520.0f, 420.0f}, ImGuiCond_FirstUseEver);
            ImGui::Begin("Wrench Shortcuts", &show_help, ImGuiWindowFlags_NoCollapse);
            ImGui::TextUnformatted("Tools");
            ImGui::BulletText("1 Select, 2 Block, 3-8 entity classes");
            ImGui::TextUnformatted("Editing");
            ImGui::BulletText("Left drag: create Block / move selected object");
            ImGui::BulletText("Middle drag or Space+Left: pan");
            ImGui::BulletText("Wheel: zoom; G: toggle grid snap");
            ImGui::BulletText("Ctrl+C / V / D: copy, paste, duplicate");
            ImGui::BulletText("Delete: delete selection");
            ImGui::BulletText("Ctrl+Z / Ctrl+Y: undo / redo");
            ImGui::BulletText("Ctrl+S / Ctrl+O: save / open map");
            ImGui::TextUnformatted("Workflow");
            ImGui::BulletText("Map > New Blockout Template for a two-site base");
            ImGui::BulletText("Map > Validate Map before saving");
            ImGui::End();
        }

        const editor::HubResult hub_result =
            editor::draw_project_hub(hub_state, recent_files, current_map_path);
        handle_hub_result(hub_result);

        // Status bar.
        ImGui::SetNextWindowPos({0.0f, display.y - status_height});
        ImGui::SetNextWindowSize({display.x, status_height});
        ImGui::Begin("##status", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoSavedSettings);
        ImGui::Text("Objects: %d | Selected: %d | Tool: %s | Cursor: %.1f, %.1f | "
                    "Zoom: %.2f px/u | %s",
                    static_cast<int>(map.objects.size()), selected,
                    (tool == Tool::brush    ? "Brush"
                     : tool == Tool::select ? "Select"
                                            : kind_label(make_object(tool, 0, 0).kind)),
                    mouse_world_x, mouse_world_y, pixels_per_unit, status.c_str());
        ImGui::End();

        ImGui::End(); // root
        (void)renderer.draw(0.05f, 0.06f, 0.08f);
    }

    ImGui::SaveIniSettingsToDisk("wrench_layout.ini");
    renderer.shutdown();
    platform.destroy();
    return 0;
}
