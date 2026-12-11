#pragma once

#include "game/maps/skinned_gltf.h"

#include <array>
#include <functional>
#include <vector>

namespace ose::maps {

// Verlet ragdoll for death: every joint is a particle, bones are distance constraints, plus a few
// cross braces that keep the torso and hips rigid. Works in engine model space (metres, +X
// forward, +Z up, relative to the character's origin); the floor callback returns the floor
// height under a point in that space.
class Ragdoll {
  public:
    using Floor = std::function<float(const std::array<float, 3>&)>;

    // Starts from the current pose (joint world matrices, engine model space) with an initial
    // velocity for every particle (m/s), plus `push` added to the upper body (the hit).
    void start(const SkinnedModel& model, const std::vector<std::array<float, 16>>& world,
               const std::array<float, 3>& velocity, const std::array<float, 3>& push);
    void step(float dt, const Floor& floor);
    [[nodiscard]] bool active() const {
        return !points_.empty();
    }
    void stop() {
        points_.clear();
    }
    // Posed joint matrices: each bone keeps its start orientation, swung to follow its particles.
    [[nodiscard]] std::vector<std::array<float, 16>> world_matrices() const;
    [[nodiscard]] std::array<float, 3> point(std::size_t joint) const {
        return points_[joint];
    }

  private:
    struct Link {
        std::size_t a = 0;
        std::size_t b = 0;
        float length = 0.0f;
    };
    std::vector<std::array<float, 3>> points_;
    std::vector<std::array<float, 3>> previous_;
    std::vector<Link> links_;
    std::vector<std::array<float, 16>> start_world_;
    std::vector<int> parent_;
    std::vector<int> aim_child_; // child whose direction drives the joint's rotation, or -1
    float accumulator_ = 0.0f;
};

} // namespace ose::maps
