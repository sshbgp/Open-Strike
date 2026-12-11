#pragma once

#include "engine/core/math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace ose {

struct BvhBounds {
    Vec3 min{};
    Vec3 max{};
};

// Flat, preorder binary AABB bounding volume hierarchy. Built once over static primitives and
// queried with a fixed stack so steady-state queries perform zero heap allocations.
class AabbBvh {
  public:
    // The fixed query stack holds 64 entries; a deeper tree could skip primitives.
    static constexpr uint32_t kMaxStoredDepth =
        52; // builder stops at depth 48; the query stack holds 64

    struct Node {
        Vec3 min{};
        uint32_t right_or_first = 0; // internal: right child index; leaf: first index in `indices_`
        Vec3 max{};
        uint32_t count = 0; // 0 = internal node; > 0 = leaf primitive count
    };

    void clear() {
        nodes_.clear();
        indices_.clear();
    }

    [[nodiscard]] bool empty() const {
        return nodes_.empty();
    }

    [[nodiscard]] std::size_t primitive_count() const {
        return indices_.size();
    }

    [[nodiscard]] std::span<const Node> nodes() const {
        return nodes_;
    }
    [[nodiscard]] std::span<const uint32_t> indices() const {
        return indices_;
    }

    // Adopts a tree built elsewhere (the compiled map's BVH section). Rejects any layout a query
    // could read out of range: bad child links, leaf spans outside `indices`, primitive indices
    // outside [0, primitive count), or depth beyond the fixed query stack.
    [[nodiscard]] bool assign(std::vector<Node> nodes, std::vector<uint32_t> indices) {
        const std::size_t primitives = indices.size();
        if (nodes.empty() != (primitives == 0)) {
            return false;
        }
        for (const uint32_t prim : indices) {
            if (prim >= primitives) {
                return false;
            }
        }
        if (nodes.empty()) {
            nodes_.clear();
            indices_.clear();
            return true;
        }
        // Depth-first walk with explicit depth: each node is visited once from its parent.
        std::vector<std::pair<uint32_t, uint32_t>> pending{{0u, 1u}};
        std::vector<bool> seen(nodes.size(), false);
        while (!pending.empty()) {
            const auto [idx, depth] = pending.back();
            pending.pop_back();
            if (idx >= nodes.size() || seen[idx] || depth > kMaxStoredDepth) {
                return false;
            }
            seen[idx] = true;
            const Node& node = nodes[idx];
            if (node.count > 0) {
                if (static_cast<std::size_t>(node.right_or_first) + node.count > primitives) {
                    return false;
                }
                continue;
            }
            // Internal: left child is the next node in preorder, right child is stored.
            if (idx + 1 >= nodes.size() || node.right_or_first <= idx) {
                return false;
            }
            pending.push_back({idx + 1, depth + 1});
            pending.push_back({node.right_or_first, depth + 1});
        }
        nodes_ = std::move(nodes);
        indices_ = std::move(indices);
        return true;
    }

    template <typename BoundsFn> void build(std::size_t count, BoundsFn&& bounds_fn) {
        clear();
        if (count == 0) {
            return;
        }
        std::vector<BvhBounds> prim_bounds(count);
        std::vector<Vec3> centroids(count);
        indices_.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            indices_[i] = static_cast<uint32_t>(i);
            const BvhBounds b = bounds_fn(static_cast<uint32_t>(i));
            prim_bounds[i] = b;
            centroids[i] = (b.min + b.max) * 0.5f;
        }
        nodes_.reserve(count * 2);
        (void)build_range(0, static_cast<uint32_t>(count), 0, prim_bounds, centroids);
    }

    // Visits every primitive index whose leaf bounds overlap [qmin, qmax]. Stops early if
    // `visit(uint32_t prim_index)` returns false.
    template <typename Visitor>
    void query_aabb(const Vec3& qmin, const Vec3& qmax, Visitor&& visit) const {
        if (nodes_.empty()) {
            return;
        }
        std::array<uint32_t, 64> stack{};
        std::size_t sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            const uint32_t idx = stack[--sp];
            const Node& node = nodes_[idx];
            if (!overlaps(node, qmin, qmax)) {
                continue;
            }
            if (node.count > 0) {
                for (uint32_t i = 0; i < node.count; ++i) {
                    if (!visit(indices_[node.right_or_first + i])) {
                        return;
                    }
                }
            } else {
                const uint32_t left = idx + 1;
                const uint32_t right = node.right_or_first;
                if (sp + 2 <= stack.size()) {
                    stack[sp++] = right;
                    stack[sp++] = left;
                }
            }
        }
    }

    // Traverses nodes hit by the ray [0, max_t] in near-to-far order. `visit(prim_index, max_t)`
    // may shrink `max_t` as closer hits are found and return false to stop traversal immediately.
    template <typename Visitor>
    void query_ray(const Vec3& origin, const Vec3& direction, float& max_t, Visitor&& visit) const {
        if (nodes_.empty() || max_t < 0.0f) {
            return;
        }
        std::array<bool, 3> parallel{};
        std::array<float, 3> inv_dir{};
        for (int axis = 0; axis < 3; ++axis) {
            const float d = direction[static_cast<std::size_t>(axis)];
            if (std::abs(d) < 1.0e-8f) {
                parallel[static_cast<std::size_t>(axis)] = true;
            } else {
                inv_dir[static_cast<std::size_t>(axis)] = 1.0f / d;
            }
        }

        float root_t = 0.0f;
        if (!ray_hits_node(nodes_[0], origin, inv_dir, parallel, max_t, root_t)) {
            return;
        }

        std::array<uint32_t, 64> stack{};
        std::size_t sp = 0;
        stack[sp++] = 0;
        while (sp > 0) {
            const uint32_t idx = stack[--sp];
            const Node& node = nodes_[idx];
            float node_t = 0.0f;
            if (!ray_hits_node(node, origin, inv_dir, parallel, max_t, node_t)) {
                continue;
            }
            if (node.count > 0) {
                for (uint32_t i = 0; i < node.count; ++i) {
                    if (!visit(indices_[node.right_or_first + i], max_t)) {
                        return;
                    }
                }
            } else {
                const uint32_t left = idx + 1;
                const uint32_t right = node.right_or_first;
                float left_t = 0.0f;
                float right_t = 0.0f;
                const bool hit_left =
                    ray_hits_node(nodes_[left], origin, inv_dir, parallel, max_t, left_t);
                const bool hit_right =
                    ray_hits_node(nodes_[right], origin, inv_dir, parallel, max_t, right_t);
                if (hit_left && hit_right) {
                    if (sp + 2 <= stack.size()) {
                        if (left_t <= right_t) {
                            stack[sp++] = right;
                            stack[sp++] = left;
                        } else {
                            stack[sp++] = left;
                            stack[sp++] = right;
                        }
                    }
                } else if (hit_left && sp < stack.size()) {
                    stack[sp++] = left;
                } else if (hit_right && sp < stack.size()) {
                    stack[sp++] = right;
                }
            }
        }
    }

  private:
    static constexpr uint32_t kLeafSize = 4;
    static constexpr int kMaxDepth = 48;

    [[nodiscard]] static bool overlaps(const Node& node, const Vec3& qmin, const Vec3& qmax) {
        return node.max.x >= qmin.x && node.min.x <= qmax.x && node.max.y >= qmin.y &&
               node.min.y <= qmax.y && node.max.z >= qmin.z && node.min.z <= qmax.z;
    }

    [[nodiscard]] static bool ray_hits_node(const Node& node, const Vec3& origin,
                                            const std::array<float, 3>& inv_dir,
                                            const std::array<bool, 3>& parallel, float max_t,
                                            float& out_t_enter) {
        float t_min = 0.0f;
        float t_max = max_t;
        for (int axis = 0; axis < 3; ++axis) {
            const auto a = static_cast<std::size_t>(axis);
            const float lo = node.min[a];
            const float hi = node.max[a];
            if (parallel[a]) {
                if (origin[a] < lo || origin[a] > hi) {
                    return false;
                }
                continue;
            }
            float t1 = (lo - origin[a]) * inv_dir[a];
            float t2 = (hi - origin[a]) * inv_dir[a];
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            t_min = std::max(t_min, t1);
            t_max = std::min(t_max, t2);
            if (t_min > t_max) {
                return false;
            }
        }
        if (t_max < 0.0f || t_min > max_t) {
            return false;
        }
        out_t_enter = std::max(t_min, 0.0f);
        return true;
    }

    uint32_t build_range(uint32_t begin, uint32_t end, int depth,
                         std::span<const BvhBounds> prim_bounds, std::span<const Vec3> centroids) {
        const uint32_t node_index = static_cast<uint32_t>(nodes_.size());
        nodes_.push_back({});

        Vec3 bmin = prim_bounds[indices_[begin]].min;
        Vec3 bmax = prim_bounds[indices_[begin]].max;
        Vec3 cmin = centroids[indices_[begin]];
        Vec3 cmax = cmin;
        for (uint32_t i = begin + 1; i < end; ++i) {
            const uint32_t p = indices_[i];
            const BvhBounds& b = prim_bounds[p];
            bmin = {std::min(bmin.x, b.min.x), std::min(bmin.y, b.min.y),
                    std::min(bmin.z, b.min.z)};
            bmax = {std::max(bmax.x, b.max.x), std::max(bmax.y, b.max.y),
                    std::max(bmax.z, b.max.z)};
            const Vec3& c = centroids[p];
            cmin = {std::min(cmin.x, c.x), std::min(cmin.y, c.y), std::min(cmin.z, c.z)};
            cmax = {std::max(cmax.x, c.x), std::max(cmax.y, c.y), std::max(cmax.z, c.z)};
        }

        nodes_[node_index].min = bmin;
        nodes_[node_index].max = bmax;

        const uint32_t count = end - begin;
        if (count <= kLeafSize || depth >= kMaxDepth) {
            nodes_[node_index].right_or_first = begin;
            nodes_[node_index].count = count;
            return node_index;
        }

        const Vec3 spread = cmax - cmin;
        int axis = 0;
        if (spread.y > spread.x) {
            axis = 1;
        }
        if (spread.z > spread[static_cast<std::size_t>(axis)]) {
            axis = 2;
        }

        uint32_t mid = begin + count / 2;
        const auto a = static_cast<std::size_t>(axis);
        if (spread[a] > 1.0e-4f) {
            const float split = (cmin[a] + cmax[a]) * 0.5f;
            auto* first = indices_.data() + begin;
            auto* last = indices_.data() + end;
            auto* part =
                std::partition(first, last, [&](uint32_t p) { return centroids[p][a] < split; });
            if (part != first && part != last) {
                mid = begin + static_cast<uint32_t>(part - first);
            } else {
                std::nth_element(first, first + count / 2, last, [&](uint32_t lhs, uint32_t rhs) {
                    return centroids[lhs][a] < centroids[rhs][a];
                });
            }
        }

        (void)build_range(begin, mid, depth + 1, prim_bounds, centroids);
        const uint32_t right_index = build_range(mid, end, depth + 1, prim_bounds, centroids);
        nodes_[node_index].right_or_first = right_index;
        nodes_[node_index].count = 0;
        return node_index;
    }

    std::vector<Node> nodes_;
    std::vector<uint32_t> indices_;
};

} // namespace ose
