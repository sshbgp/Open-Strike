// Developer console window.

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
#include "engine/weapons/weapon_catalog.h"
#include "game/bots/bots.h"
#include "game/client/effects.h"
#include "game/client/loadout.h"
#include "game/client/meshes.h"
#include "game/client/settings_screen.h"
#include "game/client/widgets.h"
#include "game/maps/animation_state_machine.h"
#include "game/maps/gltf_loader.h"
#include "game/maps/map_geometry.h"
#include "game/maps/player_model.h"
#include "game/maps/skinned_gltf.h"
#include "game/maps/wmap_loader.h"
#include "game/ui/front_end.h"
#include "game/ui/training.h"
#include "game/ui/hud.h"

#include "engine/weapons/weapon_catalog.h"
#include "engine/renderer/icons.h"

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
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>

#include "game/client/console_window.h"
#include "game/client/widgets.h"

namespace ose::client {

void draw_console_window(ConsoleWindowContext& ctx) {
    auto& [console, platform, console_open, console_focus, console_scroll_to_bottom,
           console_window_placed, console_input, console_history, console_history_index,
           console_last_input, console_suggestion_index] = ctx;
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

} // namespace ose::client
