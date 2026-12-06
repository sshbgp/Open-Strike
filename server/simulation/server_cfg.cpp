#include "server/simulation/server_cfg.h"

#include <format>
#include <string>

namespace ose::server {
namespace {

[[nodiscard]] CvarRange range(float min, float max) {
    return {true, min, true, max};
}

[[nodiscard]] std::string number(double value) {
    return std::format("{}", value);
}

} // namespace

void register_match_cvars(Console& console, const game::MatchConfig& d) {
    console.register_cvar("mp_freezetime", number(d.freeze_time),
                          "Seconds players are frozen at round start", CvarFlags::none, {},
                          range(0.0f, 60.0f));
    console.register_cvar("mp_roundtime", number(d.round_time / 60.0), "Round length in minutes",
                          CvarFlags::none, {}, range(0.25f, 60.0f));
    console.register_cvar("mp_c4timer", number(d.bomb_timer), "Seconds from plant to explosion",
                          CvarFlags::none, {}, range(10.0f, 90.0f));
    console.register_cvar("mp_round_restart_delay", number(d.round_end_delay),
                          "Seconds between round end and the next round", CvarFlags::none, {},
                          range(0.0f, 30.0f));
    console.register_cvar("mp_halftime_delay", number(d.halftime_delay),
                          "Seconds of the halftime break", CvarFlags::none, {},
                          range(0.0f, 300.0f));
    console.register_cvar("mp_buytime", number(d.buy_time),
                          "Seconds after round start that buying is allowed", CvarFlags::none, {},
                          range(0.0f, 600.0f));
    console.register_cvar("mp_maxrounds", std::to_string(d.max_rounds),
                          "Regulation rounds (24 = first to 13)", CvarFlags::none, {},
                          range(2.0f, 60.0f));
    console.register_cvar("mp_startmoney", std::to_string(d.starting_money),
                          "Money at the start of each half", CvarFlags::none, {},
                          range(0.0f, 65535.0f));
    console.register_cvar("mp_maxmoney", std::to_string(d.max_money), "Money cap", CvarFlags::none,
                          {}, range(0.0f, 65535.0f));
    console.register_cvar("hostname", "Open-Strike server", "Server name shown in logs");
}

game::MatchConfig match_config_from_cvars(const Console& console, game::MatchConfig base) {
    base.freeze_time = console.get_float("mp_freezetime", static_cast<float>(base.freeze_time));
    base.round_time =
        60.0 * console.get_float("mp_roundtime", static_cast<float>(base.round_time / 60.0));
    base.bomb_timer = console.get_float("mp_c4timer", static_cast<float>(base.bomb_timer));
    base.round_end_delay =
        console.get_float("mp_round_restart_delay", static_cast<float>(base.round_end_delay));
    base.halftime_delay =
        console.get_float("mp_halftime_delay", static_cast<float>(base.halftime_delay));
    base.buy_time = console.get_float("mp_buytime", static_cast<float>(base.buy_time));
    base.max_rounds = console.get_int("mp_maxrounds", base.max_rounds);
    base.starting_money = console.get_int("mp_startmoney", base.starting_money);
    base.max_money = console.get_int("mp_maxmoney", base.max_money);
    return base;
}

} // namespace ose::server
