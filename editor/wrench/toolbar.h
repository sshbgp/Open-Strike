#pragma once

// Wrench top toolbar (icon buttons) and the default dock layout.

#include "editor/wrench/theme.h"
#include "engine/renderer/icons.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace ose::editor {

enum class ToolbarAction {
    none,
    save,
    open,
    undo,
    redo,
    view_2d,
    view_3d,
    view_first_person,
    snap,
    validate,
    playtest
};

struct Toolbar {
    ToolbarAction action = ToolbarAction::none;
    // State shown as "on" (filled) buttons; the caller keeps these in sync.
    bool view_2d = false;
    bool view_3d = false;
    bool view_first_person = false;
    bool snap = false;
};

// Square icon button with tooltip; `on` draws it highlighted (toggle state).
inline bool toolbar_button(const char* icon, const char* tooltip, bool on = false) {
    namespace t = theme;
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_Button, t::vec(t::accent_soft));
        ImGui::PushStyleColor(ImGuiCol_Text, t::vec(t::accent_hover));
    }
    const float size = ImGui::GetFrameHeight() + 4.0f;
    const bool clicked = ImGui::Button(icon, {size, size});
    if (on) {
        ImGui::PopStyleColor(2);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::SetTooltip("%s", tooltip);
    }
    ImGui::SameLine(0.0f, 4.0f);
    return clicked;
}

inline void toolbar_divider() {
    namespace t = theme;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight() + 4.0f;
    ImGui::GetWindowDrawList()->AddLine({pos.x + 4.0f, pos.y + 6.0f},
                                        {pos.x + 4.0f, pos.y + h - 6.0f}, t::border_strong);
    ImGui::Dummy({9.0f, h});
    ImGui::SameLine(0.0f, 4.0f);
}

inline void draw_toolbar(Toolbar& bar) {
    namespace t = theme;
    bar.action = ToolbarAction::none;
    const float height = ImGui::GetFrameHeight() + 16.0f;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, t::vec(t::bg0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {t::space_s, 6.0f});
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0, 0, 0, 0});
    if (ImGui::BeginViewportSideBar("##toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, height,
                                    ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoSavedSettings)) {
        const auto act = [&](const char* icon, const char* tip, ToolbarAction action,
                             bool on = false) {
            if (toolbar_button(icon, tip, on)) {
                bar.action = action;
            }
        };
        act(ICON_SAVE, "Save (Ctrl+S)", ToolbarAction::save);
        act(ICON_OPEN, "Open (Ctrl+O)", ToolbarAction::open);
        toolbar_divider();
        act(ICON_UNDO, "Undo (Ctrl+Z)", ToolbarAction::undo);
        act(ICON_REDO, "Redo (Ctrl+Y)", ToolbarAction::redo);
        toolbar_divider();
        act(ICON_TOP_VIEW, "2D top view (F3)", ToolbarAction::view_2d, bar.view_2d);
        act(ICON_FLY, "3D fly view (F5)", ToolbarAction::view_3d, bar.view_3d);
        act(ICON_FIRST_PERSON, "First-person walk (F4)", ToolbarAction::view_first_person,
            bar.view_first_person);
        toolbar_divider();
        act(ICON_SNAP, "Grid snap (G)", ToolbarAction::snap, bar.snap);
        act(ICON_OK, "Validate map", ToolbarAction::validate);
        // Playtest is the primary action: accent button pinned to the right.
        const float play_width = 110.0f;
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - play_width);
        ImGui::PushStyleColor(ImGuiCol_Button, t::vec(t::accent));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, t::vec(t::accent_hover));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, t::vec(t::accent));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1, 1, 1, 1});
        if (ImGui::Button(ICON_PLAY "  Playtest", {play_width, ImGui::GetFrameHeight() + 4.0f})) {
            bar.action = ToolbarAction::playtest;
        }
        ImGui::PopStyleColor(4);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
}

// Tools left, Inspector over Assets on the right, Viewport in the centre. Built on first run
// (no saved layout) or when the user picks View > Reset Layout.
inline void build_default_layout(ImGuiID dock_id, bool force) {
    if (!force && ImGui::DockBuilderGetNode(dock_id) != nullptr &&
        ImGui::DockBuilderGetNode(dock_id)->IsSplitNode()) {
        return;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dock_id);
    ImGui::DockBuilderAddNode(dock_id,
                              static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_DockSpace) |
                                  ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::DockBuilderSetNodeSize(dock_id, viewport->WorkSize);
    ImGuiID center = dock_id;
    const ImGuiID left =
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Left, 0.16f, nullptr, &center);
    ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.25f, nullptr, &center);
    const ImGuiID right_bottom =
        ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.36f, nullptr, &right);
    ImGui::DockBuilderDockWindow("###Tools", left);
    ImGui::DockBuilderDockWindow("###Inspector", right);
    ImGui::DockBuilderDockWindow("###Assets", right_bottom);
    ImGui::DockBuilderDockWindow("###Viewport", center);
    ImGui::DockBuilderFinish(dock_id);
}

} // namespace ose::editor
