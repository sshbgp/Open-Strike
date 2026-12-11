#pragma once

#include "engine/core/math.h"
#include "engine/movement/movement.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ose::net {

inline constexpr uint32_t kProtocolMagic = 0x4F53324E; // "OS2N"
inline constexpr uint8_t kProtocolVersion = 26;
inline constexpr uint16_t kMaxPlayersPerSnapshot = 64;
inline constexpr std::size_t kMaxPlayerNameBytes = 10;
inline constexpr uint32_t kSerialHalfRange = 0x80000000u;

// 32-bit serial-number ordering assumes packets remain within 2^31 values of the reference.
// This is the standard serial arithmetic ambiguity boundary: differences at or beyond 2^31
// are treated as backwards/stale rather than future.
[[nodiscard]] inline uint32_t serial_delta(uint32_t before, uint32_t after) {
    return after - before;
}

[[nodiscard]] inline bool serial_before(uint32_t before, uint32_t after) {
    const uint32_t delta = serial_delta(before, after);
    return delta != 0 && delta < kSerialHalfRange;
}

[[nodiscard]] inline bool serial_after(uint32_t after, uint32_t before) {
    return serial_before(before, after);
}

[[nodiscard]] inline bool serial_within(uint32_t reference, uint32_t value, uint32_t maximum) {
    const uint32_t delta = serial_delta(reference, value);
    return delta < kSerialHalfRange && delta <= maximum;
}

inline constexpr uint32_t kActionReplayWindow = 64;

enum class ActionReplayClass : uint8_t { economy = 0, weapon, match, lifecycle, count };

class SerialReplayWindow {
  public:
    [[nodiscard]] bool accept(uint32_t sequence) {
        if (!initialized_) {
            initialized_ = true;
            highest_ = sequence;
            mask_ = 1u;
            return true;
        }

        const uint32_t forward = serial_delta(highest_, sequence);
        if (forward != 0 && forward < kSerialHalfRange) {
            if (forward >= kActionReplayWindow) {
                return false;
            }
            highest_ = sequence;
            mask_ = (mask_ << forward) | 1u;
            return true;
        }

        const uint32_t backward = serial_delta(sequence, highest_);
        if (backward == 0) {
            return false;
        }
        if (backward >= kActionReplayWindow || backward >= kSerialHalfRange) {
            return false;
        }
        const uint64_t bit = 1ULL << backward;
        if ((mask_ & bit) != 0) {
            return false;
        }
        mask_ |= bit;
        return true;
    }

  private:
    uint32_t highest_ = 0;
    uint64_t mask_ = 0;
    bool initialized_ = false;
};

enum class PacketType : uint8_t {
    input_command = 1,
    world_snapshot = 2,
    client_hello = 3,
    server_welcome = 4,
    shot_request = 5,
    buy_request = 6,
    plant_request = 7,
    defuse_request = 8,
    reload_request = 9,
    input_batch = 10,
    time_ping = 11,
    time_pong = 12,
    select_weapon = 13,
    server_challenge = 14,
    drop_request = 15,
    throw_grenade = 16,
    team_request = 17,
    disconnect = 18,
    chat_request = 19,
};

// TeamRequest::team. 255 cycles who a dead player or spectator is watching.
inline constexpr uint8_t kTeamSpectate = 0;
inline constexpr uint8_t kTeamTerrorist = 1;
inline constexpr uint8_t kTeamCounterTerrorist = 2;
inline constexpr uint8_t kTeamSpectateNext = 255;

// BuyRequest::item is a weapon catalog index (see engine/weapons/weapon_catalog.h)
// or one of these equipment codes.
inline constexpr uint8_t kBuyBodyArmor = 254;
inline constexpr int kBodyArmorPrice = 650;
inline constexpr uint8_t kBuyDefuseKit = 253;
inline constexpr int kDefuseKitPrice = 400;
// Kevlar + helmet. $1000 from nothing, $350 when kevlar is already worn, $650 to refill a
// damaged vest that already has a helmet.
inline constexpr uint8_t kBuyKevlarHelmet = 249;
inline constexpr int kKevlarHelmetPrice = 1000;
inline constexpr int kHelmetUpgradePrice = 350;
// Grenade purchases. HE, flash and smoke are kBuyGrenadeFirst + GrenadeType. Molotov, incendiary
// and decoy use grenade_buy_code() because 253 and 254 are the kit and kevlar.
inline constexpr uint8_t kBuyGrenadeFirst = 250;
inline constexpr uint8_t kBuyMolotov = 248;
inline constexpr uint8_t kBuyIncendiary = 247;
inline constexpr uint8_t kBuyDecoy = 246;
inline constexpr uint8_t kGrenadeTypes = 6;
// PlayerSnapshot::money of enemies: the server does not reveal the other team's economy.
inline constexpr int32_t kMoneyHidden = -1;

struct ClientHello {
    uint32_t client_nonce = 0;
    std::string name = "Player";
    // Echo of ServerChallenge::cookie; 0 on the first hello. Proves the client receives
    // packets at its source address, so spoofed addresses cannot claim player slots.
    uint64_t cookie = 0;
};

struct ServerChallenge {
    uint64_t cookie = 0;
};

struct ServerWelcome {
    uint32_t player_id = 0;
    uint32_t server_tick = 0;
    double server_time = 0.0;
    uint16_t tick_rate = 128;  // server simulation rate (Hz); the client predicts at this rate
    uint32_t catalog_hash = 0; // weapon_catalog_hash(): ids are catalog indices, so they must match
    uint32_t map_hash = 0;     // collision_fingerprint(): prediction walls must match the server
    uint64_t session_generation = 0;
};

struct ShotRequest {
    uint32_t sequence = 0;
    uint32_t client_tick = 0;
    // Client's predicted eye position. Never used as the bullet origin: the server fires from its
    // own eye position at `client_tick` and only uses this to reject manipulated packets.
    Vec3 origin{};
    Vec3 direction{1.0f, 0.0f, 0.0f}; // view direction; must be finite and non-zero
    uint8_t weapon_id = 0xFF; // client's active weapon; a mismatch with the server's is rejected
    uint64_t session_generation = 0;
};

// Throw a grenade the player carries. The server throws from its own eye position and velocity
// at `client_tick`; only the aim and the throw strength come from the client.
struct ThrowRequest {
    uint32_t sequence = 0;
    uint32_t client_tick = 0;
    uint8_t grenade = 0; // GrenadeType
    Vec3 direction{1.0f, 0.0f, 0.0f};
    bool lob = false; // underhand (half strength)
    uint64_t session_generation = 0;
};

inline constexpr uint8_t kMaxGrenadesPerSnapshot = 32;
inline constexpr uint8_t kMaxSmokeHolesPerSnapshot = 16;
inline constexpr uint8_t kMaxChatPerSnapshot = 3;
inline constexpr std::size_t kMaxChatLength = 80;
enum class GrenadeState : uint8_t {
    flying = 0,
    exploded = 1,
    smoking = 2,
    burning = 3,
    decoying = 4
};
struct GrenadeSnapshot {
    uint16_t id = 0;
    uint8_t type = 0; // GrenadeType
    GrenadeState state = GrenadeState::flying;
    Vec3 position{};
    uint32_t thrower_id = 0;
};

// A temporary gap in a smoke cloud (bullet or HE blast); clients cut the cloud away there.
struct SmokeHoleSnapshot {
    Vec3 position{};
    float radius = 0.0f;
};

// A chat line shown for a few seconds; snapshots repeat it so a lost packet does not drop it.
struct ChatSnapshot {
    uint16_t id = 0;
    uint32_t sender = 0;
    bool team_only = false;
    std::string text;
};

struct ChatRequest {
    uint32_t sequence = 0;
    uint64_t session_generation = 0;
    bool team_only = false;
    std::string text; // 1..kMaxChatLength printable ASCII
};

struct BuyRequest {
    uint32_t sequence = 0;
    uint8_t item = 0;
    uint64_t session_generation = 0;
};

struct PlantRequest {
    uint32_t sequence = 0;
    Vec3 position{};
    uint64_t session_generation = 0;
};

struct DefuseRequest {
    uint32_t sequence = 0;
    uint64_t session_generation = 0;
};

struct ReloadRequest {
    uint32_t sequence = 0;
    uint64_t session_generation = 0;
};

// Drop the held (non-melee) weapon; the server decides everything else.
struct DropRequest {
    uint32_t sequence = 0;
    uint64_t session_generation = 0;
};

// Join a team, go to spectator, or cycle the spectator target.
struct TeamRequest {
    uint32_t sequence = 0;
    uint8_t team = kTeamSpectate;
    uint64_t session_generation = 0;
};

// Leave the server now. The player drops the bomb and the held guns and is removed this packet,
// instead of waiting out the timeout.
struct DisconnectRequest {
    uint32_t sequence = 0;
    uint64_t session_generation = 0;
};
inline constexpr uint8_t kMaxDroppedPerSnapshot = 32;
struct DroppedWeaponSnapshot {
    uint16_t serial = 0;
    uint8_t weapon = 0;
    Vec3 position{};
    float yaw_degrees = 0.0f;
};

// Switch the active inventory slot (0 primary, 1 secondary, 2 melee, 3 equipment).
struct SelectWeaponRequest {
    uint32_t sequence = 0;
    uint8_t slot = 1;
    uint64_t session_generation = 0;
};

struct BombSnapshot {
    bool planted = false;
    bool defused = false;
    bool exploded = false;
    bool dropped = false; // on the ground at `position`; mutually exclusive with planted
    Vec3 position{};
    float timer = 0.0f;
    float plant_progress = 0.0f;  // 0..1 while a terrorist is holding still to plant
    float defuse_progress = 0.0f; // 0..1 while a counter-terrorist is holding still to defuse
    uint32_t planter_id = 0;
    uint32_t defuser_id = 0;
};

// One timestamped client input. Sequence is strictly increasing per client.
// client_tick is the client's simulation tick; reserved for sub-tick work.
struct TimePing {
    uint32_t sequence = 0;
    double client_time = 0.0;
};

struct TimePong {
    uint32_t sequence = 0;
    double client_time = 0.0;
    double server_time = 0.0;
    uint32_t server_tick = 0;
};

struct InputCommand {
    uint32_t sequence = 0;
    uint32_t client_tick = 0;
    MovementInput movement{};
    float yaw_degrees = 0.0f;
    int8_t pitch_degrees = 0; // look pitch for third-person aim (-89..89, positive = up)
    bool zoom = false;        // scope wanted; the server decides whether the player is scoped
    bool use = false;         // use held; the server plants or defuses only while this stays held
};

struct PlayerSnapshot {
    uint32_t player_id = 0;
    std::string name = "Player";
    Vec3 position{};
    Vec3 velocity{};
    float health = 100.0f;
    float armor = 0.0f;
    float ducking = 0.0f;
    float stamina = 0.0f; // movement stamina, 0..80
    bool grounded = true;
    bool jump_held = false;
    uint8_t team = 0; // 0 none, 1 terrorists, 2 counter-terrorists
    bool alive = true;
    bool position_known = true;    // false when an opponent is outside this recipient's visibility
    bool audible = true;           // position/velocity may be quantized for positional audio
    int32_t money = 0;             // kMoneyHidden for players on the other team
    uint8_t active_weapon = 0xFF;  // weapon catalog index, 0xFF = none
    uint8_t primary_weapon = 0xFF; // owned primary (0xFF = none)
    uint8_t secondary_weapon = 0xFF; // owned secondary (0xFF = none)
    uint8_t equipment_weapon = 0xFF; // owned equipment, such as a Zeus (0xFF = none)
    uint16_t ammo = 0;
    uint16_t reserve = 0;
    bool reloading = false;
    uint32_t last_processed_command = 0;
    float yaw_degrees = 0.0f;
    int8_t pitch_degrees = 0;
    uint16_t kills = 0;
    uint16_t deaths = 0;
    uint16_t ping_ms = 0;
    uint32_t last_killer_id = 0;
    std::array<uint8_t, kGrenadeTypes> grenades{}; // carried per type; 0 for the other team
    uint8_t flash_serial = 0;  // changes each time the server flashes this player
    uint8_t flash_amount = 0;  // strength of the latest flash (0..255)
    uint8_t damage_serial = 0; // changes each time this player takes damage (own snapshot only)
    uint8_t damage_yaw = 0;    // world yaw from this player toward the source, 0..255 = 0..360 deg
    bool has_bomb = false;     // this player is carrying the bomb
    bool has_defuse_kit = false;  // counter-terrorist bought a kit; halves the defuse hold
    bool helmet = false;          // kevlar + helmet; headshots ignore armor without it
    uint32_t spectate_target = 0; // who this dead player or spectator is watching; 0 is nobody
};

struct WorldSnapshot {
    double server_time = 0.0;
    uint32_t server_tick = 0;

    uint8_t round_phase = 0;
    uint8_t round_end_reason = 0;
    uint16_t round_number = 0;
    int16_t score_terrorists = 0;
    int16_t score_counter_terrorists = 0;
    float phase_time_left = 0.0f;
    BombSnapshot bomb;

    std::vector<PlayerSnapshot> players;
    std::vector<DroppedWeaponSnapshot> dropped;
    std::vector<GrenadeSnapshot> grenades;
    std::vector<SmokeHoleSnapshot> smoke_holes;
    std::vector<ChatSnapshot> chat;
};

class ByteWriter {
  public:
    ByteWriter() = default;
    explicit ByteWriter(std::vector<uint8_t>& output) : data_(&output) {
        output.clear();
    }

    void u8(uint8_t value) {
        storage().push_back(value);
    }
    void u16(uint16_t value) {
        u8(static_cast<uint8_t>(value & 0xFFu));
        u8(static_cast<uint8_t>((value >> 8) & 0xFFu));
    }
    void u32(uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            u8(static_cast<uint8_t>((value >> (8 * i)) & 0xFFu));
        }
    }
    void u64(uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            u8(static_cast<uint8_t>((value >> (8 * i)) & 0xFFu));
        }
    }
    void f32(float value) {
        u32(std::bit_cast<uint32_t>(value));
    }
    void f64(double value) {
        u64(std::bit_cast<uint64_t>(value));
    }
    void vec3(const Vec3& value) {
        f32(value.x);
        f32(value.y);
        f32(value.z);
    }
    void boolean(bool value) {
        u8(value ? 1 : 0);
    }
    void string(const std::string& value) {
        const std::size_t size = std::min<std::size_t>(value.size(), 255);
        u8(static_cast<uint8_t>(size));
        storage().insert(storage().end(), value.begin(),
                         value.begin() + static_cast<std::ptrdiff_t>(size));
    }
    void string(std::string_view value) {
        const std::size_t size = std::min<std::size_t>(value.size(), 255);
        u8(static_cast<uint8_t>(size));
        storage().insert(storage().end(), value.begin(),
                         value.begin() + static_cast<std::ptrdiff_t>(size));
    }

    [[nodiscard]] const std::vector<uint8_t>& data() const {
        return storage();
    }
    [[nodiscard]] std::vector<uint8_t> take() {
        return std::move(storage());
    }

  private:
    [[nodiscard]] std::vector<uint8_t>& storage() {
        return data_ != nullptr ? *data_ : owned_data_;
    }
    [[nodiscard]] const std::vector<uint8_t>& storage() const {
        return data_ != nullptr ? *data_ : owned_data_;
    }

    std::vector<uint8_t> owned_data_;
    std::vector<uint8_t>* data_ = nullptr;
};

class ByteReader {
  public:
    explicit ByteReader(std::span<const uint8_t> data) : data_(data) {}

    bool u8(uint8_t& value) {
        if (!ok_ || offset_ >= data_.size()) {
            ok_ = false;
            return false;
        }
        value = data_[offset_++];
        return true;
    }
    bool u16(uint16_t& value) {
        uint8_t b0 = 0;
        uint8_t b1 = 0;
        if (!u8(b0) || !u8(b1)) {
            return false;
        }
        value = static_cast<uint16_t>(b0) | (static_cast<uint16_t>(b1) << 8);
        return true;
    }
    bool u32(uint32_t& value) {
        value = 0;
        for (int i = 0; i < 4; ++i) {
            uint8_t byte = 0;
            if (!u8(byte)) {
                return false;
            }
            value |= static_cast<uint32_t>(byte) << (8 * i);
        }
        return true;
    }
    bool u64(uint64_t& value) {
        value = 0;
        for (int i = 0; i < 8; ++i) {
            uint8_t byte = 0;
            if (!u8(byte)) {
                return false;
            }
            value |= static_cast<uint64_t>(byte) << (8 * i);
        }
        return true;
    }
    bool f32(float& value) {
        uint32_t bits = 0;
        if (!u32(bits)) {
            return false;
        }
        value = std::bit_cast<float>(bits);
        return true;
    }
    bool f64(double& value) {
        uint64_t bits = 0;
        if (!u64(bits)) {
            return false;
        }
        value = std::bit_cast<double>(bits);
        return true;
    }
    bool vec3(Vec3& value) {
        return f32(value.x) && f32(value.y) && f32(value.z);
    }
    // Like vec3, but fails on NaN or infinity (shot vectors).
    bool finite_vec3(Vec3& value) {
        if (!vec3(value) || !std::isfinite(value.x) || !std::isfinite(value.y) ||
            !std::isfinite(value.z)) {
            ok_ = false;
            return false;
        }
        return true;
    }
    bool boolean(bool& value) {
        uint8_t byte = 0;
        if (!u8(byte) || byte > 1) {
            ok_ = false;
            return false;
        }
        value = byte == 1;
        return true;
    }
    bool string(std::string& value, std::size_t max_size = 255) {
        uint8_t size = 0;
        if (!u8(size) || size > max_size || offset_ + size > data_.size()) {
            ok_ = false;
            return false;
        }
        value.assign(reinterpret_cast<const char*>(data_.data() + offset_), size);
        offset_ += size;
        return true;
    }

    [[nodiscard]] bool ok() const {
        return ok_;
    }
    [[nodiscard]] bool at_end() const {
        return offset_ == data_.size();
    }
    [[nodiscard]] std::size_t remaining() const {
        return ok_ ? data_.size() - offset_ : 0;
    }

  private:
    std::span<const uint8_t> data_;
    std::size_t offset_ = 0;
    bool ok_ = true;
};

[[nodiscard]] std::vector<uint8_t> serialize_input_command(const InputCommand& command);
[[nodiscard]] bool deserialize_input_command(std::span<const uint8_t> data, InputCommand& command);
[[nodiscard]] std::vector<uint8_t> serialize_input_batch(std::span<const InputCommand> commands);
[[nodiscard]] bool deserialize_input_batch(std::span<const uint8_t> data,
                                           std::vector<InputCommand>& commands);
[[nodiscard]] std::vector<uint8_t> serialize_time_ping(const TimePing& ping);
[[nodiscard]] bool deserialize_time_ping(std::span<const uint8_t> data, TimePing& ping);
[[nodiscard]] std::vector<uint8_t> serialize_time_pong(const TimePong& pong);
[[nodiscard]] bool deserialize_time_pong(std::span<const uint8_t> data, TimePong& pong);

[[nodiscard]] std::vector<uint8_t> serialize_snapshot(const WorldSnapshot& snapshot);
void serialize_snapshot(const WorldSnapshot& snapshot, std::vector<uint8_t>& output);
[[nodiscard]] bool deserialize_snapshot(std::span<const uint8_t> data, WorldSnapshot& snapshot);

[[nodiscard]] std::vector<uint8_t> serialize_client_hello(const ClientHello& hello);
[[nodiscard]] bool deserialize_client_hello(std::span<const uint8_t> data, ClientHello& hello);
[[nodiscard]] std::vector<uint8_t> serialize_server_challenge(const ServerChallenge& challenge);
[[nodiscard]] bool deserialize_server_challenge(std::span<const uint8_t> data,
                                                ServerChallenge& challenge);

[[nodiscard]] std::vector<uint8_t> serialize_server_welcome(const ServerWelcome& welcome);
[[nodiscard]] bool deserialize_server_welcome(std::span<const uint8_t> data,
                                              ServerWelcome& welcome);

[[nodiscard]] std::vector<uint8_t> serialize_shot_request(const ShotRequest& shot);
[[nodiscard]] bool deserialize_shot_request(std::span<const uint8_t> data, ShotRequest& shot);

[[nodiscard]] std::vector<uint8_t> serialize_throw_request(const ThrowRequest& request);
[[nodiscard]] bool deserialize_throw_request(std::span<const uint8_t> data, ThrowRequest& request);

[[nodiscard]] bool valid_chat_text(std::string_view text);
[[nodiscard]] std::vector<uint8_t> serialize_chat_request(const ChatRequest& request);
[[nodiscard]] bool deserialize_chat_request(std::span<const uint8_t> data, ChatRequest& request);
[[nodiscard]] std::vector<uint8_t> serialize_buy_request(const BuyRequest& request);
[[nodiscard]] bool deserialize_buy_request(std::span<const uint8_t> data, BuyRequest& request);

[[nodiscard]] std::vector<uint8_t> serialize_plant_request(const PlantRequest& request);
[[nodiscard]] bool deserialize_plant_request(std::span<const uint8_t> data, PlantRequest& request);

[[nodiscard]] std::vector<uint8_t> serialize_defuse_request(const DefuseRequest& request);
[[nodiscard]] bool deserialize_defuse_request(std::span<const uint8_t> data,
                                              DefuseRequest& request);

[[nodiscard]] std::vector<uint8_t> serialize_drop_request(const DropRequest& request);
[[nodiscard]] bool deserialize_drop_request(std::span<const uint8_t> data, DropRequest& request);

[[nodiscard]] std::vector<uint8_t> serialize_team_request(const TeamRequest& request);
[[nodiscard]] bool deserialize_team_request(std::span<const uint8_t> data, TeamRequest& request);

[[nodiscard]] std::vector<uint8_t> serialize_disconnect(const DisconnectRequest& request);
[[nodiscard]] bool deserialize_disconnect(std::span<const uint8_t> data,
                                          DisconnectRequest& request);
[[nodiscard]] std::vector<uint8_t> serialize_reload_request(const ReloadRequest& request);
[[nodiscard]] bool deserialize_reload_request(std::span<const uint8_t> data,
                                              ReloadRequest& request);

// Returns the packet type when the header is valid, otherwise nullopt.
[[nodiscard]] std::vector<uint8_t> serialize_select_weapon(const SelectWeaponRequest& request);
[[nodiscard]] bool deserialize_select_weapon(std::span<const uint8_t> data,
                                             SelectWeaponRequest& request);

[[nodiscard]] std::optional<PacketType> peek_packet_type(std::span<const uint8_t> data);
[[nodiscard]] bool valid_player_name(std::string_view name);

} // namespace ose::net
