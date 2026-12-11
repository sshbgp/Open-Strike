#pragma once

// Offline bot AI (practice, deathmatch and bot scrims). Original implementation of the classic
// tactical-shooter bot loop: a sampled navigation graph + A*, vision cones with line of sight,
// difficulty-driven reaction time / aim speed / aim error, burst control, counter-strafing,
// strafe peeking, hearing gunfire and hunting the last known enemy position.

#include "engine/collision/collision.h"
#include "engine/core/math.h"
#include "engine/core/random.h"
#include "engine/movement/movement.h"
#include "engine/weapons/weapon.h"
#include "engine/weapons/weapon_catalog.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ose::bots {

enum class Difficulty : uint8_t { easy = 0, normal, hard, expert };

struct Profile {
    float reaction_seconds;  // time from first sight to first aim correction
    float aim_speed_degrees; // max view turn rate while tracking (deg/s)
    float aim_error_degrees; // initial aim offset, decays while tracking
    float fire_cone_degrees; // starts shooting once the aim is inside this cone
    int burst_min;
    int burst_max;
    float burst_pause_seconds;
    float view_cone_degrees; // half-angle of the vision cone
    bool counter_strafe;     // stops before shooting (accurate first shots)
    bool head_aim;           // aims at the head instead of the chest
};

[[nodiscard]] Profile profile_for(Difficulty difficulty);
[[nodiscard]] const char* difficulty_name(Difficulty difficulty);

enum class Mode : uint8_t {
    target, // stand still / strafe in place (aim maps); never shoots
    combat, // roam the map, fight enemies, respawn (deathmatch / scrim)
};

enum class Task : uint8_t { idle, roam, engage, hunt, dead };
[[nodiscard]] const char* task_name(Task task);

// Something a bot can see and shoot: the local player (id -1) or another bot (its index).
struct Agent {
    int id = -1;
    uint8_t team = 0;
    Vec3 feet{};
    float ducking = 0.0f;
    bool alive = true;
};

struct Bot {
    std::string name;
    uint8_t team = 2;
    Mode mode = Mode::combat;
    Task task = Task::roam;
    MovementState move{};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float health = 100.0f;
    float armor = 0.0f;
    bool alive = true;
    double respawn_at = 0.0;
    double died_at = 0.0;
    double blind_until = 0.0; // flashed: sees nothing until this time
    int kills = 0;
    int deaths = 0;

    WeaponId weapon_id = kNoWeapon;
    WeaponState weapon{};
    double last_fire = -10.0;

    // Navigation.
    std::vector<int> path;
    std::size_t path_index = 0;
    Vec3 goal{};
    double repath_at = 0.0;
    Vec3 last_progress_position{};
    double last_progress_time = 0.0;

    // Combat memory.
    int target = -2; // agent id, -2 = none
    double target_seen_since = 0.0;
    double target_last_seen = -100.0;
    Vec3 last_known{};
    float aim_error_yaw = 0.0f;
    float aim_error_pitch = 0.0f;
    int burst_left = 0;
    double burst_pause_until = 0.0;
    float strafe_sign = 1.0f;
    double strafe_flip_at = 0.0;
    bool wants_crouch = false;

    // Aim-map targets.
    Vec3 spawn{};
    float spawn_yaw = 0.0f;
    float phase = 0.0f;
    bool strafe_target = false;
    bool helmet = false;
    double spawned_at = 0.0; // for time-to-kill stats
    Vec3 spawn_offset{};     // random spread applied at respawn
    Vec3 drift{};            // current offset from spawn (strafe / run motion)
    float move_sign = 1.0f;
    double next_turn = 0.0;
    Vec3 run_goal{};

    // Animation hints for the client.
    bool firing_recently(double now) const {
        return now - last_fire < 0.25;
    }
};

struct Shot {
    int shooter = -1; // bot index
    Vec3 origin{};
    Vec3 end{};
    int victim = -2; // agent id hit, -2 = miss
    float damage = 0.0f;
    bool headshot = false;
    bool killed = false;
};

struct NavNode {
    Vec3 position{};
    std::vector<int> links;
};

class NavGraph {
  public:
    // Samples standable points on a grid over the world and links walkable neighbours.
    void build(const CollisionWorld& world, const Movement& movement, const Aabb& bounds,
               float spacing = 96.0f);
    void clear() {
        nodes_.clear();
    }
    [[nodiscard]] bool empty() const {
        return nodes_.empty();
    }
    [[nodiscard]] const std::vector<NavNode>& nodes() const {
        return nodes_;
    }
    // Replaces the graph with baked nodes (NAVMESH section). Fails, leaving the graph empty,
    // if any link points outside the node list.
    [[nodiscard]] bool assign(std::vector<NavNode> nodes);
    [[nodiscard]] int nearest(const Vec3& position) const;
    // A* over node links. Returns node indices from start to goal (empty when unreachable).
    [[nodiscard]] std::vector<int> find_path(int start, int goal) const;

  private:
    std::vector<NavNode> nodes_;
};

// Line of sight through the collision world (boxes, slopes and convex brushes).
[[nodiscard]] bool line_of_sight(const CollisionWorld& world, const Vec3& from, const Vec3& to);

// True when the segment passes through any smoke cloud of `radius` around the given centres.
[[nodiscard]] bool smoke_blocks(const Vec3& from, const Vec3& to, const std::vector<Vec3>& smokes,
                                float radius);

// aim_botz-style practice target behaviour (applied on respawn / every tick).
struct TargetSettings {
    enum class Motion { map, still, strafe, run };
    Motion motion = Motion::map; // map = as authored (static or sine strafe)
    float speed = 1.0f;          // movement speed scale
    int crouch = 0;              // 0 never, 1 always, 2 random per spawn
    bool face_player = true;
    float respawn_delay = 1.0f; // seconds after a kill
    float health = 100.0f;      // 1 = one-tap
    float armor = 0.0f;
    bool helmet = false;
    float spread = 0.0f; // random spawn offset radius (units)
};

struct TickContext {
    const CollisionWorld* world = nullptr;
    const Movement* movement = nullptr;
    double now = 0.0;
    float dt = 1.0f / 128.0f;
    // Non-bot agents (the local player). Bots are added automatically.
    std::vector<Agent> external;
    // Positions of gunshots heard this tick (bots turn towards nearby noise).
    std::vector<Vec3> noises;
    // Active smoke clouds (centres); bots cannot see through them.
    std::vector<Vec3> smokes;
    bool friendly_fire = false;
};

class BotManager {
  public:
    void clear();
    void set_difficulty(Difficulty difficulty) {
        difficulty_ = difficulty;
    }
    [[nodiscard]] Difficulty difficulty() const {
        return difficulty_;
    }
    // team 0 = shared list used when a team has no spawns of its own.
    void set_spawns(uint8_t team, std::vector<Vec3> spawn_points, std::vector<float> spawn_yaws);
    void build_navigation(const CollisionWorld& world, const Movement& movement);
    // Uses a graph baked at compile time instead of sampling the world at runtime.
    [[nodiscard]] bool use_baked_navigation(std::vector<NavNode> nodes) {
        return nav_.assign(std::move(nodes));
    }
    [[nodiscard]] const NavGraph& nav() const {
        return nav_;
    }

    Bot& add_combat_bot(std::string name, uint8_t team, WeaponId weapon);
    Bot& add_target_bot(const Vec3& position, float yaw, bool strafe);

    // Advances every bot by one fixed tick. Shots fired are appended to `shots`; damage to
    // bots is applied internally, damage to external agents is reported for the caller.
    void tick(const TickContext& context, std::vector<Shot>& shots);

    // Damage from the player (or anything external) to a bot. Returns true on kill.
    bool damage_bot(std::size_t index, float damage, double now, const Vec3& from);

    [[nodiscard]] std::vector<Bot>& bots() {
        return bots_;
    }
    [[nodiscard]] const std::vector<Bot>& bots() const {
        return bots_;
    }
    void set_respawn(bool respawn, float delay_seconds) {
        respawn_ = respawn;
        respawn_delay_ = delay_seconds;
    }
    void set_frozen(bool frozen) {
        frozen_ = frozen;
    }
    [[nodiscard]] bool frozen() const {
        return frozen_;
    }
    void respawn(std::size_t index, double now);
    void set_target_settings(const TargetSettings& settings) {
        target_settings_ = settings;
    }
    [[nodiscard]] const TargetSettings& target_settings() const {
        return target_settings_;
    }
    // Respawn every target now (after changing health / armor / spread).
    void reset_targets(double now);

  private:
    void tick_target(Bot& bot, const TickContext& context);
    void tick_combat(std::size_t index, const TickContext& context,
                     const std::vector<Agent>& agents, std::vector<Shot>& shots);
    void pick_roam_goal(Bot& bot, double now);
    void follow_path(Bot& bot, const TickContext& context, Vec3& wish);
    [[nodiscard]] Vec3 eye(const Bot& bot, const Movement& movement) const;

    std::vector<Bot> bots_;
    std::vector<Weapon> weapons_;
    NavGraph nav_;
    std::array<std::vector<Vec3>, 3> spawns_;
    std::array<std::vector<float>, 3> spawn_yaws_;
    Difficulty difficulty_ = Difficulty::normal;
    Rng rng_{0xB07B07ULL};
    bool respawn_ = true;
    float respawn_delay_ = 3.0f;
    bool frozen_ = false;
    TargetSettings target_settings_{};
};

// Bot names used for offline matches (original call-signs).
[[nodiscard]] const std::vector<std::string>& bot_names();

} // namespace ose::bots
