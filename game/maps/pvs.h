#pragma once

#include "engine/core/math.h"
#include "game/maps/wmap_loader.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ose::maps {

// Conservative cell-to-cell visibility (the PVS section). The map's bounds are cut into cubes
// of `cell_size` units. Cell A can see cell B when any sampled point of A has an unblocked
// segment to any sampled point of B, or when the two cells touch. Neighbours are always visible.
//
// Choice: sampled, not portal-based. Portals are exact but large and fragile on open maps; this
// stays small and errs toward "visible". Its known gap: a view through a hole smaller than the
// sample spacing (about a third of a cell) can be missed. The false-negative test checks random
// segments on the shipped maps for exactly that.
inline constexpr std::uint32_t kMaxPvsCells = 4096;

struct Pvs {
    Vec3 origin{};
    float cell_size = 256.0f;
    std::uint32_t nx = 0;
    std::uint32_t ny = 0;
    std::uint32_t nz = 0;
    std::vector<std::uint64_t> rows; // words_per_row() words per cell; bit j = cell j visible

    [[nodiscard]] std::size_t cell_count() const {
        return static_cast<std::size_t>(nx) * ny * nz;
    }
    [[nodiscard]] std::size_t words_per_row() const {
        return (cell_count() + 63) / 64;
    }
    [[nodiscard]] bool empty() const {
        return cell_count() == 0;
    }
    // Cell index for a point, or -1 when the point is outside the grid.
    [[nodiscard]] int cell_at(const Vec3& point) const;
    [[nodiscard]] bool sees(int from, int to) const;
};

[[nodiscard]] bool bake_pvs(const RuntimeMap& map, Pvs& out, std::string& error);

// One byte per chunk: 1 = draw. A camera outside the grid, or an empty PVS, sees everything.
[[nodiscard]] std::vector<std::uint8_t> pvs_chunk_visibility(const Pvs& pvs, const Vec3& camera,
                                                             std::span<const Aabb> chunk_bounds);

} // namespace ose::maps
