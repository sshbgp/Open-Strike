#include "editor/wrench/map_tools.h"
#include "editor/wrench/ui_widgets.h"

#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "engine/renderer/icons.h"

#include "editor/wrench/compiler.h"
#include "editor/wrench/document.h"
#include "editor/wrench/hub.h"
#include "editor/wrench/interop.h"
#include "editor/wrench/recent.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/platform/platform.h"
#include "engine/renderer/material_layers.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/weapon_catalog.h"
#include "game/maps/bsp.h"
#include "game/maps/map_geometry.h"
#include "game/maps/wmap_loader.h"
#include <imgui_internal.h>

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
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ose::editor {

[[nodiscard]] bool is_volume(editor::ObjectKind kind) {
    return kind == editor::ObjectKind::brush || kind == editor::ObjectKind::bombsite_a ||
           kind == editor::ObjectKind::bombsite_b || kind == editor::ObjectKind::buyzone;
}

[[nodiscard]] bool is_point(editor::ObjectKind kind) {
    return !is_volume(kind);
}

// Eases a per-widget value toward `target` (framerate independent); state lives in ImGui storage.
[[nodiscard]] const std::vector<std::string>& material_names() {
    return material_layer_names();
}

// Compass label for a face normal, e.g. "top", "+X", "slope".
[[nodiscard]] const char* face_direction(const Vec3& n) {
    if (n.z > 0.99f)
        return "top";
    if (n.z < -0.99f)
        return "bottom";
    if (n.x > 0.99f)
        return "+X";
    if (n.x < -0.99f)
        return "-X";
    if (n.y > 0.99f)
        return "+Y";
    if (n.y < -0.99f)
        return "-Y";
    return "angled";
}

// World planes of any brush; plain boxes (and slopes, approximated) become six planes.
[[nodiscard]] std::vector<Plane> brush_world_planes(const editor::MapObject& object) {
    return object.planes.empty() ? editor::box_planes(editor::object_box(object))
                                 : editor::world_planes(object);
}

// Top-view (XY) outline of a convex brush, counter-clockwise.
[[nodiscard]] std::vector<Vec3> top_outline(const std::vector<Plane>& planes) {
    std::vector<Vec3> pts = editor::convex_vertices(planes);
    std::sort(pts.begin(), pts.end(),
              [](const Vec3& a, const Vec3& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    const auto turn = [](const Vec3& o, const Vec3& a, const Vec3& b) {
        return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
    };
    std::vector<Vec3> hull;
    for (int pass = 0; pass < 2; ++pass) { // Andrew's monotone chain
        const std::size_t start = hull.size();
        for (const Vec3& p : pts) {
            while (hull.size() >= start + 2 &&
                   turn(hull[hull.size() - 2], hull.back(), p) <= 0.0f) {
                hull.pop_back();
            }
            hull.push_back(p);
        }
        hull.pop_back();
        std::reverse(pts.begin(), pts.end());
    }
    return hull;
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
    case Tool::bot_spawn:
        object.kind = editor::ObjectKind::bot_spawn;
        object.name = "practice_bot";
        object.property = "static";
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
    const bool defuse = !maps::is_practice_map(
        map.name, std::ranges::any_of(map.objects, [](const editor::MapObject& object) {
            return object.kind == editor::ObjectKind::bot_spawn;
        }));
    if (defuse && (site_a == 0 || site_b == 0)) {
        issues.push_back("Both bombsites A and B need at least one volume.");
    }
    if (defuse && buy_zones == 0) {
        issues.push_back("No buy zone volume.");
    }
    if (map.name.empty()) {
        issues.push_back("Map name is empty.");
    }
    return issues;
}

[[nodiscard]] editor::WrenchMap make_blockout_template() {
    editor::WrenchMap map;
    map.name = "de_blockout";
    map.author = "Wrench (Briscard)";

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

} // namespace ose::editor
