#pragma once

#include "editor/wrench/document.h"
#include "editor/wrench/layout.h"

#include <imgui.h>

#include <functional>
#include <string>
#include <vector>

namespace ose::editor {

struct OrthographicView {
    ImVec2 center{};
    float pixels_per_unit = 0.0f;
    ImVec2 drag_start{};
    bool move_started = false;
    struct DragObject {
        int index;
        std::string id;
        Vec3 origin;
    };
    std::vector<DragObject> drag_objects;
};

struct OrthographicViews {
    OrthographicView top;
    OrthographicView front;
    OrthographicView side;
};

struct OrthographicContext {
    WrenchMap& map;
    const std::vector<int>& selection;
    float grid_spacing;
    bool input_locked;
    std::function<float(float)> snap;
    std::function<void()> begin_move;
    std::function<void()> map_changed;
    std::function<bool(const MapObject&)> visible;
    std::function<bool(const MapObject&)> locked;
    std::function<void(int, bool, bool)> select;
    std::function<void()> clear_selection;
};

// Each view is a fixed pane at its layout rectangle (see layout.h).
void draw_orthographic_views(OrthographicViews& views, const PaneRect& top, const PaneRect& front,
                             const PaneRect& side, const OrthographicContext& context);

} // namespace ose::editor
