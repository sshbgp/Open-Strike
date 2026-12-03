// Open-Strike client.

#include "engine/console/console.h"
#include "engine/core/clock.h"
#include "engine/core/frame_stats.h"
#include "engine/core/log.h"
#include "engine/input/input.h"
#include "engine/movement/movement.h"
#include "engine/networking/network_client.h"
#include "engine/networking/udp_socket.h"
#include "engine/platform/platform.h"
#include "engine/renderer/renderer.h"
#include "engine/weapons/combat.h"
#include "engine/weapons/weapon.h"
#include "game/maps/animation_state_machine.h"
#include "game/maps/gltf_loader.h"
#include "game/maps/map_geometry.h"
#include "game/maps/player_model.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/wmap_loader.h"
#include "game/ui/hud.h"

#include "engine/weapons/weapon_catalog.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace {

using namespace ose;

constexpr float kMouseSensitivity = ose::kCS2DefaultSensitivity; // CS2 sensitivity multiplier
constexpr double kMaxFrameTime = 0.1;                            // seconds; clamp long stalls
constexpr double kTitleInterval = 0.25;                          // seconds

ose::Platform* g_binding_platform = nullptr;
ose::Console* g_binding_console = nullptr;
int g_binding_action = -1;

void save_bindings_now() {
    if (g_binding_console == nullptr) {
        return;
    }
    std::string error;
    if (!g_binding_console->save_config(error)) {
        ose::log::warn("Could not save key bindings: {}", error);
    }
}

void forward_sdl_event(const void* event) {
    ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(event));
    const auto* sdl_event = static_cast<const SDL_Event*>(event);
    if (g_binding_platform != nullptr && g_binding_action >= 0 &&
        sdl_event->type == SDL_EVENT_KEY_DOWN && !sdl_event->key.repeat) {
        if (sdl_event->key.scancode != SDL_SCANCODE_ESCAPE) {
            g_binding_platform->set_binding(static_cast<ose::InputAction>(g_binding_action),
                                            static_cast<int>(sdl_event->key.scancode));
            save_bindings_now();
        }
        g_binding_action = -1;
    }
}

[[nodiscard]] ose::net::Endpoint parse_endpoint(std::string_view value) {
    ose::net::Endpoint endpoint;
    const auto colon = value.find(':');
    if (colon == std::string_view::npos) {
        endpoint.address = std::string{value};
        return endpoint;
    }
    endpoint.address = std::string{value.substr(0, colon)};
    endpoint.port = static_cast<uint16_t>(std::atoi(std::string{value.substr(colon + 1)}.c_str()));
    return endpoint;
}

[[nodiscard]] std::filesystem::path user_config_directory() {
    if (char* preference = SDL_GetPrefPath("open-strike", "Open-Strike"); preference != nullptr) {
        const std::filesystem::path directory{preference};
        SDL_free(preference);
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        return directory;
    }
    return std::filesystem::current_path();
}

struct Tracer {
    Vec3 start{};
    Vec3 end{};
    float life = 0.0f;
    float max_life = 0.06f;
};

struct Particle {
    Vec3 position{};
    Vec3 velocity{};
    Vec3 color{1.0f, 0.8f, 0.3f};
    float life = 0.0f;
    float max_life = 0.35f;
    float size = 2.0f;
};

struct PracticeBot {
    Vec3 position{};
    Vec3 spawn{};
    float yaw = 0.0f;
    float health = 100.0f;
    bool alive = true;
    double respawn_at = 0.0;
    float phase = 0.0f;
};

void append_effect_quad(RenderMesh& mesh, const Vec3& center, const Vec3& right, const Vec3& up,
                        const Vec3& color, float half_size) {
    const Vec3 normal = normalized(cross(right, up));
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back(
        {center - right * half_size - up * half_size, normal, color, 0.0f, 0.0f, 0.0f});
    mesh.vertices.push_back(
        {center + right * half_size - up * half_size, normal, color, 1.0f, 0.0f, 0.0f});
    mesh.vertices.push_back(
        {center + right * half_size + up * half_size, normal, color, 1.0f, 1.0f, 0.0f});
    mesh.vertices.push_back(
        {center - right * half_size + up * half_size, normal, color, 0.0f, 1.0f, 0.0f});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void append_effect_line(RenderMesh& mesh, const Vec3& a, const Vec3& b, const Vec3& color,
                        float thickness, const Vec3& camera_forward, const Vec3& camera_right) {
    const Vec3 direction = normalized(b - a);
    Vec3 side = normalized(cross(direction, camera_forward));
    if (length_squared(side) < 1.0e-6f) {
        side = camera_right;
    }
    const Vec3 up = normalized(cross(side, direction));
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({a - side * thickness, up, color, 0.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({a + side * thickness, up, color, 1.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({b + side * thickness, up, color, 1.0f, 1.0f, 0.0f});
    mesh.vertices.push_back({b - side * thickness, up, color, 0.0f, 1.0f, 0.0f});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void append_effect_wire_box(RenderMesh& mesh, const Aabb& box, const Vec3& color,
                            const Vec3& camera_forward, const Vec3& camera_right) {
    const std::array<Vec3, 8> corners{{
        {box.min.x, box.min.y, box.min.z},
        {box.max.x, box.min.y, box.min.z},
        {box.max.x, box.max.y, box.min.z},
        {box.min.x, box.max.y, box.min.z},
        {box.min.x, box.min.y, box.max.z},
        {box.max.x, box.min.y, box.max.z},
        {box.max.x, box.max.y, box.max.z},
        {box.min.x, box.max.y, box.max.z},
    }};
    constexpr std::array<std::pair<int, int>, 12> edges{{
        {0, 1},
        {1, 2},
        {2, 3},
        {3, 0},
        {4, 5},
        {5, 6},
        {6, 7},
        {7, 4},
        {0, 4},
        {1, 5},
        {2, 6},
        {3, 7},
    }};
    for (const auto& [a, b] : edges) {
        append_effect_line(mesh, corners[static_cast<std::size_t>(a)],
                           corners[static_cast<std::size_t>(b)], color, 0.35f, camera_forward,
                           camera_right);
    }
}

void append_tracer(RenderMesh& mesh, const Tracer& tracer, const Vec3& camera_forward,
                   const Vec3& camera_right, const Vec3& camera_up) {
    const Vec3 direction = normalized(tracer.end - tracer.start);
    Vec3 side = normalized(cross(direction, camera_forward));
    if (length_squared(side) < 1.0e-6f) {
        side = camera_right;
    }
    const Vec3 up = normalized(cross(side, direction));
    (void)camera_up;
    const float width = 2.0f;
    const Vec3 color{1.0f, 0.82f, 0.28f};
    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({tracer.start - side * width, up, color, 0.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({tracer.start + side * width, up, color, 1.0f, 0.0f, 0.0f});
    mesh.vertices.push_back({tracer.end + side * width, up, color, 1.0f, 1.0f, 0.0f});
    mesh.vertices.push_back({tracer.end - side * width, up, color, 0.0f, 1.0f, 0.0f});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

struct ViewmodelBob {
    float time = 0.0f;
    float last_time = 0.0f;
    float last_speed = 0.0f;
    float vertical = 0.0f;
    float lateral = 0.0f;
};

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

const ImVec4 kCs2SelectedNavColor{0.51f, 0.847f, 1.0f, 1.0f};
const ImVec4 kCs2MutedTextColor{0.62f, 0.66f, 0.70f, 1.0f};

void draw_home_background(const ImVec2& size) {
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilledMultiColor({0.0f, 0.0f}, size, IM_COL32(15, 18, 23, 255),
                                  IM_COL32(11, 14, 19, 255), IM_COL32(4, 6, 9, 255),
                                  IM_COL32(7, 9, 13, 255));
    draw->AddCircleFilled({size.x * 0.52f, size.y * 0.58f}, size.y * 0.6f,
                          IM_COL32(25, 70, 110, 16), 64);

    constexpr float dot_spacing = 44.0f;
    for (float y = 20.0f; y < size.y; y += dot_spacing) {
        for (float x = 20.0f; x < size.x; x += dot_spacing) {
            draw->AddCircleFilled({x, y}, 1.0f, IM_COL32(130, 190, 255, 14));
        }
    }

    for (float x = -size.y; x < size.x; x += 128.0f) {
        draw->AddLine({x, size.y}, {x + size.y, 0.0f}, IM_COL32(120, 170, 255, 9));
    }

    draw->AddRectFilled({0.0f, 0.0f}, {size.x, 64.0f}, IM_COL32(8, 11, 15, 238));
    draw->AddLine({0.0f, 64.0f}, {size.x, 64.0f}, IM_COL32(255, 255, 255, 22));
}
bool home_mode_card(const char* title, const char* subtitle, bool selected, int index) {
    static std::array<float, 8> hover_animation{};
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(title, ImVec2{width, 56.0f});
    const bool hovered = ImGui::IsItemHovered();
    const float delta_time = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    float& hover = hover_animation[static_cast<std::size_t>(index) % hover_animation.size()];
    hover += ((hovered ? 1.0f : 0.0f) - hover) * std::min(1.0f, delta_time * 14.0f);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 background =
        selected ? IM_COL32(130, 216, 255, 28)
                 : IM_COL32(255, 255, 255, static_cast<int>(std::round(hover * 10.0f)));
    draw->AddRectFilled(position, {position.x + width, position.y + 56.0f}, background, 7.0f);
    if (selected) {
        draw->AddRectFilled({position.x, position.y + 10.0f},
                            {position.x + 3.0f, position.y + 46.0f}, IM_COL32(130, 216, 255, 255),
                            1.5f);
    }
    if (selected || hover > 0.01f) {
        const int chevron_alpha = selected ? 255 : static_cast<int>(std::round(hover * 190.0f));
        draw->AddText(ImGui::GetFont(), 18.0f, {position.x + width - 24.0f, position.y + 17.0f},
                      IM_COL32(130, 216, 255, chevron_alpha), ">");
    }

    draw->AddText(ImGui::GetFont(), 17.0f, {position.x + 16.0f, position.y + 9.0f},
                  selected ? IM_COL32(130, 216, 255, 255) : IM_COL32(235, 240, 245, 255), title);
    draw->AddText(ImGui::GetFont(), 12.0f, {position.x + 16.0f, position.y + 32.0f},
                  IM_COL32(145, 155, 165, 255), subtitle);
    return clicked;
}

bool primary_button(const char* label, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.51f, 0.847f, 1.0f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.63f, 0.90f, 1.0f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.40f, 0.75f, 0.92f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0.02f, 0.05f, 0.08f, 1.0f});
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
        next ? IM_COL32(130, 216, 255, 255) : IM_COL32(255, 255, 255, hovered ? 58 : 38);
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
                            selected ? IM_COL32(130, 216, 255, 24) : IM_COL32(255, 255, 255, 9),
                            7.0f);
    }
    if (selected) {
        draw->AddRectFilled({position.x, position.y + 8.0f},
                            {position.x + 3.0f, position.y + 36.0f}, IM_COL32(130, 216, 255, 255),
                            1.5f);
    }
    const ImU32 color = selected ? IM_COL32(130, 216, 255, 255) : IM_COL32(220, 226, 232, 255);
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

[[nodiscard]] std::string lower_copy(std::string_view text) {
    std::string value{text};
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

[[nodiscard]] int find_clip(const ose::maps::SkinnedModel& model, std::string_view name) {
    const std::string key = lower_copy(name);
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        if (lower_copy(model.clips[i].name) == key) {
            return static_cast<int>(i);
        }
    }
    for (std::size_t i = 0; i < model.clips.size(); ++i) {
        const std::string clip = lower_copy(model.clips[i].name);
        const bool matches = (key == "idle" && clip.find("idle") != std::string::npos) ||
                             (key == "walk" && clip.find("walk") != std::string::npos) ||
                             (key == "fire" && (clip.find("shot") != std::string::npos ||
                                                clip.find("fire") != std::string::npos)) ||
                             (key == "reload" && clip.find("reload") != std::string::npos);
        if (matches) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

[[nodiscard]] ose::RenderMesh to_world_weapon_render_mesh(const ose::maps::GeometryMesh& geometry,
                                                          float target_length) {
    ose::RenderMesh mesh;
    if (geometry.vertices.empty()) {
        return mesh;
    }
    ose::Vec3 min = geometry.vertices.front().position;
    ose::Vec3 max = min;
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y),
               std::min(min.z, vertex.position.z)};
        max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y),
               std::max(max.z, vertex.position.z)};
    }
    const ose::Vec3 extent = max - min;
    const float longest = std::max({extent.x, extent.y, extent.z, 0.001f});
    const float scale = target_length / longest;
    const ose::Vec3 center = (min + max) * 0.5f;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        const ose::Vec3 position = (vertex.position - center) * scale;
        mesh.vertices.push_back(
            {position, vertex.normal, vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] ose::RenderMesh
to_viewmodel_weapon_render_mesh(const ose::maps::GeometryMesh& geometry, float target_length) {
    ose::RenderMesh mesh;
    if (geometry.vertices.empty()) {
        return mesh;
    }
    ose::Vec3 min = geometry.vertices.front().position;
    ose::Vec3 max = min;
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        min = {std::min(min.x, vertex.position.x), std::min(min.y, vertex.position.y),
               std::min(min.z, vertex.position.z)};
        max = {std::max(max.x, vertex.position.x), std::max(max.y, vertex.position.y),
               std::max(max.z, vertex.position.z)};
    }
    const ose::Vec3 extent = max - min;
    const float longest = std::max({extent.x, extent.y, extent.z, 0.001f});
    const float scale = target_length / longest;
    const ose::Vec3 center = (min + max) * 0.5f;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        const ose::Vec3 local = vertex.position - center;
        // glTF weapon assets point along +X with +Z up. The viewmodel camera
        // looks down -Z with +Y up. Rotate the asset basis into view space.
        const ose::Vec3 position{local.y * scale, local.z * scale, local.x * scale};
        const ose::Vec3 normal{vertex.normal.y, vertex.normal.z, vertex.normal.x};
        mesh.vertices.push_back(
            {position, normal, vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] glm::mat4 matrix_from_array(const std::array<float, 16>& values) {
    glm::mat4 result{1.0f};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            result[column][row] = values[column * 4 + row];
        }
    }
    return result;
}

[[nodiscard]] std::array<float, 16> array_from_matrix(const glm::mat4& matrix) {
    std::array<float, 16> result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            result[column * 4 + row] = matrix[column][row];
        }
    }
    return result;
}

[[nodiscard]] ose::RenderSkinnedModel
to_render_skinned_model(const ose::maps::SkinnedModel& model) {
    ose::RenderSkinnedModel mesh;
    mesh.vertices.reserve(model.vertices.size());
    for (const ose::maps::SkinVertex& source : model.vertices) {
        ose::RenderSkinnedVertex vertex;
        vertex.position = source.vertex.position;
        vertex.normal = source.vertex.normal;
        vertex.color = source.vertex.color;
        vertex.u = source.vertex.u;
        vertex.v = source.vertex.v;
        vertex.material = source.vertex.material;
        vertex.joints = source.joints;
        vertex.weights = source.weights;
        mesh.vertices.push_back(vertex);
    }
    mesh.indices = model.indices;
    return mesh;
}

[[nodiscard]] ose::RenderMesh to_render_mesh(const ose::maps::GeometryMesh& geometry) {
    ose::RenderMesh mesh;
    mesh.vertices.reserve(geometry.vertices.size());
    for (const ose::maps::GeometryVertex& vertex : geometry.vertices) {
        mesh.vertices.push_back(
            {vertex.position, vertex.normal, vertex.color, vertex.u, vertex.v, vertex.material});
    }
    mesh.indices = geometry.indices;
    return mesh;
}

[[nodiscard]] ose::CombatTarget make_local_target() {
    using namespace ose;
    CombatTarget target;
    target.id = 1;
    target.health = 10000.0f; // local test target for repeated shots
    target.alive = true;

    target.hitboxes.boxes[hit_group_index(HitGroup::head)] =
        Aabb{{200.0f, -8.0f, 56.0f}, {216.0f, 8.0f, 72.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::chest)] =
        Aabb{{200.0f, -10.0f, 36.0f}, {216.0f, 10.0f, 56.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::stomach)] =
        Aabb{{200.0f, -10.0f, 16.0f}, {216.0f, 10.0f, 36.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::legs)] =
        Aabb{{200.0f, -10.0f, 0.0f}, {216.0f, 10.0f, 16.0f}};
    return target;
}

} // namespace

int main(int argc, char** argv) {
    using namespace ose;

    Console console;
    g_binding_console = &console;
    log::set_sink([&console](log::Level level, std::string_view message) {
        ConsoleColor color = ConsoleColor::normal;
        if (level == log::Level::warn) {
            color = ConsoleColor::warning;
        } else if (level == log::Level::error) {
            color = ConsoleColor::error;
        } else if (level == log::Level::trace || level == log::Level::debug) {
            color = ConsoleColor::info;
        }
        console.print(std::string{message}, color);
    });

    // Smoke-test mode: --frames N runs N render frames then exits. Used by the
    // automated build to verify window/input bring-up without manual interaction.
    int max_frames = 0;
    int window_width = 1920;
    int window_height = 1080;
    float mouse_sensitivity = kMouseSensitivity;
    float mouse_yaw = ose::kDefaultMouseYaw;
    float mouse_pitch = ose::kDefaultMousePitch;
    int mouse_dpi = 800;
    DisplayMode initial_display_mode = DisplayMode::fullscreen_windowed;
    std::string connect_address;
    std::string player_name = "Player";
    std::string map_path = "assets/maps/de_foundry.bsp";
    bool force_buy_menu = false;
    bool start_console = false;
    bool explicit_map = false;
    MovementProfile movement_profile = MovementProfile::csgo_inspired;
    std::vector<std::string> startup_commands;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--frames" && i + 1 < argc) {
            max_frames = std::atoi(argv[++i]);
        } else if (arg == "--width" && i + 1 < argc) {
            window_width = std::max(320, std::atoi(argv[++i]));
        } else if (arg == "--height" && i + 1 < argc) {
            window_height = std::max(240, std::atoi(argv[++i]));
        } else if (arg == "--sensitivity" && i + 1 < argc) {
            mouse_sensitivity = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.0001f, 2.0f);
        } else if (arg == "--windowed") {
            initial_display_mode = DisplayMode::windowed;
        } else if (arg == "--fullscreen") {
            initial_display_mode = DisplayMode::fullscreen;
        } else if (arg == "--fullscreen-windowed" || arg == "--borderless") {
            initial_display_mode = DisplayMode::fullscreen_windowed;
        } else if (arg == "--map" && i + 1 < argc) {
            map_path = argv[++i];
            explicit_map = true;
        } else if (arg == "--connect" && i + 1 < argc) {
            connect_address = argv[++i];
        } else if (arg == "--name" && i + 1 < argc) {
            player_name = argv[++i];
            if (player_name.size() > 32) {
                player_name.resize(32);
            }
        } else if (arg == "--buy-menu") {
            force_buy_menu = true;
        } else if (arg == "--console") {
            start_console = true;
        } else if (arg == "--profile" && i + 1 < argc) {
            const std::string_view name{argv[++i]};
            if (!movement_profile_from_name(name, movement_profile)) {
                log::warn("Unknown movement profile: {}", name);
            }
        } else if (arg == "--exec" && i + 1 < argc) {
            startup_commands.emplace_back(argv[++i]);
        } else if (arg == "--help") {
            log::info(
                "usage: openstrike [--frames N] [--connect IP:PORT] [--map PATH] "
                "[--buy-menu] [--width N] [--height N] [--sensitivity CS2_VALUE] [--m-yaw N] "
                "[--m-pitch N] [--dpi N] "
                "[--windowed|--fullscreen|--fullscreen-windowed] [--console] [--exec COMMAND]");
            return 0;
        }
    }

    const bool quick_start = !connect_address.empty() || explicit_map || max_frames > 0;
    bool main_menu_open = !quick_start;
    int menu_page = 0;
    int menu_page_last = 0;
    float menu_page_alpha = 1.0f;
    float menu_page_slide = 0.0f;
    int settings_category = 0;
    std::string settings_feedback;
    char menu_address[128]{"127.0.0.1:27015"};
    std::string menu_status;

    PlatformConfig config;
    config.title = "Open-Strike | Move WASD/ZQSD, Space jump, Ctrl crouch, "
                   "Mouse fire, R reload, E plant/defuse, B buy menu, 1/2 items, Esc settings";
    config.width = window_width;
    config.height = window_height;
    config.display_mode = initial_display_mode;
    config.vsync = false;

    Platform platform;
    std::string error;
    if (!platform.create(config, error)) {
        log::error("{}", error);
        return 1;
    }
    platform.set_event_callback(forward_sdl_event);
    g_binding_platform = &platform;

    const std::filesystem::path config_directory = user_config_directory();
    const std::filesystem::path config_path = config_directory / "openstrike.cfg";
    const std::filesystem::path autoexec_path = config_directory / "autoexec.cfg";
    std::filesystem::path load_config_path = config_path;
    {
        std::error_code config_error;
        const std::filesystem::path legacy_path =
            std::filesystem::current_path() / "openstrike.cfg";
        if (!std::filesystem::exists(config_path, config_error) &&
            std::filesystem::exists(legacy_path, config_error) && legacy_path != config_path) {
            load_config_path = legacy_path;
            log::info("Migrating config from {}", legacy_path.string());
        }
    }
    log::info("User config: {} (autoexec: {})", config_path.string(), autoexec_path.string());

    Renderer renderer;
    std::string renderer_error;
    if (!renderer.init(platform, renderer_error)) {
        log::error("Renderer init failed: {}", renderer_error);
        platform.destroy();
        return 1;
    }
    ImGui::GetIO().ConfigWindowsMoveFromTitleBarOnly = true;
    ImGuiStyle& ui_style = ImGui::GetStyle();
    ui_style.WindowPadding = {18.0f, 18.0f};
    ui_style.FramePadding = {12.0f, 8.0f};
    ui_style.CellPadding = {10.0f, 8.0f};
    ui_style.ItemSpacing = {12.0f, 10.0f};
    ui_style.ItemInnerSpacing = {8.0f, 6.0f};
    ui_style.ScrollbarSize = 13.0f;
    ui_style.GrabMinSize = 12.0f;
    ui_style.WindowRounding = 10.0f;
    ui_style.ChildRounding = 10.0f;
    ui_style.FrameRounding = 8.0f;
    ui_style.PopupRounding = 10.0f;
    ui_style.ScrollbarRounding = 8.0f;
    ui_style.GrabRounding = 6.0f;
    ui_style.TabRounding = 6.0f;
    platform.set_relative_mouse(true);
    log::info("Mouse: sensitivity {:.2f}, m_yaw {:.3f}, m_pitch {:.3f}, raw relative input",
              mouse_sensitivity, mouse_yaw, mouse_pitch);

    MovementRules rules = make_movement_rules(movement_profile);
    rules.fixed_dt = 1.0 / 128.0;
    log::info("Movement profile: {}", movement_profile_name(movement_profile));
    Movement movement{rules};

    maps::RuntimeMap runtime_map;
    bool has_map = false;
    if (!map_path.empty()) {
        std::string map_error;
        has_map = maps::load_runtime_map(map_path, runtime_map, map_error);
        if (!has_map) {
            log::error("Map load failed: {}", map_error);
        } else {
            log::info("Loaded map '{}' ({} brushes, {} T spawns, {} CT spawns, "
                      "{} bombsites, {} props, {} lights)",
                      runtime_map.name, runtime_map.brushes.size(),
                      runtime_map.terrorist_spawns.size(),
                      runtime_map.counter_terrorist_spawns.size(), runtime_map.bombsites.size(),
                      runtime_map.props.size(), runtime_map.lights.size());
            for (const std::string& issue : maps::validate_runtime_map(runtime_map)) {
                log::warn("Map validation: {}", issue);
            }
        }
    }

    CollisionWorld world;
    world.set_walkable_normal_z(rules.walkable_normal_z);
    if (has_map) {
        for (const maps::MapBrush& brush : runtime_map.brushes) {
            maps::add_brush_to_collision(world, brush);
        }
        const std::vector<maps::GeometryChunk> chunks = maps::build_map_chunks(runtime_map);
        std::vector<RenderChunk> render_chunks;
        render_chunks.reserve(chunks.size());
        for (const maps::GeometryChunk& chunk : chunks) {
            RenderChunk render_chunk;
            render_chunk.mesh = to_render_mesh(chunk.mesh);
            render_chunk.bounds_min = chunk.bounds.min;
            render_chunk.bounds_max = chunk.bounds.max;
            render_chunks.push_back(std::move(render_chunk));
        }
        renderer.set_world_chunks(render_chunks);
        log::info("World geometry: {} culling chunks", render_chunks.size());
    }

    MovementState state;
    float yaw_degrees = 0.0f;
    float pitch_degrees = 0.0f;

    if (has_map) {
        const maps::MapSpawn* spawn = nullptr;
        if (!runtime_map.terrorist_spawns.empty()) {
            spawn = &runtime_map.terrorist_spawns.front();
        } else if (!runtime_map.counter_terrorist_spawns.empty()) {
            spawn = &runtime_map.counter_terrorist_spawns.front();
        }
        if (spawn != nullptr) {
            state.position = spawn->position;
            yaw_degrees = spawn->angle;
        }
    }

    std::unique_ptr<net::NetworkClient> network;
    if (!connect_address.empty()) {
        network = std::make_unique<net::NetworkClient>(
            rules, world, parse_endpoint(connect_address), rules.fixed_dt);
        network->set_player_name(player_name);
        std::string net_error;
        if (!network->open(net_error)) {
            log::error("Network client failed: {}", net_error);
            renderer.shutdown();
            platform.destroy();
            return 1;
        }
        log::info("Network mode: connecting to {}", network->server().to_string());
    }
    uint32_t last_client_tick = 0;
    bool logged_welcome = false;
    bool buy_menu_open = force_buy_menu;
    bool settings_open = false;
    bool console_open = start_console;
    bool console_focus = start_console;
    bool console_scroll_to_bottom = start_console;
    bool console_window_placed = false;
    char console_input[512]{};
    std::vector<std::string> console_history;
    int console_history_index = -1;
    std::string console_last_input;
    int console_suggestion_index = -1;
    std::vector<Tracer> tracers;
    std::vector<Particle> particles;
    struct KillFeedDisplay {
        std::string killer;
        std::string victim;
        double expires = 0.0;
    };
    std::vector<KillFeedDisplay> kill_feed;
    std::unordered_map<uint32_t, bool> previous_alive;
    std::unordered_map<uint32_t, std::string> previous_names;
    DisplayMode current_display_mode = platform.display_mode();
    std::vector<DisplayResolution> resolutions = platform.available_resolutions();
    int settings_width = window_width;
    int settings_height = window_height;
    int settings_refresh_hz = 0;

    Weapon weapon{make_default_rifle()};
    WeaponState weapon_state;
    weapon.reset(weapon_state);

    maps::GeometryMesh static_viewmodel_source;
    std::string viewmodel_error;
    const std::string first_person_model = weapon.def().viewmodel.empty()
                                               ? "assets/models/external/ak47_quaternius_cc0.glb"
                                               : weapon.def().viewmodel;
    const bool has_static_viewmodel =
        maps::load_gltf_mesh(first_person_model, static_viewmodel_source, viewmodel_error);
    if (has_static_viewmodel) {
        renderer.set_viewmodel_mesh(
            to_viewmodel_weapon_render_mesh(static_viewmodel_source, 28.0f));
        log::info("First-person weapon mesh: {} vertices (no placeholder arms)",
                  static_viewmodel_source.vertices.size());
    } else {
        log::warn("First-person weapon unavailable: {}", viewmodel_error);
    }
    struct RemoteAnimation {
        maps::AnimationStateMachine machine;
        float run_weight = 0.0f;
    };
    std::unordered_map<uint32_t, RemoteAnimation> remote_anims;
    ViewmodelBob viewmodel_bob;

    maps::SkinnedModel remote_player_asset = maps::make_blockout_player_model();
    const int remote_idle_clip = find_clip(remote_player_asset, "idle");
    const int remote_run_clip = find_clip(remote_player_asset, "run");
    renderer.set_skinned_model(to_render_skinned_model(remote_player_asset));
    log::info("Remote player model: {} vertices, {} joints, {} clips",
              remote_player_asset.vertices.size(), remote_player_asset.joints.size(),
              remote_player_asset.clips.size());
    {
        maps::GeometryMesh rifle_mesh;
        maps::GeometryMesh pistol_mesh;
        std::string weapon_error;
        if (maps::load_gltf_mesh("assets/models/external/ak47_quaternius_cc0.glb", rifle_mesh,
                                 weapon_error)) {
            renderer.set_world_weapon_model(1, to_world_weapon_render_mesh(rifle_mesh, 32.0f));
            log::info("World rifle mesh: {} vertices", rifle_mesh.vertices.size());
        } else {
            log::warn("World rifle unavailable: {}", weapon_error);
        }
        if (maps::load_gltf_mesh("assets/models/external/m9_bayonet_cc0.glb", pistol_mesh,
                                 weapon_error)) {
            renderer.set_world_weapon_model(2, to_world_weapon_render_mesh(pistol_mesh, 24.0f));
            log::info("World pistol mesh: {} vertices", pistol_mesh.vertices.size());
        } else {
            log::warn("World pistol unavailable: {}", weapon_error);
        }
    }

    CombatWorld combat_world;
    combat_world.targets.push_back(make_local_target());
    std::string last_shot_status = "ready";
    bool practice_mode = false;
    std::vector<PracticeBot> practice_bots;
    int practice_bot_kills = 0;

    const auto reset_local_player = [&]() {
        state = MovementState{};
        state.grounded = true;
        if (has_map) {
            const maps::MapSpawn* spawn = nullptr;
            if (!runtime_map.terrorist_spawns.empty()) {
                spawn = &runtime_map.terrorist_spawns.front();
            } else if (!runtime_map.counter_terrorist_spawns.empty()) {
                spawn = &runtime_map.counter_terrorist_spawns.front();
            }
            if (spawn != nullptr) {
                state.position = spawn->position;
                yaw_degrees = spawn->angle;
            }
        }
        weapon.reset(weapon_state);
    };
    const auto spawn_practice_bots = [&]() {
        practice_bots.clear();
        practice_bot_kills = 0;
        const float yaw_rad = yaw_degrees * (kPi / 180.0f);
        const Vec3 forward{std::cos(yaw_rad), std::sin(yaw_rad), 0.0f};
        const Vec3 right{forward.y, -forward.x, 0.0f};
        for (int i = 0; i < 5; ++i) {
            PracticeBot bot;
            const float row = static_cast<float>(i / 5);
            const float spread = (static_cast<float>(i % 5) - 2.0f) * 36.0f;
            bot.position = state.position + forward * (110.0f + row * 45.0f) + right * spread;
            bot.spawn = bot.position;
            bot.phase = static_cast<float>(i) * 1.37f;
            bot.yaw = yaw_degrees + 180.0f;
            practice_bots.push_back(bot);
        }
    };
    const auto start_local = [&](bool bots) {
        if (network) {
            network->close();
            network.reset();
        }
        practice_mode = bots;
        main_menu_open = false;
        settings_open = false;
        console_open = false;
        buy_menu_open = false;
        reset_local_player();
        if (bots) {
            spawn_practice_bots();
        } else {
            practice_bots.clear();
        }
    };
    const auto start_network = [&](const std::string& address, std::string& error_out) {
        if (network) {
            network->close();
            network.reset();
        }
        network = std::make_unique<net::NetworkClient>(rules, world, parse_endpoint(address),
                                                       rules.fixed_dt);
        network->set_player_name(player_name);
        if (!network->open(error_out)) {
            network.reset();
            return false;
        }
        logged_welcome = false;
        previous_alive.clear();
        previous_names.clear();
        kill_feed.clear();
        practice_mode = false;
        practice_bots.clear();
        buy_menu_open = false;
        main_menu_open = false;
        return true;
    };

    double accumulator = 0.0;
    double last_time = now_seconds();
    double title_timer = 0.0;
    int frames_since_title = 0;
    int title_ticks = 0;
    float smoothed_fps = 0.0f;
    uint64_t sim_tick = 0;
    bool jump_pending = false;
    MovementStep debug_step;
    FrameStats frame_stats;

    log::info("Client started. Simulation rate: {:.0f} Hz.", 1.0 / rules.fixed_dt);

    bool running = true;
    console.set_config_path(config_path.string());
    console.register_default_commands();
    console.print("Open-Strike console. Type help, cvarlist or find <text>.", ConsoleColor::info);
    console.print("Development mode: sv_cheats defaults to 1.", ConsoleColor::info);

    console.register_cvar(
        "sensitivity", std::format("{:.2f}", mouse_sensitivity), "CS2 sensitivity multiplier",
        CvarFlags::archive, [&](std::string_view value) {
            mouse_sensitivity = std::clamp(
                static_cast<float>(std::atof(std::string{value}.c_str())), 0.0001f, 8.0f);
        });
    console.register_cvar(
        "m_yaw", std::format("{:.3f}", mouse_yaw),
        "Horizontal degrees per count before sensitivity", CvarFlags::archive,
        [&](std::string_view value) {
            mouse_yaw =
                std::clamp(static_cast<float>(std::atof(std::string{value}.c_str())), 0.001f, 1.0f);
        });
    console.register_cvar(
        "m_pitch", std::format("{:.3f}", mouse_pitch),
        "Vertical degrees per count before sensitivity", CvarFlags::archive,
        [&](std::string_view value) {
            mouse_pitch =
                std::clamp(static_cast<float>(std::atof(std::string{value}.c_str())), 0.001f, 1.0f);
        });
    console.register_cvar("dpi", std::to_string(mouse_dpi), "Mouse DPI (info only)",
                          CvarFlags::archive, [&](std::string_view value) {
                              mouse_dpi =
                                  std::clamp(std::atoi(std::string{value}.c_str()), 100, 32000);
                          });
    console.register_cvar("mouse_inverty", "0", "Invert vertical mouse look", CvarFlags::archive);
    console.register_cvar("sensitivity_y_scale", "1.0", "Vertical sensitivity multiplier",
                          CvarFlags::archive);
    console.register_cvar("m_rawinput", "1", "Raw relative mouse input (always on)");
    console.register_cvar("m_customaccel", "0", "Mouse acceleration (always off)");

    console.register_cvar("fov", "90", "Horizontal world FOV", CvarFlags::archive);
    console.register_cvar("viewmodel_fov", "60", "Viewmodel FOV (60-68)", CvarFlags::archive);
    console.register_cvar("viewmodel_offset_x", "1", "Viewmodel horizontal offset",
                          CvarFlags::archive);
    console.register_cvar("viewmodel_offset_y", "1", "Viewmodel depth offset", CvarFlags::archive);
    console.register_cvar("viewmodel_offset_z", "-1", "Viewmodel vertical offset",
                          CvarFlags::archive);
    console.register_cvar("viewmodel_rot_x", "0", "Viewmodel X rotation", CvarFlags::archive);
    console.register_cvar("viewmodel_rot_y", "0", "Viewmodel Y rotation", CvarFlags::archive);
    console.register_cvar("viewmodel_rot_z", "0", "Viewmodel Z rotation", CvarFlags::archive);
    console.register_cvar("viewmodel_scale", "1.0", "Viewmodel scale", CvarFlags::archive);
    console.register_cvar("cl_prefer_lefthanded", "0", "Prefer left-handed viewmodel",
                          CvarFlags::archive);
    console.register_cvar("cl_righthand", "1", "CS:GO-style right-hand viewmodel",
                          CvarFlags::archive);
    console.register_cvar("r_drawviewmodel", "1", "Draw the first-person viewmodel",
                          CvarFlags::archive);
    console.register_cvar("r_drawhitboxes", "0", "Draw remote-player hitboxes", CvarFlags::archive);
    console.register_cvar("cl_bob", "1", "Enable viewmodel bob", CvarFlags::archive);
    console.register_cvar("cl_bobcycle", "0.98", "Viewmodel bob cycle", CvarFlags::archive);
    console.register_cvar("cl_bobup", "0.5", "Viewmodel bob up fraction", CvarFlags::archive);
    console.register_cvar("cl_bobamt_vert", "0.25", "Vertical bob amount", CvarFlags::archive);
    console.register_cvar("cl_bobamt_lat", "0.4", "Lateral bob amount", CvarFlags::archive);
    console.register_cvar("cl_bob_lower_amt", "21", "Viewmodel lowering when moving",
                          CvarFlags::archive);
    console.register_cvar("viewmodel_presetpos", "1", "Viewmodel preset (1 Desktop, 2 Classic)",
                          CvarFlags::archive);
    console.register_cvar("fps_max", "400", "Frame limit (0 = uncapped, max 1000)",
                          CvarFlags::archive | CvarFlags::not_connected, {},
                          CvarRange{true, 0.0f, true, 1000.0f});
    console.register_cvar("fps_max_ui", "200", "Menu/UI frame limit (0 = uncapped, max 1000)",
                          CvarFlags::archive, {}, CvarRange{true, 0.0f, true, 1000.0f});
    console.register_cvar("vsync", "0", "Vertical sync", CvarFlags::archive);
    console.register_cvar("r_anti_aliasing", "1",
                          "0 none, 1 CMAA2, 2 2x MSAA, 3 4x MSAA, 4 8x MSAA", CvarFlags::archive);
    console.register_cvar("r_shadow_quality", "3", "0 low, 1 medium, 2 high, 3 ultra",
                          CvarFlags::archive);
    console.register_cvar("r_dynamic_shadows", "2", "0 off, 1 sun only, 2 all", CvarFlags::archive);
    console.register_cvar("r_shadows", "1", "Directional shadow enable", CvarFlags::archive);
    console.register_cvar("r_sun_intensity", "1.15", "Sun intensity", CvarFlags::archive);
    console.register_cvar("r_sun_azimuth", "-128", "Sun azimuth degrees", CvarFlags::archive);
    console.register_cvar("r_sun_elevation", "55", "Sun elevation degrees", CvarFlags::archive);
    console.register_cvar("r_shadow_softness", "1.25", "Shadow PCF softness", CvarFlags::archive);
    console.register_cvar("r_shadow_strength", "0.72", "Shadow strength", CvarFlags::archive);
    console.register_cvar("r_model_texture_detail", "2", "0 low, 1 medium, 2 high",
                          CvarFlags::archive);
    console.register_cvar("r_texture_filtering", "4", "0 bilinear .. 6 anisotropic 16x",
                          CvarFlags::archive);
    console.register_cvar("r_shader_detail", "2", "0 low, 1 medium, 2 high", CvarFlags::archive);
    console.register_cvar("r_particle_detail", "2", "0 low, 1 medium, 2 high", CvarFlags::archive);
    console.register_cvar("r_ambient_occlusion", "0", "0 off, 1 low, 2 medium, 3 high",
                          CvarFlags::archive);
    console.register_cvar("r_hdr", "1", "0 performance, 1 quality", CvarFlags::archive);
    console.register_cvar("r_fsr", "0", "0 off, 1 quality, 2 balanced, 3 performance",
                          CvarFlags::archive);
    console.register_cvar("r_reflex", "1", "0 off, 1 on, 2 on + boost", CvarFlags::archive);
    console.register_cvar("r_boost_player_contrast", "1", "Boost player contrast",
                          CvarFlags::archive);
    console.register_cvar("volume", "1.0", "Master volume (no audio assets installed)",
                          CvarFlags::archive);
    console.register_cvar("snd_mute", "0", "Mute all audio", CvarFlags::archive);
    console.register_cvar("snd_musicvolume", "1.0", "Music volume", CvarFlags::archive);
    console.register_cvar("voice_modenable", "1", "Voice chat enabled", CvarFlags::archive);
    console.register_cvar("net_graph", "0", "Network graph (stored setting)", CvarFlags::archive);
    console.register_cvar("cl_crosshairsize", "5", "Legacy CS:GO crosshair size",
                          CvarFlags::hidden);
    console.register_cvar("cl_crosshaircolor", "1", "Legacy CS:GO crosshair colour",
                          CvarFlags::hidden);
    console.register_cvar("cl_crosshairgap", "0", "Legacy CS:GO crosshair gap", CvarFlags::hidden);
    console.register_cvar("cl_crosshairthickness", "0.5", "Legacy CS:GO crosshair thickness",
                          CvarFlags::hidden);
    console.register_cvar("cl_crosshair_length", "5", "CS2 crosshair length", CvarFlags::archive);
    console.register_cvar("cl_crosshair_gap", "0", "CS2 crosshair gap", CvarFlags::archive);
    console.register_cvar("cl_crosshair_thickness", "0.5", "CS2 crosshair thickness",
                          CvarFlags::archive);
    console.register_cvar("hud_scaling", "1.0", "HUD scale", CvarFlags::archive, {},
                          CvarRange{true, 0.5f, true, 1.5f});
    console.register_cvar("r_drawtracers_firstperson", "1", "Draw first-person tracers",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairstyle", "4", "Crosshair style", CvarFlags::archive);
    console.register_cvar("cl_crosshair_t", "0", "T-style crosshair (hide top bar)",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairdot", "0", "Crosshair centre dot", CvarFlags::archive);
    console.register_cvar("cl_crosshair_drawoutline", "1", "Crosshair outline", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor_r", "80", "Crosshair red", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor_g", "255", "Crosshair green", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor_b", "120", "Crosshair blue", CvarFlags::archive);
    console.register_cvar("cl_crosshaircolor_a", "230", "Crosshair alpha", CvarFlags::archive);
    console.register_cvar("cl_crosshairoutline_r", "0", "Crosshair outline red",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairoutline_g", "0", "Crosshair outline green",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairoutline_b", "0", "Crosshair outline blue",
                          CvarFlags::archive);
    console.register_cvar("cl_crosshairoutline_a", "180", "Crosshair outline alpha",
                          CvarFlags::archive);
    console.register_cvar("safezonex", "1.0", "HUD horizontal safe zone", CvarFlags::archive, {},
                          CvarRange{true, 0.5f, true, 1.0f});
    console.register_cvar("safezoney", "1.0", "HUD vertical safe zone", CvarFlags::archive, {},
                          CvarRange{true, 0.5f, true, 1.0f});
    console.register_cvar("cl_radar_scale", "1.0", "Radar scale", CvarFlags::archive);
    console.register_cvar("cl_radar_always_centered", "1", "Centre radar on player",
                          CvarFlags::archive);
    console.register_cvar("cl_autowepswitch", "0", "Auto-switch to picked-up weapons",
                          CvarFlags::archive);
    console.register_cvar("cl_use_opens_buy_menu", "1", "E opens the buy menu", CvarFlags::archive);
    console.register_cvar("cl_teamid_overhead_always", "0", "Always show team IDs",
                          CvarFlags::archive);

    const auto add_cvar = [&](std::string name, std::string value, std::string help,
                              CvarFlags flags = CvarFlags::archive) {
        console.register_cvar(std::move(name), std::move(value), std::move(help), flags);
    };
    add_cvar("sv_gravity", "800", "World gravity", CvarFlags::cheat);
    add_cvar("sv_maxspeed", "320", "Maximum run speed", CvarFlags::cheat);
    add_cvar("sv_accelerate", "5.5", "Ground acceleration", CvarFlags::cheat);
    add_cvar("sv_friction", "5.2", "Ground friction", CvarFlags::cheat);
    add_cvar("sv_infinite_ammo", "0", "Infinite ammunition", CvarFlags::cheat);
    add_cvar("sv_showimpacts", "0", "Show bullet impacts", CvarFlags::cheat);
    add_cvar("sv_showlagcompensation", "0", "Show lag-compensation boxes", CvarFlags::cheat);
    add_cvar("sv_grenade_trajectory", "0", "Show grenade trajectories", CvarFlags::cheat);
    add_cvar("host_timescale", "1.0", "Simulation timescale", CvarFlags::cheat);
    add_cvar("mp_freezetime", "15", "Freeze time in seconds");
    add_cvar("mp_roundtime", "1.92", "Round time in minutes");
    add_cvar("mp_buytime", "20", "Buy time in seconds");
    add_cvar("mp_startmoney", "800", "Starting money");
    add_cvar("mp_maxrounds", "24", "Maximum regulation rounds");
    add_cvar("mp_halftime", "1", "Enable halftime");
    add_cvar("mp_overtime_enable", "1", "Enable overtime");
    add_cvar("mp_overtime_maxrounds", "6", "Overtime rounds");
    add_cvar("mp_overtime_startmoney", "10000", "Overtime starting money");
    add_cvar("mp_winlimit", "0", "Win limit (0 = disabled)");
    add_cvar("mp_timelimit", "0", "Time limit in minutes (0 = disabled)");

    const auto open_console = [&]() {
        console_open = true;
        console_focus = true;
        console_scroll_to_bottom = true;
        settings_open = false;
        buy_menu_open = false;
        platform.set_relative_mouse(false);
    };
    const auto close_console = [&]() {
        console_open = false;
        console_focus = false;
        platform.set_relative_mouse(true);
    };
    console.register_command("showconsole", "Open the developer console",
                             [&](Console&, const std::vector<std::string>&) { open_console(); });
    console.register_command("hideconsole", "Close the developer console",
                             [&](Console&, const std::vector<std::string>&) { close_console(); });
    console.register_command("toggleconsole", "Toggle the developer console",
                             [&](Console&, const std::vector<std::string>&) {
                                 if (console_open) {
                                     close_console();
                                 } else {
                                     open_console();
                                 }
                             });

    console.register_command("quit", "Exit the game",
                             [&](Console& c, const std::vector<std::string>&) {
                                 c.print("Quitting.");
                                 running = false;
                             });
    console.register_command("disconnect", "Disconnect from the current server",
                             [&](Console& c, const std::vector<std::string>&) {
                                 if (network) {
                                     network->close();
                                     network.reset();
                                     c.print("Disconnected.");
                                 } else {
                                     c.print("Not connected.");
                                 }
                             });
    console.register_command(
        "status", "Show local/server status", [&](Console& c, const std::vector<std::string>&) {
            c.print(std::format("map: {}", has_map ? runtime_map.name : "none"));
            c.print(std::format(
                "player: {}  hp: {:.0f}  sens: {:.2f}  m_yaw: {:.3f}  m_pitch: {:.3f}",
                network ? network->player_id() : 0, network ? network->health() : 100.0f,
                mouse_sensitivity, mouse_yaw, mouse_pitch));
            c.print(std::format("display: {}x{}  sv_cheats: {}", settings_width, settings_height,
                                console.cheats_enabled() ? 1 : 0));
            if (network) {
                c.print(std::format("server: {}  snapshots: {}  phase: {}  alive: {}",
                                    network->server().to_string(), network->snapshots_received(),
                                    network->round_phase(), network->alive() ? "yes" : "no"));
                c.print(std::format("users: {}", network->latest_players().size()));
            }
        });
    console.register_command(
        "users", "List connected players", [&](Console& c, const std::vector<std::string>&) {
            if (!network) {
                c.print("Not connected.");
                return;
            }
            for (const net::PlayerSnapshot& player : network->latest_players()) {
                c.print(std::format("#{} {:<24} {} K{} D{} {}ms {}", player.player_id, player.name,
                                    player.team == 1.0 ? "T" : "CT", player.kills, player.deaths,
                                    player.ping_ms, player.alive ? "alive" : "dead"));
            }
        });
    console.register_command("cmdlist", "List console commands",
                             [&](Console& c, const std::vector<std::string>&) {
                                 for (const auto& [name, command] : c.commands()) {
                                     c.print(name + " - " + command.help);
                                 }
                             });
    console.register_command(
        "connect", "Connect to a server: connect IP:PORT",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 2) {
                c.print("usage: connect <ip:port>");
            } else {
                c.print("In-session connect is not wired yet; launch with --connect " + args[1]);
            }
        });
    console.register_command(
        "map", "Load a map: map <path>", [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 2) {
                c.print("usage: map <path>");
            } else {
                c.print("In-session map change is not wired yet; launch with --map " + args[1]);
            }
        });
    console.register_command(
        "mat_setvideomode",
        "mat_setvideomode <width> <height> <0 windowed|1 fullscreen|2 borderless>",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 4) {
                c.print("usage: mat_setvideomode <width> <height> <mode>");
                return;
            }
            const int width = std::clamp(std::atoi(args[1].c_str()), 320, 7680);
            const int height = std::clamp(std::atoi(args[2].c_str()), 240, 4320);
            const int mode = std::atoi(args[3].c_str());
            current_display_mode = mode == 0   ? DisplayMode::windowed
                                   : mode == 1 ? DisplayMode::fullscreen
                                               : DisplayMode::fullscreen_windowed;
            settings_width = width;
            settings_height = height;
            std::string display_error;
            if (!platform.set_display_mode(current_display_mode, width, height, settings_refresh_hz,
                                           display_error)) {
                c.print("Display change failed: " + display_error);
            } else {
                c.print(std::format("Display {}x{} mode {}", width, height, mode));
            }
        });
    const auto list_bindings = [&platform](Console& c) {
        for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
            const auto action = static_cast<InputAction>(i);
            const int scancode = platform.binding(action);
            if (action == InputAction::fire && scancode < 0) {
                c.print("+attack = Mouse1 (fixed)");
                continue;
            }
            c.print(std::format("{} = {}", input_action_config_name(action),
                                platform.scancode_display_name(scancode)));
        }
    };
    console.register_command(
        "key_listboundkeys", "List the active key bindings",
        [&](Console& c, const std::vector<std::string>&) { list_bindings(c); });
    console.register_command(
        "bind", "Bind a key to a Source-style action: bind <key> <action>",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() == 1) {
                list_bindings(c);
                return;
            }
            if (args.size() == 2) {
                const int scancode = platform.scancode_from_name(args[1]);
                if (scancode < 0) {
                    c.print("Unknown key: " + args[1]);
                    return;
                }
                for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
                    const auto action = static_cast<InputAction>(i);
                    if (platform.binding(action) == scancode) {
                        c.print(std::format("{} = {}", args[1], input_action_config_name(action)));
                        return;
                    }
                }
                c.print(args[1] + " = Unbound");
                return;
            }
            const int scancode = platform.scancode_from_name(args[1]);
            if (scancode < 0) {
                c.print("Unknown key: " + args[1]);
                return;
            }
            std::string command = args[2];
            for (std::size_t i = 3; i < args.size(); ++i) {
                command.push_back(' ');
                command += args[i];
            }
            const std::optional<InputAction> action = input_action_from_config_name(command);
            if (!action.has_value()) {
                c.print("Unsupported bind action: " + command);
                c.print("Try +forward, +back, +moveleft, +moveright, +jump, +duck, +speed, "
                        "+attack, +reload, +use, +buy, +scoreboard or toggleconsole.");
                return;
            }
            platform.set_binding(*action, scancode);
        });
    console.register_command("unbind", "Unbind a key: unbind <key>",
                             [&](Console& c, const std::vector<std::string>& args) {
                                 if (args.size() < 2) {
                                     c.print("usage: unbind <key>");
                                     return;
                                 }
                                 const int scancode = platform.scancode_from_name(args[1]);
                                 if (scancode < 0) {
                                     c.print("Unknown key: " + args[1]);
                                     return;
                                 }
                                 platform.unbind(scancode);
                             });
    console.register_command(
        "unbindall", "Unbind every key",
        [&](Console&, const std::vector<std::string>&) { platform.clear_bindings(); });
    console.register_command(
        "binddefaults", "Bind all keys to their default values",
        [&](Console&, const std::vector<std::string>&) { platform.reset_bindings(); });
    console.register_command(
        "key_findbinding", "Find the key bound to an action",
        [&](Console& c, const std::vector<std::string>& args) {
            if (args.size() < 2) {
                c.print("usage: key_findbinding <action>");
                return;
            }
            const std::optional<InputAction> action = input_action_from_config_name(args[1]);
            if (!action.has_value()) {
                c.print("Unknown action: " + args[1]);
                return;
            }
            c.print(std::format("{} = {}", input_action_config_name(*action),
                                platform.scancode_display_name(platform.binding(*action))));
        });
    console.set_config_writer([&platform]() {
        std::string text = "unbindall\n";
        for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
            const auto action = static_cast<InputAction>(i);
            const int scancode = platform.binding(action);
            if (scancode < 0) {
                continue;
            }
            text += std::format("bind \"{}\" \"{}\"\n", platform.scancode_name(scancode),
                                input_action_config_name(action));
        }
        return text;
    });

    console.register_command("switchhands", "Toggle left/right viewmodel hand",
                             [&](Console& c, const std::vector<std::string>&) {
                                 const bool left = !c.get_bool("cl_prefer_lefthanded");
                                 (void)c.set_cvar("cl_prefer_lefthanded", left ? "1" : "0");
                                 c.print(left ? "Left-handed viewmodel."
                                              : "Right-handed viewmodel.");
                             });
    console.register_command("switchhandsleft", "Force left-handed viewmodel",
                             [&](Console& c, const std::vector<std::string>&) {
                                 (void)c.set_cvar("cl_prefer_lefthanded", "1");
                                 c.print("Left-handed viewmodel.");
                             });
    console.register_command("switchhandsright", "Force right-handed viewmodel",
                             [&](Console& c, const std::vector<std::string>&) {
                                 (void)c.set_cvar("cl_prefer_lefthanded", "0");
                                 c.print("Right-handed viewmodel.");
                             });

    std::string config_error;
    if (!console.exec_file(load_config_path.string(), config_error, true) &&
        !config_error.empty()) {
        log::warn("Config load failed: {}", config_error);
    }
    std::string autoexec_error;
    if (!console.exec_file(autoexec_path.string(), autoexec_error, true) &&
        !autoexec_error.empty()) {
        log::warn("Autoexec load failed: {}", autoexec_error);
    }
    const auto migrate_crosshair = [&](std::string_view legacy, std::string_view current,
                                       std::string_view default_value) {
        if (console.get_cvar(current) == default_value) {
            const std::string legacy_value = console.get_cvar(legacy);
            if (!legacy_value.empty() && legacy_value != default_value) {
                (void)console.set_cvar(current, legacy_value, true);
            }
        }
    };
    migrate_crosshair("cl_crosshairsize", "cl_crosshair_length", "5");
    migrate_crosshair("cl_crosshairgap", "cl_crosshair_gap", "0");
    migrate_crosshair("cl_crosshairthickness", "cl_crosshair_thickness", "0.5");
    for (const std::string& command : startup_commands) {
        console.print("] " + command, ConsoleColor::command);
        (void)console.execute(command);
    }

    int frame_count = 0;
    double next_frame_time = now_seconds();
    while (running) {
        const bool ui_frame = settings_open || console_open || main_menu_open;
        const float fps_limit = ui_frame ? console.get_float("fps_max_ui", 200.0f)
                                         : console.get_float("fps_max", 400.0f);
        const double frame_start = now_seconds();
        if (fps_limit > 0.0f) {
            const double target = 1.0 / std::clamp(fps_limit, 1.0f, 1000.0f);
            constexpr double kSpinSeconds = 0.00015;
            const double sleep_until = next_frame_time - kSpinSeconds;
            if (sleep_until > frame_start) {
                SDL_DelayPrecise(
                    static_cast<Uint64>((sleep_until - frame_start) * 1'000'000'000.0));
            }
            while (now_seconds() < next_frame_time) {
                std::this_thread::yield();
            }
            next_frame_time += target;
            const double after_sleep = now_seconds();
            if (next_frame_time < after_sleep) {
                next_frame_time = after_sleep;
            }
        } else {
            next_frame_time = frame_start;
        }
        InputFrame frame;
        if (!platform.poll(frame)) {
            break;
        }
        if (frame.console.pressed) {
            console_open = !console_open;
            console_focus = console_open;
            console_scroll_to_bottom = console_open;
            if (console_open) {
                settings_open = false;
                buy_menu_open = false;
            }
        }
        if (frame.quit) {
            if (console_open) {
                console_open = false;
            } else {
                settings_open = !settings_open;
                if (settings_open) {
                    console_open = false;
                    buy_menu_open = false;
                }
            }
            console_focus = console_open;
        }
        platform.set_relative_mouse(!(settings_open || console_open || main_menu_open));
        platform.set_text_input(console_open || main_menu_open);
        if (settings_open || console_open || main_menu_open) {
            frame = InputFrame{};
        }
        const float yaw_start = yaw_degrees;
        const LookDelta look = look_delta_from_mouse(frame.mouse_dx, frame.mouse_dy,
                                                     mouse_sensitivity, mouse_yaw, mouse_pitch);
        const float pitch_scale = console.get_float("sensitivity_y_scale", 1.0f);
        const float pitch_delta =
            console.get_bool("mouse_inverty") ? -look.pitch_degrees : look.pitch_degrees;
        yaw_degrees += look.yaw_degrees;
        pitch_degrees = clamp(pitch_degrees + pitch_delta * pitch_scale, -89.0f, 89.0f);
        jump_pending = jump_pending || frame.jump.pressed;

        const double now = now_seconds();
        const double raw_frame_time = now - last_time;
        last_time = now;
        frame_stats.add(raw_frame_time * 1000.0);
        double frame_time = std::min(raw_frame_time, kMaxFrameTime);
        accumulator += frame_time;

        const float yaw_end = yaw_degrees;
        const int pending_ticks = static_cast<int>(accumulator / rules.fixed_dt);
        int tick_in_frame = 0;
        while (accumulator >= rules.fixed_dt) {
            const float yaw_alpha = pending_ticks > 0 ? static_cast<float>(tick_in_frame + 1) /
                                                            static_cast<float>(pending_ticks)
                                                      : 1.0f;
            const float wish_yaw = yaw_start + (yaw_end - yaw_start) * yaw_alpha;
            MovementInput input;
            input.wish_dir = wish_dir_from_input(frame, wish_yaw);
            input.jump = frame.jump.down || jump_pending;
            input.crouch = frame.crouch.down;
            input.walk = frame.walk.down;

            if (network && (network->round_phase() != 2 || !network->alive())) {
                // Freeze time / round end / dead: do not predict movement.
                input = MovementInput{};
            }

            if (network) {
                const net::InputCommand command = network->send_input(input, wish_yaw, now);
                last_client_tick = command.client_tick;
                state = network->predicted_state();
                debug_step.stuck = false;
                debug_step.ground_normal =
                    state.grounded ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 0.0f, 0.0f};
            } else {
                const MovementStep step = movement.step(state, input, world);
                state = step.state;
                debug_step = step;
            }

            jump_pending = false;
            ++tick_in_frame;
            accumulator -= rules.fixed_dt;
            ++sim_tick;
            ++title_ticks;
        }

        if (network) {
            network->receive(now);
            console.set_connected(network->welcome_received());
            state = network->predicted_state();
            const auto players = network->latest_players();
            std::unordered_map<uint32_t, std::string> current_names;
            for (const net::PlayerSnapshot& player : players) {
                current_names[player.player_id] = player.name;
            }
            for (const net::PlayerSnapshot& player : players) {
                const auto previous = previous_alive.find(player.player_id);
                if (previous != previous_alive.end() && previous->second && !player.alive) {
                    std::string killer = "World";
                    if (player.last_killer_id != 0) {
                        const auto current = current_names.find(player.last_killer_id);
                        if (current != current_names.end()) {
                            killer = current->second;
                        } else {
                            const auto old = previous_names.find(player.last_killer_id);
                            if (old != previous_names.end()) {
                                killer = old->second;
                            }
                        }
                    }
                    kill_feed.push_back({killer, player.name, now + 6.0});
                }
                previous_alive[player.player_id] = player.alive;
                previous_names[player.player_id] = player.name;
            }
            kill_feed.erase(std::remove_if(kill_feed.begin(), kill_feed.end(),
                                           [now](const KillFeedDisplay& entry) {
                                               return entry.expires <= now;
                                           }),
                            kill_feed.end());
            while (kill_feed.size() > 6) {
                kill_feed.erase(kill_feed.begin());
            }
            if (!logged_welcome && network->welcome_received()) {
                log::info("Server assigned player {} ({}, hp {:.0f})", network->player_id(),
                          network->team() == 1 ? "T" : "CT", network->health());
                logged_welcome = true;
            }

            if (frame.use.pressed) {
                if (network->team() == 1) {
                    (void)network->send_plant(state.position);
                } else if (network->team() == 2) {
                    (void)network->send_defuse();
                }
            }
            if (frame.buy.pressed) {
                buy_menu_open = !buy_menu_open;
            }
            if (buy_menu_open && frame.buy_rifle.pressed) {
                (void)network->send_buy(0); // rifle
            }
            if (buy_menu_open && frame.buy_armor.pressed) {
                (void)network->send_buy(1); // armor
            }
            if (frame.reload.pressed) {
                (void)network->send_reload();
            }
        }

        if (!network && practice_mode && !main_menu_open) {
            for (PracticeBot& bot : practice_bots) {
                if (!bot.alive) {
                    if (now >= bot.respawn_at) {
                        bot.alive = true;
                        bot.health = 100.0f;
                        bot.position = bot.spawn;
                    }
                    continue;
                }
                bot.phase += static_cast<float>(frame_time) * 1.4f;
                bot.position = bot.spawn + Vec3{std::sin(bot.phase) * 28.0f,
                                                std::cos(bot.phase * 0.73f) * 18.0f, 0.0f};
                bot.yaw = 180.0f + std::sin(bot.phase * 0.41f) * 25.0f;
            }
        }
        combat_world.targets.clear();
        if (!network && practice_mode) {
            for (std::size_t i = 0; i < practice_bots.size(); ++i) {
                const PracticeBot& bot = practice_bots[i];
                if (!bot.alive) {
                    continue;
                }
                CombatTarget target;
                target.id = 1000u + static_cast<uint32_t>(i);
                target.health = bot.health;
                target.armor = 0.0f;
                target.alive = true;
                target.hitboxes = make_player_hitboxes(bot.position, 0.0f);
                combat_world.targets.push_back(std::move(target));
            }
        } else {
            combat_world.targets.push_back(make_local_target());
        }

        // Weapon state, reload and hitscan firing.
        weapon.tick(weapon_state, now);
        if (frame.reload.pressed) {
            (void)weapon.start_reload(weapon_state, now);
        }
        if (!buy_menu_open && frame.fire.down) {
            const float yaw_rad = yaw_degrees * (kPi / 180.0f);
            const float pitch_rad = pitch_degrees * (kPi / 180.0f);
            const float cp = std::cos(pitch_rad);

            FireContext fire;
            fire.origin = state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)};
            fire.direction = {cp * std::cos(yaw_rad), cp * std::sin(yaw_rad), std::sin(pitch_rad)};
            fire.horizontal_speed = length_2d(state.velocity);
            fire.grounded = state.grounded;
            fire.crouched = state.ducking > 0.5f;
            fire.rng_seed =
                static_cast<uint64_t>(now * 1000.0) ^ (sim_tick * 0x9E3779B97F4A7C15ULL);

            bool shot_fired = false;
            ShotEvent shot;
            if (weapon.try_fire(weapon_state, now, fire, shot)) {
                shot_fired = true;
                if (network) {
                    // Server-authoritative hit registration with lag compensation.
                    if (last_client_tick > 0) {
                        network->send_shot(fire.origin, fire.direction, last_client_tick);
                    }
                    last_shot_status = "sent";
                } else {
                    const ResolvedShot hit = resolve_shot(shot, weapon.def(), combat_world);
                    if (hit.hit_target) {
                        last_shot_status =
                            std::format("{} {:.0f}", hit_group_name(hit.group), hit.damage);
                        log::debug("Hit {} with {} for {:.1f} (walls {})", hit.target_id,
                                   hit_group_name(hit.group), hit.damage, hit.walls_penetrated);
                        if (hit.target_id >= 1000) {
                            const std::size_t bot_index =
                                static_cast<std::size_t>(hit.target_id - 1000);
                            if (bot_index < practice_bots.size()) {
                                PracticeBot& bot = practice_bots[bot_index];
                                bot.health -= hit.damage;
                                if (bot.health <= 0.0f) {
                                    bot.alive = false;
                                    bot.respawn_at = now + 2.5;
                                    ++practice_bot_kills;
                                }
                            }
                        }
                    } else {
                        last_shot_status = "miss";
                    }
                }
            }
            if (shot_fired) {
                Vec3 effect_end = fire.origin + fire.direction * 3000.0f;
                Vec3 effect_normal{0.0f, 0.0f, 1.0f};
                float nearest = 3000.0f;
                for (const Aabb& box : world.boxes()) {
                    const RayHit wall_hit = ray_vs_aabb(fire.origin, fire.direction, nearest, box);
                    if (wall_hit.hit && wall_hit.t_enter < nearest) {
                        nearest = wall_hit.t_enter;
                        effect_normal = wall_hit.normal;
                    }
                }
                effect_end = fire.origin + fire.direction * nearest;
                if (console.get_bool("r_drawtracers_firstperson", true)) {
                    tracers.push_back(
                        {fire.origin + fire.direction * 24.0f, effect_end, 0.10f, 0.10f});
                }
                std::uint32_t spark_seed = static_cast<std::uint32_t>(sim_tick * 747796405u) ^
                                           static_cast<std::uint32_t>(tracers.size() * 2891336453u);
                for (int i = 0; i < 8; ++i) {
                    spark_seed = spark_seed * 1664525u + 1013904223u;
                    const float rand_a = static_cast<float>(spark_seed >> 8u) / 16777216.0f - 0.5f;
                    spark_seed = spark_seed * 1664525u + 1013904223u;
                    const float rand_b = static_cast<float>(spark_seed >> 8u) / 16777216.0f - 0.5f;
                    Particle spark;
                    spark.position = effect_end;
                    spark.velocity =
                        effect_normal * (90.0f + std::abs(rand_a) * 160.0f) +
                        Vec3{rand_a * 180.0f, rand_b * 180.0f, std::abs(rand_b) * 120.0f};
                    spark.color = {1.0f, 0.62f - std::abs(rand_a) * 0.2f, 0.18f};
                    spark.life = 0.25f + std::abs(rand_b) * 0.25f;
                    spark.max_life = spark.life;
                    spark.size = 1.2f + std::abs(rand_a) * 1.8f;
                    particles.push_back(spark);
                }
            }
        }

        RenderCamera camera;
        camera.position = state.position + Vec3{0.0f, 0.0f, movement.eye_height(state)};
        camera.yaw_degrees = yaw_degrees;
        camera.pitch_degrees = pitch_degrees;
        camera.fov_degrees = std::clamp(console.get_float("fov", 90.0f), 60.0f, 120.0f);
        renderer.set_camera(camera);

        RenderSun sun;
        const float azimuth = console.get_float("r_sun_azimuth", -128.0f) * (kPi / 180.0f);
        const float elevation = console.get_float("r_sun_elevation", 55.0f) * (kPi / 180.0f);
        sun.direction = {std::cos(elevation) * std::cos(azimuth),
                         std::cos(elevation) * std::sin(azimuth), std::sin(elevation)};
        sun.intensity = std::clamp(console.get_float("r_sun_intensity", 1.15f), 0.0f, 4.0f);
        sun.shadow_softness =
            std::clamp(console.get_float("r_shadow_softness", 1.25f), 0.25f, 6.0f);
        sun.shadow_strength = std::clamp(console.get_float("r_shadow_strength", 0.72f), 0.0f, 1.0f);
        sun.shadows_enabled =
            console.get_bool("r_shadows", true) && console.get_int("r_dynamic_shadows", 2) > 0;
        renderer.set_scene_visible(!main_menu_open);
        renderer.set_sun(sun);
        renderer.set_shadow_quality(console.get_int("r_shadow_quality", 3));
        const int aa_mode = console.get_int("r_anti_aliasing", 2);
        renderer.set_msaa_samples(aa_mode == 0 ? 1 : (aa_mode == 1 ? 2 : (aa_mode == 2 ? 4 : 8)));
        renderer.set_vsync(console.get_bool("vsync"));
        RenderViewmodel viewmodel_render;
        const bool left_handed =
            console.get_bool("cl_prefer_lefthanded") || !console.get_bool("cl_righthand", true);
        const float offset_x =
            std::clamp(console.get_float("viewmodel_offset_x", 1.0f), -2.0f, 2.5f);
        const float offset_y =
            std::clamp(console.get_float("viewmodel_offset_y", 1.0f), -2.0f, 2.0f);
        const float offset_z =
            std::clamp(console.get_float("viewmodel_offset_z", -1.0f), -2.0f, 2.0f);
        viewmodel_render.fov_degrees =
            std::clamp(console.get_float("viewmodel_fov", 60.0f), 60.0f, 68.0f);
        viewmodel_render.mirrored = left_handed;
        viewmodel_render.position =
            left_handed ? Vec3{-7.0f - offset_x, -7.0f + offset_z, -16.0f - offset_y}
                        : Vec3{7.0f + offset_x, -7.0f + offset_z, -16.0f - offset_y};
        viewmodel_render.rotation_degrees = {console.get_float("viewmodel_rot_x", 0.0f),
                                             console.get_float("viewmodel_rot_y", 0.0f),
                                             console.get_float("viewmodel_rot_z", 0.0f)};
        viewmodel_render.scale = std::clamp(console.get_float("viewmodel_scale", 1.0f), 0.1f, 4.0f);

        if (console.get_bool("cl_bob", true) && frame_time > 0.0) {
            const float bob_cycle = std::max(console.get_float("cl_bobcycle", 0.98f), 0.1f);
            const float bob_up = std::clamp(console.get_float("cl_bobup", 0.5f), 0.05f, 0.95f);
            const float bob_vert_amt = console.get_float("cl_bobamt_vert", 0.25f);
            const float bob_lat_amt = console.get_float("cl_bobamt_lat", 0.4f);
            const float lower_amt = console.get_float("cl_bob_lower_amt", 21.0f);

            const float dt = static_cast<float>(frame_time);
            float bob_speed = std::clamp(length_2d(state.velocity), 0.0f, 320.0f);
            const float max_delta = std::max(0.0f, dt * 620.0f);
            bob_speed = std::clamp(bob_speed, viewmodel_bob.last_speed - max_delta,
                                   viewmodel_bob.last_speed + max_delta);
            bob_speed = std::clamp(bob_speed, 0.0f, 320.0f);
            viewmodel_bob.last_speed = bob_speed;
            const float speed_offset = bob_speed / 320.0f;
            viewmodel_bob.time += dt * speed_offset;

            const float cycle_time = (((1000.0f - 150.0f) / 3.5f) * 0.001f) * bob_cycle * 1.25f;
            auto bob_wave = [&](float divisor) {
                float cycle =
                    std::fmod(viewmodel_bob.time, cycle_time * divisor) / (cycle_time * divisor);
                if (cycle < bob_up) {
                    return kPi * cycle / bob_up;
                }
                return kPi + kPi * (cycle - bob_up) / (1.0f - bob_up);
            };
            const float bob_scale = state.grounded ? 0.00625f : 0.00125f;
            float vertical = bob_speed * (bob_scale * bob_vert_amt);
            vertical = vertical * 0.3f + vertical * 0.7f * std::sin(bob_wave(1.0f));
            vertical = std::clamp(vertical - lower_amt * bob_speed * 0.001f, -8.0f, 4.0f);
            float lateral = bob_speed * (bob_scale * bob_lat_amt);
            lateral = lateral * 0.3f + lateral * 0.7f * std::sin(bob_wave(2.0f));
            lateral = std::clamp(lateral, -7.0f, 4.0f);
            viewmodel_bob.vertical = vertical;
            viewmodel_bob.lateral = lateral;

            viewmodel_render.position.x += lateral * 0.2f;
            viewmodel_render.position.y += vertical * 0.1f;
            viewmodel_render.position.z -= vertical * 0.4f;
        }

        renderer.set_viewmodel(viewmodel_render);
        renderer.set_viewmodel_visible(console.get_bool("r_drawviewmodel", true) &&
                                       !main_menu_open);
        for (Tracer& tracer : tracers) {
            tracer.life -= static_cast<float>(frame_time);
        }
        tracers.erase(std::remove_if(tracers.begin(), tracers.end(),
                                     [](const Tracer& tracer) { return tracer.life <= 0.0f; }),
                      tracers.end());
        for (Particle& particle : particles) {
            particle.life -= static_cast<float>(frame_time);
            particle.position += particle.velocity * static_cast<float>(frame_time);
            particle.velocity.z -= 500.0f * static_cast<float>(frame_time);
        }
        particles.erase(
            std::remove_if(particles.begin(), particles.end(),
                           [](const Particle& particle) { return particle.life <= 0.0f; }),
            particles.end());

        const float camera_yaw = camera.yaw_degrees * (kPi / 180.0f);
        const float camera_pitch = camera.pitch_degrees * (kPi / 180.0f);
        const Vec3 camera_forward{std::cos(camera_pitch) * std::cos(camera_yaw),
                                  std::cos(camera_pitch) * std::sin(camera_yaw),
                                  std::sin(camera_pitch)};
        const Vec3 camera_right = normalized(cross(camera_forward, {0.0f, 0.0f, 1.0f}));
        const Vec3 camera_up = normalized(cross(camera_right, camera_forward));
        RenderMesh effect_mesh;
        for (const Tracer& tracer : tracers) {
            append_tracer(effect_mesh, tracer, camera_forward, camera_right, camera_up);
        }
        for (const Particle& particle : particles) {
            const float fade =
                std::clamp(particle.life / std::max(particle.max_life, 0.001f), 0.0f, 1.0f);
            append_effect_quad(effect_mesh, particle.position, camera_right, camera_up,
                               particle.color * fade, particle.size * (0.5f + fade * 0.5f));
        }
        std::vector<RenderSkinnedPlayer> remote_players;
        if (network && network->clock_synced()) {
            const double render_time = network->estimated_server_time(now);
            const bool draw_hitboxes = console.get_bool("r_drawhitboxes", false);
            for (const net::PlayerSnapshot& player : network->latest_players()) {
                if (player.player_id == network->player_id() || !player.alive) {
                    continue;
                }
                const net::InterpolatedPlayer interpolated =
                    network->interpolator().interpolate_player(player.player_id, render_time);
                if (!interpolated.valid) {
                    continue;
                }
                const Vec3 tint = player.team == 1   ? Vec3{0.95f, 0.55f, 0.15f}
                                  : player.team == 2 ? Vec3{0.20f, 0.55f, 1.0f}
                                                     : Vec3{0.7f, 0.7f, 0.7f};
                RemoteAnimation& animation = remote_anims[player.player_id];
                maps::AnimationContext animation_context;
                animation_context.horizontal_speed = length_2d(interpolated.velocity);
                animation_context.vertical_speed = interpolated.velocity.z;
                animation_context.ducking = interpolated.ducking;
                animation_context.grounded = interpolated.grounded;
                animation.machine.update(animation_context, static_cast<float>(frame_time));
                const bool wants_run =
                    animation.machine.state() == maps::AnimationState::run ||
                    animation.machine.state() == maps::AnimationState::crouch_walk;
                const float target_run_weight = wants_run ? 1.0f : 0.0f;
                animation.run_weight += (target_run_weight - animation.run_weight) *
                                        std::min(1.0f, static_cast<float>(frame_time) * 12.0f);
                const float run_weight = std::clamp(animation.run_weight, 0.0f, 1.0f);
                const auto idle_palette = maps::sample_skin_palette(
                    remote_player_asset, remote_idle_clip, static_cast<float>(now));
                const auto run_palette = maps::sample_skin_palette(
                    remote_player_asset, remote_run_clip, static_cast<float>(now));
                RenderSkinnedPlayer render_player;
                render_player.position = interpolated.position;
                render_player.yaw_degrees = interpolated.yaw_degrees;
                render_player.tint = tint;
                render_player.joints =
                    maps::blend_skin_palettes(idle_palette, run_palette, run_weight);
                const int socket_index = maps::find_joint(remote_player_asset, "weapon_socket");
                if (socket_index >= 0) {
                    const int socket_clip = run_weight > 0.5f ? remote_run_clip : remote_idle_clip;
                    const auto socket_world = maps::sample_bone_world_matrices(
                        remote_player_asset, socket_clip, static_cast<float>(now));
                    if (socket_index < static_cast<int>(socket_world.size())) {
                        glm::mat4 player_model =
                            glm::translate(glm::mat4(1.0f), glm::vec3{interpolated.position.x,
                                                                      interpolated.position.y,
                                                                      interpolated.position.z});
                        player_model =
                            glm::rotate(player_model, glm::radians(interpolated.yaw_degrees),
                                        glm::vec3{0.0f, 0.0f, 1.0f});
                        const glm::mat4 socket =
                            matrix_from_array(socket_world[static_cast<std::size_t>(socket_index)]);
                        const glm::mat4 weapon_local =
                            glm::translate(glm::mat4(1.0f), glm::vec3{10.0f, 0.0f, 0.0f});
                        render_player.weapon_transform =
                            array_from_matrix(player_model * socket * weapon_local);
                        render_player.weapon_slot = player.weapon_slot == 1 ? 1 : 2;
                    }
                }
                remote_players.push_back(std::move(render_player));

                if (draw_hitboxes) {
                    const HitboxSet hitboxes =
                        make_player_hitboxes(interpolated.position, interpolated.ducking);
                    constexpr std::array<Vec3, static_cast<std::size_t>(HitGroup::count)> colors{{
                        {1.0f, 0.20f, 0.18f},
                        {1.0f, 0.82f, 0.22f},
                        {1.0f, 0.48f, 0.16f},
                        {0.30f, 0.95f, 0.42f},
                    }};
                    for (std::size_t group = 0; group < colors.size(); ++group) {
                        append_effect_wire_box(effect_mesh, hitboxes.boxes[group], colors[group],
                                               camera_forward, camera_right);
                    }
                }
            }
        }
        if (!network && practice_mode && !main_menu_open) {
            for (const PracticeBot& bot : practice_bots) {
                if (!bot.alive) {
                    continue;
                }
                RenderSkinnedPlayer render_player;
                render_player.position = bot.position;
                render_player.yaw_degrees = bot.yaw;
                render_player.tint = {0.95f, 0.38f, 0.25f};
                render_player.joints = maps::sample_skin_palette(
                    remote_player_asset, remote_idle_clip, static_cast<float>(now));
                remote_players.push_back(std::move(render_player));
            }
        }
        renderer.set_skinned_players(remote_players);
        renderer.set_effect_mesh(effect_mesh);

        if (renderer.ui_available() && renderer.begin_ui_frame()) {
            ui::HudState hud;
            if (network) {
                hud.networked = true;
                hud.health = static_cast<int>(network->health());
                hud.armor = static_cast<int>(network->armor());
                hud.ammo = network->ammo();
                hud.reserve = network->reserve();
                hud.money = network->money();
                hud.round_phase = network->round_phase();
                hud.round_number = network->round_number();
                hud.score_t = network->score_terrorists();
                hud.score_ct = network->score_counter_terrorists();
                hud.alive_t = network->alive_terrorists();
                hud.alive_ct = network->alive_counter_terrorists();
                hud.phase_time_left = network->phase_time_left();
                hud.bomb_planted = network->bomb().planted;
                hud.bomb_timer = network->bomb().timer;
                hud.team = network->team();
                hud.alive = network->alive();
                hud.weapon_slot = network->weapon_slot();
                hud.reloading = network->reloading();
                hud.show_scoreboard = frame.scoreboard.down;
                for (const net::PlayerSnapshot& player : network->latest_players()) {
                    ui::ScoreboardPlayer row;
                    row.name = player.name;
                    row.team = player.team;
                    row.kills = player.kills;
                    row.deaths = player.deaths;
                    row.ping_ms = player.ping_ms;
                    row.money = player.money;
                    row.alive = player.alive;
                    row.local = player.player_id == network->player_id();
                    hud.scoreboard.push_back(std::move(row));
                }
                std::sort(hud.scoreboard.begin(), hud.scoreboard.end(),
                          [](const ui::ScoreboardPlayer& a, const ui::ScoreboardPlayer& b) {
                              if (a.team != b.team) {
                                  return a.team < b.team;
                              }
                              if (a.kills != b.kills) {
                                  return a.kills > b.kills;
                              }
                              return a.name < b.name;
                          });
                for (const KillFeedDisplay& entry : kill_feed) {
                    hud.kill_feed.push_back({entry.killer, entry.victim});
                }
            } else {
                hud.health = 100;
                hud.armor = 0;
                hud.ammo = weapon_state.ammo_in_mag;
                hud.reserve = weapon_state.reserve_ammo;
                hud.money = 800;
                hud.team = 0;
                hud.alive = true;
                hud.weapon_slot = 1;
                hud.reloading = weapon_state.reloading;
            }
            hud.buy_menu_open = buy_menu_open;
            hud.safezone_x = console.get_float("safezonex", 1.0f);
            hud.safezone_y = console.get_float("safezoney", 1.0f);
            hud.hud_scale = console.get_float("hud_scaling", 1.0f);
            hud.crosshair.style = console.get_int("cl_crosshairstyle", 2);
            hud.crosshair.size = console.get_float("cl_crosshair_length", 5.0f);
            hud.crosshair.gap = console.get_float("cl_crosshair_gap", 0.0f);
            hud.crosshair.thickness = console.get_float("cl_crosshair_thickness", 0.5f);
            hud.crosshair.t_style = console.get_bool("cl_crosshair_t");
            hud.crosshair.dot = console.get_bool("cl_crosshairdot");
            hud.crosshair.outline = console.get_bool("cl_crosshair_drawoutline", true);
            hud.crosshair.red = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshaircolor_r", 80), 0, 255));
            hud.crosshair.green = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshaircolor_g", 255), 0, 255));
            hud.crosshair.blue = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshaircolor_b", 120), 0, 255));
            hud.crosshair.alpha = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshaircolor_a", 230), 0, 255));
            hud.crosshair.outline_red = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_r", 0), 0, 255));
            hud.crosshair.outline_green = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_g", 0), 0, 255));
            hud.crosshair.outline_blue = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_b", 0), 0, 255));
            hud.crosshair.outline_alpha = static_cast<uint8_t>(
                std::clamp(console.get_int("cl_crosshairoutline_a", 180), 0, 255));
            hud.crosshair.dynamic_spread =
                weapon_state.current_spread * 4.0f +
                (state.grounded ? 0.0f : std::min(length_2d(state.velocity) * 0.03f, 12.0f));
            if (!settings_open && !console_open && !main_menu_open) {
                ui::draw_hud(hud);
            }

            if (main_menu_open) {
                const ImVec2 display_size = ImGui::GetIO().DisplaySize;
                constexpr float outer = 16.0f;
                constexpr float gap = 16.0f;
                constexpr float body_top = 80.0f;
                const float left_width = std::clamp(display_size.x * 0.27f, 300.0f, 460.0f);
                const float right_width = std::clamp(display_size.x * 0.25f, 280.0f, 420.0f);
                const float left_x = outer;
                const float center_x = left_x + left_width + gap;
                const float right_x = display_size.x - outer - right_width;
                const float center_width = settings_open
                                               ? std::max(0.0f, display_size.x - outer - center_x)
                                               : std::max(0.0f, right_x - gap - center_x);
                const float body_height = std::max(0.0f, display_size.y - body_top - outer);
                const float delta_time = std::min(ImGui::GetIO().DeltaTime, 0.05f);
                if (menu_page_last != menu_page) {
                    menu_page_last = menu_page;
                    menu_page_alpha = 0.0f;
                    menu_page_slide = 18.0f;
                }
                menu_page_alpha = std::min(1.0f, menu_page_alpha + delta_time * 8.0f);
                menu_page_slide *= std::exp(-delta_time * 20.0f);

                draw_home_background(display_size);
                ImGui::SetNextWindowSize(display_size, ImGuiCond_Always);
                ImGui::SetNextWindowPos({0.0f, 0.0f}, ImGuiCond_Always);
                push_console_style();
                ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.035f, 0.043f, 0.055f, 0.82f});
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{1.0f, 1.0f, 1.0f, 0.07f});
                ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0.08f, 0.095f, 0.115f, 0.90f});
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.12f, 0.145f, 0.175f, 1.0f});
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.18f, 0.215f, 0.255f, 1.0f});
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.24f, 0.29f, 0.34f, 1.0f});
                ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4{1.0f, 1.0f, 1.0f, 0.08f});
                ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImVec4{0.55f, 0.60f, 0.66f, 1.0f});
                ImGui::Begin("##home", nullptr,
                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground);

                ImGui::SetCursorPos({16.0f, 16.0f});
                ImGui::SetWindowFontScale(1.55f);
                ImGui::TextUnformatted("OPEN-STRIKE");
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::SetWindowFontScale(0.85f);
                ImGui::TextDisabled("ALPHA");
                ImGui::SetWindowFontScale(1.0f);
                ImGui::SetCursorPos({230.0f, 15.0f});
                ImGui::SetWindowFontScale(1.35f);
                const auto nav_button = [&](const char* label, bool selected, int page) {
                    const float width = ImGui::CalcTextSize(label).x + 12.0f;
                    ImGui::PushStyleColor(ImGuiCol_Text, selected
                                                             ? kCs2SelectedNavColor
                                                             : ImVec4{0.92f, 0.94f, 0.96f, 1.0f});
                    if (ImGui::Selectable(label, false, 0, ImVec2{width, 34.0f})) {
                        menu_page = page;
                        menu_status.clear();
                        settings_open = false;
                    }
                    ImGui::PopStyleColor();
                    if (selected) {
                        const ImVec2 item_min = ImGui::GetItemRectMin();
                        const ImVec2 item_max = ImGui::GetItemRectMax();
                        ImGui::GetWindowDrawList()->AddRectFilled(
                            {item_min.x, item_max.y - 2.0f}, {item_max.x, item_max.y},
                            IM_COL32(130, 216, 255, 255), 1.0f);
                    }
                };
                ImGui::PushStyleColor(ImGuiCol_Header, ImVec4{0.0f, 0.0f, 0.0f, 0.0f});
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4{1.0f, 1.0f, 1.0f, 0.04f});
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4{0.51f, 0.847f, 1.0f, 0.10f});
                nav_button("PLAY", menu_page != 4, 0);
                ImGui::SameLine(0.0f, 18.0f);
                nav_button("PRACTICE", menu_page == 4, 4);
                ImGui::SameLine(0.0f, 18.0f);
                const bool settings_selected = settings_open;
                ImGui::PushStyleColor(ImGuiCol_Text, settings_selected ? kCs2SelectedNavColor
                                                                       : kCs2MutedTextColor);
                if (ImGui::Selectable("SETTINGS", false, 0,
                                      ImVec2{ImGui::CalcTextSize("SETTINGS").x + 12.0f, 34.0f})) {
                    settings_open = !settings_open;
                }
                ImGui::PopStyleColor();
                if (settings_selected) {
                    const ImVec2 item_min = ImGui::GetItemRectMin();
                    const ImVec2 item_max = ImGui::GetItemRectMax();
                    ImGui::GetWindowDrawList()->AddRectFilled({item_min.x, item_max.y - 2.0f},
                                                              {item_max.x, item_max.y},
                                                              IM_COL32(130, 216, 255, 255), 1.0f);
                }
                ImGui::SetWindowFontScale(1.0f);

                const float status_x = std::max(560.0f, display_size.x - 90.0f);
                ImGui::SetCursorPos({status_x, 20.0f});
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0.92f, 0.94f, 0.96f, 1.0f});
                if (ImGui::Selectable("QUIT", false, 0,
                                      ImVec2{ImGui::CalcTextSize("QUIT").x + 12.0f, 34.0f})) {
                    running = false;
                }
                ImGui::PopStyleColor();
                ImGui::PopStyleColor(3);

                ImGui::SetCursorPos({left_x, body_top});
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20.0f, 20.0f});
                ImGui::BeginChild("##home_modes", {left_width, body_height}, true);
                ImGui::SetWindowFontScale(1.5f);
                ImGui::TextColored(kCs2SelectedNavColor, "PLAY");
                ImGui::SetWindowFontScale(1.0f);
                ImGui::PushStyleColor(ImGuiCol_Text, kCs2MutedTextColor);
                ImGui::TextWrapped("Choose a mode to play.");
                ImGui::PopStyleColor();
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                if (home_mode_card("CASUAL", "Warmup with practice bots", menu_page == 0, 0)) {
                    menu_page = 0;
                    menu_status.clear();
                    settings_open = false;
                }
                if (home_mode_card("MATCHMAKING", "Direct connect", menu_page == 1, 1)) {
                    menu_page = 1;
                    menu_status.clear();
                    settings_open = false;
                }
                if (home_mode_card("SCRIMS", "5v5 server or bot match", menu_page == 2, 2)) {
                    menu_page = 2;
                    menu_status.clear();
                    settings_open = false;
                }
                if (home_mode_card("MODES", "Surf, KZ and combat", menu_page == 3, 3)) {
                    menu_page = 3;
                    menu_status.clear();
                    settings_open = false;
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();

                ImGui::SetCursorPos({center_x, body_top});
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {28.0f, 24.0f});
                ImGui::BeginChild("##home_content", {center_width, body_height}, true);
                ImGui::PushStyleVar(ImGuiStyleVar_Alpha, menu_page_alpha);
                ImGui::SetCursorPosX(28.0f + menu_page_slide);
                const char* page_title = menu_page == 0   ? "CASUAL"
                                         : menu_page == 1 ? "MATCHMAKING"
                                         : menu_page == 2 ? "SCRIMS"
                                         : menu_page == 3 ? "MODES"
                                                          : "PRACTICE";
                ImGui::TextDisabled("OPEN-STRIKE / PLAY");
                ImGui::SetWindowFontScale(2.0f);
                ImGui::TextColored(kCs2SelectedNavColor, "%s", page_title);
                ImGui::SetWindowFontScale(1.0f);
                ImGui::Separator();
                ImGui::SetWindowFontScale(1.15f);
                if (menu_page == 0) {
                    ImGui::TextWrapped("Warm up with practice bots.");
                    ImGui::Spacing();
                    if (primary_button("START CASUAL", {-1.0f, 46.0f})) {
                        start_local(true);
                    }
                } else if (menu_page == 1) {
                    ImGui::TextWrapped("Connect directly to a community server running the "
                                       "Open-Strike dedicated server.");
                    ImGui::Spacing();
                    ImGui::TextDisabled("SERVER ADDRESS");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::InputText("##matchmaking_address", menu_address, sizeof(menu_address));
                    if (primary_button("CONNECT", {-1.0f, 46.0f})) {
                        std::string connect_error;
                        if (start_network(menu_address, connect_error)) {
                            menu_status.clear();
                        } else {
                            menu_status = connect_error;
                        }
                    }
                } else if (menu_page == 2) {
                    ImGui::TextWrapped("Direct-connect 5v5 scrims, or host a bot scrim "
                                       "for practice.");
                    ImGui::Spacing();
                    ImGui::TextDisabled("SERVER ADDRESS");
                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::InputText("##scrim_address", menu_address, sizeof(menu_address));
                    if (primary_button("CONNECT TO SCRIM", {-1.0f, 46.0f})) {
                        std::string connect_error;
                        if (start_network(menu_address, connect_error)) {
                            menu_status.clear();
                        } else {
                            menu_status = connect_error;
                        }
                    }
                    if (ImGui::Button("HOST 5V5 BOT SCRIM", {-1.0f, 42.0f})) {
                        start_local(true);
                    }
                } else if (menu_page == 3) {
                    ImGui::TextWrapped("Surf and KZ use the same movement core.");
                    ImGui::BeginDisabled();
                    ImGui::Button("SURF (NO MAPS INSTALLED)", {-1.0f, 42.0f});
                    ImGui::Button("KZ (NO MAPS INSTALLED)", {-1.0f, 42.0f});
                    ImGui::EndDisabled();
                    if (primary_button("START COMBAT", {-1.0f, 46.0f})) {
                        start_local(false);
                    }
                } else {
                    ImGui::TextWrapped("Warm up with practice bots. Bots strafe and respawn; "
                                       "use this range to test weapons, crosshair and telemetry.");
                    ImGui::Spacing();
                    if (primary_button("START PRACTICE", {-1.0f, 46.0f})) {
                        start_local(true);
                    }
                }
                ImGui::SetWindowFontScale(1.0f);
                if (!menu_status.empty()) {
                    ImGui::Spacing();
                    ImGui::TextColored({0.98f, 0.45f, 0.35f, 1.0f}, "%s", menu_status.c_str());
                }
                ImGui::PopStyleVar();
                ImGui::EndChild();
                ImGui::PopStyleVar();

                if (!settings_open) {
                    ImGui::SetCursorPos({right_x, body_top});
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
                    ImGui::BeginChild("##home_sidebar", {right_width, body_height}, false);
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {16.0f, 16.0f});
                    ImGui::BeginChild("##profile_card", {0.0f, 140.0f}, true);
                    ImGui::TextDisabled("PROFILE");
                    ImGui::SameLine(ImGui::GetWindowWidth() - 84.0f);
                    ImGui::TextColored(kCs2SelectedNavColor, "READY");
                    ImGui::Separator();
                    ImGui::SetWindowFontScale(1.6f);
                    ImGui::TextUnformatted(player_name.empty() ? "PLAYER" : player_name.c_str());
                    ImGui::SetWindowFontScale(1.0f);
                    ImGui::TextDisabled("Level 1  |  0 XP");
                    ImGui::EndChild();

                    ImGui::Dummy({0.0f, 10.0f});
                    ImGui::BeginChild("##party_card", {0.0f, 142.0f}, true);
                    ImGui::TextDisabled("PARTY");
                    ImGui::SameLine(ImGui::GetWindowWidth() - 72.0f);
                    ImGui::TextColored(kCs2SelectedNavColor, "1 / 5");
                    ImGui::Separator();
                    ImGui::TextUnformatted("YOU");
                    ImGui::Spacing();
                    ImGui::PushStyleColor(ImGuiCol_Text, kCs2MutedTextColor);
                    ImGui::TextWrapped("Invite friends from the Open-Strike client.");
                    ImGui::PopStyleColor();
                    ImGui::EndChild();

                    ImGui::Dummy({0.0f, 10.0f});
                    ImGui::BeginChild("##session_card", {0.0f, 0.0f}, true);
                    ImGui::TextDisabled("SESSION");
                    ImGui::Separator();
                    if (ImGui::BeginTable("##session_stats", 2,
                                          ImGuiTableFlags_SizingStretchProp)) {
                        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch,
                                                0.6f);
                        ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch,
                                                0.4f);
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("MODE");
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(page_title);
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("MAP");
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted("de_foundry");
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("BOTS");
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(menu_page == 1 ? "0" : "5");
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("BUILD");
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted("ALPHA");
                        ImGui::EndTable();
                    }
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::PushStyleColor(ImGuiCol_Text, kCs2MutedTextColor);
                    ImGui::TextWrapped("Official matchmaking, server browser and match summary are "
                                       "not implemented yet.");
                    ImGui::PopStyleColor();
                    ImGui::EndChild();
                    ImGui::PopStyleVar();
                    ImGui::EndChild();
                    ImGui::PopStyleVar();
                }
                ImGui::End();
                ImGui::PopStyleVar(4);
                ImGui::PopStyleColor(8);
                pop_console_style();
            }

            if (settings_open) {
                const bool inline_settings = main_menu_open;
                const ImVec2 display_size = ImGui::GetIO().DisplaySize;
                constexpr float outer = 16.0f;
                constexpr float panel_gap = 16.0f;
                constexpr float body_top = 80.0f;
                const float left_width = std::clamp(display_size.x * 0.27f, 300.0f, 460.0f);
                const float right_width = std::clamp(display_size.x * 0.25f, 280.0f, 420.0f);
                const float center_x = outer + left_width + panel_gap;
                const float right_x = display_size.x - outer - right_width;
                const float panel_right = inline_settings ? display_size.x - outer : right_x;
                const float center_width = std::max(0.0f, panel_right - panel_gap - center_x);
                const float body_height = std::max(0.0f, display_size.y - body_top - outer);
                if (inline_settings) {
                    push_console_style();
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
                    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
                    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {28.0f, 24.0f});
                    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.035f, 0.043f, 0.055f, 0.98f});
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.035f, 0.043f, 0.055f, 0.98f});
                    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{1.0f, 1.0f, 1.0f, 0.07f});
                    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0.08f, 0.095f, 0.115f, 0.90f});
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.12f, 0.145f, 0.175f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                          ImVec4{0.18f, 0.215f, 0.255f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.24f, 0.29f, 0.34f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4{1.0f, 1.0f, 1.0f, 0.08f});
                    ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImVec4{0.55f, 0.60f, 0.66f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4{0.51f, 0.847f, 1.0f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4{0.51f, 0.847f, 1.0f, 0.85f});
                    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,
                                          ImVec4{0.63f, 0.90f, 1.0f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4{0.07f, 0.08f, 0.10f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4{0.51f, 0.847f, 1.0f, 0.18f});
                    ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4{0.51f, 0.847f, 1.0f, 0.16f});
                    ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline,
                                          ImVec4{0.51f, 0.847f, 1.0f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4{0.04f, 0.05f, 0.06f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected,
                                          ImVec4{0.51f, 0.847f, 1.0f, 0.10f});
                    ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline,
                                          ImVec4{0.51f, 0.847f, 1.0f, 0.80f});
                    ImGui::SetNextWindowPos({center_x, body_top}, ImGuiCond_Always);
                    ImGui::SetNextWindowSize({center_width, body_height}, ImGuiCond_Always);
                    ImGui::Begin("##inline_settings", nullptr,
                                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);
                } else {
                    ImGui::SetNextWindowSize({620.0f, 620.0f}, ImGuiCond_FirstUseEver);
                    ImGui::SetNextWindowPos({display_size.x * 0.5f, display_size.y * 0.5f},
                                            ImGuiCond_FirstUseEver, ImVec2{0.5f, 0.5f});
                    ImGui::Begin("Settings", &settings_open, ImGuiWindowFlags_NoCollapse);
                }

                const float settings_window_width = ImGui::GetContentRegionAvail().x;
                const float rail_width = std::clamp(settings_window_width * 0.24f, 160.0f, 220.0f);
                constexpr float footer_height = 54.0f;

                ImGui::SetWindowFontScale(1.7f);
                ImGui::TextColored(kCs2SelectedNavColor, "SETTINGS");
                ImGui::SetWindowFontScale(1.0f);
                ImGui::TextDisabled("Display, audio, gameplay and input");
                ImGui::Separator();
                ImGui::Spacing();

                const float settings_body_height =
                    std::max(120.0f, ImGui::GetContentRegionAvail().y - footer_height);

                const auto section = [](const char* title) {
                    ImGui::Spacing();
                    ImGui::TextDisabled("%s", title);
                    ImGui::Separator();
                };
                const auto start_table = [](const char* id) {
                    if (!ImGui::BeginTable(id, 2,
                                           ImGuiTableFlags_RowBg |
                                               ImGuiTableFlags_SizingStretchProp |
                                               ImGuiTableFlags_NoBordersInBody)) {
                        return false;
                    }
                    ImGui::TableSetupColumn("##setting", ImGuiTableColumnFlags_WidthStretch, 0.62f);
                    ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 0.38f);
                    return true;
                };
                const auto row = [](const char* label, const char* description, auto&& control) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(label);
                    if (description != nullptr && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", description);
                    }
                    ImGui::TableNextColumn();
                    control();
                    if (description != nullptr && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", description);
                    }
                };
                const auto bool_row = [&](const char* label, const char* description,
                                          const char* cvar) {
                    row(label, description, [&] {
                        const bool value = console.get_bool(cvar);
                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                                             ImGui::GetContentRegionAvail().x - 44.0f);
                        const bool next = settings_toggle(label, value);
                        if (next != value) {
                            (void)console.set_cvar(cvar, next ? "1" : "0");
                        }
                    });
                };
                const auto combo_row = [&](const char* label, const char* description,
                                           const char* cvar, int value, const char* const* items,
                                           int count) {
                    row(label, description, [&, value] {
                        int selected = value;
                        const std::string id = std::string{"##"} + label;
                        ImGui::SetNextItemWidth(-1.0f);
                        if (ImGui::Combo(id.c_str(), &selected, items, count)) {
                            (void)console.set_cvar(cvar, std::to_string(selected));
                        }
                    });
                };
                const auto float_row = [&](const char* label, const char* description,
                                           const char* cvar, float value, float minimum,
                                           float maximum, int precision, ImGuiSliderFlags flags) {
                    row(label, description, [&, value, precision, flags] {
                        float current = value;
                        const std::string id = std::string{"##"} + label;
                        const std::string display_format = std::format("%.{}f", precision);
                        ImGui::SetNextItemWidth(-1.0f);
                        if (ImGui::SliderFloat(id.c_str(), &current, minimum, maximum,
                                               display_format.c_str(), flags)) {
                            (void)console.set_cvar(cvar,
                                                   std::format("{:.{}f}", current, precision));
                        }
                    });
                };
                const auto int_row = [&](const char* label, const char* description,
                                         const char* cvar, int value, int minimum, int maximum,
                                         int step) {
                    row(label, description, [&, value] {
                        int current = value;
                        const std::string id = std::string{"##"} + label;
                        ImGui::SetNextItemWidth(-1.0f);
                        if (ImGui::InputInt(id.c_str(), &current, step, step * 4)) {
                            current = std::clamp(current, minimum, maximum);
                            (void)console.set_cvar(cvar, std::to_string(current));
                        }
                    });
                };

                std::vector<DisplayResolution> unique_resolutions;
                for (const DisplayResolution& resolution : resolutions) {
                    const bool exists =
                        std::any_of(unique_resolutions.begin(), unique_resolutions.end(),
                                    [&](const DisplayResolution& existing) {
                                        return existing.width == resolution.width &&
                                               existing.height == resolution.height;
                                    });
                    if (!exists) {
                        unique_resolutions.push_back(resolution);
                    }
                }
                std::vector<int> refresh_rates;
                for (const DisplayResolution& resolution : resolutions) {
                    if (resolution.width != settings_width ||
                        resolution.height != settings_height || resolution.refresh_hz <= 0) {
                        continue;
                    }
                    if (std::find(refresh_rates.begin(), refresh_rates.end(),
                                  resolution.refresh_hz) == refresh_rates.end()) {
                        refresh_rates.push_back(resolution.refresh_hz);
                    }
                }
                std::sort(refresh_rates.begin(), refresh_rates.end(),
                          [](int a, int b) { return a > b; });

                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
                ImGui::BeginChild("##settings_rail", {rail_width, settings_body_height}, false);
                ImGui::TextDisabled("CATEGORIES");
                ImGui::Spacing();
                if (settings_category_button(0, "Video", settings_category == 0)) {
                    settings_category = 0;
                    settings_feedback.clear();
                }
                if (settings_category_button(1, "Advanced", settings_category == 1)) {
                    settings_category = 1;
                    settings_feedback.clear();
                }
                if (settings_category_button(2, "Audio", settings_category == 2)) {
                    settings_category = 2;
                    settings_feedback.clear();
                }
                if (settings_category_button(3, "Crosshair", settings_category == 3)) {
                    settings_category = 3;
                    settings_feedback.clear();
                }
                if (settings_category_button(4, "Input", settings_category == 4)) {
                    settings_category = 4;
                    settings_feedback.clear();
                }
                ImGui::EndChild();

                ImGui::SameLine(0.0f, 18.0f);
                ImGui::BeginChild("##settings_body", {0.0f, settings_body_height}, false);
                const char* category_title = settings_category == 0   ? "VIDEO"
                                             : settings_category == 1 ? "ADVANCED"
                                             : settings_category == 2 ? "AUDIO"
                                             : settings_category == 3 ? "CROSSHAIR"
                                                                      : "INPUT";
                const char* category_description =
                    settings_category == 0   ? "Display mode, resolution and frame pacing."
                    : settings_category == 1 ? "Quality, lighting and graphics features."
                    : settings_category == 2 ? "Output and voice settings."
                    : settings_category == 3 ? "Crosshair style, colour and outline."
                                             : "Mouse, sensitivity and key bindings.";
                ImGui::SetWindowFontScale(1.45f);
                ImGui::TextColored(kCs2SelectedNavColor, "%s", category_title);
                ImGui::SetWindowFontScale(1.0f);
                ImGui::TextDisabled("%s", category_description);
                ImGui::Spacing();
                ImGui::Separator();

                if (settings_category == 0) {
                    section("DISPLAY");
                    if (start_table("##display_table")) {
                        row("Window Mode", "Choose how the game fills the display.", [&] {
                            int mode = static_cast<int>(current_display_mode);
                            static constexpr const char* modes[] = {"Windowed", "Fullscreen",
                                                                    "Borderless"};
                            ImGui::SetNextItemWidth(-1.0f);
                            if (ImGui::Combo("##window_mode", &mode, modes,
                                             static_cast<int>(std::size(modes)))) {
                                current_display_mode = static_cast<DisplayMode>(mode);
                                settings_feedback.clear();
                            }
                        });
                        row("Resolution", "Rendering resolution. Apply Display to activate.", [&] {
                            const std::string current_label =
                                std::format("{} x {}", settings_width, settings_height);
                            ImGui::SetNextItemWidth(-1.0f);
                            if (ImGui::BeginCombo("##resolution", current_label.c_str())) {
                                for (const DisplayResolution& resolution : unique_resolutions) {
                                    const bool selected = settings_width == resolution.width &&
                                                          settings_height == resolution.height;
                                    const std::string label =
                                        std::format("{} x {}", resolution.width, resolution.height);
                                    if (ImGui::Selectable(label.c_str(), selected)) {
                                        settings_width = resolution.width;
                                        settings_height = resolution.height;
                                    }
                                    if (selected) {
                                        ImGui::SetItemDefaultFocus();
                                    }
                                }
                                ImGui::EndCombo();
                            }
                        });
                        row("Refresh Rate", "Preferred refresh rate for the resolution.", [&] {
                            const std::string current_label =
                                settings_refresh_hz == 0
                                    ? "Desktop"
                                    : std::format("{} Hz", settings_refresh_hz);
                            ImGui::SetNextItemWidth(-1.0f);
                            if (ImGui::BeginCombo("##refresh_rate", current_label.c_str())) {
                                if (ImGui::Selectable("Desktop", settings_refresh_hz == 0)) {
                                    settings_refresh_hz = 0;
                                }
                                for (int refresh_hz : refresh_rates) {
                                    const std::string label = std::format("{} Hz", refresh_hz);
                                    if (ImGui::Selectable(label.c_str(),
                                                          settings_refresh_hz == refresh_hz)) {
                                        settings_refresh_hz = refresh_hz;
                                    }
                                }
                                ImGui::EndCombo();
                            }
                        });
                        row("Apply Display",
                            "Apply the selected mode, resolution and refresh rate.", [&] {
                                if (ImGui::Button("Apply Display", {-1.0f, 32.0f})) {
                                    std::string display_error;
                                    if (!platform.set_display_mode(
                                            current_display_mode, settings_width, settings_height,
                                            settings_refresh_hz, display_error)) {
                                        log::warn("Display change failed: {}", display_error);
                                        settings_feedback = "Display change failed.";
                                    } else {
                                        settings_feedback = "Display applied.";
                                    }
                                }
                            });
                        ImGui::EndTable();
                    }

                    section("PERFORMANCE");
                    if (start_table("##performance_table")) {
                        bool_row("VSync", "Synchronize presentation with the display refresh.",
                                 "vsync");
                        const bool fps_locked = network && network->welcome_received();
                        row("FPS Limit", "Maximum rendered frames per second.", [&] {
                            ImGui::BeginDisabled(fps_locked);
                            float current = console.get_float("fps_max", 400.0f);
                            ImGui::SetNextItemWidth(-1.0f);
                            if (ImGui::SliderFloat("##fps_max", &current, 0.0f, 1000.0f, "%.0f")) {
                                (void)console.set_cvar("fps_max", std::format("{:.0f}", current));
                            }
                            ImGui::EndDisabled();
                        });
                        float_row("UI FPS Limit", "Menu and interface frame limit.", "fps_max_ui",
                                  console.get_float("fps_max_ui", 200.0f), 0.0f, 1000.0f, 0, 0);
                        ImGui::EndTable();
                    }

                    section("HUD");
                    if (start_table("##hud_table")) {
                        bool_row("FPS Counter", "Show the current frame rate.", "cl_showfps");
                        float_row("Radar Scale", "Size of the radar.", "cl_radar_scale",
                                  console.get_float("cl_radar_scale", 1.0f), 0.5f, 2.0f, 2, 0);
                        float_row("HUD Safe Zone X", "Horizontal HUD inset.", "safezonex",
                                  console.get_float("safezonex", 1.0f), 0.5f, 1.0f, 2, 0);
                        float_row("HUD Safe Zone Y", "Vertical HUD inset.", "safezoney",
                                  console.get_float("safezoney", 1.0f), 0.5f, 1.0f, 2, 0);
                        ImGui::EndTable();
                    }
                } else if (settings_category == 1) {
                    section("PRESET");
                    {
                        static constexpr const char* preset_names[] = {"Very Low", "Low", "Medium",
                                                                       "High", "Very High"};
                        static constexpr std::array<std::array<int, 13>, 5> preset_values = {{
                            {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
                            {0, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0},
                            {1, 2, 2, 1, 2, 1, 1, 0, 0, 0, 1, 1, 1},
                            {2, 3, 2, 2, 4, 2, 2, 1, 1, 0, 1, 1, 1},
                            {4, 3, 2, 2, 5, 2, 2, 3, 1, 0, 2, 1, 1},
                        }};
                        const auto preset_matches = [&](const std::array<int, 13>& values) {
                            return console.get_int("r_anti_aliasing", 1) == values[0] &&
                                   console.get_int("r_shadow_quality", 3) == values[1] &&
                                   console.get_int("r_dynamic_shadows", 2) == values[2] &&
                                   console.get_int("r_model_texture_detail", 2) == values[3] &&
                                   console.get_int("r_texture_filtering", 4) == values[4] &&
                                   console.get_int("r_shader_detail", 2) == values[5] &&
                                   console.get_int("r_particle_detail", 2) == values[6] &&
                                   console.get_int("r_ambient_occlusion", 0) == values[7] &&
                                   console.get_int("r_hdr", 1) == values[8] &&
                                   console.get_int("r_fsr", 0) == values[9] &&
                                   console.get_int("r_reflex", 1) == values[10] &&
                                   console.get_bool("r_boost_player_contrast") ==
                                       (values[11] != 0) &&
                                   console.get_bool("r_shadows") == (values[12] != 0);
                        };
                        const auto apply_preset = [&](const std::array<int, 13>& values) {
                            (void)console.set_cvar("r_anti_aliasing", std::to_string(values[0]));
                            (void)console.set_cvar("r_shadow_quality", std::to_string(values[1]));
                            (void)console.set_cvar("r_dynamic_shadows", std::to_string(values[2]));
                            (void)console.set_cvar("r_model_texture_detail",
                                                   std::to_string(values[3]));
                            (void)console.set_cvar("r_texture_filtering",
                                                   std::to_string(values[4]));
                            (void)console.set_cvar("r_shader_detail", std::to_string(values[5]));
                            (void)console.set_cvar("r_particle_detail", std::to_string(values[6]));
                            (void)console.set_cvar("r_ambient_occlusion",
                                                   std::to_string(values[7]));
                            (void)console.set_cvar("r_hdr", std::to_string(values[8]));
                            (void)console.set_cvar("r_fsr", std::to_string(values[9]));
                            (void)console.set_cvar("r_reflex", std::to_string(values[10]));
                            (void)console.set_cvar("r_boost_player_contrast",
                                                   std::to_string(values[11]));
                            (void)console.set_cvar("r_shadows", std::to_string(values[12]));
                            settings_feedback = "Graphics preset applied.";
                        };
                        const float button_spacing = ImGui::GetStyle().ItemSpacing.x;
                        const float button_width =
                            (ImGui::GetContentRegionAvail().x - button_spacing * 4.0f) / 5.0f;
                        for (int i = 0; i < 5; ++i) {
                            if (i > 0) {
                                ImGui::SameLine();
                            }
                            const bool selected = preset_matches(preset_values[i]);
                            if (selected) {
                                ImGui::PushStyleColor(ImGuiCol_Button, kCs2SelectedNavColor);
                                ImGui::PushStyleColor(ImGuiCol_Text,
                                                      ImVec4{0.02f, 0.05f, 0.08f, 1.0f});
                            }
                            if (ImGui::Button(preset_names[i], {button_width, 32.0f})) {
                                apply_preset(preset_values[i]);
                            }
                            if (selected) {
                                ImGui::PopStyleColor(2);
                            }
                        }
                    }

                    section("QUALITY");
                    if (start_table("##advanced_quality_table")) {
                        static constexpr const char* aa_modes[] = {"None", "CMAA2", "2x MSAA",
                                                                   "4x MSAA", "8x MSAA"};
                        combo_row("Anti-Aliasing", "Smooths geometric edges.", "r_anti_aliasing",
                                  console.get_int("r_anti_aliasing", 1), aa_modes,
                                  static_cast<int>(std::size(aa_modes)));
                        static constexpr const char* shadow_quality_modes[] = {"Low", "Medium",
                                                                               "High", "Ultra"};
                        combo_row("Global Shadow Quality", "Shadow resolution and filtering.",
                                  "r_shadow_quality", console.get_int("r_shadow_quality", 3),
                                  shadow_quality_modes,
                                  static_cast<int>(std::size(shadow_quality_modes)));
                        static constexpr const char* dynamic_shadow_modes[] = {"Off", "Sun Only",
                                                                               "All"};
                        combo_row("Dynamic Shadows", "Which objects cast moving shadows.",
                                  "r_dynamic_shadows", console.get_int("r_dynamic_shadows", 2),
                                  dynamic_shadow_modes,
                                  static_cast<int>(std::size(dynamic_shadow_modes)));
                        static constexpr const char* detail_modes[] = {"Low", "Medium", "High"};
                        combo_row("Model / Texture Detail", "Model and texture quality.",
                                  "r_model_texture_detail",
                                  console.get_int("r_model_texture_detail", 2), detail_modes,
                                  static_cast<int>(std::size(detail_modes)));
                        static constexpr const char* filtering_modes[] = {
                            "Bilinear",       "Trilinear",      "Anisotropic 2x",
                            "Anisotropic 4x", "Anisotropic 8x", "Anisotropic 16x"};
                        combo_row("Texture Filtering", "Texture sampling quality.",
                                  "r_texture_filtering", console.get_int("r_texture_filtering", 4),
                                  filtering_modes, static_cast<int>(std::size(filtering_modes)));
                        combo_row("Shader Detail", "Shader complexity and effects.",
                                  "r_shader_detail", console.get_int("r_shader_detail", 2),
                                  detail_modes, static_cast<int>(std::size(detail_modes)));
                        combo_row("Particle Detail", "Particle count and quality.",
                                  "r_particle_detail", console.get_int("r_particle_detail", 2),
                                  detail_modes, static_cast<int>(std::size(detail_modes)));
                        static constexpr const char* ao_modes[] = {"Off", "Low", "Medium", "High"};
                        combo_row("Ambient Occlusion", "Contact shadows in creases.",
                                  "r_ambient_occlusion", console.get_int("r_ambient_occlusion", 0),
                                  ao_modes, static_cast<int>(std::size(ao_modes)));
                        static constexpr const char* hdr_modes[] = {"Performance", "Quality"};
                        combo_row("High Dynamic Range", "HDR rendering quality.", "r_hdr",
                                  console.get_int("r_hdr", 1), hdr_modes,
                                  static_cast<int>(std::size(hdr_modes)));
                        static constexpr const char* fsr_modes[] = {"Disabled", "Quality",
                                                                    "Balanced", "Performance"};
                        combo_row("FidelityFX Super Resolution", "AMD upscaling mode.", "r_fsr",
                                  console.get_int("r_fsr", 0), fsr_modes,
                                  static_cast<int>(std::size(fsr_modes)));
                        static constexpr const char* reflex_modes[] = {"Off", "Enabled",
                                                                       "Enabled + Boost"};
                        combo_row("NVIDIA Reflex Low Latency", "Reduce input latency.", "r_reflex",
                                  console.get_int("r_reflex", 1), reflex_modes,
                                  static_cast<int>(std::size(reflex_modes)));
                        bool_row("Boost Player Contrast",
                                 "Improve player visibility against the environment.",
                                 "r_boost_player_contrast");
                        bool_row("Render Shadows", "Enable dynamic shadow rendering.", "r_shadows");
                        ImGui::EndTable();
                    }

                } else if (settings_category == 2) {
                    section("OUTPUT");
                    if (start_table("##audio_output_table")) {
                        float_row("Master Volume", "Overall game volume.", "volume",
                                  console.get_float("volume", 1.0f), 0.0f, 1.0f, 2, 0);
                        float_row("Music Volume", "Menu and match music.", "snd_musicvolume",
                                  console.get_float("snd_musicvolume", 1.0f), 0.0f, 1.0f, 2, 0);
                        bool_row("Mute All Audio", "Silence all game output.", "snd_mute");
                        ImGui::EndTable();
                    }
                    section("VOICE");
                    if (start_table("##audio_voice_table")) {
                        bool_row("Voice Chat", "Enable incoming and outgoing voice.",
                                 "voice_modenable");
                        ImGui::EndTable();
                    }
                } else if (settings_category == 3) {
                    const int crosshair_style = console.get_int("cl_crosshairstyle", 4);
                    const ImU32 crosshair_color =
                        IM_COL32(std::clamp(console.get_int("cl_crosshaircolor_r", 80), 0, 255),
                                 std::clamp(console.get_int("cl_crosshaircolor_g", 255), 0, 255),
                                 std::clamp(console.get_int("cl_crosshaircolor_b", 120), 0, 255),
                                 std::clamp(console.get_int("cl_crosshaircolor_a", 230), 0, 255));
                    const ImU32 crosshair_outline_color =
                        IM_COL32(std::clamp(console.get_int("cl_crosshairoutline_r", 0), 0, 255),
                                 std::clamp(console.get_int("cl_crosshairoutline_g", 0), 0, 255),
                                 std::clamp(console.get_int("cl_crosshairoutline_b", 0), 0, 255),
                                 std::clamp(console.get_int("cl_crosshairoutline_a", 180), 0, 255));

                    section("PREVIEW");
                    {
                        constexpr float preview_size = 220.0f;
                        ImGui::Dummy({preview_size, preview_size});
                        const ImVec2 preview_min = ImGui::GetItemRectMin();
                        const ImVec2 preview_max = ImGui::GetItemRectMax();
                        const ImVec2 preview_center{(preview_min.x + preview_max.x) * 0.5f,
                                                    (preview_min.y + preview_max.y) * 0.5f};
                        ImDrawList* draw = ImGui::GetWindowDrawList();
                        draw->AddRectFilled(preview_min, preview_max, IM_COL32(14, 17, 21, 255),
                                            8.0f);
                        draw->AddRect(preview_min, preview_max, IM_COL32(255, 255, 255, 26), 8.0f,
                                      0, 1.0f);
                        draw->AddLine({preview_min.x, preview_center.y},
                                      {preview_max.x, preview_center.y},
                                      IM_COL32(255, 255, 255, 12), 1.0f);
                        draw->AddLine({preview_center.x, preview_min.y},
                                      {preview_center.x, preview_max.y},
                                      IM_COL32(255, 255, 255, 12), 1.0f);
                        draw_crosshair_preview(draw, preview_center, 4.0f, crosshair_style,
                                               console.get_float("cl_crosshair_length", 5.0f),
                                               console.get_float("cl_crosshair_gap", 0.0f),
                                               console.get_float("cl_crosshair_thickness", 0.5f),
                                               console.get_bool("cl_crosshair_t"),
                                               console.get_bool("cl_crosshairdot"),
                                               console.get_bool("cl_crosshair_drawoutline", true),
                                               crosshair_color, crosshair_outline_color);
                    }
                    section("CROSSHAIR");
                    if (start_table("##gameplay_crosshair_table")) {
                        static constexpr const char* styles[] = {"Cross", "Dynamic Cross", "Dot",
                                                                 "Circle", "Square"};
                        static constexpr int style_values[] = {4, 2, 6, 3, 8};
                        row("Style", "Crosshair shape.", [&] {
                            int style_index = 0;
                            for (int i = 0; i < 5; ++i) {
                                if (style_values[i] == crosshair_style) {
                                    style_index = i;
                                    break;
                                }
                            }
                            ImGui::SetNextItemWidth(-1.0f);
                            if (ImGui::Combo("##crosshair_style", &style_index, styles, 5)) {
                                (void)console.set_cvar("cl_crosshairstyle",
                                                       std::to_string(style_values[style_index]));
                            }
                        });
                        float_row("Length", "Crosshair line length.", "cl_crosshair_length",
                                  console.get_float("cl_crosshair_length", 5.0f), 0.0f, 20.0f, 1,
                                  0);
                        float_row("Gap", "Space between lines.", "cl_crosshair_gap",
                                  console.get_float("cl_crosshair_gap", 0.0f), -10.0f, 20.0f, 1, 0);
                        float_row(
                            "Thickness", "Crosshair line thickness.", "cl_crosshair_thickness",
                            console.get_float("cl_crosshair_thickness", 0.5f), 0.0f, 8.0f, 1, 0);
                        bool_row("T-Style", "Hide the top crosshair line.", "cl_crosshair_t");
                        bool_row("Center Dot", "Draw a centre dot.", "cl_crosshairdot");
                        bool_row("Outline", "Draw a dark outline.", "cl_crosshair_drawoutline");
                        row("Colour", "Crosshair colour and opacity.", [&] {
                            float color[4] = {
                                static_cast<float>(console.get_int("cl_crosshaircolor_r", 80)) /
                                    255.0f,
                                static_cast<float>(console.get_int("cl_crosshaircolor_g", 255)) /
                                    255.0f,
                                static_cast<float>(console.get_int("cl_crosshaircolor_b", 120)) /
                                    255.0f,
                                static_cast<float>(console.get_int("cl_crosshaircolor_a", 230)) /
                                    255.0f};
                            ImGui::SetNextItemWidth(-1.0f);
                            if (ImGui::ColorEdit4("##crosshair_colour", color,
                                                  ImGuiColorEditFlags_NoInputs)) {
                                (void)console.set_cvar(
                                    "cl_crosshaircolor_r",
                                    std::to_string(static_cast<int>(color[0] * 255.0f)));
                                (void)console.set_cvar(
                                    "cl_crosshaircolor_g",
                                    std::to_string(static_cast<int>(color[1] * 255.0f)));
                                (void)console.set_cvar(
                                    "cl_crosshaircolor_b",
                                    std::to_string(static_cast<int>(color[2] * 255.0f)));
                                (void)console.set_cvar(
                                    "cl_crosshaircolor_a",
                                    std::to_string(static_cast<int>(color[3] * 255.0f)));
                            }
                        });
                        row("Outline Colour", "Outline colour and opacity.", [&] {
                            float color[4] = {
                                static_cast<float>(console.get_int("cl_crosshairoutline_r", 0)) /
                                    255.0f,
                                static_cast<float>(console.get_int("cl_crosshairoutline_g", 0)) /
                                    255.0f,
                                static_cast<float>(console.get_int("cl_crosshairoutline_b", 0)) /
                                    255.0f,
                                static_cast<float>(console.get_int("cl_crosshairoutline_a", 180)) /
                                    255.0f};
                            ImGui::SetNextItemWidth(-1.0f);
                            if (ImGui::ColorEdit4("##crosshair_outline_colour", color,
                                                  ImGuiColorEditFlags_NoInputs)) {
                                (void)console.set_cvar(
                                    "cl_crosshairoutline_r",
                                    std::to_string(static_cast<int>(color[0] * 255.0f)));
                                (void)console.set_cvar(
                                    "cl_crosshairoutline_g",
                                    std::to_string(static_cast<int>(color[1] * 255.0f)));
                                (void)console.set_cvar(
                                    "cl_crosshairoutline_b",
                                    std::to_string(static_cast<int>(color[2] * 255.0f)));
                                (void)console.set_cvar(
                                    "cl_crosshairoutline_a",
                                    std::to_string(static_cast<int>(color[3] * 255.0f)));
                            }
                        });
                        ImGui::EndTable();
                    }
                } else {
                    section("MOUSE");
                    if (start_table("##input_mouse_table")) {
                        row("Keyboard Layout", "Displayed key names follow this layout.", [&] {
                            ImGui::TextUnformatted(platform.keyboard_layout_name().c_str());
                        });
                        float_row("Sensitivity", "CS2 mouse sensitivity multiplier.", "sensitivity",
                                  console.get_float("sensitivity", 2.5f), 0.0001f, 8.0f, 2,
                                  ImGuiSliderFlags_Logarithmic);
                        float_row("Horizontal Sensitivity", "Degrees per mouse count.", "m_yaw",
                                  console.get_float("m_yaw", 0.022f), 0.001f, 1.0f, 3, 0);
                        float_row("Vertical Sensitivity", "Vertical degrees per mouse count.",
                                  "m_pitch", console.get_float("m_pitch", 0.022f), 0.001f, 1.0f, 3,
                                  0);
                        bool_row("Invert Vertical Look", "Reverse vertical mouse movement.",
                                 "mouse_inverty");
                        float_row("Vertical Scale", "Scale vertical sensitivity.",
                                  "sensitivity_y_scale",
                                  console.get_float("sensitivity_y_scale", 1.0f), 0.1f, 2.0f, 2, 0);
                        int_row("Mouse DPI", "Mouse DPI used for the distance readout.", "dpi",
                                console.get_int("dpi", mouse_dpi), 100, 32000, 100);
                        row("360 Distance", "Approximate distance for a full turn.", [&] {
                            const int dpi = std::max(console.get_int("dpi", mouse_dpi), 100);
                            const float sensitivity =
                                std::max(console.get_float("sensitivity", 2.5f), 0.0001f);
                            const float yaw = std::max(console.get_float("m_yaw", 0.022f), 0.001f);
                            const float cm360 =
                                914.4f / (static_cast<float>(dpi) * sensitivity * yaw);
                            ImGui::Text("%.2f cm", cm360);
                        });
                        ImGui::EndTable();
                    }
                    section("KEY BINDINGS");
                    ImGui::TextDisabled("Keyboard layout: %s",
                                        platform.keyboard_layout_name().c_str());
                    ImGui::TextDisabled("Bindings use physical key positions.");
                    ImGui::Spacing();
                    if (ImGui::BeginTable("bindings", 2,
                                          ImGuiTableFlags_RowBg |
                                              ImGuiTableFlags_SizingStretchProp |
                                              ImGuiTableFlags_BordersInnerH)) {
                        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch,
                                                0.55f);
                        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 0.45f);
                        ImGui::TableHeadersRow();
                        for (int i = 0; i < static_cast<int>(InputAction::count); ++i) {
                            const auto action = static_cast<InputAction>(i);
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            ImGui::AlignTextToFramePadding();
                            ImGui::TextUnformatted(input_action_name(action));
                            ImGui::TableSetColumnIndex(1);
                            if (action == InputAction::fire) {
                                ImGui::TextUnformatted("Mouse 1");
                                continue;
                            }
                            const std::string key =
                                platform.scancode_display_name(platform.binding(action));
                            if (ImGui::Button((key + "##bind" + std::to_string(i)).c_str(),
                                              {-1.0f, 26.0f})) {
                                g_binding_action = i;
                            }
                            if (g_binding_action == i) {
                                ImGui::SameLine();
                                ImGui::TextColored({1.0f, 0.8f, 0.3f, 1.0f}, "Press a key");
                            }
                        }
                        ImGui::EndTable();
                    }
                    if (g_binding_action >= 0) {
                        ImGui::TextColored({1.0f, 0.8f, 0.3f, 1.0f},
                                           "Waiting for key... Esc cancels the bind.");
                    }
                    if (ImGui::Button("Reset Key Bindings", {-1.0f, 32.0f})) {
                        platform.reset_bindings();
                        save_bindings_now();
                        g_binding_action = -1;
                        settings_feedback = "Key bindings reset.";
                    }
                }

                ImGui::EndChild();
                ImGui::PopStyleVar();

                ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 46.0f);
                ImGui::Separator();
                if (ImGui::Button("Reset Section", {132.0f, 32.0f})) {
                    const auto set_default = [&](const char* cvar, const char* value) {
                        (void)console.set_cvar(cvar, value);
                    };
                    if (settings_category == 0) {
                        set_default("vsync", "0");
                        set_default("fps_max", "400");
                        set_default("fps_max_ui", "200");
                        set_default("cl_showfps", "0");
                        set_default("cl_radar_scale", "1.0");
                        set_default("safezonex", "1.0");
                        set_default("safezoney", "1.0");
                        current_display_mode = DisplayMode::windowed;
                        settings_width = 1280;
                        settings_height = 720;
                        settings_refresh_hz = 0;
                    } else if (settings_category == 1) {
                        set_default("r_anti_aliasing", "1");
                        set_default("r_shadow_quality", "3");
                        set_default("r_dynamic_shadows", "2");
                        set_default("r_model_texture_detail", "2");
                        set_default("r_texture_filtering", "4");
                        set_default("r_shader_detail", "2");
                        set_default("r_particle_detail", "2");
                        set_default("r_ambient_occlusion", "0");
                        set_default("r_hdr", "1");
                        set_default("r_fsr", "0");
                        set_default("r_reflex", "1");
                        set_default("r_boost_player_contrast", "1");
                        set_default("r_shadows", "1");
                    } else if (settings_category == 2) {
                        set_default("volume", "1.0");
                        set_default("snd_musicvolume", "1.0");
                        set_default("snd_mute", "0");
                        set_default("voice_modenable", "1");
                    } else if (settings_category == 3) {
                        set_default("cl_crosshairstyle", "4");
                        set_default("cl_crosshair_length", "5");
                        set_default("cl_crosshair_gap", "0");
                        set_default("cl_crosshair_thickness", "0.5");
                        set_default("cl_crosshair_t", "0");
                        set_default("cl_crosshairdot", "0");
                        set_default("cl_crosshair_drawoutline", "1");
                        set_default("cl_crosshaircolor_r", "80");
                        set_default("cl_crosshaircolor_g", "255");
                        set_default("cl_crosshaircolor_b", "120");
                        set_default("cl_crosshaircolor_a", "230");
                        set_default("cl_crosshairoutline_r", "0");
                        set_default("cl_crosshairoutline_g", "0");
                        set_default("cl_crosshairoutline_b", "0");
                        set_default("cl_crosshairoutline_a", "180");
                    } else {
                        set_default("sensitivity", "2.50");
                        set_default("m_yaw", "0.022");
                        set_default("m_pitch", "0.022");
                        set_default("mouse_inverty", "0");
                        set_default("sensitivity_y_scale", "1.0");
                        set_default("dpi", "800");
                    }
                    settings_feedback = "Section reset.";
                }
                if (!settings_feedback.empty()) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", settings_feedback.c_str());
                }
                ImGui::SameLine(ImGui::GetWindowWidth() - 206.0f);
                if (primary_button("Apply", {88.0f, 32.0f})) {
                    std::string settings_error;
                    if (!platform.set_display_mode(current_display_mode, settings_width,
                                                   settings_height, settings_refresh_hz,
                                                   settings_error)) {
                        log::warn("Display change failed: {}", settings_error);
                        settings_feedback = "Display change failed.";
                    } else if (!console.save_config(settings_error)) {
                        log::warn("Could not save settings: {}", settings_error);
                        settings_feedback = "Could not save settings.";
                    } else {
                        settings_feedback = "Applied.";
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(inline_settings ? "Close" : "Resume", {100.0f, 32.0f})) {
                    settings_open = false;
                }

                ImGui::End();
                if (inline_settings) {
                    ImGui::PopStyleColor(19);
                    ImGui::PopStyleVar(4);
                    pop_console_style();
                }
                if (!settings_open) {
                    g_binding_action = -1;
                    platform.set_relative_mouse(true);
                }
            }

            if (console_open) {
                if (!console_window_placed) {
                    ImGui::SetNextWindowSize({820.0f, 560.0f});
                    ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x * 0.08f,
                                             ImGui::GetIO().DisplaySize.y * 0.08f});
                    console_window_placed = true;
                }
                const auto make_suggestions = [&]() {
                    const std::string input_text{console_input};
                    const std::size_t token_start = input_text.find_last_of(' ');
                    const std::string prefix = token_start == std::string::npos
                                                   ? input_text
                                                   : input_text.substr(token_start + 1);
                    std::vector<std::string> result =
                        prefix.empty() ? std::vector<std::string>{} : console.complete(prefix);
                    if (result.size() > 8) {
                        result.resize(8);
                    }
                    return result;
                };
                std::vector<std::string> suggestions = make_suggestions();
                const float suggestions_height =
                    suggestions.empty()
                        ? 0.0f
                        : std::min<float>(8.0f, static_cast<float>(suggestions.size())) * 20.0f +
                              6.0f;
                push_console_style();
                ImGui::Begin("CONSOLE", &console_open, ImGuiWindowFlags_NoCollapse);
                ImGui::BeginChild("##console_output", {0.0f, -(48.0f + suggestions_height)}, true,
                                  ImGuiWindowFlags_HorizontalScrollbar);
                const auto& output = console.output();
                const auto& colors = console.output_colors();
                for (std::size_t i = 0; i < output.size(); ++i) {
                    const ConsoleColor color = i < colors.size() ? colors[i] : ConsoleColor::normal;
                    ImGui::TextColored(console_color(color), "%s", output[i].c_str());
                }
                if (console_scroll_to_bottom) {
                    ImGui::SetScrollHereY(1.0f);
                    console_scroll_to_bottom = false;
                }
                ImGui::EndChild();

                if (console_focus) {
                    ImGui::SetKeyboardFocusHere();
                    console_focus = false;
                }
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputText("##console_input", console_input, sizeof(console_input),
                                     ImGuiInputTextFlags_EnterReturnsTrue)) {
                    const std::string command = console_input;
                    if (!command.empty()) {
                        console.print("] " + command, ConsoleColor::command);
                        (void)console.execute(command);
                        console_history.push_back(command);
                        console_history_index = -1;
                    }
                    console_input[0] = '\0';
                    console_scroll_to_bottom = true;
                    console_focus = true;
                }

                const auto apply_suggestion = [&](const std::string& suggestion) {
                    const std::string input_text{console_input};
                    const std::size_t token_start = input_text.find_last_of(' ');
                    const std::string replacement =
                        (token_start == std::string::npos ? std::string{}
                                                          : input_text.substr(0, token_start + 1)) +
                        suggestion + " ";
                    std::snprintf(console_input, sizeof(console_input), "%s", replacement.c_str());
                    console_scroll_to_bottom = true;
                    console_focus = true;
                };

                const std::string input_after_edit{console_input};
                if (input_after_edit != console_last_input) {
                    console_last_input = input_after_edit;
                    console_suggestion_index = -1;
                }
                suggestions = make_suggestions();
                if (suggestions.empty()) {
                    console_suggestion_index = -1;
                } else {
                    const int count = static_cast<int>(suggestions.size());
                    if (console_suggestion_index >= count) {
                        console_suggestion_index = count - 1;
                    }
                    if (ImGui::IsWindowFocused()) {
                        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
                            console_suggestion_index = console_suggestion_index < 0
                                                           ? 0
                                                           : (console_suggestion_index + 1) % count;
                        }
                        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
                            console_suggestion_index = console_suggestion_index <= 0
                                                           ? count - 1
                                                           : console_suggestion_index - 1;
                        }
                    }
                }

                if (!suggestions.empty() && ImGui::IsWindowFocused() &&
                    ImGui::IsKeyPressed(ImGuiKey_Tab)) {
                    const int chosen = console_suggestion_index >= 0 ? console_suggestion_index : 0;
                    apply_suggestion(suggestions[static_cast<std::size_t>(chosen)]);
                }
                if (!suggestions.empty()) {
                    const float height =
                        std::min<float>(8.0f, static_cast<float>(suggestions.size())) * 20.0f +
                        6.0f;
                    const float width = std::min(600.0f, ImGui::GetContentRegionAvail().x);
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.239f, 0.267f, 0.282f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 1.0f, 1.0f, 0.60f});
                    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4{0.345f, 0.369f, 0.384f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,
                                          ImVec4{0.345f, 0.369f, 0.384f, 1.0f});
                    ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                                          ImVec4{0.345f, 0.369f, 0.384f, 1.0f});
                    ImGui::BeginChild("##console_suggestions", {width, height}, true,
                                      ImGuiWindowFlags_NoScrollbar);
                    for (std::size_t i = 0; i < suggestions.size(); ++i) {
                        const std::string label = console.suggestion_label(suggestions[i]);
                        if (ImGui::Selectable(label.c_str(),
                                              console_suggestion_index == static_cast<int>(i))) {
                            apply_suggestion(suggestions[i]);
                        }
                    }
                    ImGui::EndChild();
                    ImGui::PopStyleColor(5);
                }
                if (suggestions.empty() && ImGui::IsKeyPressed(ImGuiKey_UpArrow) &&
                    !console_history.empty()) {
                    console_history_index = std::min(console_history_index + 1,
                                                     static_cast<int>(console_history.size()) - 1);
                    const std::string& previous = console_history[static_cast<std::size_t>(
                        console_history.size() - 1 - console_history_index)];
                    std::snprintf(console_input, sizeof(console_input), "%s", previous.c_str());
                    console_last_input = console_input;
                }
                if (suggestions.empty() && ImGui::IsKeyPressed(ImGuiKey_DownArrow) &&
                    console_history_index >= 0) {
                    --console_history_index;
                    if (console_history_index < 0) {
                        console_input[0] = '\0';
                    } else {
                        const std::string& next = console_history[static_cast<std::size_t>(
                            console_history.size() - 1 - console_history_index)];
                        std::snprintf(console_input, sizeof(console_input), "%s", next.c_str());
                    }
                    console_last_input = console_input;
                }
                ImGui::End();
                pop_console_style();
                if (!console_open) {
                    platform.set_relative_mouse(true);
                }
            }

            if (console.get_bool("cl_showmovement") && !main_menu_open) {
                ImGui::SetNextWindowPos({12.0f, 12.0f}, ImGuiCond_Always);
                ImGui::SetNextWindowBgAlpha(0.45f);
                ImGui::Begin("##movement_debug", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
                ImGui::Text("speed %.1f  vz %.1f", length_2d(state.velocity), state.velocity.z);
                ImGui::Text("grounded %s  duck %.2f", state.grounded ? "yes" : "no", state.ducking);
                ImGui::Text("tick %llu  stuck %s", static_cast<unsigned long long>(sim_tick),
                            debug_step.stuck ? "yes" : "no");
                ImGui::Text("ground normal (%.2f, %.2f, %.2f)", debug_step.ground_normal.x,
                            debug_step.ground_normal.y, debug_step.ground_normal.z);
                ImGui::End();
            }

            const int showfps = console.get_int("cl_showfps", 0);
            if (showfps > 0 && !main_menu_open) {
                const float raw_fps = ImGui::GetIO().Framerate;
                smoothed_fps =
                    smoothed_fps <= 0.0f ? raw_fps : smoothed_fps * 0.92f + raw_fps * 0.08f;
                const float shown_fps = showfps >= 2 ? smoothed_fps : raw_fps;
                ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x - 12.0f, 12.0f},
                                        ImGuiCond_Always, ImVec2{1.0f, 0.0f});
                ImGui::SetNextWindowBgAlpha(0.35f);
                ImGui::Begin("##fps_counter", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
                ImGui::Text("%.0f FPS  %.2f ms", shown_fps, 1000.0f / std::max(shown_fps, 1.0f));
                if (showfps >= 3 && network) {
                    ImGui::Text("ping %.0f ms  loss %.1f%%", network->rtt_seconds() * 1000.0,
                                network->last_prediction_error() * 100.0f);
                }
                ImGui::End();
            }

            const int net_graph = console.get_int("net_graph", 0);
            if (net_graph > 0 && !main_menu_open) {
                const float y = console.get_int("cl_showfps", 0) > 0 ? 54.0f : 12.0f;
                ImGui::SetNextWindowPos({ImGui::GetIO().DisplaySize.x - 12.0f, y}, ImGuiCond_Always,
                                        ImVec2{1.0f, 0.0f});
                ImGui::SetNextWindowBgAlpha(0.35f);
                ImGui::Begin("##net_graph", nullptr,
                             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
                ImGui::Text("FPS %.0f  frame %.2f ms", ImGui::GetIO().Framerate,
                            1000.0f / std::max(ImGui::GetIO().Framerate, 1.0f));
                ImGui::Text("tick %llu  sim %.0f Hz", static_cast<unsigned long long>(sim_tick),
                            1.0 / rules.fixed_dt);
                if (network) {
                    ImGui::Text("ping %.0f ms  snapshots %llu", network->rtt_seconds() * 1000.0,
                                static_cast<unsigned long long>(network->snapshots_received()));
                    ImGui::Text("pred err %.2f  ack %u", network->last_prediction_error(),
                                network->last_acknowledged());
                } else {
                    ImGui::Text("local  bots %zu  kills %d", practice_bots.size(),
                                practice_bot_kills);
                }
                ImGui::End();
            }
        }

        // Draw the first shader-driven geometry. The clear colour still reflects
        // horizontal speed for quick visual feedback.
        const float speed = length_2d(state.velocity);
        const float tint = std::min(speed / 1000.0f, 1.0f);
        if (!renderer.draw(0.04f + tint * 0.10f, 0.05f, 0.08f)) {
            log::error("Renderer draw failed; exiting.");
            break;
        }

        ++frames_since_title;
        title_timer += frame_time;
        if (title_timer >= kTitleInterval) {
            const double fps = static_cast<double>(frames_since_title) / title_timer;
            const double tps = static_cast<double>(title_ticks) / title_timer;

            std::string match_status = "local";
            if (network) {
                const char* phase = "?";
                switch (network->round_phase()) {
                case 0:
                    phase = "warmup";
                    break;
                case 1:
                    phase = "freeze";
                    break;
                case 2:
                    phase = "live";
                    break;
                case 3:
                    phase = "roundend";
                    break;
                case 4:
                    phase = "halftime";
                    break;
                case 5:
                    phase = "matchend";
                    break;
                default:
                    break;
                }
                const char* team = network->team() == 1   ? "T"
                                   : network->team() == 2 ? "CT"
                                                          : "spec";
                std::string bomb = "";
                if (network->bomb().planted) {
                    bomb = std::format(" bomb{:.0f}s", network->bomb().timer);
                }
                const char* weapon_name = network->weapon_slot() == 1 ? "rifle" : "pistol";
                const std::string buy_hint =
                    buy_menu_open ? " BUY[1 rifle $2700 | 2 armor $650]" : "";
                match_status =
                    std::format("{} r{} {} {}:{} {:.0f}s ${} {} | {} {}/{}{}{}{}", team,
                                network->round_number(), phase, network->score_terrorists(),
                                network->score_counter_terrorists(), network->phase_time_left(),
                                network->money(), network->alive() ? "alive" : "dead", weapon_name,
                                network->ammo(), network->reserve(),
                                network->reloading() ? " R" : "", bomb, buy_hint);
            }

            if (main_menu_open) {
                platform.set_title("Open-Strike");
            } else {
                platform.set_title(std::format(
                    "Open-Strike | {} | kbd {} | player {} hp {:.0f} | {} | FPS {:.0f} | "
                    "avg {:.2f}ms | p99 {:.2f}ms | 1% low {:.0f} | sim {:.0f}Hz | tick {} | "
                    "pos ({:.1f}, {:.1f}, {:.1f}) | speed {:.1f} | grounded {} | "
                    "duck {:.2f} | ammo {}/{} | {}",
                    renderer.device_name(), platform.keyboard_layout_name(),
                    network ? network->player_id() : 0, network ? network->health() : 100.0f,
                    match_status, fps, frame_stats.average_ms(), frame_stats.percentile_ms(0.99),
                    frame_stats.one_percent_low_fps(), tps, sim_tick, state.position.x,
                    state.position.y, state.position.z, speed, state.grounded ? "yes" : "no",
                    state.ducking, weapon_state.ammo_in_mag, weapon_state.reserve_ammo,
                    last_shot_status));
            }
            title_timer = 0.0;
            frames_since_title = 0;
            title_ticks = 0;
        }

        // Allow Alt+F4 / window close to be handled promptly next iteration.
        running = platform.valid();
        ++frame_count;
        if (max_frames > 0 && frame_count >= max_frames) {
            log::info("Smoke frame limit reached ({}).", max_frames);
            running = false;
        }
    }

    std::string config_save_error;
    if (!console.save_config(config_save_error)) {
        log::warn("Could not save config: {}", config_save_error);
    }

    platform.set_relative_mouse(false);
    if (network) {
        network->close();
    }
    renderer.shutdown();
    platform.destroy();
    log::info("Client exited after {} simulation ticks and {} shots; frames {} "
              "(avg {:.2f} ms, p99 {:.2f} ms, 1% low {:.0f} FPS).",
              sim_tick, weapon_state.shots_fired, frame_stats.count(), frame_stats.average_ms(),
              frame_stats.percentile_ms(0.99), frame_stats.one_percent_low_fps());
    if (network) {
        log::info("Network: player {} | snapshots {} | avg correction {:.2f} | hp {:.0f}",
                  network->player_id(), network->snapshots_received(),
                  network->average_prediction_error(), network->health());
    }
    return 0;
}
