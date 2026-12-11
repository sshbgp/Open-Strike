#include "game/maps/pvs.h"

#include "engine/collision/collision.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ose::maps {
namespace {

constexpr float kInitialCellSize = 256.0f;
constexpr float kCellGrowth = 1.25f;
constexpr std::size_t kDenseSampleCellLimit = 150;

struct Coords {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;
};

[[nodiscard]] Coords coords_of(std::size_t index, std::uint32_t nx, std::uint32_t ny) {
    Coords c;
    c.x = static_cast<std::uint32_t>(index % nx);
    c.y = static_cast<std::uint32_t>((index / nx) % ny);
    c.z = static_cast<std::uint32_t>(index / (static_cast<std::size_t>(nx) * ny));
    return c;
}

[[nodiscard]] bool touching(const Coords& a, const Coords& b) {
    const auto near = [](std::uint32_t p, std::uint32_t q) { return p + 1 >= q && q + 1 >= p; };
    return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
}

} // namespace

int Pvs::cell_at(const Vec3& point) const {
    if (empty()) {
        return -1;
    }
    const Vec3 local = point - origin;
    const float fx = std::floor(local.x / cell_size);
    const float fy = std::floor(local.y / cell_size);
    const float fz = std::floor(local.z / cell_size);
    if (fx < 0.0f || fy < 0.0f || fz < 0.0f || fx >= static_cast<float>(nx) ||
        fy >= static_cast<float>(ny) || fz >= static_cast<float>(nz)) {
        return -1;
    }
    const auto x = static_cast<std::size_t>(fx);
    const auto y = static_cast<std::size_t>(fy);
    const auto z = static_cast<std::size_t>(fz);
    return static_cast<int>(x + nx * (y + static_cast<std::size_t>(ny) * z));
}

bool Pvs::sees(int from, int to) const {
    if (from < 0 || to < 0) {
        return true;
    }
    const auto row = static_cast<std::size_t>(from) * words_per_row();
    const auto column = static_cast<std::size_t>(to);
    return (rows[row + column / 64] >> (column % 64)) & 1u;
}

bool bake_pvs(const RuntimeMap& map, Pvs& out, std::string& error) {
    out = {};
    if (map.brushes.empty()) {
        return true;
    }
    Aabb bounds = map.brushes.front().box;
    for (const MapBrush& brush : map.brushes) {
        bounds.min = {std::min(bounds.min.x, brush.box.min.x),
                      std::min(bounds.min.y, brush.box.min.y),
                      std::min(bounds.min.z, brush.box.min.z)};
        bounds.max = {std::max(bounds.max.x, brush.box.max.x),
                      std::max(bounds.max.y, brush.box.max.y),
                      std::max(bounds.max.z, brush.box.max.z)};
    }
    const Vec3 extent = bounds.max - bounds.min;

    // Grow the cells until the grid fits the cell budget (large maps get coarser cells).
    float cell = kInitialCellSize;
    std::uint64_t cells = 0;
    for (;;) {
        const auto cx = static_cast<std::uint64_t>(std::max(1.0f, std::ceil(extent.x / cell)));
        const auto cy = static_cast<std::uint64_t>(std::max(1.0f, std::ceil(extent.y / cell)));
        const auto cz = static_cast<std::uint64_t>(std::max(1.0f, std::ceil(extent.z / cell)));
        cells = cx * cy * cz;
        if (cells <= kMaxPvsCells) {
            out.nx = static_cast<std::uint32_t>(cx);
            out.ny = static_cast<std::uint32_t>(cy);
            out.nz = static_cast<std::uint32_t>(cz);
            break;
        }
        cell *= kCellGrowth;
    }
    out.origin = bounds.min;
    out.cell_size = cell;

    CollisionWorld occluders;
    add_visual_occluders(occluders, map);

    // Open sample points per cell: samples_xy x samples_xy x 2 inside the cell, dropping points
    // inside solids.
    const std::size_t count = out.cell_count();
    // Denser samples catch views through narrow gaps; the pair test costs samples^2 per cell pair,
    // so big maps fall back to a coarser grid (documented in AGENTS.md).
    const int samples_xy = count <= kDenseSampleCellLimit ? 9 : 5;
    constexpr int kSamplesZ = 2;
    std::vector<float> fractions_xy(static_cast<std::size_t>(samples_xy));
    for (int i = 0; i < samples_xy; ++i) {
        fractions_xy[static_cast<std::size_t>(i)] =
            (static_cast<float>(i) + 0.5f) / static_cast<float>(samples_xy);
    }
    float fractions_z[kSamplesZ];
    for (int i = 0; i < kSamplesZ; ++i) {
        fractions_z[i] = (static_cast<float>(i) + 0.5f) / kSamplesZ;
    }
    std::vector<std::vector<Vec3>> samples(count);
    for (std::size_t index = 0; index < count; ++index) {
        const Coords c = coords_of(index, out.nx, out.ny);
        const Vec3 corner{out.origin.x + static_cast<float>(c.x) * cell,
                          out.origin.y + static_cast<float>(c.y) * cell,
                          out.origin.z + static_cast<float>(c.z) * cell};
        for (const float fz : fractions_z) {
            for (const float fy : fractions_xy) {
                for (const float fx : fractions_xy) {
                    const Vec3 point = corner + Vec3{fx * cell, fy * cell, fz * cell};
                    if (!occluders.segment_blocked(point, point)) {
                        samples[index].push_back(point);
                    }
                }
            }
        }
    }

    // Visible pairs set both bits. A cell with no open sample cannot be tested, so it sees and
    // is seen by everything.
    const std::size_t words = out.words_per_row();
    out.rows.assign(count * words, 0);
    const auto set_pair = [&](std::size_t a, std::size_t b) {
        out.rows[a * words + b / 64] |= std::uint64_t{1} << (b % 64);
        out.rows[b * words + a / 64] |= std::uint64_t{1} << (a % 64);
    };
    for (std::size_t a = 0; a < count; ++a) {
        if (samples[a].empty()) {
            for (std::size_t b = 0; b < count; ++b) {
                set_pair(a, b);
            }
        }
    }
    for (std::size_t a = 0; a < count; ++a) {
        const Coords ca = coords_of(a, out.nx, out.ny);
        for (std::size_t b = a; b < count; ++b) {
            if (samples[a].empty() || samples[b].empty()) {
                continue; // already set above
            }
            if (touching(ca, coords_of(b, out.nx, out.ny))) {
                set_pair(a, b);
                continue;
            }
            for (const Vec3& from : samples[a]) {
                bool found = false;
                for (const Vec3& to : samples[b]) {
                    if (!occluders.segment_blocked(from, to)) {
                        found = true;
                        break;
                    }
                }
                if (found) {
                    set_pair(a, b);
                    break;
                }
            }
        }
    }
    (void)error;
    return true;
}

std::vector<std::uint8_t> pvs_chunk_visibility(const Pvs& pvs, const Vec3& camera,
                                               std::span<const Aabb> chunk_bounds) {
    std::vector<std::uint8_t> visible(chunk_bounds.size(), 1);
    const int camera_cell = pvs.cell_at(camera);
    if (pvs.empty() || camera_cell < 0) {
        return visible;
    }
    // A chunk counts as visible when any cell it touches, or any cell next to one, is visible.
    // The one-cell margin covers a face whose own cell holds no open sample on its near side.
    const auto range = [](float low, float high, std::uint32_t count, float cell) {
        const auto lo = static_cast<long>(std::floor(low / cell)) - 1;
        const auto hi = static_cast<long>(std::floor(high / cell)) + 1;
        return std::pair{std::clamp(lo, 0L, static_cast<long>(count) - 1),
                         std::clamp(hi, 0L, static_cast<long>(count) - 1)};
    };
    for (std::size_t i = 0; i < chunk_bounds.size(); ++i) {
        const Aabb& box = chunk_bounds[i];
        const Vec3 lo_local = box.min - pvs.origin;
        const Vec3 hi_local = box.max - pvs.origin;
        const auto [x0, x1] = range(lo_local.x, hi_local.x, pvs.nx, pvs.cell_size);
        const auto [y0, y1] = range(lo_local.y, hi_local.y, pvs.ny, pvs.cell_size);
        const auto [z0, z1] = range(lo_local.z, hi_local.z, pvs.nz, pvs.cell_size);
        bool any = false;
        for (long z = z0; z <= z1 && !any; ++z) {
            for (long y = y0; y <= y1 && !any; ++y) {
                for (long x = x0; x <= x1 && !any; ++x) {
                    const auto cell = static_cast<int>(
                        static_cast<std::size_t>(x) +
                        pvs.nx * (static_cast<std::size_t>(y) +
                                  static_cast<std::size_t>(pvs.ny) * static_cast<std::size_t>(z)));
                    any = pvs.sees(camera_cell, cell);
                }
            }
        }
        visible[i] = any ? 1 : 0;
    }
    return visible;
}

} // namespace ose::maps
