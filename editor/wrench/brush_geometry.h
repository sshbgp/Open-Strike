#pragma once

// Convex brush math for Wrench. A plane keeps the inside where dot(normal, p) <= distance.
// Editor brushes store planes in "local" space: the brush's bounding box mapped to the unit
// cube, so moving/resizing the box reshapes the brush without touching the planes.

#include "engine/collision/collision.h"
#include "engine/core/math.h"

#include <optional>
#include <vector>

namespace ose::editor {

// Corners of the convex region bounded by `planes` (deduplicated). Empty if degenerate.
[[nodiscard]] std::vector<Vec3> convex_vertices(const std::vector<Plane>& planes);

// Polygon of face `face_index`, ordered counter-clockwise when viewed from outside.
[[nodiscard]] std::vector<Vec3> convex_face(const std::vector<Plane>& planes,
                                            std::size_t face_index);

// Bounding box of a convex region; nullopt if it has no volume.
[[nodiscard]] std::optional<Aabb> convex_bounds(const std::vector<Plane>& planes);

// Planes of the convex hull of `points` (needs >= 4 non-coplanar points).
[[nodiscard]] std::vector<Plane> hull_planes(const std::vector<Vec3>& points);

// The six planes of a box.
[[nodiscard]] std::vector<Plane> box_planes(const Aabb& box);

// World <-> unit-cube-of-`box` space.
[[nodiscard]] std::vector<Plane> planes_to_local(const std::vector<Plane>& world, const Aabb& box);
[[nodiscard]] std::vector<Plane> planes_to_world(const std::vector<Plane>& local, const Aabb& box);

// Split a convex region by `cut`. `back` keeps dot(n,p) <= d, `front` the rest.
// A side with no volume comes back empty.
struct ConvexSplit {
    std::vector<Plane> back;
    std::vector<Plane> front;
};
[[nodiscard]] ConvexSplit split_convex(const std::vector<Plane>& planes, const Plane& cut);

} // namespace ose::editor
