#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace ose::editor {

// Per-weapon first-person hold adjustments, read by the Blender build (tools/blender:
// fp_hold/load_hold). Offsets in metres, view space (right +X, forward +Y, up +Z), added to the
// weapon's preset hand and shoulder positions.
struct HoldSide {
    std::array<float, 3> grip{};
    std::array<float, 3> shoulder{};
};
struct ViewmodelHold {
    HoldSide right;
    HoldSide left;
};

[[nodiscard]] std::string hold_path(const std::string& weapon_id,
                                    const std::string& sources = "assets_src");
// Missing file = all zero (preset hold), not an error.
[[nodiscard]] bool load_hold(const std::string& path, ViewmodelHold& hold, std::string& error);
// Updates grip/shoulder and keeps any other keys already in the file (fingers, palm, ...).
[[nodiscard]] bool save_hold(const std::string& path, const ViewmodelHold& hold,
                             std::string& error);

// Rebuilds one weapon's viewmodel with Blender in the background (no window). `process` is an
// opaque handle for rebuild_running(). Uses the installed Blender (it has the MPFB add-on).
[[nodiscard]] bool start_viewmodel_rebuild(const std::string& weapon_id, std::uintptr_t& process,
                                           std::string& error);
// True while running; on exit sets `exit_code` and releases the handle.
[[nodiscard]] bool rebuild_running(std::uintptr_t& process, int& exit_code);

} // namespace ose::editor
