#include "game/bots/bots.h"

#include "engine/weapons/grenade.h"

#include "engine/weapons/combat.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <unordered_map>

namespace ose::bots {

namespace {

constexpr float kDegToRad = kPi / 180.0f;

[[nodiscard]] float wrap_degrees(float degrees) {
    while (degrees > 180.0f) {
        degrees -= 360.0f;
    }
    while (degrees < -180.0f) {
        degrees += 360.0f;
    }
    return degrees;
}

[[nodiscard]] float approach_angle(float current, float target, float max_step) {
    const float delta = wrap_degrees(target - current);
    return current + std::clamp(delta, -max_step, max_step);
}

[[nodiscard]] Vec3 direction_from_angles(float yaw, float pitch) {
    const float y = yaw * kDegToRad;
    const float p = pitch * kDegToRad;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
}

void angles_to(const Vec3& from, const Vec3& to, float& yaw, float& pitch) {
    const Vec3 d = to - from;
    yaw = std::atan2(d.y, d.x) / kDegToRad;
    pitch = std::atan2(d.z, std::max(0.001f, length_2d(d))) / kDegToRad;
}

// Segment [0,1] vs AABB slab test.
[[nodiscard]] bool segment_hits_box(const Vec3& a, const Vec3& b, const Aabb& box) {
    float t0 = 0.0f;
    float t1 = 1.0f;
    const float origin[3] = {a.x, a.y, a.z};
    const float delta[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
    const float lo[3] = {box.min.x, box.min.y, box.min.z};
    const float hi[3] = {box.max.x, box.max.y, box.max.z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(delta[axis]) < 1e-6f) {
            if (origin[axis] < lo[axis] || origin[axis] > hi[axis]) {
                return false;
            }
            continue;
        }
        float near = (lo[axis] - origin[axis]) / delta[axis];
        float far = (hi[axis] - origin[axis]) / delta[axis];
        if (near > far) {
            std::swap(near, far);
        }
        t0 = std::max(t0, near);
        t1 = std::min(t1, far);
        if (t0 > t1) {
            return false;
        }
    }
    return true;
}

// Cyrus-Beck clip of the segment against a convex solid.
[[nodiscard]] bool segment_hits_convex(const Vec3& a, const Vec3& b,
                                       const std::vector<Plane>& planes) {
    float t0 = 0.0f;
    float t1 = 1.0f;
    const Vec3 d = b - a;
    for (const Plane& plane : planes) {
        const float denom = dot(plane.normal, d);
        const float dist = plane.distance - dot(plane.normal, a);
        if (std::abs(denom) < 1e-6f) {
            if (dist < 0.0f) {
                return false;
            }
            continue;
        }
        const float t = dist / denom;
        if (denom < 0.0f) {
            t0 = std::max(t0, t);
        } else {
            t1 = std::min(t1, t);
        }
        if (t0 > t1) {
            return false;
        }
    }
    return true;
}

} // namespace

Profile profile_for(Difficulty difficulty) {
    switch (difficulty) {
    case Difficulty::easy:
        return {0.55f, 120.0f, 9.0f, 6.0f, 1, 3, 0.70f, 55.0f, false, false};
    case Difficulty::normal:
        return {0.35f, 240.0f, 5.0f, 3.5f, 2, 5, 0.45f, 65.0f, false, false};
    case Difficulty::hard:
        return {0.22f, 420.0f, 2.5f, 2.0f, 3, 6, 0.30f, 75.0f, true, true};
    case Difficulty::expert:
        return {0.15f, 720.0f, 1.2f, 1.2f, 3, 8, 0.20f, 85.0f, true, true};
    }
    return profile_for(Difficulty::normal);
}

const char* difficulty_name(Difficulty difficulty) {
    switch (difficulty) {
    case Difficulty::easy:
        return "easy";
    case Difficulty::normal:
        return "normal";
    case Difficulty::hard:
        return "hard";
    case Difficulty::expert:
        return "expert";
    }
    return "normal";
}

const char* task_name(Task task) {
    switch (task) {
    case Task::idle:
        return "idle";
    case Task::roam:
        return "roam";
    case Task::engage:
        return "engage";
    case Task::hunt:
        return "hunt";
    case Task::dead:
        return "dead";
    }
    return "idle";
}

const std::vector<std::string>& bot_names() {
    static const std::vector<std::string> names = {
        "Vector", "Basalt", "Rook",   "Kestrel", "Juniper", "Mako",  "Quill",  "Sable",
        "Talon",  "Onyx",   "Riven",  "Cinder",  "Halyard", "Bramble", "Fathom", "Gale",
        "Ingot",  "Lumen",  "Marrow", "Nettle",  "Pike",    "Shale",  "Thorn",  "Umber"};
    return names;
}

bool smoke_blocks(const Vec3& from, const Vec3& to, const std::vector<Vec3>& smokes, float radius) {
    const Vec3 segment = to - from;
    const float length_sq = std::max(dot(segment, segment), 1e-6f);
    for (const Vec3& centre : smokes) {
        const float t = std::clamp(dot(centre - from, segment) / length_sq, 0.0f, 1.0f);
        const Vec3 closest = from + segment * t;
        if (length_squared(centre - closest) < radius * radius) {
            return true;
        }
    }
    return false;
}

bool line_of_sight(const CollisionWorld& world, const Vec3& from, const Vec3& to) {
    for (const Aabb& box : world.boxes()) {
        if (segment_hits_box(from, to, box)) {
            return false;
        }
    }
    for (const Slope& slope : world.slopes()) {
        if (segment_hits_box(from, to, slope.box)) {
            return false;
        }
    }
    for (const ConvexBrush& brush : world.convex_brushes()) {
        if (segment_hits_box(from, to, brush.bounds) &&
            segment_hits_convex(from, to, brush.planes)) {
            return false;
        }
    }
    return true;
}

// --- Navigation -------------------------------------------------------------------------

void NavGraph::build(const CollisionWorld& world, const Movement& movement, const Aabb& bounds,
                     float spacing) {
    nodes_.clear();
    const Vec3 half = movement.hull_half_extents(MovementState{});
    const float step = movement.rules().step_height;
    const int cells_x = std::clamp(static_cast<int>((bounds.max.x - bounds.min.x) / spacing), 1, 160);
    const int cells_y = std::clamp(static_cast<int>((bounds.max.y - bounds.min.y) / spacing), 1, 160);
    std::unordered_map<int64_t, std::vector<int>> cells;
    const auto key = [](int x, int y) {
        return (static_cast<int64_t>(x) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(y));
    };

    for (int cx = 0; cx <= cells_x; ++cx) {
        for (int cy = 0; cy <= cells_y; ++cy) {
            const float x = bounds.min.x + static_cast<float>(cx) * spacing;
            const float y = bounds.min.y + static_cast<float>(cy) * spacing;
            std::vector<float> tops;
            for (const Aabb& box : world.boxes()) {
                if (x >= box.min.x && x <= box.max.x && y >= box.min.y && y <= box.max.y) {
                    tops.push_back(box.max.z);
                }
            }
            std::sort(tops.begin(), tops.end());
            tops.erase(std::unique(tops.begin(), tops.end(),
                                   [](float a, float b) { return std::abs(a - b) < 4.0f; }),
                       tops.end());
            for (const float top : tops) {
                const Vec3 feet{x, y, top + 0.5f};
                if (world.hull_overlaps_solid(feet + Vec3{0.0f, 0.0f, 1.0f}, half)) {
                    continue;
                }
                cells[key(cx, cy)].push_back(static_cast<int>(nodes_.size()));
                nodes_.push_back({feet, {}});
            }
        }
    }

    // Link neighbours (8-connected). Step-ups must fit the step height; drops are one-way.
    for (int cx = 0; cx <= cells_x; ++cx) {
        for (int cy = 0; cy <= cells_y; ++cy) {
            const auto here = cells.find(key(cx, cy));
            if (here == cells.end()) {
                continue;
            }
            for (int dx = -1; dx <= 1; ++dx) {
                for (int dy = -1; dy <= 1; ++dy) {
                    if (dx == 0 && dy == 0) {
                        continue;
                    }
                    const auto there = cells.find(key(cx + dx, cy + dy));
                    if (there == cells.end()) {
                        continue;
                    }
                    for (const int a : here->second) {
                        for (const int b : there->second) {
                            const Vec3 pa = nodes_[static_cast<std::size_t>(a)].position;
                            const Vec3 pb = nodes_[static_cast<std::size_t>(b)].position;
                            const float rise = pb.z - pa.z;
                            if (rise > step + 2.0f || rise < -160.0f) {
                                continue;
                            }
                            const Vec3 mid = (pa + pb) * 0.5f;
                            const float probe_z = std::max(pa.z, pb.z) + 1.0f;
                            if (world.hull_overlaps_solid({mid.x, mid.y, probe_z}, half)) {
                                continue;
                            }
                            // Require ground under the midpoint unless this is a drop.
                            if (rise > -step &&
                                !world.hull_overlaps_solid({mid.x, mid.y, std::min(pa.z, pb.z) - 3.0f},
                                                           {2.0f, 2.0f, 2.0f})) {
                                continue;
                            }
                            nodes_[static_cast<std::size_t>(a)].links.push_back(b);
                        }
                    }
                }
            }
        }
    }

    // Drop isolated nodes' influence by leaving them in place; they are simply unreachable.
}

int NavGraph::nearest(const Vec3& position) const {
    int best = -1;
    float best_distance = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const Vec3 delta = nodes_[i].position - position;
        // Penalise vertical distance so bots pick the node on their own floor.
        const float d = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z * 4.0f;
        if (d < best_distance && !nodes_[i].links.empty()) {
            best_distance = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

std::vector<int> NavGraph::find_path(int start, int goal) const {
    if (start < 0 || goal < 0 || start >= static_cast<int>(nodes_.size()) ||
        goal >= static_cast<int>(nodes_.size())) {
        return {};
    }
    const std::size_t count = nodes_.size();
    std::vector<float> g(count, std::numeric_limits<float>::max());
    std::vector<int> came(count, -1);
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    const Vec3 target = nodes_[static_cast<std::size_t>(goal)].position;
    g[static_cast<std::size_t>(start)] = 0.0f;
    open.push({length(nodes_[static_cast<std::size_t>(start)].position - target), start});
    int expanded = 0;
    while (!open.empty() && expanded < 20000) {
        const auto [f, current] = open.top();
        open.pop();
        ++expanded;
        if (current == goal) {
            std::vector<int> path;
            for (int at = goal; at != -1; at = came[static_cast<std::size_t>(at)]) {
                path.push_back(at);
            }
            std::reverse(path.begin(), path.end());
            return path;
        }
        const NavNode& node = nodes_[static_cast<std::size_t>(current)];
        for (const int next : node.links) {
            const float cost = g[static_cast<std::size_t>(current)] +
                               length(nodes_[static_cast<std::size_t>(next)].position - node.position);
            if (cost < g[static_cast<std::size_t>(next)]) {
                g[static_cast<std::size_t>(next)] = cost;
                came[static_cast<std::size_t>(next)] = current;
                open.push({cost + length(nodes_[static_cast<std::size_t>(next)].position - target),
                           next});
            }
        }
    }
    return {};
}

// --- Manager ----------------------------------------------------------------------------

void BotManager::clear() {
    bots_.clear();
    weapons_.clear();
}

void BotManager::set_spawns(uint8_t team, std::vector<Vec3> spawn_points,
                            std::vector<float> spawn_yaws) {
    const std::size_t slot = std::min<std::size_t>(team, 2);
    spawns_[slot] = std::move(spawn_points);
    spawn_yaws_[slot] = std::move(spawn_yaws);
}

void BotManager::build_navigation(const CollisionWorld& world, const Movement& movement) {
    Aabb bounds{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
    for (const Aabb& box : world.boxes()) {
        bounds.min = {std::min(bounds.min.x, box.min.x), std::min(bounds.min.y, box.min.y),
                      std::min(bounds.min.z, box.min.z)};
        bounds.max = {std::max(bounds.max.x, box.max.x), std::max(bounds.max.y, box.max.y),
                      std::max(bounds.max.z, box.max.z)};
    }
    if (bounds.min.x > bounds.max.x) {
        nav_.clear();
        return;
    }
    nav_.build(world, movement, bounds);
}

Bot& BotManager::add_combat_bot(std::string name, uint8_t team, WeaponId weapon) {
    Bot bot;
    bot.name = std::move(name);
    bot.team = team;
    bot.mode = Mode::combat;
    bot.weapon_id = is_valid_weapon(weapon) ? weapon : default_pistol(team);
    bot.phase = rng_.uniform(0.0f, 10.0f);
    bots_.push_back(std::move(bot));
    weapons_.emplace_back(weapon_def(bots_.back().weapon_id));
    weapons_.back().reset(bots_.back().weapon);
    respawn(bots_.size() - 1, 0.0);
    return bots_.back();
}

Bot& BotManager::add_target_bot(const Vec3& position, float yaw, bool strafe) {
    Bot bot;
    bot.name = "Target";
    bot.team = 2;
    bot.mode = Mode::target;
    bot.task = Task::idle;
    bot.move.position = position;
    bot.spawn = position;
    bot.yaw = yaw;
    bot.spawn_yaw = yaw;
    bot.strafe_target = strafe;
    bot.phase = static_cast<float>(bots_.size()) * 1.37f;
    bot.weapon_id = default_pistol(2);
    bots_.push_back(std::move(bot));
    weapons_.emplace_back(weapon_def(bots_.back().weapon_id));
    return bots_.back();
}

void BotManager::respawn(std::size_t index, double now) {
    Bot& bot = bots_[index];
    bot.alive = true;
    bot.health = 100.0f;
    bot.armor = bot.mode == Mode::combat ? 100.0f : 0.0f;
    bot.task = bot.mode == Mode::combat ? Task::roam : Task::idle;
    bot.target = -2;
    bot.path.clear();
    bot.burst_left = 0;
    bot.move.velocity = {};
    if (bot.mode == Mode::target) {
        const TargetSettings& t = target_settings_;
        bot.health = std::max(1.0f, t.health);
        bot.armor = t.armor;
        bot.helmet = t.helmet;
        Vec3 offset{};
        if (t.spread > 0.0f) {
            const float angle = rng_.uniform(0.0f, 2.0f * kPi);
            const float radius = t.spread * std::sqrt(rng_.next_float());
            offset = {std::cos(angle) * radius, std::sin(angle) * radius, 0.0f};
        }
        bot.spawn_offset = offset;
        bot.move.position = bot.spawn + offset;
        bot.drift = {};
        bot.yaw = bot.spawn_yaw;
        bot.move.ducking = (t.crouch == 1 || (t.crouch == 2 && rng_.next_float() < 0.5f)) ? 1.0f : 0.0f;
        bot.move_sign = rng_.next_float() < 0.5f ? -1.0f : 1.0f;
        bot.next_turn = now;
        bot.run_goal = bot.move.position;
        bot.spawned_at = now;
        return;
    }
    bot.helmet = true;
    const std::size_t team_slot = std::min<std::size_t>(bot.team, 2);
    const std::size_t list = spawns_[team_slot].empty() ? 0 : team_slot;
    if (!spawns_[list].empty()) {
        const std::vector<Vec3>& points = spawns_[list];
        const std::size_t pick =
            static_cast<std::size_t>(rng_.next_u64() % static_cast<uint64_t>(points.size()));
        // Small jitter so bots sharing a spawn do not stack.
        bot.move.position = points[pick] + Vec3{rng_.uniform(-24.0f, 24.0f),
                                                rng_.uniform(-24.0f, 24.0f), 0.0f};
        bot.yaw = pick < spawn_yaws_[list].size() ? spawn_yaws_[list][pick] : 0.0f;
    }
    bot.move.grounded = true;
    bot.last_progress_position = bot.move.position;
    bot.last_progress_time = now;
    weapons_[index].reset(bot.weapon);
}

bool BotManager::damage_bot(std::size_t index, float damage, double now, const Vec3& from) {
    if (index >= bots_.size() || !bots_[index].alive) {
        return false;
    }
    Bot& bot = bots_[index];
    bot.health -= damage;
    if (bot.mode == Mode::combat && bot.target == -2) {
        // Turn towards whoever shot us.
        bot.last_known = from;
        bot.target_last_seen = now;
        bot.task = Task::hunt;
        bot.path.clear();
    }
    if (bot.health <= 0.0f) {
        bot.alive = false;
        bot.task = Task::dead;
        bot.died_at = now;
        bot.respawn_at =
            now + (bot.mode == Mode::target ? target_settings_.respawn_delay : respawn_delay_);
        ++bot.deaths;
        return true;
    }
    return false;
}

Vec3 BotManager::eye(const Bot& bot, const Movement& movement) const {
    return bot.move.position + Vec3{0.0f, 0.0f, movement.eye_height(bot.move)};
}

void BotManager::tick(const TickContext& context, std::vector<Shot>& shots) {
    std::vector<Agent> agents = context.external;
    for (std::size_t i = 0; i < bots_.size(); ++i) {
        const Bot& bot = bots_[i];
        if (bot.mode == Mode::combat) {
            agents.push_back({static_cast<int>(i), bot.team, bot.move.position, bot.move.ducking,
                              bot.alive});
        }
    }
    for (std::size_t i = 0; i < bots_.size(); ++i) {
        Bot& bot = bots_[i];
        if (!bot.alive) {
            if ((respawn_ || bot.mode == Mode::target) && context.now >= bot.respawn_at) {
                respawn(i, context.now);
            }
            continue;
        }
        if (bot.mode == Mode::target) {
            tick_target(bot, context);
        } else if (!frozen_) {
            tick_combat(i, context, agents, shots);
        }
    }
}

void BotManager::tick_target(Bot& bot, const TickContext& context) {
    using Motion = TargetSettings::Motion;
    const TargetSettings& t = target_settings_;
    const Vec3 home = bot.spawn + bot.spawn_offset;
    const Vec3 before = bot.move.position;
    const float dt = std::max(context.dt, 1e-4f);
    const Motion motion = t.motion == Motion::map ? (bot.strafe_target ? Motion::map : Motion::still)
                                                  : t.motion;
    switch (motion) {
    case Motion::still:
        bot.move.position = home;
        break;
    case Motion::map:  // authored smooth strafe
        bot.phase += dt * 1.4f * t.speed;
        bot.move.position = home + Vec3{std::sin(bot.phase) * 28.0f, std::cos(bot.phase * 0.73f) * 18.0f, 0.0f};
        break;
    case Motion::strafe: {
        // A/D strafing like a player: constant speed, random direction changes, stay near home.
        const float yaw_rad = bot.spawn_yaw * (kPi / 180.0f);
        const Vec3 side{-std::sin(yaw_rad), std::cos(yaw_rad), 0.0f};
        const float along = dot(bot.drift, side);
        if (context.now >= bot.next_turn || std::abs(along) > 110.0f) {
            bot.move_sign = std::abs(along) > 110.0f ? (along > 0.0f ? -1.0f : 1.0f) : -bot.move_sign;
            bot.next_turn = context.now + rng_.uniform(0.25f, 0.9f);
        }
        bot.drift = bot.drift + side * (bot.move_sign * 220.0f * t.speed * dt);
        bot.move.position = home + bot.drift;
        break;
    }
    case Motion::run: {
        // Wander between random points around home at running speed.
        Vec3 to_goal = bot.run_goal - bot.move.position;
        to_goal.z = 0.0f;
        if (length(to_goal) < 12.0f) {
            const float angle = rng_.uniform(0.0f, 2.0f * kPi);
            const float radius = rng_.uniform(40.0f, 180.0f);
            bot.run_goal = home + Vec3{std::cos(angle) * radius, std::sin(angle) * radius, 0.0f};
            to_goal = bot.run_goal - bot.move.position;
            to_goal.z = 0.0f;
        }
        const float step = std::min(length(to_goal), 250.0f * t.speed * dt);
        bot.move.position = bot.move.position + normalized(to_goal) * step;
        break;
    }
    }
    bot.move.velocity = (bot.move.position - before) * (1.0f / dt);
    bot.yaw = bot.spawn_yaw;
    if (t.face_player) {
        for (const Agent& agent : context.external) {
            if (agent.id == -1 && agent.alive) {
                const Vec3 d = agent.feet - bot.move.position;
                bot.yaw = std::atan2(d.y, d.x) * (180.0f / kPi);
                break;
            }
        }
    } else if (motion == Motion::map) {
        bot.yaw = bot.spawn_yaw + std::sin(bot.phase * 0.41f) * 25.0f;
    }
}

void BotManager::reset_targets(double now) {
    for (std::size_t i = 0; i < bots_.size(); ++i) {
        if (bots_[i].mode == Mode::target) {
            respawn(i, now);
        }
    }
}

void BotManager::pick_roam_goal(Bot& bot, double now) {
    bot.path.clear();
    bot.path_index = 0;
    if (nav_.empty()) {
        return;
    }
    const int start = nav_.nearest(bot.move.position);
    for (int attempt = 0; attempt < 6; ++attempt) {
        int goal = -1;
        // Bias roaming towards spawn points (where fights happen), otherwise anywhere.
        const std::vector<Vec3>& shared = spawns_[0];
        if (!shared.empty() && rng_.next_float() < 0.5f) {
            goal = nav_.nearest(shared[static_cast<std::size_t>(rng_.next_u64() % shared.size())]);
        } else {
            goal = static_cast<int>(rng_.next_u64() % nav_.nodes().size());
        }
        bot.path = nav_.find_path(start, goal);
        if (bot.path.size() > 2) {
            bot.goal = nav_.nodes()[static_cast<std::size_t>(goal)].position;
            break;
        }
    }
    bot.repath_at = now + 12.0;
}

void BotManager::follow_path(Bot& bot, const TickContext& context, Vec3& wish) {
    while (bot.path_index < bot.path.size()) {
        const Vec3 node = nav_.nodes()[static_cast<std::size_t>(bot.path[bot.path_index])].position;
        const Vec3 delta = node - bot.move.position;
        if (length_2d(delta) < 28.0f && std::abs(delta.z) < 48.0f) {
            ++bot.path_index;
            continue;
        }
        wish = normalized_2d(delta);
        // Look slightly ahead along the route.
        float yaw = 0.0f;
        float pitch = 0.0f;
        angles_to(bot.move.position, node, yaw, pitch);
        bot.yaw = approach_angle(bot.yaw, yaw, 300.0f * context.dt);
        bot.pitch = approach_angle(bot.pitch, 0.0f, 90.0f * context.dt);
        return;
    }
    bot.path.clear();
}

void BotManager::tick_combat(std::size_t index, const TickContext& context,
                             const std::vector<Agent>& agents, std::vector<Shot>& shots) {
    Bot& bot = bots_[index];
    Weapon& weapon = weapons_[index];
    const Profile profile = profile_for(difficulty_);
    const double now = context.now;
    const Movement& movement = *context.movement;
    const CollisionWorld& world = *context.world;
    weapon.tick(bot.weapon, now);

    // --- Perception ---------------------------------------------------------------------
    const Vec3 my_eye = eye(bot, movement);
    const Vec3 facing = direction_from_angles(bot.yaw, 0.0f);
    int best = -2;
    float best_score = std::numeric_limits<float>::max();
    Vec3 best_point{};
    const bool blind = now < bot.blind_until;
    for (const Agent& agent : agents) {
        if (blind || !agent.alive || agent.id == static_cast<int>(index) ||
            (agent.team == bot.team && bot.team != 0)) {
            continue;
        }
        const float body_height = 64.0f - agent.ducking * 18.0f;
        const Vec3 chest = agent.feet + Vec3{0.0f, 0.0f, body_height * 0.72f};
        const Vec3 head = agent.feet + Vec3{0.0f, 0.0f, body_height - 2.0f};
        const Vec3 to = chest - my_eye;
        const float distance = length(to);
        if (distance > 4500.0f) {
            continue;
        }
        const float cos_angle = dot(normalized_2d(to), facing);
        const bool already_tracking = agent.id == bot.target && now - bot.target_last_seen < 0.5;
        const bool in_cone = cos_angle >= std::cos(profile.view_cone_degrees * kDegToRad);
        if (!in_cone && distance > 220.0f && !already_tracking) {
            continue;
        }
        if (smoke_blocks(my_eye, chest, context.smokes, kSmokeRadius) &&
            smoke_blocks(my_eye, head, context.smokes, kSmokeRadius)) {
            continue;
        }
        Vec3 point{};
        if (line_of_sight(world, my_eye, head)) {
            point = head;
        } else if (line_of_sight(world, my_eye, chest)) {
            point = chest;
        } else {
            continue;
        }
        if (!profile.head_aim && point.z == head.z && line_of_sight(world, my_eye, chest)) {
            point = chest;
        }
        const float score = distance * (agent.id == bot.target ? 0.6f : 1.0f);
        if (score < best_score) {
            best_score = score;
            best = agent.id;
            best_point = point;
        }
    }

    if (best != -2) {
        if (best != bot.target || now - bot.target_last_seen > 1.0) {
            bot.target_seen_since = now;
            const float error = profile.aim_error_degrees;
            bot.aim_error_yaw = rng_.uniform(-error, error);
            bot.aim_error_pitch = rng_.uniform(-error * 0.5f, error * 0.5f);
            bot.burst_left = 0;
        }
        bot.target = best;
        bot.target_last_seen = now;
        bot.last_known = best_point;
        bot.task = Task::engage;
    } else if (bot.task == Task::engage) {
        bot.task = Task::hunt;
        bot.target = -2;
        bot.path.clear();
    }

    if (bot.task != Task::engage && bot.task != Task::hunt) {
        for (const Vec3& noise : context.noises) {
            if (length(noise - bot.move.position) < 1400.0f) {
                bot.last_known = noise;
                bot.target_last_seen = now;
                bot.task = Task::hunt;
                bot.path.clear();
                break;
            }
        }
    }

    // --- Decide movement + aim ----------------------------------------------------------
    Vec3 wish{};
    bool jump = false;
    bool crouch = false;
    bool walk = false;

    if (bot.task == Task::engage) {
        bot.aim_error_yaw *= std::exp(-context.dt * 2.5f);
        bot.aim_error_pitch *= std::exp(-context.dt * 2.5f);
        const bool reacted = now - bot.target_seen_since >= profile.reaction_seconds;
        float want_yaw = 0.0f;
        float want_pitch = 0.0f;
        angles_to(my_eye, bot.last_known, want_yaw, want_pitch);
        want_yaw += bot.aim_error_yaw;
        want_pitch += bot.aim_error_pitch;
        // Compensate a little for weapon recoil on harder difficulties.
        if (profile.counter_strafe) {
            want_pitch -= bot.weapon.recoil_pitch * 0.6f;
            want_yaw -= bot.weapon.recoil_yaw * 0.6f;
        }
        if (reacted) {
            bot.yaw = approach_angle(bot.yaw, want_yaw, profile.aim_speed_degrees * context.dt);
            bot.pitch =
                approach_angle(bot.pitch, want_pitch, profile.aim_speed_degrees * context.dt);
        }
        const float aim_off = std::hypot(wrap_degrees(want_yaw - bot.yaw),
                                         wrap_degrees(want_pitch - bot.pitch));
        const float distance = length(bot.last_known - my_eye);

        // Strafe-peek: shuffle left/right, stop to shoot when counter-strafing.
        if (now >= bot.strafe_flip_at) {
            bot.strafe_sign = rng_.next_float() < 0.5f ? -1.0f : 1.0f;
            bot.strafe_flip_at = now + rng_.uniform(0.35f, 0.9f);
            bot.wants_crouch = distance > 900.0f && rng_.next_float() < 0.35f;
        }
        const Vec3 right{std::sin(bot.yaw * kDegToRad), -std::cos(bot.yaw * kDegToRad), 0.0f};
        const bool ready_to_fire = reacted && aim_off < profile.fire_cone_degrees &&
                                   now >= bot.burst_pause_until && bot.weapon.ammo_in_mag > 0 &&
                                   !bot.weapon.reloading;
        if (!(ready_to_fire && profile.counter_strafe)) {
            wish = right * bot.strafe_sign;
            walk = distance > 1400.0f;
        }
        if (weapon_def(bot.weapon_id).category == WeaponCategory::shotgun ||
            weapon_def(bot.weapon_id).category == WeaponCategory::smg) {
            if (distance > 700.0f) {
                wish = wish + normalized_2d(bot.last_known - bot.move.position); // close in
            }
        }
        crouch = bot.wants_crouch && ready_to_fire;

        if (ready_to_fire) {
            if (bot.burst_left <= 0) {
                bot.burst_left = profile.burst_min +
                                 static_cast<int>(rng_.next_u64() %
                                                  static_cast<uint64_t>(profile.burst_max -
                                                                        profile.burst_min + 1));
            }
            FireContext fire;
            fire.origin = my_eye;
            fire.direction = direction_from_angles(bot.yaw, bot.pitch);
            fire.horizontal_speed = length_2d(bot.move.velocity);
            fire.grounded = bot.move.grounded;
            fire.crouched = bot.move.ducking > 0.5f;
            fire.scoped = true; // bots aim through the scope with sniper rifles
            fire.rng_seed = rng_.next_u64();
            ShotEvent event;
            if (weapon.try_fire(bot.weapon, now, fire, event)) {
                bot.last_fire = now;
                --bot.burst_left;
                if (bot.burst_left <= 0) {
                    bot.burst_pause_until = now + profile.burst_pause_seconds;
                }
                for (const Vec3& direction : weapon.pellet_directions(event)) {
                    CombatWorld targets;
                    for (const Agent& agent : agents) {
                        if (!agent.alive || agent.id == static_cast<int>(index) ||
                            (agent.team == bot.team && bot.team != 0 && !context.friendly_fire)) {
                            continue;
                        }
                        CombatTarget target;
                        target.id = agent.id + 10; // keep ids non-negative
                        target.hitboxes = make_player_hitboxes(agent.feet, agent.ducking);
                        target.health = 100.0f;
                        targets.targets.push_back(target);
                    }
                    ShotEvent pellet = event;
                    pellet.direction = direction;
                    const ResolvedShot hit = resolve_shot(pellet, weapon.def(), targets);
                    Shot shot;
                    shot.shooter = static_cast<int>(index);
                    shot.origin = my_eye;
                    shot.end = my_eye + direction * 3000.0f;
                    if (hit.hit_target && line_of_sight(world, my_eye, hit.point)) {
                        shot.end = hit.point;
                        shot.victim = hit.target_id - 10;
                        shot.damage = hit.damage;
                        shot.headshot = hit.group == HitGroup::head;
                        if (shot.victim >= 0) {
                            shot.killed = damage_bot(static_cast<std::size_t>(shot.victim),
                                                     hit.damage, now, bot.move.position);
                            if (shot.killed) {
                                ++bot.kills;
                            }
                        }
                    }
                    shots.push_back(shot);
                }
            }
        }
        if (bot.weapon.ammo_in_mag <= 0 && !bot.weapon.reloading) {
            (void)weapon.start_reload(bot.weapon, now);
            bot.wants_crouch = false;
        }
    } else {
        if (bot.weapon.ammo_in_mag < weapon.def().magazine / 2 && !bot.weapon.reloading) {
            (void)weapon.start_reload(bot.weapon, now);
        }
        if (bot.task == Task::hunt) {
            if (now - bot.target_last_seen > 8.0) {
                bot.task = Task::roam;
                bot.path.clear();
            } else if (bot.path.empty() && !nav_.empty()) {
                bot.path = nav_.find_path(nav_.nearest(bot.move.position),
                                          nav_.nearest(bot.last_known));
                bot.path_index = 0;
                if (bot.path.empty()) {
                    bot.task = Task::roam;
                }
            }
            if (bot.path.empty() || bot.path_index >= bot.path.size()) {
                // Arrived (or no route): look towards the noise.
                float yaw = 0.0f;
                float pitch = 0.0f;
                angles_to(my_eye, bot.last_known, yaw, pitch);
                bot.yaw = approach_angle(bot.yaw, yaw, 240.0f * context.dt);
            }
        }
        if (bot.task == Task::roam && (bot.path.empty() || bot.path_index >= bot.path.size() ||
                                       now >= bot.repath_at)) {
            pick_roam_goal(bot, now);
        }
        follow_path(bot, context, wish);
        walk = bot.task == Task::hunt && now - bot.target_last_seen < 3.0;
    }

    // Stuck detection: jump, then pick another route.
    if (length_2d(wish) > 0.1f) {
        if (length_2d(bot.move.position - bot.last_progress_position) > 24.0f) {
            bot.last_progress_position = bot.move.position;
            bot.last_progress_time = now;
        } else if (now - bot.last_progress_time > 0.8) {
            jump = true;
            if (now - bot.last_progress_time > 2.0) {
                bot.path.clear();
                bot.last_progress_time = now;
                if (bot.task == Task::roam) {
                    pick_roam_goal(bot, now);
                }
            }
        }
    } else {
        bot.last_progress_time = now;
    }

    MovementInput input;
    input.wish_dir = wish;
    input.jump = jump;
    input.crouch = crouch;
    input.walk = walk;
    if (bot.weapon_id != kNoWeapon) {
        input.max_speed = weapon_def(bot.weapon_id).move_speed;
    }
    bot.move = movement.step(bot.move, input, world).state;
    if (bot.move.position.z < -4000.0f) {
        (void)damage_bot(index, 1000.0f, now, bot.move.position);
    }
}

} // namespace ose::bots
