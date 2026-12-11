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
#include "engine/renderer/video_quality.h"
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
#include "game/ui/hud.h"
#include "game/ui/training.h"

#include "engine/renderer/icons.h"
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
    const float body_top =
        main_menu_open ? 40.0f : std::clamp(display_size.y * 0.05f, 24.0f, 64.0f);
    const float center_x = main_menu_open ? ui::fe::side_nav_width() + side : side;
    const float center_width = std::max(0.0f, display_size.x - center_x - side);
    const float body_height = std::max(0.0f, display_size.y - body_top -
                                                 std::clamp(display_size.y * 0.04f, 16.0f, 48.0f));
    if (inline_settings) {
        push_console_style();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 10.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {28.0f, 24.0f});
        ImGui::PushStyleColor(
            ImGuiCol_WindowBg,
            ImVec4{0.035f, 0.045f, 0.06f, 0.98f}); // opaque: the menu must not show through
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4{0.03f, 0.04f, 0.05f, 0.55f});
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4{1.0f, 1.0f, 1.0f, 0.07f});
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{0.08f, 0.095f, 0.115f, 0.90f});
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.12f, 0.145f, 0.175f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{0.18f, 0.215f, 0.255f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{0.24f, 0.29f, 0.34f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_Separator, ImVec4{1.0f, 1.0f, 1.0f, 0.08f});
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImVec4{0.55f, 0.60f, 0.66f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_CheckMark, kSelectedNavColor);
        ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImVec4{kSelectedNavColor.x, kSelectedNavColor.y,
                                                          kSelectedNavColor.z, 0.85f});
        ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ImVec4{0.98f, 0.76f, 0.42f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_Tab, ImVec4{0.07f, 0.08f, 0.10f, 1.0f});
        ImGui::PushStyleColor(ImGuiCol_TabHovered, ImVec4{kSelectedNavColor.x, kSelectedNavColor.y,
                                                          kSelectedNavColor.z, 0.18f});
        ImGui::PushStyleColor(ImGuiCol_TabSelected, ImVec4{kSelectedNavColor.x, kSelectedNavColor.y,
                                                           kSelectedNavColor.z, 0.16f});
        ImGui::PushStyleColor(ImGuiCol_TabSelectedOverline, kSelectedNavColor);
        ImGui::PushStyleColor(ImGuiCol_TabDimmed, ImVec4{0.04f, 0.05f, 0.06f, 1.0f});
        ImGui::PushStyleColor(
            ImGuiCol_TabDimmedSelected,
            ImVec4{kSelectedNavColor.x, kSelectedNavColor.y, kSelectedNavColor.z, 0.10f});
        ImGui::PushStyleColor(
            ImGuiCol_TabDimmedSelectedOverline,
            ImVec4{kSelectedNavColor.x, kSelectedNavColor.y, kSelectedNavColor.z, 0.80f});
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
    ImGui::TextColored(kSelectedNavColor, "SETTINGS");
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
                               ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp |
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
    const auto bool_row = [&](const char* label, const char* description, const char* cvar) {
        row(label, description, [&] {
            const bool value = console.get_bool(cvar);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - 44.0f);
            const bool next = settings_toggle(label, value);
            if (next != value) {
                (void)console.set_cvar(cvar, next ? "1" : "0");
            }
        });
    };
    const auto combo_row = [&](const char* label, const char* description, const char* cvar,
                               int value, const char* const* items, int count) {
        row(label, description, [&, value] {
            int selected = std::clamp(value, 0, count - 1); // old configs may hold wider values
            const std::string id = std::string{"##"} + label;
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::Combo(id.c_str(), &selected, items, count)) {
                (void)console.set_cvar(cvar, std::to_string(selected));
            }
        });
    };
    const auto float_row = [&](const char* label, const char* description, const char* cvar,
                               float value, float minimum, float maximum, int precision,
                               ImGuiSliderFlags flags) {
        row(label, description, [&, value, precision, flags] {
            float current = value;
            const std::string id = std::string{"##"} + label;
            const std::string display_format = std::format("%.{}f", precision);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat(id.c_str(), &current, minimum, maximum, display_format.c_str(),
                                   flags)) {
                (void)console.set_cvar(cvar, std::format("{:.{}f}", current, precision));
            }
        });
    };
    const auto int_row = [&](const char* label, const char* description, const char* cvar,
                             int value, int minimum, int maximum, int step) {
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
        const bool exists = std::any_of(unique_resolutions.begin(), unique_resolutions.end(),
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
        if (resolution.width != settings_width || resolution.height != settings_height ||
            resolution.refresh_hz <= 0) {
            continue;
        }
        if (std::find(refresh_rates.begin(), refresh_rates.end(), resolution.refresh_hz) ==
            refresh_rates.end()) {
            refresh_rates.push_back(resolution.refresh_hz);
        }
    }
    std::sort(refresh_rates.begin(), refresh_rates.end(), [](int a, int b) { return a > b; });

    // Game tab (reference): HUD, radar and viewmodel, above the crosshair editor.
    const auto draw_game_hud_and_viewmodel = [&] {
        section("HUD");
        if (start_table("##hud_table")) {
            bool_row("FPS Counter", "Top-left green counter: 299 fps on maps/name.omap.",
                     "cl_showfps");
            float_row("Radar Map Zoom", "How much of the map the radar shows.", "cl_radar_scale",
                      console.get_float("cl_radar_scale", 0.7f), 0.25f, 1.0f, 2, 0);
            float_row("HUD Safe Zone X", "Horizontal HUD inset.", "safezonex",
                      console.get_float("safezonex", 1.0f), 0.5f, 1.0f, 2, 0);
            float_row("HUD Safe Zone Y", "Vertical HUD inset.", "safezoney",
                      console.get_float("safezoney", 1.0f), 0.5f, 1.0f, 2, 0);
            ImGui::EndTable();
        }
        section("VIEWMODEL");
        if (start_table("##viewmodel_table")) {
            static constexpr const char* positions[] = {"Desktop", "Couch", "Classic"};
            row("Viewmodel Position", "Preset for viewmodel FOV and offsets.", [&] {
                // The preset is not stored: show which preset the current values match.
                const float fov = console.get_float("viewmodel_fov", 68.0f);
                const float x = console.get_float("viewmodel_offset_x", 2.5f);
                const int selected = fov == 60.0f && x == 1.0f   ? 0
                                     : fov == 54.0f && x == 0.0f ? 1
                                     : fov == 68.0f && x == 2.5f ? 2
                                                                 : -1;
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::BeginCombo("##vm_preset",
                                      selected < 0 ? "Custom" : positions[selected])) {
                    for (int i = 0; i < 3; ++i) {
                        if (ImGui::Selectable(positions[i], i == selected)) {
                            (void)console.set_cvar("viewmodel_presetpos", std::to_string(i + 1));
                        }
                    }
                    ImGui::EndCombo();
                }
            });
            bool_row("Left-Handed Viewmodel", "Hold weapons in the left hand.",
                     "cl_prefer_lefthanded");
            float_row("Viewmodel FOV", "Viewmodel field of view.", "viewmodel_fov",
                      console.get_float("viewmodel_fov", 68.0f), 54.0f, 68.0f, 0, 0);
            float_row("Viewmodel Offset X", "Right (+) / left (-).", "viewmodel_offset_x",
                      console.get_float("viewmodel_offset_x", 2.5f), -2.5f, 2.5f, 1, 0);
            float_row("Viewmodel Offset Y", "Forward (+) / back (-).", "viewmodel_offset_y",
                      console.get_float("viewmodel_offset_y", 0.0f), -2.0f, 2.0f, 1, 0);
            float_row("Viewmodel Offset Z", "Up (+) / down (-).", "viewmodel_offset_z",
                      console.get_float("viewmodel_offset_z", -1.5f), -2.0f, 2.0f, 1, 0);
            ImGui::EndTable();
        }
    };

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
    ImGui::BeginChild("##settings_rail", {rail_width, settings_body_height}, false);
    ImGui::TextDisabled("CATEGORIES");
    ImGui::Spacing();
    // reference order: Game, Audio, Video, Advanced Video, Keyboard / Mouse (ids kept stable).
    static constexpr std::array<std::pair<int, const char*>, 5> kTabs{
        {{3, "Game"}, {2, "Audio"}, {0, "Video"}, {1, "Advanced Video"}, {4, "Keyboard / Mouse"}}};
    for (const auto& [id, label] : kTabs) {
        if (settings_category_button(id, label, settings_category == id)) {
            settings_category = id;
            settings_feedback.clear();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 18.0f);
    ImGui::BeginChild("##settings_body", {0.0f, settings_body_height}, false);
    const char* category_title = settings_category == 0   ? "VIDEO"
                                 : settings_category == 1 ? "ADVANCED VIDEO"
                                 : settings_category == 2 ? "AUDIO"
                                 : settings_category == 3 ? "GAME"
                                                          : "KEYBOARD / MOUSE";
    const char* category_description =
        settings_category == 0   ? "Display mode, resolution and refresh rate."
        : settings_category == 1 ? "Latency, presets and the quality the renderer runs."
        : settings_category == 2 ? "Volume."
        : settings_category == 3 ? "HUD, radar, viewmodel and crosshair."
                                 : "Mouse, sensitivity and key bindings.";
    ImGui::SetWindowFontScale(1.45f);
    ImGui::TextColored(kSelectedNavColor, "%s", category_title);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextDisabled("%s", category_description);
    ImGui::Spacing();
    ImGui::Separator();

    if (settings_category == 0) {
        section("DISPLAY");
        if (start_table("##display_table")) {
            row("Window Mode", "Choose how the game fills the display.", [&] {
                int mode = static_cast<int>(current_display_mode);
                static constexpr const char* modes[] = {"Windowed", "Fullscreen", "Borderless"};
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
                const std::string current_label = settings_refresh_hz == 0
                                                      ? "Desktop"
                                                      : std::format("{} Hz", settings_refresh_hz);
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::BeginCombo("##refresh_rate", current_label.c_str())) {
                    if (ImGui::Selectable("Desktop", settings_refresh_hz == 0)) {
                        settings_refresh_hz = 0;
                    }
                    for (int refresh_hz : refresh_rates) {
                        const std::string label = std::format("{} Hz", refresh_hz);
                        if (ImGui::Selectable(label.c_str(), settings_refresh_hz == refresh_hz)) {
                            settings_refresh_hz = refresh_hz;
                        }
                    }
                    ImGui::EndCombo();
                }
            });
            row("Apply Display", "Apply the selected mode, resolution and refresh rate.", [&] {
                if (ImGui::Button("Apply Display", {-1.0f, 32.0f})) {
                    std::string display_error;
                    if (!platform.set_display_mode(current_display_mode, settings_width,
                                                   settings_height, settings_refresh_hz,
                                                   display_error)) {
                        log::warn("Display change failed: {}", display_error);
                        settings_feedback = "Display change failed.";
                    } else {
                        settings_feedback = "Display applied.";
                    }
                }
            });
            ImGui::EndTable();
        }

    } else if (settings_category == 1) {
        const auto current_quality = [&] {
            ose::VideoQuality quality;
            quality.anti_aliasing = console.get_int("r_anti_aliasing", 1);
            quality.shadow_quality = console.get_int("r_shadow_quality", 3);
            quality.dynamic_shadows = console.get_int("r_dynamic_shadows", 1) > 0 ? 1 : 0;
            quality.model_detail = console.get_int("r_model_detail", 2);
            quality.texture_filtering = console.get_int("r_texture_filtering", 4);
            quality.shader_detail = console.get_int("r_shader_detail", 1);
            quality.particle_detail = console.get_int("r_particle_detail", 2);
            quality.ambient_occlusion = console.get_int("r_ambient_occlusion", 2);
            quality.parallax = console.get_int("r_parallax", 0);
            quality.hdr = console.get_int("r_hdr", 1);
            quality.fsr = console.get_int("r_fsr", 0);
            return quality;
        };
        const auto apply_quality = [&](const ose::VideoQuality& quality) {
            (void)console.set_cvar("r_anti_aliasing", std::to_string(quality.anti_aliasing));
            (void)console.set_cvar("r_shadow_quality", std::to_string(quality.shadow_quality));
            (void)console.set_cvar("r_dynamic_shadows", std::to_string(quality.dynamic_shadows));
            (void)console.set_cvar("r_model_detail", std::to_string(quality.model_detail));
            (void)console.set_cvar("r_texture_filtering",
                                   std::to_string(quality.texture_filtering));
            (void)console.set_cvar("r_shader_detail", std::to_string(quality.shader_detail));
            (void)console.set_cvar("r_particle_detail", std::to_string(quality.particle_detail));
            (void)console.set_cvar("r_ambient_occlusion",
                                   std::to_string(quality.ambient_occlusion));
            (void)console.set_cvar("r_parallax", std::to_string(quality.parallax));
            (void)console.set_cvar("r_hdr", std::to_string(quality.hdr));
            (void)console.set_cvar("r_fsr", std::to_string(quality.fsr));
        };
        if (start_table("##advanced_video_table")) {
            static constexpr const char* off_on[] = {"Disabled", "Enabled"};
            combo_row("Boost Player Contrast", "Separates characters from the background.",
                      "r_player_contrast", console.get_int("r_player_contrast", 1), off_on, 2);
            combo_row("V-Sync", "Wait for the display refresh.", "vsync",
                      console.get_int("vsync", 0), off_on, 2);
            combo_row("NVIDIA G-Sync / AMD FreeSync",
                      "The swap chain can tear while VSync is off, which a variable-refresh "
                      "display needs. Also enable it in the GPU control panel.",
                      "r_vrr", console.get_int("r_vrr", 0), off_on, 2);
            static constexpr const char* latency[] = {"Disabled", "Enabled", "Enabled + Boost"};
            combo_row("NVIDIA Reflex Low Latency",
                      "How many frames are queued on the GPU. Boost also raises GPU priority. "
                      "This is the Direct3D path, not the NVIDIA Reflex SDK.",
                      "r_low_latency", console.get_int("r_low_latency", 1), latency, 3);
            const bool fps_locked = network && network->welcome_received();
            row("Maximum FPS In Game", "0 is uncapped.", [&] {
                ImGui::BeginDisabled(fps_locked);
                float current = console.get_float("fps_max", 400.0f);
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::SliderFloat("##fps_max", &current, 0.0f, 1000.0f, "%.0f")) {
                    (void)console.set_cvar("fps_max", std::format("{:.0f}", current));
                }
                ImGui::EndDisabled();
            });
            float_row("Maximum FPS In Menus", "Cap while a menu is open.", "fps_max_ui",
                      console.get_float("fps_max_ui", 144.0f), 0.0f, 1000.0f, 0, 0);
            row("Current Video Values Preset", "Low through Very High set the rows below.", [&] {
                static constexpr const char* names[] = {"Low", "Medium", "High", "Very High",
                                                        "Custom"};
                const int matched = static_cast<int>(ose::matching_video_preset(current_quality()));
                int selected = matched;
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::Combo("##video_preset", &selected, names, 5) && selected < 4) {
                    apply_quality(ose::kVideoPresets[selected]);
                    settings_feedback = "Graphics preset applied.";
                }
            });
            static constexpr const char* aa_modes[] = {"None", "2x MSAA", "4x MSAA", "8x MSAA"};
            combo_row("Multisampling Anti-Aliasing Mode", "Smooths geometric edges.",
                      "r_anti_aliasing", console.get_int("r_anti_aliasing", 1), aa_modes, 4);
            static constexpr const char* shadow_quality_modes[] = {"Low", "Medium", "High",
                                                                   "Very High"};
            combo_row("Global Shadow Quality", "Shadow map resolution.", "r_shadow_quality",
                      console.get_int("r_shadow_quality", 3), shadow_quality_modes, 4);
            static constexpr const char* dynamic_shadow_modes[] = {"Off", "All"};
            combo_row("Dynamic Shadows", "Sun shadows from the world and from players.",
                      "r_dynamic_shadows", console.get_int("r_dynamic_shadows", 1) > 0 ? 1 : 0,
                      dynamic_shadow_modes, 2);
            static constexpr const char* model_modes[] = {"Low", "Medium", "High"};
            combo_row("Model / Texture Detail", "Mip bias. Low is blurrier, high is sharper.",
                      "r_model_detail", console.get_int("r_model_detail", 2), model_modes, 3);
            static constexpr const char* filtering_modes[] = {"Bilinear",       "Trilinear",
                                                              "Anisotropic 2x", "Anisotropic 4x",
                                                              "Anisotropic 8x", "Anisotropic 16x"};
            combo_row("Texture Filtering Mode", "How textures are sampled at an angle.",
                      "r_texture_filtering", console.get_int("r_texture_filtering", 4),
                      filtering_modes, 6);
            static constexpr const char* shader_modes[] = {"Low", "High"};
            combo_row("Shader Detail", "High adds image-based specular.", "r_shader_detail",
                      console.get_int("r_shader_detail", 1), shader_modes, 2);
            combo_row("Particle Detail", "Impact sparks.", "r_particle_detail",
                      console.get_int("r_particle_detail", 2), model_modes, 3);
            static constexpr const char* ao_modes[] = {"Disabled", "Medium", "High"};
            combo_row("Ambient Occlusion", "How much the occlusion map darkens crevices.",
                      "r_ambient_occlusion", console.get_int("r_ambient_occlusion", 2), ao_modes,
                      3);
            combo_row("Parallax Occlusion Mapping",
                      "Shifts texture coordinates using the normal map as height.", "r_parallax",
                      console.get_int("r_parallax", 0), off_on, 2);
            static constexpr const char* hdr_modes[] = {"Performance", "Quality"};
            combo_row("High Dynamic Range", "Performance is a fast tonemap. Quality is ACES.",
                      "r_hdr", console.get_int("r_hdr", 1), hdr_modes, 2);
            static constexpr const char* fsr_modes[] = {"Disabled (Highest Quality)",
                                                        "Ultra Quality", "Quality", "Balanced",
                                                        "Performance"};
            combo_row("FidelityFX Super Resolution",
                      "Renders the world at an FSR 1 scale, then sharpens it to the display.",
                      "r_fsr", console.get_int("r_fsr", 0), fsr_modes, 5);
            ImGui::EndTable();
        }

    } else if (settings_category == 2) {
        section("OUTPUT");
        if (start_table("##audio_output_table")) {
            float_row("Master Volume", "Overall game volume.", "volume",
                      console.get_float("volume", 1.0f), 0.0f, 1.0f, 2, 0);
            bool_row("Mute All Audio", "Silence all game output.", "snd_mute");
            ImGui::EndTable();
        }
    } else if (settings_category == 3) {
        draw_game_hud_and_viewmodel();
        const int crosshair_style = console.get_int("cl_crosshairstyle", 4);
        const ImU32 crosshair_color =
            IM_COL32(std::clamp(console.get_int("cl_crosshaircolor_r", 80), 0, 255),
                     std::clamp(console.get_int("cl_crosshaircolor_g", 255), 0, 255),
                     std::clamp(console.get_int("cl_crosshaircolor_b", 120), 0, 255),
                     std::clamp(console.get_int("cl_crosshairalpha", 200), 0, 255));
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
            draw->AddRectFilled(preview_min, preview_max, IM_COL32(14, 17, 21, 255), 8.0f);
            draw->AddRect(preview_min, preview_max, IM_COL32(255, 255, 255, 26), 8.0f, 0, 1.0f);
            draw->AddLine({preview_min.x, preview_center.y}, {preview_max.x, preview_center.y},
                          IM_COL32(255, 255, 255, 12), 1.0f);
            draw->AddLine({preview_center.x, preview_min.y}, {preview_center.x, preview_max.y},
                          IM_COL32(255, 255, 255, 12), 1.0f);
            draw_crosshair_preview(draw, preview_center, 4.0f, crosshair_style,
                                   console.get_float("cl_crosshairsize", 5.0f),
                                   console.get_float("cl_crosshairgap", 0.0f),
                                   console.get_float("cl_crosshairthickness", 0.5f),
                                   console.get_bool("cl_crosshair_t"),
                                   console.get_bool("cl_crosshairdot"),
                                   console.get_bool("cl_crosshair_drawoutline", true),
                                   crosshair_color, crosshair_outline_color);
        }
        section("CROSSHAIR");
        if (start_table("##gameplay_crosshair_table")) {
            static constexpr const char* styles[] = {"Cross", "Dynamic Cross", "Dot", "Circle",
                                                     "Square"};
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
            float_row("Length", "Crosshair line length.", "cl_crosshairsize",
                      console.get_float("cl_crosshairsize", 5.0f), 0.0f, 20.0f, 1, 0);
            float_row("Gap", "Space between lines.", "cl_crosshairgap",
                      console.get_float("cl_crosshairgap", 0.0f), -10.0f, 20.0f, 1, 0);
            float_row("Thickness", "Crosshair line thickness.", "cl_crosshairthickness",
                      console.get_float("cl_crosshairthickness", 0.5f), 0.0f, 8.0f, 1, 0);
            bool_row("T-Style", "Hide the top crosshair line.", "cl_crosshair_t");
            bool_row("Center Dot", "Draw a centre dot.", "cl_crosshairdot");
            bool_row("Outline", "Draw a dark outline.", "cl_crosshair_drawoutline");
            row("Colour", "Crosshair colour and opacity.", [&] {
                float color[4] = {
                    static_cast<float>(console.get_int("cl_crosshaircolor_r", 80)) / 255.0f,
                    static_cast<float>(console.get_int("cl_crosshaircolor_g", 255)) / 255.0f,
                    static_cast<float>(console.get_int("cl_crosshaircolor_b", 120)) / 255.0f,
                    static_cast<float>(console.get_int("cl_crosshairalpha", 200)) / 255.0f};
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::ColorEdit4("##crosshair_colour", color, ImGuiColorEditFlags_NoInputs)) {
                    (void)console.set_cvar("cl_crosshaircolor_r",
                                           std::to_string(static_cast<int>(color[0] * 255.0f)));
                    (void)console.set_cvar("cl_crosshaircolor_g",
                                           std::to_string(static_cast<int>(color[1] * 255.0f)));
                    (void)console.set_cvar("cl_crosshaircolor_b",
                                           std::to_string(static_cast<int>(color[2] * 255.0f)));
                    (void)console.set_cvar("cl_crosshairalpha",
                                           std::to_string(static_cast<int>(color[3] * 255.0f)));
                }
            });
            row("Outline Colour", "Outline colour and opacity.", [&] {
                float color[4] = {
                    static_cast<float>(console.get_int("cl_crosshairoutline_r", 0)) / 255.0f,
                    static_cast<float>(console.get_int("cl_crosshairoutline_g", 0)) / 255.0f,
                    static_cast<float>(console.get_int("cl_crosshairoutline_b", 0)) / 255.0f,
                    static_cast<float>(console.get_int("cl_crosshairoutline_a", 180)) / 255.0f};
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::ColorEdit4("##crosshair_outline_colour", color,
                                      ImGuiColorEditFlags_NoInputs)) {
                    (void)console.set_cvar("cl_crosshairoutline_r",
                                           std::to_string(static_cast<int>(color[0] * 255.0f)));
                    (void)console.set_cvar("cl_crosshairoutline_g",
                                           std::to_string(static_cast<int>(color[1] * 255.0f)));
                    (void)console.set_cvar("cl_crosshairoutline_b",
                                           std::to_string(static_cast<int>(color[2] * 255.0f)));
                    (void)console.set_cvar("cl_crosshairoutline_a",
                                           std::to_string(static_cast<int>(color[3] * 255.0f)));
                }
            });
            ImGui::EndTable();
        }
    } else {
        section("MOUSE");
        if (start_table("##input_mouse_table")) {
            row("Keyboard Layout", "Displayed key names follow this layout.",
                [&] { ImGui::TextUnformatted(platform.keyboard_layout_name().c_str()); });
            float_row("Sensitivity", "reference mouse sensitivity multiplier.", "sensitivity",
                      console.get_float("sensitivity", 2.5f), 0.0001f, 8.0f, 2,
                      ImGuiSliderFlags_Logarithmic);
            float_row("Horizontal Sensitivity", "Degrees per mouse count.", "m_yaw",
                      console.get_float("m_yaw", 0.022f), 0.001f, 1.0f, 3, 0);
            float_row("Vertical Sensitivity", "Vertical degrees per mouse count.", "m_pitch",
                      console.get_float("m_pitch", 0.022f), 0.001f, 1.0f, 3, 0);
            bool_row("Invert Vertical Look", "Reverse vertical mouse movement.", "mouse_inverty");
            float_row("Vertical Scale", "Scale vertical sensitivity.", "sensitivity_y_scale",
                      console.get_float("sensitivity_y_scale", 1.0f), 0.1f, 2.0f, 2, 0);
            int_row("Mouse DPI", "Mouse DPI used for the distance readout.", "dpi",
                    console.get_int("dpi", mouse_dpi), 100, 32000, 100);
            row("360 Distance", "Approximate distance for a full turn.", [&] {
                const int dpi = std::max(console.get_int("dpi", mouse_dpi), 100);
                const float sensitivity = std::max(console.get_float("sensitivity", 2.5f), 0.0001f);
                const float yaw = std::max(console.get_float("m_yaw", 0.022f), 0.001f);
                const float cm360 = 914.4f / (static_cast<float>(dpi) * sensitivity * yaw);
                ImGui::Text("%.2f cm", cm360);
            });
            ImGui::EndTable();
        }
        section("KEY BINDINGS");
        ImGui::TextDisabled("Keyboard layout: %s", platform.keyboard_layout_name().c_str());
        ImGui::TextDisabled("Bindings use physical key positions.");
        ImGui::Spacing();
        if (ImGui::BeginTable("bindings", 2,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp |
                                  ImGuiTableFlags_BordersInnerH)) {
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 0.55f);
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
                const std::string key = platform.scancode_display_name(platform.binding(action));
                if (ImGui::Button((key + "##bind" + std::to_string(i)).c_str(), {-1.0f, 26.0f})) {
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
            set_default("cl_showfps", "0");
            set_default("cl_radar_scale", "0.7");
            set_default("safezonex", "1.0");
            set_default("safezoney", "1.0");
            current_display_mode = DisplayMode::windowed;
            settings_width = 1280;
            settings_height = 720;
            settings_refresh_hz = 0;
        } else if (settings_category == 1) {
            set_default("r_player_contrast", "1");
            set_default("vsync", "0");
            set_default("r_vrr", "0");
            set_default("r_low_latency", "1");
            set_default("fps_max", "400");
            set_default("fps_max_ui", "144");
            set_default("r_anti_aliasing", "1");
            set_default("r_shadow_quality", "3");
            set_default("r_dynamic_shadows", "1");
            set_default("r_model_detail", "2");
            set_default("r_texture_filtering", "4");
            set_default("r_shader_detail", "1");
            set_default("r_particle_detail", "2");
            set_default("r_ambient_occlusion", "2");
            set_default("r_parallax", "0");
            set_default("r_hdr", "1");
            set_default("r_fsr", "0");
            set_default("r_perf_overlay", "0");
            set_default("r_hero_textures", "1");
            set_default("r_hero_budget_mb", "64");
            set_default("r_shadows", "1");
        } else if (settings_category == 2) {
            set_default("volume", "1.0");
            set_default("snd_mute", "0");
        } else if (settings_category == 3) {
            set_default("cl_crosshairstyle", "4");
            set_default("cl_crosshairsize", "5");
            set_default("cl_crosshairgap", "0");
            set_default("cl_crosshairthickness", "0.5");
            set_default("cl_crosshair_t", "0");
            set_default("cl_crosshairdot", "0");
            set_default("cl_crosshair_drawoutline", "1");
            set_default("cl_crosshaircolor_r", "80");
            set_default("cl_crosshaircolor_g", "255");
            set_default("cl_crosshaircolor_b", "120");
            set_default("cl_crosshairalpha", "200");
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
        if (!platform.set_display_mode(current_display_mode, settings_width, settings_height,
                                       settings_refresh_hz, settings_error)) {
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
