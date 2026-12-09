#include "game/client/main_menu.h"

#include "engine/renderer/icons.h"
#include "game/ui/front_end.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace ose::client {
namespace {

namespace fe = ui::fe;

constexpr ImU32 kInk = IM_COL32(240, 244, 248, 255);
constexpr ImU32 kSoft = IM_COL32(170, 180, 190, 255);
constexpr ImU32 kFaint = IM_COL32(110, 122, 134, 220);
constexpr ImU32 kLine = IM_COL32(255, 255, 255, 24);

struct Mode {
    const char* title;
    const char* line;
    const char* tag;
    const char* glyph;
    ImU32 accent;
    SessionMode mode;
    bool picks_map;
    bool bots;
    bool online;
};

constexpr std::array<fe::NavItem, 3> kNavigation{{
    {ICON_ATTACKER, "Play"},
    {ICON_TARGET, "Practice"},
    {ICON_GLOBE, "Online"},
}};
const std::array<std::vector<Mode>, 3> kModes{{
    {{"Competitive", "Rounds, economy and bomb objectives", "5V5 / OBJECTIVES", ICON_BOMBSITE,
      IM_COL32(233, 170, 72, 255), SessionMode::competitive, true, true, false},
     {"Deathmatch", "Warm up in a fast free-for-all", "FREE FOR ALL", ICON_CROSSHAIR,
      IM_COL32(236, 110, 92, 255), SessionMode::deathmatch, true, true, false},
     {"Team deathmatch", "Attackers versus defenders", "TEAM PLAY", ICON_USERS,
      IM_COL32(91, 166, 255, 255), SessionMode::team_deathmatch, true, true, false},
     {"Duel", "A focused one-on-one gunfight", "1V1", ICON_ATTACKER, IM_COL32(173, 132, 255, 255),
      SessionMode::duel, true, true, false}},
    {{"Aim range", "Tune your aim against moving targets", "TRAINING", ICON_TARGET,
      IM_COL32(91, 204, 174, 255), SessionMode::practice, true, false, false},
     {"Free roam", "Explore the map and test your loadout", "SANDBOX", ICON_FLY,
      IM_COL32(91, 166, 255, 255), SessionMode::freeplay, true, false, false}},
    {{"Direct connect", "Join a server using its address", "MULTIPLAYER", ICON_SERVER,
      IM_COL32(91, 166, 255, 255), SessionMode::none, false, false, true}},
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

int word_choice(const char* id, const std::vector<std::string>& words, int selected, ImVec2 pos,
                float scale, ImDrawList* draw) {
    float x = pos.x;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const float w = fe::text_width(0, 14.0f * scale, words[i].c_str()) + 26.0f * scale;
        ImGui::PushID(id);
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetCursorScreenPos({x, pos.y});
        if (ImGui::InvisibleButton("##choice", {w, 34.0f * scale})) {
            selected = static_cast<int>(i);
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        ImGui::PopID();
        const bool on = static_cast<int>(i) == selected;
        draw->AddRectFilled(
            {x, pos.y}, {x + w, pos.y + 34.0f * scale},
            on ? fe::kAccentSoft
               : (hovered ? IM_COL32(255, 255, 255, 18) : IM_COL32(255, 255, 255, 8)),
            7.0f * scale);
        draw->AddRect({x, pos.y}, {x + w, pos.y + 34.0f * scale}, on ? fe::kAccent : kLine,
                      7.0f * scale);
        fe::text(draw, on ? 1 : 0, 14.0f * scale, {x + 13.0f * scale, pos.y + 8.0f * scale},
                 on ? fe::kAccent : kSoft, words[i].c_str());
        x += w + 8.0f * scale;
    }
    return selected;
}

} // namespace

void draw_main_menu(MainMenuContext& ctx) {
    auto& [console, now, has_map, running, settings_open, menu_tab, menu_card, menu_map,
           menu_address, menu_status, player_name, start_session, start_network, console_key] = ctx;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float u = std::clamp(display.y / 900.0f, 0.75f, 1.25f);
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    if (!has_map) {
        fe::backdrop(bg, display, static_cast<float>(now), 1.0f);
    }
    bg->AddRectFilledMultiColor({0, 0}, display, IM_COL32(5, 8, 12, 242), IM_COL32(8, 13, 19, 174),
                                IM_COL32(8, 13, 19, 188), IM_COL32(5, 8, 12, 246));

    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(display);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##main_menu", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    menu_tab = std::clamp(menu_tab, 0, static_cast<int>(kNavigation.size()) - 1);
    const fe::NavResult nav =
        fe::side_nav(kNavigation, menu_tab, settings_open, player_name.c_str());
    if (nav.clicked >= 0) {
        menu_tab = nav.clicked;
        menu_status.clear();
    }
    if (nav.settings) {
        settings_open = true;
    }
    if (nav.quit) {
        running = false;
    }

    const float content_x = fe::side_nav_width() + 52.0f * u;
    const float content_right = display.x - 48.0f * u;
    const float content_w = std::max(320.0f, content_right - content_x);
    const float top = 52.0f * u;
    fe::text(draw, 0, 12.0f * u, {content_x, top}, fe::kAccent, "OPEN-STRIKE  /  FRONTLINE");
    fe::text(draw, 1, 34.0f * u, {content_x, top + 24.0f * u}, kInk,
             menu_tab == 0   ? "Choose your match"
             : menu_tab == 1 ? "Build your aim"
                             : "Join a server");
    const char* subtitle = menu_tab == 0   ? "Select a mode and set up your session."
                           : menu_tab == 1 ? "Train at your pace. Your settings stay in sync."
                                           : "Connect directly to an Open-Strike server.";
    fe::text(draw, 0, 15.0f * u, {content_x, top + 68.0f * u}, kSoft, subtitle);

    const std::vector<Mode>& modes = kModes[static_cast<std::size_t>(menu_tab)];
    int& chosen = menu_card[static_cast<std::size_t>(menu_tab)];
    chosen = std::clamp(chosen, 0, static_cast<int>(modes.size()) - 1);
    const float gap = 14.0f * u;
    const float card_w = (content_w - gap) * 0.5f;
    const float card_h = 142.0f * u;
    const float cards_y = top + 112.0f * u;
    const int columns = modes.size() == 1 ? 1 : 2;
    for (std::size_t i = 0; i < modes.size(); ++i) {
        const int col = static_cast<int>(i) % columns;
        const int row = static_cast<int>(i) / columns;
        const ImVec2 size{columns == 1 ? content_w : card_w, card_h};
        const ImVec2 pos{content_x + static_cast<float>(col) * (card_w + gap),
                         cards_y + static_cast<float>(row) * (card_h + gap)};
        ImGui::SetCursorScreenPos(pos);
        const Mode& mode = modes[i];
        ImGui::PushID(static_cast<int>(i));
        if (fe::mode_card("##mode", {mode.title, mode.line, mode.tag, mode.glyph, mode.accent},
                          size, static_cast<int>(i) == chosen,
                          menu_tab * 8 + static_cast<int>(i))) {
            chosen = static_cast<int>(i);
            menu_status.clear();
        }
        ImGui::PopID();
    }

    const Mode& active = modes[static_cast<std::size_t>(chosen)];
    const int rows = (static_cast<int>(modes.size()) + columns - 1) / columns;
    float options_y = cards_y + static_cast<float>(rows) * (card_h + gap) + 18.0f * u;
    draw->AddLine({content_x, options_y}, {content_right, options_y}, kLine, 1.0f);
    options_y += 20.0f * u;
    fe::text(draw, 1, 12.0f * u, {content_x, options_y}, fe::kAccent, "SESSION SETUP");
    options_y += 26.0f * u;

    if (active.picks_map) {
        const auto& maps = available_maps();
        std::vector<std::string> names;
        names.reserve(maps.size());
        for (const auto& path : maps) {
            names.push_back(std::filesystem::path(path).stem().string());
        }
        fe::text(draw, 1, 11.0f * u, {content_x, options_y}, kFaint, "MAP");
        if (!names.empty()) {
            menu_map = word_choice("##map", names,
                                   std::clamp(menu_map, 0, static_cast<int>(names.size()) - 1),
                                   {content_x, options_y + 18.0f * u}, u, draw);
        } else {
            fe::text(draw, 0, 14.0f * u, {content_x, options_y + 20.0f * u}, kSoft,
                     "No playable maps found.");
        }
    }

    const float detail_x = content_x + content_w * 0.52f;
    if (active.bots) {
        static const std::vector<std::string> kLevels{"Easy", "Normal", "Hard", "Expert"};
        fe::text(draw, 1, 11.0f * u, {detail_x, options_y}, kFaint, "BOT DIFFICULTY");
        const int level = std::clamp(console.get_int("bot_difficulty", 1), 0, 3);
        if (const int picked =
                word_choice("##level", kLevels, level, {detail_x, options_y + 18.0f * u}, u, draw);
            picked != level) {
            (void)console.set_cvar("bot_difficulty", std::to_string(picked));
        }
    } else if (active.online) {
        fe::text(draw, 1, 11.0f * u, {content_x, options_y}, kFaint, "SERVER ADDRESS");
        ImGui::SetCursorScreenPos({content_x, options_y + 18.0f * u});
        ImGui::SetNextItemWidth(std::min(content_w, 460.0f * u));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(255, 255, 255, 12));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(255, 255, 255, 20));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f * u);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {12.0f * u, 9.0f * u});
        ImGui::InputTextWithHint("##address", "address:port", menu_address, sizeof(menu_address));
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    } else {
        fe::text(draw, 0, 14.0f * u, {detail_x, options_y + 20.0f * u}, kSoft, "No bots required");
    }

    const float action_y = display.y - 100.0f * u;
    ImGui::SetCursorScreenPos({content_x, action_y});
    const ImVec2 action_size{180.0f * u, 48.0f * u};
    const bool start = fe::button(active.online ? "Connect##start" : "Start match##start",
                                  action_size, fe::ButtonStyle::primary, 100 + menu_tab);
    if (start || (ImGui::IsKeyPressed(ImGuiKey_Enter) && !ImGui::GetIO().WantTextInput)) {
        if (active.online) {
            if (std::string error; !start_network(menu_address, error)) {
                menu_status = error;
            }
        } else {
            const auto& maps = available_maps();
            const std::string path = active.picks_map && !maps.empty()
                                         ? maps[static_cast<std::size_t>(std::clamp(
                                               menu_map, 0, static_cast<int>(maps.size()) - 1))]
                                         : std::string{};
            if (!start_session(active.mode, path)) {
                menu_status = "Could not load the map.";
            }
        }
    }
    if (!menu_status.empty()) {
        fe::text(draw, 0, 13.0f * u, {content_x + action_size.x + 18.0f * u, action_y + 15.0f * u},
                 fe::kDanger, menu_status.c_str());
    }
    const std::string hint = "ENTER  Start        " + ctx.console_key + "  Console";
    fe::text(draw, 0, 12.0f * u, {content_x, display.y - 30.0f * u}, kFaint, hint.c_str());
    ImGui::End();
    ImGui::PopStyleVar(2);
}

} // namespace ose::client
