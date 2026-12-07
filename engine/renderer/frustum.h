#pragma once

#include "engine/core/math.h"

#include <cmath>

namespace ose {

// Column-major view-projection, the same memory layout as glm::mat4.
// False only when the box is completely outside one clip plane of a
// right-handed zero-to-one projection (the renderer's perspectiveRH_ZO).
// A box that touches a plane is kept, so visible geometry is not dropped.
[[nodiscard]] inline bool aabb_in_frustum(const float m[16], Vec3 box_min, Vec3 box_max) {
    const Vec3 center = (box_min + box_max) * 0.5f;
    const Vec3 extent{std::fabs(box_max.x - box_min.x) * 0.5f,
                      std::fabs(box_max.y - box_min.y) * 0.5f,
                      std::fabs(box_max.z - box_min.z) * 0.5f};
    const auto outside = [&](float nx, float ny, float nz, float d) {
        const float reach =
            extent.x * std::fabs(nx) + extent.y * std::fabs(ny) + extent.z * std::fabs(nz);
        return nx * center.x + ny * center.y + nz * center.z + d + reach < 0.0f;
    };
    // Row r of a column-major matrix is (m[r], m[4+r], m[8+r], m[12+r]).
    const auto nx = [&](int row) { return m[row]; };
    const auto ny = [&](int row) { return m[4 + row]; };
    const auto nz = [&](int row) { return m[8 + row]; };
    const auto nd = [&](int row) { return m[12 + row]; };
    const auto reject = [&](int add, int sub) {
        return outside(nx(add) + nx(sub), ny(add) + ny(sub), nz(add) + nz(sub), nd(add) + nd(sub));
    };
    const auto reject_sub = [&](int add, int sub) {
        return outside(nx(add) - nx(sub), ny(add) - ny(sub), nz(add) - nz(sub), nd(add) - nd(sub));
    };
    // left, right, bottom, top, near (clip z >= 0), far (clip z <= clip w)
    if (reject(3, 0) || reject_sub(3, 0) || reject(3, 1) || reject_sub(3, 1) ||
        outside(nx(2), ny(2), nz(2), nd(2)) || reject_sub(3, 2)) {
        return false;
    }
    return true;
}

} // namespace ose
