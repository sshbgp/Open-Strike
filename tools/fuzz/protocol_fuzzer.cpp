#include "engine/networking/protocol.h"
#include "engine/networking/udp_socket.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, std::size_t size) {
    if (data == nullptr || size == 0 || size > ose::net::kMaxProtocolPacketBytes) {
        return 0;
    }
    const uint8_t parser = data[0] % 18;
    const uint8_t* mutations = data + 1;
    const std::size_t mutation_size = size - 1;

    const auto mutate = [&](std::vector<uint8_t> packet) {
        if (mutation_size != 0) {
            const std::size_t mutations_to_apply =
                mutation_size < packet.size() ? mutation_size : packet.size();
            for (std::size_t i = 0; i < mutations_to_apply; ++i) {
                packet[i] = static_cast<uint8_t>(packet[i] ^ mutations[i]);
            }
        }
        if (mutation_size > packet.size()) {
            packet.insert(packet.end(), mutations + packet.size(), mutations + mutation_size);
        }
        switch (mutation_size % 5) {
        case 1:
            if (!packet.empty()) {
                packet.resize(packet.size() - 1);
            }
            break;
        case 2:
            packet.push_back(0);
            break;
        case 3:
            packet.push_back(0);
            packet.push_back(0);
            break;
        default:
            break;
        }
        if (packet.size() > ose::net::kMaxProtocolPacketBytes) {
            packet.resize(ose::net::kMaxProtocolPacketBytes);
        }
        return packet;
    };

    switch (parser) {
    case 0: {
        ose::net::InputCommand value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_input_command(value));
        (void)ose::net::deserialize_input_command(packet, value);
        break;
    }
    case 1: {
        ose::net::WorldSnapshot value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_snapshot(value));
        (void)ose::net::deserialize_snapshot(packet, value);
        break;
    }
    case 2: {
        ose::net::ClientHello value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_client_hello(value));
        (void)ose::net::deserialize_client_hello(packet, value);
        break;
    }
    case 3: {
        ose::net::ServerChallenge value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_server_challenge(value));
        (void)ose::net::deserialize_server_challenge(packet, value);
        break;
    }
    case 4: {
        ose::net::ServerWelcome value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_server_welcome(value));
        (void)ose::net::deserialize_server_welcome(packet, value);
        break;
    }
    case 5: {
        ose::net::ShotRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_shot_request(value));
        (void)ose::net::deserialize_shot_request(packet, value);
        break;
    }
    case 6: {
        ose::net::BuyRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_buy_request(value));
        (void)ose::net::deserialize_buy_request(packet, value);
        break;
    }
    case 7: {
        ose::net::PlantRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_plant_request(value));
        (void)ose::net::deserialize_plant_request(packet, value);
        break;
    }
    case 8: {
        ose::net::DefuseRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_defuse_request(value));
        (void)ose::net::deserialize_defuse_request(packet, value);
        break;
    }
    case 9: {
        ose::net::ReloadRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_reload_request(value));
        (void)ose::net::deserialize_reload_request(packet, value);
        break;
    }
    case 10: {
        ose::net::ThrowRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_throw_request(value));
        (void)ose::net::deserialize_throw_request(packet, value);
        break;
    }
    case 11: {
        std::vector<ose::net::InputCommand> value;
        std::vector<ose::net::InputCommand> valid_batch{ose::net::InputCommand{}};
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_input_batch(valid_batch));
        (void)ose::net::deserialize_input_batch(packet, value);
        break;
    }
    case 12: {
        ose::net::TimePing value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_time_ping(value));
        (void)ose::net::deserialize_time_ping(packet, value);
        break;
    }
    case 13: {
        ose::net::TimePong value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_time_pong(value));
        (void)ose::net::deserialize_time_pong(packet, value);
        break;
    }
    case 14: {
        ose::net::SelectWeaponRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_select_weapon(value));
        (void)ose::net::deserialize_select_weapon(packet, value);
        break;
    }
    case 15: {
        ose::net::DropRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_drop_request(value));
        (void)ose::net::deserialize_drop_request(packet, value);
        break;
    }
    case 16: {
        ose::net::TeamRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_team_request(value));
        (void)ose::net::deserialize_team_request(packet, value);
        break;
    }
    case 17: {
        ose::net::DisconnectRequest value;
        const std::vector<uint8_t> packet = mutate(ose::net::serialize_disconnect(value));
        (void)ose::net::deserialize_disconnect(packet, value);
        break;
    }
    }

    return 0;
}
