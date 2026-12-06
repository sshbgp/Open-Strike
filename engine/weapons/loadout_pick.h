#pragma once

#include <string_view>

namespace ose {

// The buy menu sells one gun from each pair. The other stays in the catalog.
struct LoadoutPicks {
    std::string_view pistol = "usp_s";  // usp_s or p2000, defenders
    std::string_view rifle = "rifle";   // rifle (M4A4) or m4a1s, defenders
    std::string_view heavy = "deagle";  // deagle or r8, both teams
};

enum class LoadoutGroupId : unsigned char { pistol, rifle, heavy, count };

struct LoadoutGroup {
    LoadoutGroupId id;
    const char* cvar;
    const char* label;
    unsigned char team; // 0 = both teams, 2 = defenders
    const char* fallback;
    const char* a;
    const char* b;
};

inline constexpr LoadoutGroup kLoadoutGroups[] = {
    {LoadoutGroupId::pistol, "loadout_pistol", "PISTOL", 2, "usp_s", "usp_s", "p2000"},
    {LoadoutGroupId::rifle, "loadout_rifle", "RIFLE", 2, "rifle", "rifle", "m4a1s"},
    {LoadoutGroupId::heavy, "loadout_heavy", "HEAVY PISTOL", 0, "deagle", "deagle", "r8"},
};

[[nodiscard]] inline std::string_view loadout_raw(LoadoutGroupId id, const LoadoutPicks& picks) {
    switch (id) {
    case LoadoutGroupId::pistol:
        return picks.pistol;
    case LoadoutGroupId::rifle:
        return picks.rifle;
    case LoadoutGroupId::heavy:
        return picks.heavy;
    case LoadoutGroupId::count:
        break;
    }
    return {};
}

[[nodiscard]] inline std::string_view loadout_choice(const LoadoutGroup& group,
                                                     const LoadoutPicks& picks) {
    const std::string_view raw = loadout_raw(group.id, picks);
    if (raw == group.a || raw == group.b) {
        return raw;
    }
    return group.fallback;
}

[[nodiscard]] inline bool loadout_group_visible(const LoadoutGroup& group, unsigned char team) {
    return team == 0 || group.team == 0 || team == group.team;
}

// True when this gun is the one the buy menu should offer. Team rules are separate.
[[nodiscard]] inline bool weapon_in_loadout(std::string_view id, unsigned char team,
                                            const LoadoutPicks& picks) {
    for (const LoadoutGroup& group : kLoadoutGroups) {
        if (id != group.a && id != group.b) {
            continue;
        }
        if (!loadout_group_visible(group, team)) {
            return true;
        }
        return id == loadout_choice(group, picks);
    }
    return true;
}

[[nodiscard]] inline const char* loadout_cvar_for(std::string_view id) {
    for (const LoadoutGroup& group : kLoadoutGroups) {
        if (id == group.a || id == group.b) {
            return group.cvar;
        }
    }
    return nullptr;
}

} // namespace ose
