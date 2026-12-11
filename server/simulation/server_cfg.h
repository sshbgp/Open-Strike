#pragma once

#include "engine/console/console.h"
#include "game/rules/match.h"

namespace ose::server {

// Source-style match cvars for the dedicated server (mp_freezetime, mp_roundtime, ...), so match
// rules live in .cfg files (cfg/gamemode_competitive.cfg, cfg/server.cfg) instead of code.
// Defaults come from `defaults`; values are clamped to sane ranges.
void register_match_cvars(Console& console, const game::MatchConfig& defaults = {});

// Reads the cvars back into a MatchConfig (mp_roundtime is in minutes, like CS).
[[nodiscard]] game::MatchConfig match_config_from_cvars(const Console& console,
                                                        game::MatchConfig base = {});

} // namespace ose::server
