#pragma once

// Shot tracers, impact particles and effect-mesh builders.

#include "engine/console/console.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/combat.h"
#include "game/client/impacts.h"
#include "game/maps/map_geometry.h"
#include "game/maps/skinned_gltf.h"

#include <glm/glm.hpp>
#include <imgui.h>

#include <array>
#include <string>
#include <string_view>

namespace ose::client {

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
                        const Vec3& color, float half_size);
void append_effect_puff(RenderMesh& mesh, const Vec3& center, const Vec3& right, const Vec3& up,
                        const Vec3& color, float radius);
void append_effect_line(RenderMesh& mesh, const Vec3& a, const Vec3& b, const Vec3& color,
                        float thickness, const Vec3& camera_forward, const Vec3& camera_right);
void append_effect_wire_box(RenderMesh& mesh, const Aabb& box, const Vec3& color,
                            const Vec3& camera_forward, const Vec3& camera_right);
// Material value that the mesh shader draws unlit at full brightness (flashes, glows).
inline constexpr float kEmissiveMaterial = -1.0f;

// Bullet hole lying on its surface: a dark hole inside a lighter scorch ring.
void append_decal(RenderMesh& mesh, const BulletDecal& decal);
// Muzzle flash star facing the camera; `age` in seconds since the shot.
void append_muzzle_flash(RenderMesh& mesh, const MuzzleFlash& flash, float age,
                         const Vec3& camera_right, const Vec3& camera_up);

void append_tracer(RenderMesh& mesh, const Tracer& tracer, const Vec3& camera_forward,
                   const Vec3& camera_right, const Vec3& camera_up);
struct ViewmodelBob {
    float time = 0.0f;
    float last_time = 0.0f;
    float last_speed = 0.0f;
    float vertical = 0.0f;
    float lateral = 0.0f;
    float last_spread_ratio = 0.0f; // weapon spread / max spread last frame
    float accuracy_shift = 0.0f;    // eased sideways shift: + right (accuracy falling), - left
};

} // namespace ose::client
