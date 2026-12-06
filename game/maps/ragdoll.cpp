#include "game/maps/ragdoll.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace ose::maps {
namespace {

using V3 = std::array<float, 3>;
using M4 = std::array<float, 16>;

constexpr float kStep = 1.0f / 120.0f;
constexpr int kIterations = 10;
constexpr float kGravity = 12.0f;  // m/s^2, a little above real so bodies drop with game pace
constexpr float kRadius = 0.06f;   // particle size against the floor
constexpr float kDamping = 0.995f; // per step, air drag
constexpr float kFriction = 0.6f;  // fraction of ground-contact sliding removed per step

V3 sub(const V3& a, const V3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
float dot(const V3& a, const V3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
V3 cross(const V3& a, const V3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
float length(const V3& a) {
    return std::sqrt(dot(a, a));
}
V3 position(const M4& m) {
    return {m[12], m[13], m[14]};
}

// Rotation (3x3, column-major) turning unit vector a onto unit vector b.
std::array<float, 9> rotation_between(V3 a, V3 b) {
    const float la = length(a);
    const float lb = length(b);
    std::array<float, 9> r{1, 0, 0, 0, 1, 0, 0, 0, 1};
    if (la < 1e-6f || lb < 1e-6f) {
        return r;
    }
    a = {a[0] / la, a[1] / la, a[2] / la};
    b = {b[0] / lb, b[1] / lb, b[2] / lb};
    V3 axis = cross(a, b);
    const float s = length(axis);
    const float c = dot(a, b);
    if (s < 1e-6f) {
        if (c > 0.0f) {
            return r;
        }
        // Opposite: turn 180 degrees about any perpendicular axis.
        axis = std::abs(a[0]) < 0.9f ? cross(a, {1, 0, 0}) : cross(a, {0, 1, 0});
        const float l = length(axis);
        axis = {axis[0] / l, axis[1] / l, axis[2] / l};
    } else {
        axis = {axis[0] / s, axis[1] / s, axis[2] / s};
    }
    const float angle = std::atan2(s, c);
    const float cs = std::cos(angle);
    const float sn = std::sin(angle);
    const float t = 1.0f - cs;
    const float x = axis[0];
    const float y = axis[1];
    const float z = axis[2];
    // Column-major Rodrigues.
    return {t * x * x + cs,     t * x * y + sn * z, t * x * z - sn * y,
            t * x * y - sn * z, t * y * y + cs,     t * y * z + sn * x,
            t * x * z + sn * y, t * y * z - sn * x, t * z * z + cs};
}

std::array<float, 9> multiply3(const std::array<float, 9>& a, const std::array<float, 9>& b) {
    std::array<float, 9> r{};
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) {
            float v = 0.0f;
            for (int k = 0; k < 3; ++k) {
                v += a[k * 3 + row] * b[col * 3 + k];
            }
            r[col * 3 + row] = v;
        }
    }
    return r;
}

} // namespace

void Ragdoll::start(const SkinnedModel& model, const std::vector<M4>& world, const V3& velocity,
                    const V3& push) {
    const std::size_t count = std::min(model.joints.size(), world.size());
    start_world_.assign(world.begin(), world.begin() + static_cast<std::ptrdiff_t>(count));
    points_.resize(count);
    previous_.resize(count);
    parent_.assign(count, -1);
    aim_child_.assign(count, -1);
    links_.clear();
    accumulator_ = 0.0f;
    const auto upper_body = [&](std::size_t j) {
        const std::string_view name = model.joints[j].name;
        return name.starts_with("spine_03") || name.starts_with("neck") || name == "head" ||
               name.starts_with("clavicle") || name.starts_with("upperarm");
    };
    for (std::size_t j = 0; j < count; ++j) {
        points_[j] = position(world[j]);
        V3 v = velocity;
        if (upper_body(j)) {
            v = {v[0] + push[0], v[1] + push[1], v[2] + push[2]};
        }
        // Verlet: previous = current - velocity * step.
        previous_[j] = {points_[j][0] - v[0] * kStep, points_[j][1] - v[1] * kStep,
                        points_[j][2] - v[2] * kStep};
        const int parent = model.joints[j].parent;
        parent_[j] = parent >= 0 && static_cast<std::size_t>(parent) < count ? parent : -1;
    }
    for (std::size_t j = 0; j < count; ++j) {
        const int p = parent_[j];
        if (p < 0) {
            continue;
        }
        const float l = length(sub(points_[j], points_[static_cast<std::size_t>(p)]));
        if (l > 1e-4f) {
            links_.push_back({static_cast<std::size_t>(p), j, l});
        }
        // The joint's rotation follows its main child: spine-ward for the pelvis, else the
        // farthest child (the bone's own length).
        int& aim = aim_child_[static_cast<std::size_t>(p)];
        const std::string_view name = model.joints[j].name;
        const std::string_view parent_name = model.joints[static_cast<std::size_t>(p)].name;
        const bool prefer = parent_name == "pelvis"               ? name.starts_with("spine")
                            : parent_name.starts_with("spine_03") ? name.starts_with("neck")
                                                                  : false;
        if (l > 1e-4f && (aim < 0 || prefer ||
                          (!(parent_name == "pelvis" || parent_name.starts_with("spine_03")) &&
                           l > length(sub(points_[static_cast<std::size_t>(aim)],
                                          points_[static_cast<std::size_t>(p)]))))) {
            aim = static_cast<int>(j);
        }
    }
    // Cross braces: keep the torso, shoulders and hips from folding up.
    const auto brace = [&](std::string_view a, std::string_view b) {
        const int ia = find_joint(model, a);
        const int ib = find_joint(model, b);
        if (ia < 0 || ib < 0 || static_cast<std::size_t>(ia) >= count ||
            static_cast<std::size_t>(ib) >= count) {
            return;
        }
        links_.push_back({static_cast<std::size_t>(ia), static_cast<std::size_t>(ib),
                          length(sub(points_[static_cast<std::size_t>(ia)],
                                     points_[static_cast<std::size_t>(ib)]))});
    };
    for (const auto& [a, b] :
         {std::pair{"pelvis", "spine_03"}, std::pair{"pelvis", "neck_01"},
          std::pair{"spine_01", "spine_03"}, std::pair{"thigh_l", "thigh_r"},
          std::pair{"thigh_l", "spine_02"}, std::pair{"thigh_r", "spine_02"},
          std::pair{"clavicle_l", "clavicle_r"}, std::pair{"upperarm_l", "upperarm_r"},
          std::pair{"upperarm_l", "spine_01"}, std::pair{"upperarm_r", "spine_01"},
          std::pair{"neck_01", "spine_02"}, std::pair{"head", "spine_03"}}) {
        brace(a, b);
    }
}

void Ragdoll::step(float dt, const Floor& floor) {
    if (points_.empty()) {
        return;
    }
    accumulator_ = std::min(accumulator_ + std::max(dt, 0.0f), 0.1f);
    while (accumulator_ >= kStep) {
        accumulator_ -= kStep;
        for (std::size_t i = 0; i < points_.size(); ++i) {
            V3& p = points_[i];
            const V3 old = p;
            for (int k = 0; k < 3; ++k) {
                p[static_cast<std::size_t>(k)] +=
                    (p[static_cast<std::size_t>(k)] - previous_[i][static_cast<std::size_t>(k)]) *
                    kDamping;
            }
            p[2] -= kGravity * kStep * kStep;
            previous_[i] = old;
        }
        for (int iteration = 0; iteration < kIterations; ++iteration) {
            for (const Link& link : links_) {
                V3& a = points_[link.a];
                V3& b = points_[link.b];
                const V3 d = sub(b, a);
                const float l = length(d);
                if (l < 1e-6f) {
                    continue;
                }
                const float k = 0.5f * (l - link.length) / l;
                for (std::size_t c = 0; c < 3; ++c) {
                    a[c] += d[c] * k;
                    b[c] -= d[c] * k;
                }
            }
            for (std::size_t i = 0; i < points_.size(); ++i) {
                V3& p = points_[i];
                const float ground = (floor ? floor(p) : 0.0f) + kRadius;
                if (p[2] < ground) {
                    p[2] = ground;
                    // Ground friction: drag the previous position toward the current one.
                    previous_[i][0] += (p[0] - previous_[i][0]) * kFriction;
                    previous_[i][1] += (p[1] - previous_[i][1]) * kFriction;
                    previous_[i][2] = std::max(previous_[i][2], p[2] - 0.001f);
                }
            }
        }
    }
}

std::vector<M4> Ragdoll::world_matrices() const {
    std::vector<M4> world = start_world_;
    std::vector<std::array<float, 9>> rotation(points_.size(), {1, 0, 0, 0, 1, 0, 0, 0, 1});
    // Parents come before children in the joint order the loader guarantees? Not assumed: resolve
    // each joint's rotation, falling back to the nearest ancestor that has an aim child.
    for (std::size_t j = 0; j < points_.size(); ++j) {
        const int child = aim_child_[j];
        if (child >= 0) {
            const auto c = static_cast<std::size_t>(child);
            rotation[j] =
                rotation_between(sub(position(start_world_[c]), position(start_world_[j])),
                                 sub(points_[c], points_[j]));
        }
    }
    for (std::size_t j = 0; j < points_.size(); ++j) {
        std::array<float, 9> r = rotation[j];
        if (aim_child_[j] < 0) {
            for (int p = parent_[j]; p >= 0; p = parent_[static_cast<std::size_t>(p)]) {
                if (aim_child_[static_cast<std::size_t>(p)] >= 0) {
                    r = rotation[static_cast<std::size_t>(p)];
                    break;
                }
            }
        }
        const M4& m = start_world_[j];
        const std::array<float, 9> basis{m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]};
        const std::array<float, 9> turned = multiply3(r, basis);
        M4& out = world[j];
        out[0] = turned[0];
        out[1] = turned[1];
        out[2] = turned[2];
        out[4] = turned[3];
        out[5] = turned[4];
        out[6] = turned[5];
        out[8] = turned[6];
        out[9] = turned[7];
        out[10] = turned[8];
        out[12] = points_[j][0];
        out[13] = points_[j][1];
        out[14] = points_[j][2];
    }
    return world;
}

} // namespace ose::maps
