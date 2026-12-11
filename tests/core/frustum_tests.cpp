#include "engine/renderer/frustum.h"

#include <cmath>
#include <gtest/gtest.h>

namespace {

// glm::perspectiveRH_ZO, column-major, identity view (camera at the origin
// looking down -Z). 90 degree vertical fov, square aspect.
void fill_perspective_rh_zo(float m[16], float near_z, float far_z) {
    for (int i = 0; i < 16; ++i) {
        m[i] = 0.0f;
    }
    const float tan_half = std::tan(0.5f * 3.14159265f / 2.0f);
    m[0] = 1.0f / tan_half; // [0][0]
    m[5] = 1.0f / tan_half; // [1][1]
    m[10] = far_z / (near_z - far_z);
    m[11] = -1.0f; // [2][3]
    m[14] = -(far_z * near_z) / (far_z - near_z);
}

ose::Vec3 point(float x, float y, float z) {
    return {x, y, z};
}

} // namespace

TEST(Frustum, KeepsABoxInsideAndDropsOneFullyOutside) {
    float identity[16] = {};
    identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;
    EXPECT_TRUE(ose::aabb_in_frustum(identity, point(0.2f, 0.2f, 0.2f), point(0.4f, 0.4f, 0.4f)));
    EXPECT_FALSE(ose::aabb_in_frustum(identity, point(2.0f, 0.0f, 0.2f), point(3.0f, 1.0f, 0.4f)));
    EXPECT_FALSE(
        ose::aabb_in_frustum(identity, point(-0.2f, -0.2f, -2.0f), point(0.2f, 0.2f, -1.0f)));
}

TEST(Frustum, ABoxThatTouchesTheFrustumIsKept) {
    float identity[16] = {};
    identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;
    // Crosses the near plane z = 0 of the zero-to-one clip volume.
    EXPECT_TRUE(
        ose::aabb_in_frustum(identity, point(-0.2f, -0.2f, -0.2f), point(0.2f, 0.2f, 0.2f)));
    // Touches z = 0 from outside. The plane test is closed, so it stays.
    EXPECT_TRUE(
        ose::aabb_in_frustum(identity, point(-0.2f, -0.2f, -1.0f), point(0.2f, 0.2f, 0.0f)));
}

TEST(Frustum, PerspectiveMatchesTheRendererClipVolume) {
    float projection[16] = {};
    fill_perspective_rh_zo(projection, 1.0f, 100.0f);
    EXPECT_TRUE(
        ose::aabb_in_frustum(projection, point(-0.2f, -0.2f, -4.0f), point(0.2f, 0.2f, -2.0f)));
    // Closer than the near plane, entirely.
    EXPECT_FALSE(
        ose::aabb_in_frustum(projection, point(-0.1f, -0.1f, -0.4f), point(0.1f, 0.1f, -0.2f)));
    // Behind the camera.
    EXPECT_FALSE(
        ose::aabb_in_frustum(projection, point(-1.0f, -1.0f, 2.0f), point(1.0f, 1.0f, 8.0f)));
    // Past the far plane.
    EXPECT_FALSE(
        ose::aabb_in_frustum(projection, point(-1.0f, -1.0f, -250.0f), point(1.0f, 1.0f, -200.0f)));
    // Straddles the right edge of a 90 degree frustum at z = -10 (edge is x = 10).
    EXPECT_TRUE(
        ose::aabb_in_frustum(projection, point(8.0f, -1.0f, -11.0f), point(12.0f, 1.0f, -9.0f)));
    EXPECT_FALSE(
        ose::aabb_in_frustum(projection, point(20.0f, -1.0f, -11.0f), point(24.0f, 1.0f, -9.0f)));
}
