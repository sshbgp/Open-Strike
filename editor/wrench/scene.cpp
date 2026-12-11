#include "editor/wrench/scene.h"
#include "editor/wrench/map_tools.h"
#include "editor/wrench/ui_widgets.h"

#include "editor/wrench/assets.h"
#include "editor/wrench/brush_geometry.h"
#include "editor/wrench/theme.h"
#include "editor/wrench/toolbar.h"
#include "engine/renderer/icons.h"
#include "game/maps/lightmap_bake.h"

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
                              const std::function<bool(const editor::MapObject&)>& filter) {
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

void upload_editor_map(Renderer& renderer, const editor::WrenchMap& source) {
    const maps::RuntimeMap runtime = runtime_map_from_editor(source);
    // Same lighting as the compiled map. A bake failure (atlas too large) falls back to
    // per-pixel lights only, so the preview still shows the map.
    std::vector<maps::GeometryChunk> chunks = maps::build_map_chunks(runtime);
    maps::LightmapImage lightmap;
    std::string bake_error;
    if (!maps::bake_lightmaps(runtime, chunks, lightmap, bake_error)) {
        chunks = maps::build_map_chunks(runtime);
        lightmap = {};
    }
    std::vector<RenderLight> lights;
    lights.reserve(runtime.lights.size());
    for (const maps::MapLight& light : runtime.lights) {
        RenderLight out;
        out.position = light.position;
        out.color = light.color;
        out.intensity = light.intensity;
        out.radius = light.radius;
        out.spot = light.spot;
        out.dynamic = light.dynamic;
        out.direction = light.direction;
        out.cone_degrees = light.cone_degrees;
        lights.push_back(out);
    }
    std::vector<RenderChunk> render_chunks;
    render_chunks.reserve(chunks.size());
    // Uploaded in full. Renderer::draw skips a chunk outside the camera frustum,
    // which is also the Wrench 3D viewport.
    for (const maps::GeometryChunk& chunk : chunks) {
        RenderChunk render_chunk;
        render_chunk.mesh.vertices.reserve(chunk.mesh.vertices.size());
        for (const maps::GeometryVertex& vertex : chunk.mesh.vertices) {
            render_chunk.mesh.vertices.push_back({vertex.position, vertex.normal, vertex.color,
                                                  vertex.u, vertex.v, vertex.material,
                                                  vertex.lightmap_u, vertex.lightmap_v});
        }
        render_chunk.mesh.indices = chunk.mesh.indices;
        render_chunk.bounds_min = chunk.bounds.min;
        render_chunk.bounds_max = chunk.bounds.max;
        render_chunks.push_back(std::move(render_chunk));
    }
    renderer.set_world_chunks(render_chunks);
    renderer.set_world_lights(lights);
    renderer.set_world_lightmap(lightmap.width, lightmap.height, lightmap.rgb);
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

} // namespace ose::editor
