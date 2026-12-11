// Open-Strike shooting laboratory.
//
// Headless deterministic scenarios for weapon fire rate, recoil, spread, damage,
// armor and wall penetration. Prints CSV/summary data for regression review.

#include "engine/weapons/combat.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"

#include <cmath>
#include <cstdio>
#include <string_view>

namespace {

using namespace ose;

[[nodiscard]] CombatTarget make_target(float x, float health = 100.0f) {
    CombatTarget target;
    target.id = 1;
    target.health = health;
    target.hitboxes.boxes[hit_group_index(HitGroup::head)] =
        Aabb{{x, -8.0f, 56.0f}, {x + 16.0f, 8.0f, 72.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::chest)] =
        Aabb{{x, -10.0f, 36.0f}, {x + 16.0f, 10.0f, 56.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::stomach)] =
        Aabb{{x, -10.0f, 16.0f}, {x + 16.0f, 10.0f, 36.0f}};
    target.hitboxes.boxes[hit_group_index(HitGroup::legs)] =
        Aabb{{x, -10.0f, 0.0f}, {x + 16.0f, 10.0f, 16.0f}};
    return target;
}

[[nodiscard]] FireContext aim_from_origin(float z, uint64_t seed) {
    FireContext ctx;
    ctx.origin = {0.0f, 0.0f, z};
    ctx.direction = {1.0f, 0.0f, 0.0f};
    ctx.grounded = true;
    ctx.rng_seed = seed;
    return ctx;
}

void run_spray() {
    Weapon weapon{weapon_def(find_weapon("rifle").value_or(0))}; // the real catalog rifle
    WeaponState state;
    weapon.reset(state);

    CombatWorld world;
    world.targets.push_back(make_target(200.0f, 100000.0f));

    std::printf("shot,time,ammo,spread_deg,recoil_yaw,recoil_pitch,dir_z,hit,group,damage\n");
    for (int i = 0; i < 30; ++i) {
        const double now = static_cast<double>(i) * 0.1;
        weapon.tick(state, now);
        ShotEvent shot;
        if (!weapon.try_fire(state, now, aim_from_origin(64.0f, 0x5EED), shot)) {
            std::printf("%d,%.3f,%d,cooldown,,,,\n", i, now, state.ammo_in_mag);
            continue;
        }
        const ResolvedShot hit = resolve_shot(shot, weapon.def(), world);
        if (hit.hit_target) {
            std::printf("%d,%.3f,%d,%.3f,%.3f,%.3f,%.4f,1,%s,%.2f\n", i, now, shot.ammo_after,
                        static_cast<double>(shot.spread_degrees),
                        static_cast<double>(shot.recoil_yaw_degrees),
                        static_cast<double>(shot.recoil_pitch_degrees),
                        static_cast<double>(shot.direction.z), hit_group_name(hit.group),
                        static_cast<double>(hit.damage));
        } else {
            std::printf("%d,%.3f,%d,%.3f,%.3f,%.3f,%.4f,0,,\n", i, now, shot.ammo_after,
                        static_cast<double>(shot.spread_degrees),
                        static_cast<double>(shot.recoil_yaw_degrees),
                        static_cast<double>(shot.recoil_pitch_degrees),
                        static_cast<double>(shot.direction.z));
        }
    }
}

void run_reload() {
    Weapon weapon{make_default_rifle()};
    WeaponState state;
    weapon.reset(state);

    std::printf("event,time,ammo,reserve,reloading\n");
    for (int i = 0; i < 5; ++i) {
        const double now = static_cast<double>(i) * 0.1;
        weapon.tick(state, now);
        ShotEvent shot;
        (void)weapon.try_fire(state, now, aim_from_origin(64.0f, 1), shot);
        std::printf("fire,%.2f,%d,%d,%d\n", now, state.ammo_in_mag, state.reserve_ammo,
                    state.reloading ? 1 : 0);
    }
    const double reload_start = 0.5;
    std::printf("reload_start,%.2f,%d,%d,%d\n", reload_start, state.ammo_in_mag, state.reserve_ammo,
                weapon.start_reload(state, reload_start) ? 1 : 0);
    for (double now = 0.6; now <= 3.2; now += 0.4) {
        weapon.tick(state, now);
        std::printf("tick,%.2f,%d,%d,%d\n", now, state.ammo_in_mag, state.reserve_ammo,
                    state.reloading ? 1 : 0);
    }
}

void run_hits() {
    const WeaponDef def = make_default_rifle();
    CombatWorld world;
    // Large health so each case measures damage without killing the target.
    world.targets.push_back(make_target(200.0f, 100000.0f));
    world.walls.push_back(
        StaticMaterialBox{Aabb{{100.0f, -20.0f, 0.0f}, {104.0f, 20.0f, 100.0f}}, {}, 1.0f});

    std::printf("case,hit,group,damage,walls,distance\n");
    const float heights[] = {64.0f, 46.0f, 24.0f, 8.0f};
    const char* names[] = {"head", "chest", "stomach", "legs"};
    for (int i = 0; i < 4; ++i) {
        ShotEvent shot;
        shot.origin = {0.0f, 0.0f, heights[i]};
        shot.direction = {1.0f, 0.0f, 0.0f};
        const ResolvedShot hit = resolve_shot(shot, def, world);
        std::printf("%s,%d,%s,%.2f,%d,%.2f\n", names[i], hit.hit_target ? 1 : 0,
                    hit.hit_target ? hit_group_name(hit.group) : "",
                    static_cast<double>(hit.damage), hit.walls_penetrated,
                    static_cast<double>(hit.distance));
    }
}

void run_spread() {
    const WeaponDef def = make_default_rifle();
    Weapon weapon{def};

    auto spread_for = [&](float speed, bool grounded, bool crouched) {
        WeaponState state;
        weapon.reset(state);
        FireContext ctx = aim_from_origin(46.0f, 7);
        ctx.horizontal_speed = speed;
        ctx.grounded = grounded;
        ctx.crouched = crouched;
        ShotEvent shot;
        weapon.tick(state, 0.0);
        (void)weapon.try_fire(state, 0.0, ctx, shot);
        return shot.spread_degrees;
    };

    std::printf("stance,spread_deg\n");
    std::printf("standing,%.3f\n", static_cast<double>(spread_for(0.0f, true, false)));
    std::printf("moving,%.3f\n", static_cast<double>(spread_for(250.0f, true, false)));
    std::printf("jumping,%.3f\n", static_cast<double>(spread_for(0.0f, false, false)));
    std::printf("crouched,%.3f\n", static_cast<double>(spread_for(250.0f, true, true)));
}

} // namespace

int main(int argc, char** argv) {
    std::string_view only;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--scenario" && i + 1 < argc) {
            only = argv[++i];
        } else if (arg == "--help") {
            std::printf("usage: shooting_lab [--scenario spray|reload|hits|spread]\n");
            return 0;
        }
    }

    if (only.empty() || only == "spray") {
        run_spray();
    }
    if (only.empty() || only == "reload") {
        run_reload();
    }
    if (only.empty() || only == "hits") {
        run_hits();
    }
    if (only.empty() || only == "spread") {
        run_spread();
    }
    return 0;
}
