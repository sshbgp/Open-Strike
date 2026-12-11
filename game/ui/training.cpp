#include "game/ui/training.h"

#include "engine/console/console.h"
#include "game/ui/front_end.h"

#include <imgui.h>

#include <array>
#include <format>

namespace ose::ui {
namespace {

void label(const char* text) {
    ImGui::Dummy({0.0f, 6.0f});
    fe::text(ImGui::GetWindowDrawList(), 1, 12.0f, ImGui::GetCursorScreenPos(), fe::kMuted, text);
    ImGui::Dummy({0.0f, 16.0f});
}

// Chip row bound to an integer cvar holding one of `values`.
template <std::size_t N>
void choice(Console& console, const char* id, const char* cvar,
            const std::array<const char*, N>& labels, const std::array<int, N>& values,
            int fallback) {
    const int current = console.get_int(cvar, fallback);
    int selected = 0;
    for (std::size_t i = 0; i < N; ++i) {
        if (values[i] == current) {
            selected = static_cast<int>(i);
        }
    }
    const int picked = fe::chips(id, labels, selected);
    if (picked != selected) {
        (void)console.set_cvar(cvar, std::to_string(values[static_cast<std::size_t>(picked)]),
                               true);
    }
}

} // namespace

void draw_training_panel(Console& console) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float width = 360.0f;
    ImGui::SetNextWindowPos({display.x - width - 24.0f, 90.0f});
    ImGui::SetNextWindowSize({width, display.y - 180.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20.0f, 18.0f});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.05f, 0.06f, 0.08f, 0.92f});
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{1.0f, 1.0f, 1.0f, 0.08f});
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0.08f, 0.095f, 0.115f, 0.95f});
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4{0.12f, 0.14f, 0.16f, 1.0f});
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, fe::kAccentV4);
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ImVec4{0.98f, 0.76f, 0.42f, 1.0f});
    ImGui::Begin("##training", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);
    fe::text(ImGui::GetWindowDrawList(), 1, 20.0f, ImGui::GetCursorScreenPos(), fe::kText,
             "TRAINING");
    ImGui::Dummy({0.0f, 26.0f});

    label("TARGET MOVEMENT");
    choice<4>(console, "motion", "aim_bot_motion", {"MAP", "STILL", "STRAFE", "RUN"}, {0, 1, 2, 3},
              0);
    label("SPEED");
    {
        float speed = console.get_float("aim_bot_speed", 1.0f);
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderFloat("##speedf", &speed, 0.25f, 2.0f, "%.2fx")) {
            (void)console.set_cvar("aim_bot_speed", std::format("{:.2f}", speed), true);
        }
    }
    label("STANCE");
    choice<3>(console, "crouch", "aim_bot_crouch", {"STAND", "CROUCH", "MIXED"}, {0, 1, 2}, 0);
    label("TARGETS FACE YOU");
    choice<2>(console, "face", "aim_bot_face", {"ON", "OFF"}, {1, 0}, 1);

    label("HEALTH");
    choice<3>(console, "health", "aim_bot_health", {"FULL", "ONE TAP", "50 HP"}, {100, 1, 50}, 100);
    label("ARMOR");
    choice<3>(console, "armor", "aim_bot_armor", {"NONE", "KEVLAR", "+ HELMET"}, {0, 1, 2}, 0);
    label("HEADSHOTS ONLY");
    choice<2>(console, "hsonly", "aim_headshot_only", {"OFF", "ON"}, {0, 1}, 0);

    label("RESPAWN DELAY");
    choice<4>(console, "respawn", "aim_bot_respawn", {"INSTANT", "1 S", "2 S", "4 S"}, {0, 1, 2, 4},
              1);
    label("RANDOM POSITIONS");
    choice<3>(console, "spread", "aim_bot_spread", {"OFF", "SMALL", "LARGE"}, {0, 64, 160}, 0);
    label("TARGET COUNT");
    choice<4>(console, "count", "aim_bot_count", {"ALL", "20", "10", "5"}, {0, 20, 10, 5}, 0);
    label("INFINITE AMMO");
    choice<2>(console, "ammo", "sv_infinite_ammo", {"OFF", "ON"}, {0, 1}, 0);

    label("TIMED CHALLENGE");
    const float third = (width - 40.0f) / 3.0f;
    for (const int kills : {25, 50, 100}) {
        if (fe::button(std::format("{} KILLS", kills).c_str(), {third - 6.0f, 34.0f})) {
            (void)console.execute(std::format("aim_challenge {}", kills));
        }
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::Dummy({0.0f, 8.0f});
    const float half = (width - 40.0f) / 2.0f;
    if (fe::button("RESET STATS", {half - 6.0f, 36.0f})) {
        (void)console.execute("aim_reset");
        (void)console.execute("aim_challenge 0");
    }
    ImGui::SameLine();
    if (fe::button("RESPAWN ALL", {half - 6.0f, 36.0f}, fe::ButtonStyle::primary)) {
        (void)console.execute("aim_respawn");
    }
    ImGui::End();
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(3);
}

} // namespace ose::ui
