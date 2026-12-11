#include "engine/networking/protocol.h"
#include "engine/weapons/weapon_def.h"
#include "game/rules/match.h"

#include <cmath>

#include <algorithm>

namespace ose::net {
namespace {

constexpr uint8_t kFlagJump = 1u << 0;
constexpr uint8_t kFlagCrouch = 1u << 1;
constexpr uint8_t kFlagWalk = 1u << 2;
constexpr uint8_t kFlagZoom = 1u << 3;
constexpr uint8_t kFlagUse = 1u << 4;
constexpr uint8_t kInputFlagMask = kFlagJump | kFlagCrouch | kFlagWalk | kFlagZoom | kFlagUse;

constexpr uint8_t kFlagGrounded = 1u << 0;
constexpr uint8_t kFlagJumpHeld = 1u << 1;
constexpr uint8_t kFlagHasBomb = 1u << 2;
constexpr uint8_t kFlagDefuseKit = 1u << 3;
constexpr uint8_t kFlagHelmet = 1u << 4;
constexpr uint8_t kFlagPositionKnown = 1u << 5;
constexpr uint8_t kFlagAudible = 1u << 6;
constexpr uint8_t kBombDropped = 1u << 3;

[[nodiscard]] bool valid_name_impl(std::string_view name) {
    if (name.empty() || name.size() > kMaxPlayerNameBytes) {
        return false;
    }
    bool has_non_whitespace = false;
    std::size_t i = 0;
    while (i < name.size()) {
        const uint8_t byte = static_cast<uint8_t>(name[i]);
        uint32_t codepoint = 0;
        std::size_t width = 0;
        if (byte < 0x80) {
            if (byte < 0x20 || byte == 0x7F) {
                return false;
            }
            codepoint = byte;
            width = 1;
        } else if (byte >= 0xC2 && byte <= 0xDF && i + 1 < name.size()) {
            const uint8_t b1 = static_cast<uint8_t>(name[i + 1]);
            if ((b1 & 0xC0u) != 0x80u) {
                return false;
            }
            codepoint = ((byte & 0x1Fu) << 6) | (b1 & 0x3Fu);
            width = 2;
        } else if (byte >= 0xE0 && byte <= 0xEF && i + 2 < name.size()) {
            const uint8_t b1 = static_cast<uint8_t>(name[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(name[i + 2]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
                return false;
            }
            if ((byte == 0xE0 && b1 < 0xA0) || (byte == 0xED && b1 >= 0xA0) ||
                (b1 & 0xC0u) != 0x80u) {
                return false;
            }
            codepoint = ((byte & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
            width = 3;
        } else if (byte >= 0xF0 && byte <= 0xF4 && i + 3 < name.size()) {
            const uint8_t b1 = static_cast<uint8_t>(name[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(name[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(name[i + 3]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) {
                return false;
            }
            if ((byte == 0xF0 && b1 < 0x90) || (byte == 0xF4 && b1 >= 0x90)) {
                return false;
            }
            codepoint =
                ((byte & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) | ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
            width = 4;
        } else {
            return false;
        }

        if (codepoint >= 0x80u && codepoint <= 0x9Fu) {
            return false;
        }
        if (codepoint == 0x200Bu || codepoint == 0x200Eu || codepoint == 0x200Fu ||
            codepoint == 0x202Au || codepoint == 0x202Bu || codepoint == 0x202Cu ||
            codepoint == 0x202Du || codepoint == 0x202Eu || codepoint == 0x2066u ||
            codepoint == 0x2067u || codepoint == 0x2068u || codepoint == 0x2069u ||
            codepoint == 0xFEFFu) {
            return false;
        }

        const bool whitespace = codepoint == 0x20u || codepoint == 0xA0u || codepoint == 0x1680u ||
                                (codepoint >= 0x2000u && codepoint <= 0x200Au) ||
                                codepoint == 0x2028u || codepoint == 0x2029u ||
                                codepoint == 0x202Fu || codepoint == 0x205Fu ||
                                codepoint == 0x3000u;
        if (!whitespace) {
            has_non_whitespace = true;
        }
        i += width;
    }
    return has_non_whitespace;
}

[[nodiscard]] bool finite_double(double value) {
    return std::isfinite(value);
}

[[nodiscard]] bool finite_float(float value) {
    return std::isfinite(value);
}

[[nodiscard]] bool unit_view_direction(const Vec3& direction) {
    const float length = ose::length(direction);
    return finite_float(length) && length > 0.5f && length < 2.0f &&
           std::abs(direction.z / length) <= 0.99985f;
}

[[nodiscard]] bool bounded_world_position(const Vec3& position) {
    constexpr float kMaxWorldCoordinate = 1.0e6f;
    return finite_float(position.x) && finite_float(position.y) && finite_float(position.z) &&
           std::abs(position.x) <= kMaxWorldCoordinate &&
           std::abs(position.y) <= kMaxWorldCoordinate &&
           std::abs(position.z) <= kMaxWorldCoordinate;
}

void write_input_body(ByteWriter& writer, const InputCommand& command) {
    writer.u32(command.sequence);
    writer.u32(command.client_tick);
    writer.vec3(command.movement.wish_dir);
    uint8_t flags = 0;
    if (command.movement.jump) {
        flags |= kFlagJump;
    }
    if (command.movement.crouch) {
        flags |= kFlagCrouch;
    }
    if (command.movement.walk) {
        flags |= kFlagWalk;
    }
    if (command.zoom) {
        flags |= kFlagZoom;
    }
    if (command.use) {
        flags |= kFlagUse;
    }
    writer.u8(flags);
    writer.f32(command.yaw_degrees);
    writer.u8(static_cast<uint8_t>(command.pitch_degrees));
}

bool read_input_body(ByteReader& reader, InputCommand& command) {
    InputCommand parsed;
    uint8_t flags = 0;
    if (!reader.u32(parsed.sequence) || !reader.u32(parsed.client_tick) ||
        !reader.vec3(parsed.movement.wish_dir) || !reader.u8(flags) ||
        !reader.f32(parsed.yaw_degrees)) {
        return false;
    }
    uint8_t pitch = 0;
    if (!reader.u8(pitch) || !std::isfinite(parsed.yaw_degrees) || (flags & ~kInputFlagMask) != 0) {
        return false;
    }
    if (!finite_float(parsed.movement.wish_dir.x) || !finite_float(parsed.movement.wish_dir.y) ||
        !finite_float(parsed.movement.wish_dir.z) ||
        std::abs(parsed.movement.wish_dir.x) > 3500.0f ||
        std::abs(parsed.movement.wish_dir.y) > 3500.0f ||
        std::abs(parsed.movement.wish_dir.z) > 3500.0f || std::abs(parsed.yaw_degrees) > 360.0f) {
        return false;
    }
    parsed.pitch_degrees = static_cast<int8_t>(pitch);
    if (parsed.pitch_degrees < -89 || parsed.pitch_degrees > 89) {
        return false;
    }
    parsed.movement.jump = (flags & kFlagJump) != 0;
    parsed.movement.crouch = (flags & kFlagCrouch) != 0;
    parsed.movement.walk = (flags & kFlagWalk) != 0;
    parsed.zoom = (flags & kFlagZoom) != 0;
    parsed.use = (flags & kFlagUse) != 0;
    command = parsed;
    return true;
}

} // namespace

bool valid_player_name(std::string_view name) {
    return valid_name_impl(name);
}

std::vector<uint8_t> serialize_input_command(const InputCommand& command) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::input_command));
    write_input_body(writer, command);
    return writer.take();
}

bool deserialize_input_command(std::span<const uint8_t> data, InputCommand& command) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::input_command)) {
        return false;
    }
    if (!read_input_body(reader, command)) {
        return false;
    }
    return reader.at_end();
}

std::vector<uint8_t> serialize_input_batch(std::span<const InputCommand> commands) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::input_batch));
    const std::size_t count = std::min<std::size_t>(commands.size(), 16);
    writer.u8(static_cast<uint8_t>(count));
    for (std::size_t i = commands.size() - count; i < commands.size(); ++i) {
        write_input_body(writer, commands[i]);
    }
    return writer.take();
}

bool deserialize_input_batch(std::span<const uint8_t> data, std::vector<InputCommand>& commands) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    uint8_t count = 0;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) || !reader.u8(count)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::input_batch) || count == 0 || count > 16) {
        return false;
    }
    std::vector<InputCommand> parsed;
    parsed.reserve(count);
    for (uint8_t i = 0; i < count; ++i) {
        InputCommand command;
        if (!read_input_body(reader, command)) {
            return false;
        }
        parsed.push_back(command);
    }
    if (!reader.at_end()) {
        return false;
    }
    commands = std::move(parsed);
    return true;
}

std::vector<uint8_t> serialize_time_ping(const TimePing& ping) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::time_ping));
    writer.u32(ping.sequence);
    writer.f64(ping.client_time);
    return writer.take();
}

bool deserialize_time_ping(std::span<const uint8_t> data, TimePing& ping) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    TimePing parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.f64(parsed.client_time)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::time_ping) || !finite_double(parsed.client_time) ||
        !reader.at_end()) {
        return false;
    }
    ping = parsed;
    return true;
}

std::vector<uint8_t> serialize_time_pong(const TimePong& pong) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::time_pong));
    writer.u32(pong.sequence);
    writer.f64(pong.client_time);
    writer.f64(pong.server_time);
    writer.u32(pong.server_tick);
    return writer.take();
}

bool deserialize_time_pong(std::span<const uint8_t> data, TimePong& pong) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    TimePong parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.f64(parsed.client_time) ||
        !reader.f64(parsed.server_time) || !reader.u32(parsed.server_tick)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::time_pong) || !finite_double(parsed.client_time) ||
        !finite_double(parsed.server_time) || !reader.at_end()) {
        return false;
    }
    pong = parsed;
    return true;
}

std::vector<uint8_t> serialize_snapshot(const WorldSnapshot& snapshot) {
    std::vector<uint8_t> data;
    serialize_snapshot(snapshot, data);
    return data;
}

void serialize_snapshot(const WorldSnapshot& snapshot, std::vector<uint8_t>& output) {
    ByteWriter writer{output};
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::world_snapshot));
    writer.f64(snapshot.server_time);
    writer.u32(snapshot.server_tick);

    writer.u8(snapshot.round_phase);
    writer.u8(snapshot.round_end_reason);
    writer.u16(snapshot.round_number);
    writer.u16(static_cast<uint16_t>(snapshot.score_terrorists));
    writer.u16(static_cast<uint16_t>(snapshot.score_counter_terrorists));
    writer.f32(snapshot.phase_time_left);

    uint8_t bomb_flags = 0;
    if (snapshot.bomb.planted) {
        bomb_flags |= 1u << 0;
    }
    if (snapshot.bomb.defused) {
        bomb_flags |= 1u << 1;
    }
    if (snapshot.bomb.exploded) {
        bomb_flags |= 1u << 2;
    }
    if (snapshot.bomb.dropped) {
        bomb_flags |= kBombDropped;
    }
    writer.u8(bomb_flags);
    writer.vec3(snapshot.bomb.position);
    writer.f32(snapshot.bomb.timer);
    writer.f32(snapshot.bomb.plant_progress);
    writer.f32(snapshot.bomb.defuse_progress);
    writer.u32(snapshot.bomb.planter_id);
    writer.u32(snapshot.bomb.defuser_id);

    const auto count = static_cast<uint16_t>(
        std::min<std::size_t>(snapshot.players.size(), kMaxPlayersPerSnapshot));
    writer.u16(count);
    for (uint16_t i = 0; i < count; ++i) {
        const PlayerSnapshot& player = snapshot.players[i];
        writer.u32(player.player_id);
        writer.string(valid_player_name(player.name) ? std::string_view{player.name}
                                                     : std::string_view{"Player"});
        writer.vec3(player.position);
        writer.vec3(player.velocity);
        writer.f32(player.health);
        writer.f32(player.armor);
        writer.f32(player.ducking);
        writer.f32(player.stamina);
        writer.u8(player.team);
        writer.boolean(player.alive);
        writer.u32(static_cast<uint32_t>(player.money));
        writer.u8(player.active_weapon);
        writer.u8(player.primary_weapon);
        writer.u8(player.secondary_weapon);
        writer.u8(player.equipment_weapon);
        writer.u16(player.ammo);
        writer.u16(player.reserve);
        writer.boolean(player.reloading);
        uint8_t flags = 0;
        if (player.grounded) {
            flags |= kFlagGrounded;
        }
        if (player.jump_held) {
            flags |= kFlagJumpHeld;
        }
        if (player.has_bomb) {
            flags |= kFlagHasBomb;
        }
        if (player.has_defuse_kit) {
            flags |= kFlagDefuseKit;
        }
        if (player.helmet) {
            flags |= kFlagHelmet;
        }
        if (player.position_known) {
            flags |= kFlagPositionKnown;
        }
        if (player.audible) {
            flags |= kFlagAudible;
        }
        writer.u8(flags);
        writer.u32(player.last_processed_command);
        writer.f32(player.yaw_degrees);
        writer.u8(static_cast<uint8_t>(player.pitch_degrees));
        writer.u16(player.kills);
        writer.u16(player.deaths);
        writer.u16(player.ping_ms);
        writer.u32(player.last_killer_id);
        uint16_t packed_grenades = 0;
        for (uint8_t slot = 0; slot < kGrenadeTypes; ++slot) {
            packed_grenades |= static_cast<uint16_t>((player.grenades[slot] & 0x3u) << (2 * slot));
        }
        writer.u16(packed_grenades);
        writer.u8(player.flash_serial);
        writer.u8(player.flash_amount);
        writer.u8(player.damage_serial);
        writer.u8(player.damage_yaw);
        writer.u32(player.spectate_target);
    }
    const auto dropped = static_cast<uint8_t>(
        std::min<std::size_t>(snapshot.dropped.size(), kMaxDroppedPerSnapshot));
    writer.u8(dropped);
    for (uint8_t i = 0; i < dropped; ++i) {
        const DroppedWeaponSnapshot& d = snapshot.dropped[i];
        writer.u16(d.serial);
        writer.u8(d.weapon);
        writer.vec3(d.position);
        writer.f32(d.yaw_degrees);
    }
    const auto grenades = static_cast<uint8_t>(
        std::min<std::size_t>(snapshot.grenades.size(), kMaxGrenadesPerSnapshot));
    writer.u8(grenades);
    for (uint8_t i = 0; i < grenades; ++i) {
        const GrenadeSnapshot& g = snapshot.grenades[i];
        writer.u16(g.id);
        writer.u8(g.type);
        writer.u8(static_cast<uint8_t>(g.state));
        writer.vec3(g.position);
        writer.u32(g.thrower_id);
    }
    const auto holes = static_cast<uint8_t>(
        std::min<std::size_t>(snapshot.smoke_holes.size(), kMaxSmokeHolesPerSnapshot));
    writer.u8(holes);
    for (uint8_t i = 0; i < holes; ++i) {
        writer.vec3(snapshot.smoke_holes[i].position);
        writer.f32(snapshot.smoke_holes[i].radius);
    }
    const auto chats =
        static_cast<uint8_t>(std::min<std::size_t>(snapshot.chat.size(), kMaxChatPerSnapshot));
    writer.u8(chats);
    for (uint8_t i = 0; i < chats; ++i) {
        writer.u16(snapshot.chat[i].id);
        writer.u32(snapshot.chat[i].sender);
        writer.boolean(snapshot.chat[i].team_only);
        writer.string(snapshot.chat[i].text);
    }
}

bool deserialize_snapshot(std::span<const uint8_t> data, WorldSnapshot& snapshot) {
    ByteReader reader{data};

    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::world_snapshot)) {
        return false;
    }

    WorldSnapshot parsed;
    uint16_t count = 0;
    uint16_t score_t = 0;
    uint16_t score_ct = 0;
    uint8_t bomb_flags = 0;
    if (!reader.f64(parsed.server_time) || !reader.u32(parsed.server_tick) ||
        !reader.u8(parsed.round_phase) || !reader.u8(parsed.round_end_reason) ||
        !reader.u16(parsed.round_number) || !reader.u16(score_t) || !reader.u16(score_ct) ||
        !reader.f32(parsed.phase_time_left) || !reader.u8(bomb_flags) ||
        !reader.finite_vec3(parsed.bomb.position) || !reader.f32(parsed.bomb.timer) ||
        !reader.f32(parsed.bomb.plant_progress) || !reader.f32(parsed.bomb.defuse_progress) ||
        !reader.u32(parsed.bomb.planter_id) || !reader.u32(parsed.bomb.defuser_id) ||
        !reader.u16(count)) {
        return false;
    }
    if (count > kMaxPlayersPerSnapshot ||
        parsed.round_phase > static_cast<uint8_t>(game::RoundPhase::match_end) ||
        parsed.round_end_reason > static_cast<uint8_t>(game::RoundEndReason::time_expired) ||
        (bomb_flags & ~static_cast<uint8_t>((1u << 0) | (1u << 1) | (1u << 2) | kBombDropped)) !=
            0 ||
        !finite_double(parsed.server_time) || parsed.server_time < 0.0 ||
        !bounded_world_position(parsed.bomb.position) || !finite_float(parsed.phase_time_left) ||
        parsed.phase_time_left < 0.0f || !finite_float(parsed.bomb.timer) ||
        parsed.bomb.timer < 0.0f || !finite_float(parsed.bomb.plant_progress) ||
        parsed.bomb.plant_progress < 0.0f || parsed.bomb.plant_progress > 1.0f ||
        !finite_float(parsed.bomb.defuse_progress) || parsed.bomb.defuse_progress < 0.0f ||
        parsed.bomb.defuse_progress > 1.0f || (score_t & 0x8000u) != 0 ||
        (score_ct & 0x8000u) != 0) {
        return false;
    }

    parsed.score_terrorists = static_cast<int16_t>(score_t);
    parsed.score_counter_terrorists = static_cast<int16_t>(score_ct);
    parsed.bomb.planted = (bomb_flags & (1u << 0)) != 0;
    parsed.bomb.defused = (bomb_flags & (1u << 1)) != 0;
    parsed.bomb.exploded = (bomb_flags & (1u << 2)) != 0;
    parsed.bomb.dropped = (bomb_flags & kBombDropped) != 0;

    parsed.players.resize(count);
    for (PlayerSnapshot& player : parsed.players) {
        uint8_t flags = 0;
        uint32_t money = 0;
        uint8_t pitch = 0;
        if (!reader.u32(player.player_id) || !reader.string(player.name, 10) ||
            !reader.finite_vec3(player.position) || !reader.finite_vec3(player.velocity) ||
            !reader.f32(player.health) || !reader.f32(player.armor) ||
            !reader.f32(player.ducking) || !reader.f32(player.stamina) || !reader.u8(player.team) ||
            !reader.boolean(player.alive) || !reader.u32(money) ||
            !reader.u8(player.active_weapon) || !reader.u8(player.primary_weapon) ||
            !reader.u8(player.secondary_weapon) || !reader.u8(player.equipment_weapon) ||
            !reader.u16(player.ammo) || !reader.u16(player.reserve) ||
            !reader.boolean(player.reloading) || !reader.u8(flags) ||
            !reader.u32(player.last_processed_command) || !reader.f32(player.yaw_degrees) ||
            !reader.u8(pitch) || !reader.u16(player.kills) || !reader.u16(player.deaths) ||
            !reader.u16(player.ping_ms) || !reader.u32(player.last_killer_id)) {
            return false;
        }
        if (!valid_player_name(player.name)) {
            return false;
        }
        if (!finite_float(player.health) || player.health < 0.0f || player.health > 100.0f ||
            !bounded_world_position(player.position) || std::abs(player.velocity.x) > 3500.0f ||
            std::abs(player.velocity.y) > 3500.0f || std::abs(player.velocity.z) > 3500.0f ||
            !finite_float(player.armor) || player.armor < 0.0f || player.armor > 100.0f ||
            !finite_float(player.ducking) || player.ducking < 0.0f || player.ducking > 1.0f ||
            !finite_float(player.stamina) || player.stamina < 0.0f || player.stamina > 80.0f ||
            player.team > 2 ||
            (flags & ~static_cast<uint8_t>((1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) |
                                           (1u << 4) | (1u << 5) | (1u << 6))) != 0 ||
            !finite_float(player.yaw_degrees) || std::abs(player.yaw_degrees) > 360.0f ||
            !(pitch <= 89 || pitch >= 167) || !(money == 0xFFFFFFFFu || money <= 16000u)) {
            return false;
        }
        uint16_t packed = 0;
        if (!reader.u16(packed) || !reader.u8(player.flash_serial) ||
            !reader.u8(player.flash_amount) || !reader.u8(player.damage_serial) ||
            !reader.u8(player.damage_yaw) || !reader.u32(player.spectate_target) ||
            (packed & 0xF000u) != 0) {
            return false;
        }
        for (uint8_t i = 0; i < kGrenadeTypes; ++i) {
            player.grenades[i] = static_cast<uint8_t>((packed >> (2 * i)) & 0x3u);
        }
        player.pitch_degrees = static_cast<int8_t>(pitch);
        player.money = static_cast<int32_t>(money);
        player.grounded = (flags & kFlagGrounded) != 0;
        player.jump_held = (flags & kFlagJumpHeld) != 0;
        player.has_bomb = (flags & kFlagHasBomb) != 0;
        player.has_defuse_kit = (flags & kFlagDefuseKit) != 0;
        player.helmet = (flags & kFlagHelmet) != 0;
        player.position_known = (flags & kFlagPositionKnown) != 0;
        player.audible = (flags & kFlagAudible) != 0;
    }
    uint8_t dropped = 0;
    if (!reader.u8(dropped) || dropped > kMaxDroppedPerSnapshot) {
        return false;
    }
    parsed.dropped.resize(dropped);
    for (DroppedWeaponSnapshot& d : parsed.dropped) {
        if (!reader.u16(d.serial) || !reader.u8(d.weapon) || !reader.finite_vec3(d.position) ||
            !reader.f32(d.yaw_degrees)) {
            return false;
        }
        if (d.weapon == 0xFFu || !bounded_world_position(d.position) ||
            !finite_float(d.yaw_degrees) || std::abs(d.yaw_degrees) > 360.0f) {
            return false;
        }
    }
    uint8_t grenades = 0;
    if (!reader.u8(grenades) || grenades > kMaxGrenadesPerSnapshot) {
        return false;
    }
    parsed.grenades.resize(grenades);
    for (GrenadeSnapshot& g : parsed.grenades) {
        uint8_t state = 0;
        if (!reader.u16(g.id) || !reader.u8(g.type) || !reader.u8(state) ||
            !reader.finite_vec3(g.position) || !reader.u32(g.thrower_id) ||
            g.type >= kGrenadeTypes || state > static_cast<uint8_t>(GrenadeState::decoying) ||
            !bounded_world_position(g.position)) {
            return false;
        }
        g.state = static_cast<GrenadeState>(state);
    }
    uint8_t holes = 0;
    if (!reader.u8(holes) || holes > kMaxSmokeHolesPerSnapshot) {
        return false;
    }
    parsed.smoke_holes.resize(holes);
    for (SmokeHoleSnapshot& hole : parsed.smoke_holes) {
        if (!reader.finite_vec3(hole.position) || !reader.f32(hole.radius) ||
            !bounded_world_position(hole.position) || !finite_float(hole.radius) ||
            hole.radius < 0.0f || hole.radius > 256.0f) {
            return false;
        }
    }
    uint8_t chats = 0;
    if (!reader.u8(chats) || chats > kMaxChatPerSnapshot) {
        return false;
    }
    parsed.chat.resize(chats);
    for (ChatSnapshot& line : parsed.chat) {
        if (!reader.u16(line.id) || !reader.u32(line.sender) || !reader.boolean(line.team_only) ||
            !reader.string(line.text, kMaxChatLength) || !valid_chat_text(line.text)) {
            return false;
        }
    }
    if (!reader.at_end()) {
        return false;
    }

    snapshot = std::move(parsed);
    return true;
}

std::vector<uint8_t> serialize_client_hello(const ClientHello& hello) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::client_hello));
    writer.u32(hello.client_nonce);
    writer.string(hello.name);
    writer.u64(hello.cookie);
    return writer.take();
}

bool deserialize_client_hello(std::span<const uint8_t> data, ClientHello& hello) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    ClientHello parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.client_nonce) || !reader.string(parsed.name, kMaxPlayerNameBytes) ||
        !reader.u64(parsed.cookie)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::client_hello) || !reader.at_end() ||
        (!parsed.name.empty() && !valid_player_name(parsed.name))) {
        return false;
    }
    hello = parsed;
    return true;
}

std::vector<uint8_t> serialize_server_challenge(const ServerChallenge& challenge) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::server_challenge));
    writer.u64(challenge.cookie);
    return writer.take();
}

bool deserialize_server_challenge(std::span<const uint8_t> data, ServerChallenge& challenge) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    ServerChallenge parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u64(parsed.cookie)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::server_challenge) || !reader.at_end()) {
        return false;
    }
    challenge = parsed;
    return true;
}

std::vector<uint8_t> serialize_server_welcome(const ServerWelcome& welcome) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::server_welcome));
    writer.u32(welcome.player_id);
    writer.u32(welcome.server_tick);
    writer.f64(welcome.server_time);
    writer.u16(welcome.tick_rate);
    writer.u32(welcome.catalog_hash);
    writer.u32(welcome.map_hash);
    writer.u64(welcome.session_generation);
    return writer.take();
}

bool deserialize_server_welcome(std::span<const uint8_t> data, ServerWelcome& welcome) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    ServerWelcome parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.player_id) || !reader.u32(parsed.server_tick) ||
        !reader.f64(parsed.server_time) || !reader.u16(parsed.tick_rate) ||
        !reader.u32(parsed.catalog_hash) || !reader.u32(parsed.map_hash) ||
        !reader.u64(parsed.session_generation) || !reader.at_end() || parsed.tick_rate < 16 ||
        parsed.tick_rate > 512 || !finite_double(parsed.server_time) || parsed.server_time < 0.0) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::server_welcome)) {
        return false;
    }
    welcome = parsed;
    return true;
}

std::vector<uint8_t> serialize_shot_request(const ShotRequest& shot) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::shot_request));
    writer.u32(shot.sequence);
    writer.u32(shot.client_tick);
    writer.vec3(shot.origin);
    writer.vec3(shot.direction);
    writer.u8(shot.weapon_id);
    writer.u64(shot.session_generation);
    return writer.take();
}

bool deserialize_shot_request(std::span<const uint8_t> data, ShotRequest& shot) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    ShotRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u32(parsed.client_tick) ||
        !reader.finite_vec3(parsed.origin) || !reader.finite_vec3(parsed.direction) ||
        !reader.u8(parsed.weapon_id) || !reader.u64(parsed.session_generation) ||
        !reader.at_end()) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::shot_request) ||
        !unit_view_direction(parsed.direction) || !bounded_world_position(parsed.origin) ||
        parsed.weapon_id == 0xFFu) {
        return false;
    }
    shot = parsed;
    return true;
}

std::vector<uint8_t> serialize_throw_request(const ThrowRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::throw_grenade));
    writer.u32(request.sequence);
    writer.u32(request.client_tick);
    writer.u8(request.grenade);
    writer.vec3(request.direction);
    writer.boolean(request.lob);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_throw_request(std::span<const uint8_t> data, ThrowRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    uint8_t lob = 0;
    ThrowRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u32(parsed.client_tick) ||
        !reader.u8(parsed.grenade) || !reader.finite_vec3(parsed.direction) || !reader.u8(lob) ||
        !reader.u64(parsed.session_generation) || !reader.at_end()) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::throw_grenade) ||
        parsed.grenade >= kGrenadeTypes || lob > 1 || !unit_view_direction(parsed.direction)) {
        return false;
    }
    parsed.lob = lob == 1;
    request = parsed;
    return true;
}

bool valid_chat_text(std::string_view text) {
    if (text.empty() || text.size() > kMaxChatLength) {
        return false;
    }
    return std::ranges::all_of(text, [](char ch) { return ch >= 32 && ch <= 126; });
}

std::vector<uint8_t> serialize_chat_request(const ChatRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::chat_request));
    writer.u32(request.sequence);
    writer.u64(request.session_generation);
    writer.boolean(request.team_only);
    writer.string(request.text);
    return writer.take();
}

bool deserialize_chat_request(std::span<const uint8_t> data, ChatRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    ChatRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u64(parsed.session_generation) ||
        !reader.boolean(parsed.team_only) || !reader.string(parsed.text, kMaxChatLength)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::chat_request) || !valid_chat_text(parsed.text) ||
        !reader.at_end()) {
        return false;
    }
    request = std::move(parsed);
    return true;
}

std::vector<uint8_t> serialize_buy_request(const BuyRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::buy_request));
    writer.u32(request.sequence);
    writer.u8(request.item);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_buy_request(std::span<const uint8_t> data, BuyRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    BuyRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u8(parsed.item) ||
        !reader.u64(parsed.session_generation)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::buy_request) || parsed.item == 0xFFu ||
        !reader.at_end()) {
        return false;
    }
    request = parsed;
    return true;
}

std::vector<uint8_t> serialize_plant_request(const PlantRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::plant_request));
    writer.u32(request.sequence);
    writer.vec3(request.position);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_plant_request(std::span<const uint8_t> data, PlantRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    PlantRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.finite_vec3(parsed.position) ||
        !reader.u64(parsed.session_generation)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::plant_request) || !reader.at_end() ||
        !bounded_world_position(parsed.position)) {
        return false;
    }
    request = parsed;
    return true;
}

std::vector<uint8_t> serialize_defuse_request(const DefuseRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::defuse_request));
    writer.u32(request.sequence);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_defuse_request(std::span<const uint8_t> data, DefuseRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    DefuseRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u64(parsed.session_generation)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::defuse_request) || !reader.at_end()) {
        return false;
    }
    request = parsed;
    return true;
}

std::vector<uint8_t> serialize_drop_request(const DropRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::drop_request));
    writer.u32(request.sequence);
    writer.u64(request.session_generation);
    return writer.take();
}

std::vector<uint8_t> serialize_team_request(const TeamRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::team_request));
    writer.u32(request.sequence);
    writer.u8(request.team);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_team_request(std::span<const uint8_t> data, TeamRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    TeamRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u8(parsed.team) ||
        !reader.u64(parsed.session_generation) || magic != kProtocolMagic ||
        version != kProtocolVersion || type != static_cast<uint8_t>(PacketType::team_request) ||
        !reader.at_end() ||
        !(parsed.team == kTeamSpectate || parsed.team == kTeamTerrorist ||
          parsed.team == kTeamCounterTerrorist || parsed.team == kTeamSpectateNext)) {
        return false;
    }
    request = parsed;
    return true;
}

std::vector<uint8_t> serialize_disconnect(const DisconnectRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::disconnect));
    writer.u32(request.sequence);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_disconnect(std::span<const uint8_t> data, DisconnectRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    DisconnectRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u64(parsed.session_generation) ||
        magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::disconnect) || !reader.at_end()) {
        return false;
    }
    request = parsed;
    return true;
}

bool deserialize_drop_request(std::span<const uint8_t> data, DropRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    DropRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u64(parsed.session_generation) ||
        magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::drop_request) || !reader.at_end()) {
        return false;
    }
    request = parsed;
    return true;
}

std::vector<uint8_t> serialize_reload_request(const ReloadRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::reload_request));
    writer.u32(request.sequence);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_reload_request(std::span<const uint8_t> data, ReloadRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    ReloadRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u64(parsed.session_generation)) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::reload_request) || !reader.at_end()) {
        return false;
    }
    request = parsed;
    return true;
}

std::vector<uint8_t> serialize_select_weapon(const SelectWeaponRequest& request) {
    ByteWriter writer;
    writer.u32(kProtocolMagic);
    writer.u8(kProtocolVersion);
    writer.u8(static_cast<uint8_t>(PacketType::select_weapon));
    writer.u32(request.sequence);
    writer.u8(request.slot);
    writer.u64(request.session_generation);
    return writer.take();
}

bool deserialize_select_weapon(std::span<const uint8_t> data, SelectWeaponRequest& request) {
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    SelectWeaponRequest parsed;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type) ||
        !reader.u32(parsed.sequence) || !reader.u8(parsed.slot) ||
        !reader.u64(parsed.session_generation) || !reader.at_end()) {
        return false;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion ||
        type != static_cast<uint8_t>(PacketType::select_weapon) ||
        parsed.slot >= static_cast<uint8_t>(ose::WeaponSlot::count)) {
        return false;
    }
    request = parsed;
    return true;
}

std::optional<PacketType> peek_packet_type(std::span<const uint8_t> data) {
    if (data.size() < 6) {
        return std::nullopt;
    }
    ByteReader reader{data};
    uint32_t magic = 0;
    uint8_t version = 0;
    uint8_t type = 0;
    if (!reader.u32(magic) || !reader.u8(version) || !reader.u8(type)) {
        return std::nullopt;
    }
    if (magic != kProtocolMagic || version != kProtocolVersion) {
        return std::nullopt;
    }
    switch (static_cast<PacketType>(type)) {
    case PacketType::input_command:
    case PacketType::world_snapshot:
    case PacketType::client_hello:
    case PacketType::server_welcome:
    case PacketType::shot_request:
    case PacketType::buy_request:
    case PacketType::plant_request:
    case PacketType::defuse_request:
    case PacketType::reload_request:
    case PacketType::throw_grenade:
    case PacketType::input_batch:
    case PacketType::time_ping:
    case PacketType::time_pong:
    case PacketType::select_weapon:
    case PacketType::server_challenge:
    case PacketType::drop_request:
    case PacketType::team_request:
    case PacketType::disconnect:
    case PacketType::chat_request:
        return static_cast<PacketType>(type);
    }
    return std::nullopt;
}

} // namespace ose::net
