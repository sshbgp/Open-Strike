#include "editor/wrench/movement_panel.h"

#include "editor/wrench/playtest.h"
#include "engine/networking/control_server.h"

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>

namespace ose::editor {
namespace {
constexpr std::uint16_t kGamePort = 27900;
} // namespace

std::string MovementPanel::commands() const {
    return std::format("sv_cheats 1;sv_gravity {:.1f};sv_accelerate {:.2f};sv_friction "
                       "{:.2f};sv_airaccelerate {:.1f};"
                       "sv_autobunnyhopping {};sv_enablebunnyhopping {}",
                       gravity_, accelerate_, friction_, air_accelerate_, auto_bhop_ ? 1 : 0,
                       enable_bhop_ ? 1 : 0);
}

void MovementPanel::draw(bool& open, float dt) {
    if (!open) {
        return;
    }
    ImGui::SetNextWindowSize({380.0f, 0.0f}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Movement Lab", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    // Live readout from the running test game (10 times a second).
    poll_ += dt;
    if (poll_ > 0.1f) {
        poll_ = 0.0f;
        std::string reply, error;
        connected_ = net::control_request(kGamePort, "state", reply, error);
        if (connected_) {
            float vx = 0.0f, vy = 0.0f;
            if (const auto at = reply.find("\"vel\":[");
                at != std::string::npos &&
                std::sscanf(reply.c_str() + at + 7, "%f,%f", &vx, &vy) == 2) {
                speed_ = std::hypot(vx, vy);
                top_speed_ = std::max(top_speed_, speed_);
            }
        }
    }
    ImGui::TextDisabled(connected_ ? "Test game connected" : "No test game running");
    if (connected_) {
        ImGui::Text("Speed %.0f u/s   top %.0f", speed_, top_speed_);
        ImGui::SameLine();
        if (ImGui::SmallButton("reset")) {
            top_speed_ = 0.0f;
        }
    }
    ImGui::Separator();
    bool changed = false;
    changed |= ImGui::SliderFloat("Gravity", &gravity_, 200.0f, 1600.0f, "%.0f");
    changed |= ImGui::SliderFloat("Accelerate", &accelerate_, 1.0f, 15.0f, "%.2f");
    changed |= ImGui::SliderFloat("Friction", &friction_, 0.0f, 10.0f, "%.2f");
    changed |= ImGui::SliderFloat("Air accelerate", &air_accelerate_, 0.0f, 200.0f, "%.0f");
    changed |= ImGui::Checkbox("Auto bunnyhop", &auto_bhop_);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("No speed cap", &enable_bhop_);
    if (ImGui::Button("CS2 defaults")) {
        *this = MovementPanel{};
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Surf")) {
        air_accelerate_ = 150.0f;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Climb")) {
        air_accelerate_ = 100.0f;
        changed = true;
    }
    if (changed && connected_) { // live: the game applies the cvars on its next frame
        std::string reply, error;
        status_ =
            net::control_request(kGamePort, commands(), reply, error) ? "Applied live" : error;
    }
    ImGui::Separator();
    char map[64];
    std::snprintf(map, sizeof map, "%s", map_.c_str());
    if (ImGui::InputText("Map", map, sizeof map)) {
        map_ = map;
    }
    if (ImGui::Button(connected_ ? "Restart test game" : "Launch test game")) {
        std::string reply, error;
        if (connected_) {
            (void)net::control_request(kGamePort, "quit", reply, error);
        }
        const char* candidates[] = {"build/windows-gcc-release/game/client/openstrike.exe",
                                    "build/windows-gcc-debug/game/client/openstrike.exe",
                                    "game/client/openstrike.exe"};
        std::string exe;
        for (const char* c : candidates) {
            if (std::filesystem::exists(c)) {
                exe = std::filesystem::absolute(c).string();
                break;
            }
        }
        // shortcut: --exec values are also saved to the player's config by the game; the
        // defaults buttons restore them.
        status_ =
            exe.empty() ? "game not built"
            : start_process(exe, {"--control", "--map", map_, "--exec", commands()}, false, error)
                ? "Launched: move with WASD, changes apply live"
                : error;
        top_speed_ = 0.0f;
    }
    if (!status_.empty()) {
        ImGui::TextWrapped("%s", status_.c_str());
    }
    ImGui::End();
}

} // namespace ose::editor
