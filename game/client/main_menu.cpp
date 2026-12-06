#include "game/client/main_menu.h"

#include "game/ui/front_end.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

// Main menu (rebuilt 2026-12): editorial layout. A quiet wordmark top-left, four large section
// names down the left, and on the right a plain list of modes; the chosen mode opens inline with
// its options and one primary action. Calm colour, one accent, generous spacing, short motion.

namespace ose::client {
namespace {

namespace fe = ui::fe;

constexpr ImU32 kInk = IM_COL32(236, 239, 243, 255);
constexpr ImU32 kSoft = IM_COL32(236, 239, 243, 120);
constexpr ImU32 kFaint = IM_COL32(236, 239, 243, 46);
constexpr ImU32 kLine = IM_COL32(255, 255, 255, 22);

struct Mode {
    const char* title;
    const char* line; // one-line description
    SessionMode mode;
    bool picks_map;
    bool bots;
    bool online;
};

constexpr std::array<const char*, 4> kSections{"Play", "Practice", "Movement", "Online"};
const std::array<std::vector<Mode>, 4> kModes{{
    {{"Competitive", "Bomb defusal on a local server. Bots plant and defuse.",
      SessionMode::competitive, true, true, false},
     {"Deathmatch", "Everyone for themselves against bots. Instant respawn.",
      SessionMode::deathmatch, true, true, false},
     {"Team deathmatch", "Attackers against defenders, you and four bots per side.",
      SessionMode::team_deathmatch, true, true, false},
     {"Duel", "One bot, one map, one gunfight at a time.", SessionMode::duel, true, true, false}},
    {{"Aim range", "Static, strafing and far targets with accuracy stats.", SessionMode::practice,
      true, false, false},
     {"Free roam", "An empty map to learn angles and test weapons.", SessionMode::freeplay, true,
      false, false}},
    {{"Surf", "Slide the ramps, air-strafe for speed, beat the clock.", SessionMode::surf, false,
      false, false},
     {"Climb", "Jump course with checkpoints. Touch the floor and you restart.", SessionMode::kz,
      false, false, false}},
    {{"Direct connect", "Join a dedicated server by address.", SessionMode::none, false, false,
      true}},
}};

// Every playable map in assets/maps (compiled .bsp preferred over its .wmap source), the
// default map first. Scanned once per menu visit is fine: the folder is small.
const std::vector<std::string>& available_maps() {
    static std::vector<std::string> maps;
    static double scanned_at = -10.0;
    const double now = ImGui::GetTime();
    if (now - scanned_at < 2.0) {
        return maps;
    }
    scanned_at = now;
    maps.clear();
    std::error_code ec;
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator("assets/maps", ec)) {
        const auto ext = entry.path().extension();
        const auto stem = entry.path().stem().string();
        if ((ext == ".wmap" || ext == ".bsp") && !stem.starts_with("wrench_")) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    for (const auto& file : files) {
        auto bsp = file;
        bsp.replace_extension(".bsp");
        if (file.extension() == ".wmap" && std::filesystem::exists(bsp, ec)) {
            continue; // the compiled package is listed instead
        }
        if (file.stem() == "default") {
            maps.insert(maps.begin(), file.generic_string());
        } else {
            maps.push_back(file.generic_string());
        }
    }
    return maps;
}

// A text row that reacts to the mouse; returns true when clicked.
bool text_row(const char* id, ImVec2 pos, ImVec2 size) {
    ImGui::SetCursorScreenPos(pos);
    return ImGui::InvisibleButton(id, size);
}

// Small pill choices drawn as plain words; returns the picked index.
int word_choice(const char* id, std::span<const char* const> words, int selected, ImVec2 pos,
                ImDrawList* draw) {
    float x = pos.x;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const float w = fe::text_width(0, 16.0f, words[i]) + 24.0f;
        ImGui::PushID(id);
        ImGui::PushID(static_cast<int>(i));
        if (text_row("##w", {x, pos.y}, {w, 34.0f})) {
            selected = static_cast<int>(i);
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        ImGui::PopID();
        const bool on = static_cast<int>(i) == selected;
        draw->AddRect({x, pos.y}, {x + w, pos.y + 34.0f},
                      on ? fe::kAccent : (hovered ? kSoft : kLine), 17.0f, 0, 1.0f);
        fe::text(draw, on ? 1 : 0, 16.0f, {x + 12.0f, pos.y + 7.0f}, on ? kInk : kSoft, words[i]);
        x += w + 8.0f;
    }
    return selected;
}

} // namespace

void draw_main_menu(MainMenuContext& ctx) {
    auto& [console, now, has_map, running, settings_open, menu_tab, menu_card, menu_map,
           menu_address, menu_status, player_name, start_session, start_network, console_key] = ctx;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float u = std::clamp(display.y / 1080.0f, 0.7f, 2.0f); // layout scale

    // Backdrop: the live scene (blurred by the caller) under one even, left-weighted shade.
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    if (!has_map) {
        fe::backdrop(bg, display, static_cast<float>(now), 1.0f);
    }
    bg->AddRectFilledMultiColor({0, 0}, display, IM_COL32(6, 8, 11, 235), IM_COL32(6, 8, 11, 150),
                                IM_COL32(6, 8, 11, 150), IM_COL32(6, 8, 11, 235));

    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##main_menu", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    menu_tab = std::clamp(menu_tab, 0, static_cast<int>(kSections.size()) - 1);

    static int shown_tab = -1;
    static double changed_at = 0.0;
    if (shown_tab != menu_tab) {
        shown_tab = menu_tab;
        changed_at = now;
    }
    const float appear = fe::ease_out(static_cast<float>(now - changed_at) / 0.3f);

    const float margin = 72.0f * u;
    // Top bar: wordmark left; player, settings and quit right.
    fe::text(draw, 1, 18.0f * u, {margin, 44.0f * u}, kInk, "OPEN-STRIKE");
    {
        float x = display.x - margin;
        const auto top_link = [&](const char* id, const char* label) {
            const float w = fe::text_width(0, 16.0f * u, label);
            x -= w;
            const bool clicked = text_row(id, {x, 40.0f * u}, {w, 28.0f * u});
            fe::text(draw, 0, 16.0f * u, {x, 44.0f * u}, ImGui::IsItemHovered() ? kInk : kSoft,
                     label);
            x -= 36.0f * u;
            return clicked;
        };
        if (top_link("##quit", "Quit")) {
            running = false;
        }
        if (top_link("##settings", "Settings")) {
            settings_open = true;
        }
        const float w = fe::text_width(0, 16.0f * u, player_name.c_str());
        x -= w;
        fe::text(draw, 0, 16.0f * u, {x, 44.0f * u}, kFaint, player_name.c_str());
    }

    // Left: sections as large words.
    const float list_top = display.y * 0.30f;
    for (std::size_t i = 0; i < kSections.size(); ++i) {
        const float size = 64.0f * u;
        const ImVec2 pos{margin, list_top + static_cast<float>(i) * 84.0f * u};
        ImGui::PushID(static_cast<int>(i));
        if (text_row("##section", pos,
                     {fe::text_width(1, size, kSections[i]) + 24.0f * u, size + 8.0f * u})) {
            menu_tab = static_cast<int>(i);
            menu_status.clear();
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        const bool on = static_cast<int>(i) == menu_tab;
        fe::text(draw, 1, size, pos, on ? kInk : (hovered ? kSoft : kFaint), kSections[i]);
        if (on) {
            draw->AddRectFilled({margin - 28.0f * u, pos.y + size * 0.42f},
                                {margin - 14.0f * u, pos.y + size * 0.42f + 3.0f * u}, fe::kAccent);
        }
    }

    // Right: the section's modes; the chosen one opens with options and the action.
    const std::vector<Mode>& modes = kModes[static_cast<std::size_t>(menu_tab)];
    int& chosen = menu_card[static_cast<std::size_t>(menu_tab)];
    chosen = std::clamp(chosen, 0, static_cast<int>(modes.size()) - 1);
    const float col_x = display.x * 0.50f;
    const float col_w = display.x - col_x - margin;
    float y = list_top + (1.0f - appear) * 16.0f * u;
    for (std::size_t i = 0; i < modes.size(); ++i) {
        const Mode& m = modes[i];
        const bool open = static_cast<int>(i) == chosen;
        draw->AddLine({col_x, y}, {col_x + col_w, y}, kLine);
        ImGui::PushID(static_cast<int>(i));
        if (text_row("##mode", {col_x, y}, {col_w, 76.0f * u})) {
            chosen = static_cast<int>(i);
            menu_status.clear();
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        fe::text(draw, 1, 28.0f * u, {col_x, y + 14.0f * u}, open || hovered ? kInk : kSoft,
                 m.title);
        fe::text(draw, 0, 15.0f * u, {col_x, y + 48.0f * u}, open ? kSoft : kFaint, m.line);
        if (open) {
            draw->AddCircleFilled({col_x + col_w - 6.0f * u, y + 30.0f * u}, 4.0f * u, fe::kAccent);
        }
        y += 84.0f * u;
        if (!open) {
            continue;
        }
        // Options for the open mode.
        if (m.picks_map) {
            const auto& maps = available_maps();
            std::vector<std::string> names;
            for (const auto& path : maps) {
                names.push_back(std::filesystem::path(path).stem().string());
            }
            std::vector<const char*> labels;
            for (const auto& n : names) {
                labels.push_back(n.c_str());
            }
            fe::text(draw, 1, 13.0f * u, {col_x, y}, kSoft, "MAP");
            if (!labels.empty()) {
                menu_map = word_choice("##map", labels,
                                       std::clamp(menu_map, 0, static_cast<int>(labels.size()) - 1),
                                       {col_x, y + 20.0f * u}, draw);
            } else {
                fe::text(draw, 0, 16.0f * u, {col_x, y + 26.0f * u}, kSoft,
                         "No maps in assets/maps");
            }
            y += 70.0f * u;
        }
        if (m.bots) {
            static constexpr std::array<const char*, 4> kLevels{"Easy", "Normal", "Hard", "Expert"};
            fe::text(draw, 1, 13.0f * u, {col_x, y}, kSoft, "BOTS");
            const int level = std::clamp(console.get_int("bot_difficulty", 1), 0, 3);
            if (const int picked =
                    word_choice("##level", kLevels, level, {col_x, y + 20.0f * u}, draw);
                picked != level) {
                (void)console.set_cvar("bot_difficulty", std::to_string(picked));
            }
            y += 70.0f * u;
        }
        if (m.online) {
            fe::text(draw, 1, 13.0f * u, {col_x, y}, kSoft, "ADDRESS");
            ImGui::SetCursorScreenPos({col_x, y + 20.0f * u});
            ImGui::SetNextItemWidth(std::min(col_w, 420.0f * u));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(255, 255, 255, 14));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {12.0f * u, 8.0f * u});
            ImGui::InputTextWithHint("##address", "ip:port", menu_address, sizeof(menu_address));
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            y += 74.0f * u;
        }
        // Primary action: one solid button.
        const char* action = m.online ? "Connect" : "Start";
        const ImVec2 bmin{col_x, y + 4.0f * u};
        const ImVec2 bsize{180.0f * u, 52.0f * u};
        const bool go = text_row("##go", bmin, bsize) ||
                        (ImGui::IsKeyPressed(ImGuiKey_Enter) && !ImGui::GetIO().WantTextInput);
        const bool hot = ImGui::IsItemHovered();
        draw->AddRectFilled(bmin, {bmin.x + bsize.x, bmin.y + bsize.y},
                            hot ? fe::kAmber : fe::kAccent, 26.0f * u);
        fe::text_centered(draw, 1, 18.0f * u, {bmin.x + bsize.x * 0.5f, bmin.y + bsize.y * 0.5f},
                          IM_COL32(12, 12, 14, 255), action);
        if (go) {
            if (m.online) {
                if (std::string error; !start_network(menu_address, error)) {
                    menu_status = error;
                }
            } else {
                const auto& maps = available_maps();
                const std::string path = m.picks_map && !maps.empty()
                                             ? maps[static_cast<std::size_t>(std::clamp(
                                                   menu_map, 0, static_cast<int>(maps.size()) - 1))]
                                             : std::string{};
                if (!start_session(m.mode, path)) {
                    menu_status = "Could not load the map.";
                }
            }
        }
        if (!menu_status.empty()) {
            fe::text(draw, 0, 15.0f * u, {bmin.x + bsize.x + 20.0f * u, bmin.y + 16.0f * u},
                     fe::kDanger, menu_status.c_str());
        }
        y += 80.0f * u;
    }
    draw->AddLine({col_x, y}, {col_x + col_w, y}, kLine);

    const std::string hint =
        "Enter  start        " + ctx.console_key + "  console        Esc  back";
    fe::text(draw, 0, 15.0f * u, {margin, display.y - 52.0f * u}, kSoft, hint.c_str());
    ImGui::End();
    ImGui::PopStyleVar(2);
}

} // namespace ose::client
