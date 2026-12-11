#include "editor/wrench/layout.h"

#include <algorithm>

namespace ose::editor {

WrenchLayout compute_wrench_layout(int window_width, int window_height) {
    WrenchLayout out;
    const int w = std::max(1, window_width);
    const int h = std::max(1, window_height);
    const int body_top = kMenuHeight + kToolbarHeight;
    const int body_h = std::max(1, h - body_top - kStatusHeight);

    out.menu = {0, 0, w, kMenuHeight};
    out.toolbar = {0, kMenuHeight, w, kToolbarHeight};
    out.status = {0, h - kStatusHeight, w, kStatusHeight};
    out.tools = {0, body_top, kToolsWidth, body_h};

    // Right column: about a fifth of the window, clamped so properties stay readable.
    const int right_w = std::clamp(w / 5, 260, 340);
    const int right_x = std::max(kToolsWidth, w - right_w);
    const int centre_x = kToolsWidth;
    const int centre_w = std::max(1, right_x - centre_x);
    const int left_w = std::max(1, centre_w / 2);
    const int right_cell_w = std::max(1, centre_w - left_w);
    const int top_h = std::max(1, body_h / 2);
    const int bottom_h = std::max(1, body_h - top_h);

    out.top = {centre_x, body_top, left_w, top_h};
    out.front = {centre_x + left_w, body_top, right_cell_w, top_h};
    out.side = {centre_x, body_top + top_h, left_w, bottom_h};
    out.view3d = {centre_x + left_w, body_top + top_h, right_cell_w, bottom_h};

    const int props_h = body_h * 11 / 20;
    out.properties = {right_x, body_top, w - right_x, props_h};
    out.textures = {right_x, body_top + props_h, w - right_x, body_h - props_h};
    return out;
}

} // namespace ose::editor
