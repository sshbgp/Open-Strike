#include "editor/wrench/orthographic_views.h"

#include "editor/wrench/theme.h"
#include "editor/wrench/ui_widgets.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ose::editor {
namespace {

struct Bounds {
    float left;
    float right;
    float bottom;
    float top;
};

struct Projection {
    const char* id;
    const char* label;
    float MapObject::* horizontal;
    float MapObject::* vertical;
    float MapObject::* width;
    float MapObject::* height;
    float Vec3::* origin_horizontal;
    float Vec3::* origin_vertical;
    ImU32 horizontal_color;
    ImU32 vertical_color;
    float vertical_direction = 1.0f;
};

constexpr Projection kTop{"##top_canvas", "Top (XY)",    &MapObject::x, &MapObject::y,
                          &MapObject::w,  &MapObject::d, &Vec3::x,      &Vec3::y,
                          theme::axis_x,  theme::axis_y, -1.0f};
constexpr Projection kFront{"##front_canvas", "Front (XZ)",  &MapObject::x, &MapObject::z,
                            &MapObject::w,    &MapObject::h, &Vec3::x,      &Vec3::z,
                            theme::axis_x,    theme::axis_z};
constexpr Projection kSide{"##side_canvas", "Side (YZ)",   &MapObject::y, &MapObject::z,
                           &MapObject::d,   &MapObject::h, &Vec3::y,      &Vec3::z,
                           theme::axis_y,   theme::axis_z};

[[nodiscard]] Bounds bounds_for(const MapObject& object, const Projection& projection) {
    const float u = object.*projection.horizontal;
    // Keep XY orientation consistent with the main top editor, where Y grows downward.
    const float v = object.*projection.vertical * projection.vertical_direction;
    const float width = object.*projection.width;
    const float height = object.*projection.height;
    if (width > 0.0f && height > 0.0f) {
        const float other = v + height * projection.vertical_direction;
        return {u, u + width, std::min(v, other), std::max(v, other)};
    }
    return {u - 12.0f, u + 12.0f, v - 12.0f, v + 12.0f};
}

void frame_view(OrthographicView& view, const OrthographicContext& context,
                const Projection& projection, ImVec2 size) {
    float min_u = std::numeric_limits<float>::max();
    float max_u = -min_u;
    float min_v = min_u;
    float max_v = max_u;
    const auto expand = [&](const MapObject& object) {
        if (!context.visible(object)) {
            return;
        }
        const Bounds b = bounds_for(object, projection);
        min_u = std::min(min_u, b.left);
        max_u = std::max(max_u, b.right);
        min_v = std::min(min_v, b.bottom);
        max_v = std::max(max_v, b.top);
    };
    if (context.selection.empty() || view.pixels_per_unit == 0.0f) {
        for (const MapObject& object : context.map.objects) {
            expand(object);
        }
    } else {
        for (int index : context.selection) {
            if (index >= 0 && static_cast<std::size_t>(index) < context.map.objects.size()) {
                expand(context.map.objects[static_cast<std::size_t>(index)]);
            }
        }
    }
    if (min_u > max_u) {
        view.center = {0.0f, 64.0f};
        view.pixels_per_unit = 0.25f;
        return;
    }
    view.center = {(min_u + max_u) * 0.5f, (min_v + max_v) * 0.5f};
    view.pixels_per_unit = std::clamp(std::min(size.x / std::max(max_u - min_u + 128.0f, 1.0f),
                                               size.y / std::max(max_v - min_v + 128.0f, 1.0f)),
                                      0.015f, 8.0f);
}

void draw_orthographic(OrthographicView& view, const OrthographicContext& context,
                       const Projection& projection, ImVec2 size) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(projection.id, size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered() && !context.input_locked;
    const ImGuiIO& io = ImGui::GetIO();
    if (context.input_locked || !ImGui::IsItemActive() || !io.MouseDown[0]) {
        view.drag_objects.clear();
        view.move_started = false;
    }
    if (view.pixels_per_unit == 0.0f ||
        (hovered && view.drag_objects.empty() && ImGui::IsKeyPressed(ImGuiKey_F))) {
        frame_view(view, context, projection, size);
    }
    const ImVec2 middle{origin.x + size.x * 0.5f, origin.y + size.y * 0.5f};
    if (!context.input_locked && ImGui::IsItemActive() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
        view.center.x -= io.MouseDelta.x / view.pixels_per_unit;
        view.center.y += io.MouseDelta.y / view.pixels_per_unit;
    }
    if (hovered && view.drag_objects.empty() && io.MouseWheel != 0.0f) {
        const float previous = view.pixels_per_unit;
        view.pixels_per_unit = std::clamp(previous * std::pow(1.2f, io.MouseWheel), 0.015f, 8.0f);
        const float scale_change = 1.0f / previous - 1.0f / view.pixels_per_unit;
        view.center.x += (io.MousePos.x - middle.x) * scale_change;
        view.center.y -= (io.MousePos.y - middle.y) * scale_change;
    }
    const auto screen = [&](float u, float v) {
        return ImVec2{middle.x + (u - view.center.x) * view.pixels_per_unit,
                      middle.y - (v - view.center.y) * view.pixels_per_unit};
    };
    auto* draw = ImGui::GetWindowDrawList();
    const ImVec2 end{origin.x + size.x, origin.y + size.y};
    draw->PushClipRect(origin, end, true);
    draw->AddRectFilled(origin, end, theme::bg0);

    // Keep the grid readable even for very large maps or very small snap steps.
    float spacing = std::max(context.grid_spacing, 1.0f);
    while (spacing * view.pixels_per_unit < 14.0f) {
        spacing *= 2.0f;
    }
    const float first_u = view.center.x - size.x / (2.0f * view.pixels_per_unit);
    const float first_v = view.center.y - size.y / (2.0f * view.pixels_per_unit);
    const auto grid = [&](float first, float extent, bool vertical) {
        const int lines = static_cast<int>(std::ceil(extent / (spacing * view.pixels_per_unit)));
        const float start = spacing * std::floor(first / spacing);
        for (int i = 0; i <= lines; ++i) {
            const float coordinate = start + i * spacing;
            const ImVec2 p = vertical ? screen(coordinate, 0) : screen(0, coordinate);
            const ImU32 color = coordinate == 0.0f ? (vertical ? projection.vertical_color
                                                               : projection.horizontal_color)
                                                   : theme::grid_minor;
            if (vertical) {
                draw->AddLine({p.x, origin.y}, {p.x, end.y}, color);
            } else {
                draw->AddLine({origin.x, p.y}, {end.x, p.y}, color);
            }
        }
    };
    grid(first_u, size.x, true);
    grid(first_v, size.y, false);

    int hit = -1;
    float hit_area = std::numeric_limits<float>::max();
    for (std::size_t index = 0; index < context.map.objects.size(); ++index) {
        const MapObject& object = context.map.objects[index];
        if (!context.visible(object)) {
            continue;
        }
        const Bounds bounds = bounds_for(object, projection);
        const ImVec2 a = screen(bounds.left, bounds.top);
        const ImVec2 b = screen(bounds.right, bounds.bottom);
        const int object_index = static_cast<int>(index);
        const bool selected =
            std::ranges::find(context.selection, object_index) != context.selection.end();
        const ImU32 color = kind_color(object.kind, selected);
        draw->AddRect(a, b, color, 0.0f, 0, selected ? 2.0f : 1.0f);
        if (selected) {
            draw->AddText({a.x + 3.0f, a.y + 2.0f}, theme::selection, object.name.c_str());
        }
        constexpr float kPickPadding = 3.0f;
        const float area = (b.x - a.x) * (b.y - a.y);
        if (hovered && !context.locked(object) && area < hit_area &&
            io.MousePos.x >= a.x - kPickPadding && io.MousePos.x <= b.x + kPickPadding &&
            io.MousePos.y >= a.y - kPickPadding && io.MousePos.y <= b.y + kPickPadding) {
            hit = object_index;
            hit_area = area;
        }
    }
    draw->AddText({origin.x + 8.0f, origin.y + 6.0f}, theme::text, projection.label);
    draw->PopClipRect();

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hit >= 0) {
            const bool modified = io.KeyShift || io.KeyCtrl;
            if (modified || std::ranges::find(context.selection, hit) == context.selection.end()) {
                context.select(hit, modified, io.KeyCtrl);
            }
            if (!modified) {
                view.drag_start = io.MousePos;
                for (int selected : context.selection) {
                    if (selected < 0 ||
                        static_cast<std::size_t>(selected) >= context.map.objects.size()) {
                        continue;
                    }
                    const MapObject& object =
                        context.map.objects[static_cast<std::size_t>(selected)];
                    if (context.visible(object) && !context.locked(object)) {
                        view.drag_objects.push_back(
                            {selected, object.id, {object.x, object.y, object.z}});
                    }
                }
            }
        } else if (!io.KeyShift && !io.KeyCtrl) {
            context.clear_selection();
        }
    }
    if (!view.drag_objects.empty() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const float du = context.snap((io.MousePos.x - view.drag_start.x) / view.pixels_per_unit);
        const float dv = context.snap((view.drag_start.y - io.MousePos.y) / view.pixels_per_unit);
        if (!view.move_started && (du != 0.0f || dv != 0.0f)) {
            context.begin_move();
            view.move_started = true;
        }
        bool changed = false;
        for (const auto& drag : view.drag_objects) {
            if (!view.move_started ||
                static_cast<std::size_t>(drag.index) >= context.map.objects.size()) {
                continue;
            }
            MapObject& object = context.map.objects[static_cast<std::size_t>(drag.index)];
            if (object.id != drag.id || context.locked(object)) {
                continue;
            }
            float& u = object.*projection.horizontal;
            float& v = object.*projection.vertical;
            const float next_u = drag.origin.*projection.origin_horizontal + du;
            const float next_v =
                drag.origin.*projection.origin_vertical + dv * projection.vertical_direction;
            if (u != next_u || v != next_v) {
                u = next_u;
                v = next_v;
                changed = true;
            }
        }
        if (changed) {
            context.map_changed();
        }
    }
}

} // namespace

void draw_orthographic_views(OrthographicViews& views, const PaneRect& top, const PaneRect& front,
                             const PaneRect& side, const OrthographicContext& context) {
    constexpr ImGuiWindowFlags kFixed = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoDocking;
    const auto pane = [&](const PaneRect& rect, const char* title, OrthographicView& view,
                          const Projection kind) {
        ImGui::SetNextWindowPos({static_cast<float>(rect.x), static_cast<float>(rect.y)});
        ImGui::SetNextWindowSize({static_cast<float>(rect.w), static_cast<float>(rect.h)});
        if (ImGui::Begin(title, nullptr, kFixed)) {
            const ImVec2 size = ImGui::GetContentRegionAvail();
            if (size.x > 40.0f && size.y > 32.0f) {
                draw_orthographic(view, context, kind, size);
            }
        }
        ImGui::End();
    };
    pane(top, "Top (XY)###OrthoTop", views.top, kTop);
    pane(front, "Front (XZ)###OrthoFront", views.front, kFront);
    pane(side, "Side (YZ)###OrthoSide", views.side, kSide);
}

} // namespace ose::editor
