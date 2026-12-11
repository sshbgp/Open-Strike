#pragma once

// Fixed Hammer-style layout for Wrench: menu and toolbar on top, tools on the left,
// a 2x2 grid of viewports in the centre (Top, Front, Side, 3D), properties and textures on
// the right, and a status bar at the bottom. Pure geometry: no ImGui, so it can be tested.

namespace ose::editor {

struct PaneRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    [[nodiscard]] int right() const {
        return x + w;
    }
    [[nodiscard]] int bottom() const {
        return y + h;
    }
    [[nodiscard]] bool overlaps(const PaneRect& other) const {
        return x < other.right() && other.x < right() && y < other.bottom() && other.y < bottom();
    }
};

struct WrenchLayout {
    PaneRect menu;
    PaneRect toolbar;
    PaneRect tools;
    PaneRect top;   // XY
    PaneRect front; // XZ
    PaneRect side;  // YZ
    PaneRect view3d;
    PaneRect properties;
    PaneRect textures;
    PaneRect status;
};

inline constexpr int kMenuHeight = 22;
inline constexpr int kToolbarHeight = 40;
inline constexpr int kStatusHeight = 22;
inline constexpr int kToolsWidth = 52;

[[nodiscard]] WrenchLayout compute_wrench_layout(int window_width, int window_height);

} // namespace ose::editor
