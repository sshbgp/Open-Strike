#include "server/simulation/listen_server.h"

#include "engine/core/clock.h"
#include "engine/core/log.h"

#include <chrono>
#include <utility>

namespace ose::server {

ListenServer::ListenServer(GameServerConfig config, MovementRules rules, CollisionWorld world)
    : game_(std::move(config), rules, std::move(world)) {
    tick_seconds_ = game_.config().tick_seconds;
}

ListenServer::~ListenServer() {
    stop();
}

bool ListenServer::start(std::string& error) {
    if (running_.load()) {
        error = "already running";
        return false;
    }
    if (!socket_.open(error) || !socket_.bind_address("127.0.0.1", 0, error) ||
        !socket_.set_non_blocking(error)) {
        socket_.close();
        return false;
    }
    port_ = socket_.local_port();
    running_.store(true);
    thread_ = std::thread([this] { loop(); });
    log::info("Listen server on 127.0.0.1:{}", port_);
    return true;
}

void ListenServer::stop() {
    const bool was_running = running_.exchange(false);
    if (thread_.joinable()) {
        thread_.join();
    }
    if (!was_running && port_ == 0) {
        return;
    }
    std::string error;
    const double now = now_seconds();
    std::lock_guard lock(mutex_);
    for (const net::ReceivedDatagram& packet : socket_.receive_all(&error)) {
        (void)game_.handle_packet(packet.from, packet.data, now);
    }
    socket_.close();
    port_ = 0;
}

uint32_t ListenServer::add_bot(game::Team team, const std::string& name, bool objective,
                               bool combat) {
    std::lock_guard lock(mutex_);
    return game_.add_bot(team, name, objective, combat);
}

void ListenServer::loop() {
    double last = now_seconds();
    double accumulator = 0.0;
    double snapshot_timer = 0.0;
    while (running_.load()) {
        const double now = now_seconds();
        double frame = now - last;
        last = now;
        if (frame > 0.25) {
            frame = 0.25;
        }
        accumulator += frame;
        snapshot_timer += frame;

        std::string error;
        std::vector<net::ReceivedDatagram> inbound = socket_.receive_all(&error);
        std::vector<ServerMessage> outbound;
        {
            std::lock_guard lock(mutex_);
            for (const net::ReceivedDatagram& packet : inbound) {
                for (ServerMessage& response : game_.handle_packet(packet.from, packet.data, now)) {
                    outbound.push_back(std::move(response));
                }
            }
            int steps = 0;
            while (accumulator >= tick_seconds_ && steps < 8) {
                game_.tick(now);
                accumulator -= tick_seconds_;
                ++steps;
            }
            if (steps == 8) {
                accumulator = 0.0;
            }
            for (ServerMessage& message : game_.build_time_sync_packets(now)) {
                outbound.push_back(std::move(message));
            }
            if (snapshot_timer >= tick_seconds_) {
                snapshot_timer = 0.0;
                for (const SnapshotPacketView& packet : game_.build_snapshot_packet_views()) {
                    std::string send_error;
                    (void)socket_.send_to(*packet.endpoint, packet.data, send_error);
                }
            }
        }
        for (const ServerMessage& message : outbound) {
            std::string send_error;
            (void)socket_.send_to(message.endpoint, message.data, send_error);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

} // namespace ose::server
