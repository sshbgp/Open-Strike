#include "game/client/widgets.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace ose::client {

[[nodiscard]] ImVec4 console_color(ConsoleColor color) {
    switch (color) {
    case ConsoleColor::info:
        return {0.64f, 0.78f, 0.94f, 1.0f};
    case ConsoleColor::success:
        return {0.52f, 0.90f, 0.58f, 1.0f};
    case ConsoleColor::warning:
        return {0.98f, 0.78f, 0.30f, 1.0f};
    case ConsoleColor::error:
        return {0.98f, 0.38f, 0.35f, 1.0f};
    case ConsoleColor::command:
        return {0.55f, 0.78f, 1.0f, 1.0f};
    case ConsoleColor::normal:
        break;
    }
    return {0.92f, 0.94f, 0.96f, 1.0f};
}

void push_console_style() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.055f, 0.058f, 0.06f, 0.97f});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.075f, 0.078f, 0.08f, 0.98f});
    ImGui::PushStyleColor(ImGuiCol_TitleBg, ImVec4{0.16f, 0.165f, 0.17f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, ImVec4{0.21f, 0.215f, 0.22f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.18f, 0.185f, 0.19f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.27f, 0.275f, 0.28f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.33f, 0.335f, 0.34f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4{0.24f, 0.245f, 0.25f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4{0.32f, 0.325f, 0.33f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4{0.38f, 0.385f, 0.39f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0.0f, 0.0f, 0.0f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4{0.10f, 0.105f, 0.11f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4{0.14f, 0.145f, 0.15f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{0.20f, 0.20f, 0.20f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4{0.08f, 0.085f, 0.09f, 0.80f});
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4{0.32f, 0.325f, 0.33f, 0.80f});
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4{0.42f, 0.425f, 0.43f, 0.90f});
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4{0.50f, 0.505f, 0.51f, 0.90f});
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, ImVec4{0.35f, 0.355f, 0.36f, 0.80f});
}

void pop_console_style() {
    ImGui::PopStyleColor(19);
    ImGui::PopStyleVar(3);
}

bool primary_button(const char* label, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.871f, 0.627f, 0.235f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.93f, 0.72f, 0.36f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.72f, 0.50f, 0.17f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0.02f, 0.09f, 0.08f, 1.0f});
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return pressed;
}

void settings_icon(int kind, const ImVec2& center, float size, ImU32 color) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    switch (kind) {
    case 0:
        draw->AddRect({center.x - size * 0.48f, center.y - size * 0.34f},
                      {center.x + size * 0.48f, center.y + size * 0.22f}, color, 2.0f, 0, 1.5f);
        draw->AddLine({center.x, center.y + size * 0.22f}, {center.x, center.y + size * 0.40f},
                      color, 1.5f);
        draw->AddLine({center.x - size * 0.24f, center.y + size * 0.42f},
                      {center.x + size * 0.24f, center.y + size * 0.42f}, color, 1.5f);
        break;
    case 1:
        for (int i = 0; i < 3; ++i) {
            const float y = center.y + (static_cast<float>(i) - 1.0f) * size * 0.28f;
            draw->AddLine({center.x - size * 0.46f, y}, {center.x + size * 0.46f, y}, color, 1.2f);
            const float x = center.x + (i == 0   ? -size * 0.18f
                                        : i == 1 ? size * 0.22f
                                                 : -size * 0.04f);
            draw->AddCircleFilled({x, y}, size * 0.10f, color, 12);
        }
        break;
    case 2:
        draw->AddRectFilled({center.x - size * 0.46f, center.y - size * 0.12f},
                            {center.x - size * 0.22f, center.y + size * 0.12f}, color, 1.0f);
        draw->AddTriangleFilled({center.x - size * 0.22f, center.y - size * 0.12f},
                                {center.x - size * 0.22f, center.y + size * 0.12f},
                                {center.x + size * 0.08f, center.y + size * 0.34f}, color);
        draw->AddTriangleFilled({center.x - size * 0.22f, center.y - size * 0.12f},
                                {center.x - size * 0.22f, center.y + size * 0.12f},
                                {center.x + size * 0.08f, center.y - size * 0.34f}, color);
        draw->AddCircle({center.x + size * 0.18f, center.y}, size * 0.24f, color, 16, 1.4f);
        break;
    case 3:
        draw->AddCircle({center.x, center.y}, size * 0.27f, color, 20, 1.4f);
        draw->AddLine({center.x - size * 0.48f, center.y}, {center.x - size * 0.10f, center.y},
                      color, 1.4f);
        draw->AddLine({center.x + size * 0.10f, center.y}, {center.x + size * 0.48f, center.y},
                      color, 1.4f);
        draw->AddLine({center.x, center.y - size * 0.48f}, {center.x, center.y - size * 0.10f},
                      color, 1.4f);
        draw->AddLine({center.x, center.y + size * 0.10f}, {center.x, center.y + size * 0.48f},
                      color, 1.4f);
        break;
    default:
        draw->AddRect({center.x - size * 0.50f, center.y - size * 0.28f},
                      {center.x + size * 0.50f, center.y + size * 0.28f}, color, 2.0f, 0, 1.4f);
        for (int i = 0; i < 3; ++i) {
            const float x = center.x - size * 0.30f + static_cast<float>(i) * size * 0.30f;
            draw->AddLine({x, center.y - size * 0.06f}, {x + size * 0.12f, center.y - size * 0.06f},
                          color, 1.2f);
        }
        draw->AddLine({center.x - size * 0.20f, center.y + size * 0.14f},
                      {center.x + size * 0.20f, center.y + size * 0.14f}, color, 1.2f);
        break;
    }
}

bool settings_toggle(const char* id, bool value) {
    const float width = 44.0f;
    const float height = 24.0f;
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2{width, height});
    const bool hovered = ImGui::IsItemHovered();
    const bool next = clicked ? !value : value;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 background =
        next ? IM_COL32(222, 160, 60, 255) : IM_COL32(255, 255, 255, hovered ? 58 : 38);
    draw->AddRectFilled(position, {position.x + width, position.y + height}, background,
                        height * 0.5f);
    const float knob_x = position.x + (next ? width - height * 0.5f : height * 0.5f);
    draw->AddCircleFilled({knob_x, position.y + height * 0.5f}, height * 0.5f - 3.0f,
                          IM_COL32(255, 255, 255, 255), 20);
    return next;
}

bool settings_category_button(int category, const char* label, bool selected) {
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(label, ImVec2{width, 44.0f});
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (selected || hovered) {
        draw->AddRectFilled(position, {position.x + width, position.y + 44.0f},
                            selected ? IM_COL32(222, 160, 60, 24) : IM_COL32(255, 255, 255, 9),
                            7.0f);
    }
    if (selected) {
        draw->AddRectFilled({position.x, position.y + 8.0f},
                            {position.x + 3.0f, position.y + 36.0f}, IM_COL32(222, 160, 60, 255),
                            1.5f);
    }
    const ImU32 color = selected ? IM_COL32(222, 160, 60, 255) : IM_COL32(220, 226, 232, 255);
    settings_icon(category, {position.x + 22.0f, position.y + 22.0f}, 18.0f, color);
    draw->AddText(ImGui::GetFont(), 15.0f, {position.x + 44.0f, position.y + 13.0f}, color, label);
    return clicked;
}

void draw_crosshair_preview(ImDrawList* draw, const ImVec2& center, float scale, int style,
                            float length, float gap, float thickness, bool t_style, bool dot,
                            bool outline, ImU32 color, ImU32 outline_color) {
    const float size = std::clamp(length, 0.0f, 20.0f) * scale;
    const float gap_px = std::max(0.0f, std::clamp(gap, -10.0f, 20.0f) * scale);
    const float thickness_px = std::max(1.0f, std::clamp(thickness, 0.0f, 8.0f) * scale);
    const auto line = [&](ImVec2 a, ImVec2 b, ImU32 line_color, float width) {
        draw->AddLine(a, b, line_color, width);
    };
    const auto bar = [&](ImVec2 a, ImVec2 b) {
        if (outline) {
            line(a, b, outline_color, thickness_px + 2.0f * scale);
        }
        line(a, b, color, thickness_px);
    };

    if (style == 6) {
        draw->AddCircleFilled(center, thickness_px * 1.1f, color);
        return;
    }
    if (style == 8) {
        const float half = gap_px + size;
        if (outline) {
            draw->AddRect({center.x - half, center.y - half}, {center.x + half, center.y + half},
                          outline_color, 0.0f, 0, thickness_px + 2.0f * scale);
        }
        draw->AddRect({center.x - half, center.y - half}, {center.x + half, center.y + half}, color,
                      0.0f, 0, thickness_px);
        return;
    }
    if (style == 1 || style == 3) {
        if (outline) {
            draw->AddCircle(center, gap_px + size, outline_color, 64, thickness_px + 2.0f * scale);
        }
        draw->AddCircle(center, gap_px + size, color, 64, thickness_px);
        if (dot) {
            draw->AddCircleFilled(center, thickness_px * 1.1f, color);
        }
        return;
    }

    bar({center.x - gap_px - size, center.y}, {center.x - gap_px, center.y});
    bar({center.x + gap_px, center.y}, {center.x + gap_px + size, center.y});
    bar({center.x, center.y + gap_px}, {center.x, center.y + gap_px + size});
    if (!t_style) {
        bar({center.x, center.y - gap_px - size}, {center.x, center.y - gap_px});
    }
    if (dot) {
        draw->AddCircleFilled(center, thickness_px * 1.1f, color);
    }
}

} // namespace ose::client
