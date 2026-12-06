#include "game/client/effects.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace ose::client {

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

namespace {

// Quad centred on `center` spanning `a` and `b` (half extents), every corner the same colour.
void append_flat_quad(RenderMesh& mesh, const Vec3& center, const Vec3& a, const Vec3& b,
                      const Vec3& normal, const Vec3& color, float material) {
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({center - a - b, normal, color, 0.0f, 0.0f, material});
    mesh.vertices.push_back({center + a - b, normal, color, 1.0f, 0.0f, material});
    mesh.vertices.push_back({center + a + b, normal, color, 1.0f, 1.0f, material});
    mesh.vertices.push_back({center - a + b, normal, color, 0.0f, 1.0f, material});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

} // namespace

void append_decal(RenderMesh& mesh, const BulletDecal& decal) {
    const Vec3 n = normalized(decal.normal);
    const Vec3 helper = std::abs(n.z) < 0.9f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 t0 = normalized(cross(helper, n));
    const Vec3 b0 = cross(n, t0);
    const float c = std::cos(decal.spin);
    const float s = std::sin(decal.spin);
    const Vec3 t = t0 * c + b0 * s;
    const Vec3 b = b0 * c - t0 * s;
    // Lifted off the wall so they never z-fight; the hole sits above its scorch ring.
    const float ring = decal.radius * 1.9f;
    append_flat_quad(mesh, decal.position + n * 0.06f, t * ring, b * (ring * 0.85f), n,
                     {0.20f, 0.19f, 0.17f}, 0.0f);
    append_flat_quad(mesh, decal.position + n * 0.10f, t * decal.radius, b * decal.radius, n,
                     {0.025f, 0.022f, 0.02f}, 0.0f);
}

void append_muzzle_flash(RenderMesh& mesh, const MuzzleFlash& flash, float age,
                         const Vec3& camera_right, const Vec3& camera_up) {
    const float life = std::clamp(1.0f - age / static_cast<float>(kMuzzleFlashSeconds), 0.0f, 1.0f);
    if (life <= 0.0f) {
        return;
    }
    const Vec3 facing = normalized(cross(camera_up, camera_right));
    const float size = flash.size * (0.7f + 0.3f * life);
    const Vec3 hot{5.0f * life, 3.6f * life, 1.6f * life}; // HDR: blooms past white
    const Vec3 warm{2.6f * life, 1.3f * life, 0.35f * life};
    // Four-pointed star in the view plane, rotated per shot.
    const float c = std::cos(flash.spin);
    const float s = std::sin(flash.spin);
    const Vec3 r = camera_right * c + camera_up * s;
    const Vec3 u = camera_up * c - camera_right * s;
    append_flat_quad(mesh, flash.position, r * size, u * (size * 0.22f), facing, warm,
                     kEmissiveMaterial);
    append_flat_quad(mesh, flash.position, r * (size * 0.22f), u * size, facing, warm,
                     kEmissiveMaterial);
    append_flat_quad(mesh, flash.position, r * (size * 0.38f), u * (size * 0.38f), facing, hot,
                     kEmissiveMaterial);
    // A forward tongue so the flash reads from the side (third person) too.
    const Vec3 tongue = flash.position + flash.forward * (size * 0.8f);
    const Vec3 side = normalized(cross(flash.forward, camera_up));
    append_flat_quad(mesh, tongue, flash.forward * (size * 0.8f), side * (size * 0.18f), facing,
                     warm, kEmissiveMaterial);
}

void append_effect_puff(RenderMesh& mesh, const Vec3& center, const Vec3& right, const Vec3& up,
                        const Vec3& color, float radius) {
    // 12-sided fan whose normals bend outwards like a sphere, so the sun shades each puff
    // (lit side bright, far side darker) instead of drawing a flat card.
    constexpr int kSides = 12;
    const Vec3 facing = normalized(cross(up, right)); // towards the camera
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({center, facing, color, 0.5f, 0.5f, 0.0f});
    for (int i = 0; i < kSides; ++i) {
        const float a = static_cast<float>(i) * (6.2831853f / kSides);
        const Vec3 dir = right * std::cos(a) + up * std::sin(a);
        mesh.vertices.push_back({center + dir * radius, normalized(dir + facing * 0.9f),
                                 color * 0.9f, 0.5f + 0.5f * std::cos(a), 0.5f + 0.5f * std::sin(a),
                                 0.0f});
    }
    for (int i = 0; i < kSides; ++i) {
        mesh.indices.insert(mesh.indices.end(),
                            {base, base + 1 + static_cast<uint32_t>(i),
                             base + 1 + static_cast<uint32_t>((i + 1) % kSides)});
    }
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

} // namespace ose::client
