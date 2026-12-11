#pragma once

#include "engine/movement/movement.h"
#include "engine/networking/udp_socket.h"
#include "server/simulation/game_server.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace ose::server {

// In-process server on 127.0.0.1. Offline competitive uses it so the client plays the same
// GameServer rules as a dedicated server. Bots are added before or after start().
class ListenServer {
  public:
    ListenServer(GameServerConfig config, MovementRules rules, CollisionWorld world);
    ~ListenServer();

    ListenServer(const ListenServer&) = delete;
    ListenServer& operator=(const ListenServer&) = delete;

    // Binds an ephemeral port and runs the tick loop on a background thread.
    [[nodiscard]] bool start(std::string& error);
    void stop();

    [[nodiscard]] uint16_t port() const {
        return port_;
    }
    [[nodiscard]] bool running() const {
        return running_.load();
    }

    std::string debug(const std::string& line) {
        std::lock_guard lock(mutex_);
        return game_.debug_command(line);
    }

    uint32_t add_bot(game::Team team, const std::string& name, bool objective, bool combat = false);

  private:
    void loop();

    GameServer game_;
    net::UdpSocket socket_;
    std::mutex mutex_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    uint16_t port_ = 0;
    double tick_seconds_ = 1.0 / 128.0;
};

} // namespace ose::server
