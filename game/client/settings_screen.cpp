// Settings screen (video, audio, controls, crosshair, game).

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

#include "game/client/settings_screen.h"
#include "game/client/widgets.h"

namespace ose::client {

void draw_settings_screen(SettingsContext& ctx) {
    auto& [console, platform, network, settings_open, main_menu_open, settings_category,
           settings_feedback, settings_width, settings_height, settings_refresh_hz,
           current_display_mode, resolutions, mouse_dpi, g_binding_action, save_bindings_now] = ctx;
    // Settings are always a full-screen glass sheet: under the nav bar in the lobby,
    // over the blurred game in a match.
    constexpr bool inline_settings = true;
    const ImVec2 display_size = ImGui::GetIO().DisplaySize;
    const float side = std::clamp(display_size.x * 0.04f, 24.0f, 96.0f);
    const float body_top = main_menu_open ? 40.0f : std::clamp(display_size.y * 0.05f, 24.0f, 64.0f);
    const float center_x = main_menu_open ? ui::fe::side_nav_width() + side : side;
    const float center_width = std::max(0.0f, display_size.x - center_x - side);
    const float body_height =
        std::max(0.0f, display_size.y - body_top - std::clamp(display_size.y * 0.04f, 16.0f, 48.0f));
    if (inline_settings) {
        push_console_style();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {28.0f, 24.0f});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.035f, 0.045f, 0.06f, 0.78f});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.03f, 0.04f, 0.05f, 0.55f});
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{1.0f, 1.0f, 1.0f, 0.07f});
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0.08f, 0.095f, 0.115f, 0.90f});
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.12f, 0.145f, 0.175f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                              ImVec4{0.18f, 0.215f, 0.255f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.24f, 0.29f, 0.34f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4{1.0f, 1.0f, 1.0f, 0.08f});
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImVec4{0.55f, 0.60f, 0.66f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4{0.871f, 0.627f, 0.235f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4{0.871f, 0.627f, 0.235f, 0.85f});
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,
                              ImVec4{0.93f, 0.72f, 0.36f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4{0.07f, 0.08f, 0.10f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4{0.871f, 0.627f, 0.235f, 0.18f});
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4{0.871f, 0.627f, 0.235f, 0.16f});
        ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline,
                              ImVec4{0.871f, 0.627f, 0.235f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4{0.04f, 0.05f, 0.06f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_TabDimmedSelected,
                              ImVec4{0.871f, 0.627f, 0.235f, 0.10f});
        ImGui::PushStyleColor(ImGuiCol_TabDimmedSelectedOverline,
                              ImVec4{0.871f, 0.627f, 0.235f, 0.80f});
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
                                          ImVec4{0.02f, 0.09f, 0.08f, 1.0f});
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
    if (ImGui::Button(main_menu_open ? "Close" : "Back", {100.0f, 32.0f})) {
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

} // namespace ose::client
