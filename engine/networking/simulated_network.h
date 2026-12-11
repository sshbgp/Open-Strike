#pragma once

#include "engine/core/random.h"

#include <cstdint>
#include <vector>

namespace ose::net {

struct NetworkConditions {
    double latency_ms = 0.0;
    double jitter_ms = 0.0;
    double loss = 0.0; // [0, 1]
};

struct NetworkStats {
    uint64_t sent = 0;
    uint64_t dropped = 0;
    uint64_t delivered = 0;
};

// Deterministic simulated UDP link for tests and the network lab. Packets are
// delivered after a latency/jitter delay and can be dropped. Jitter may reorder
// delivery; receive() returns packets in delivery order.
class SimulatedNetwork {
  public:
    explicit SimulatedNetwork(NetworkConditions conditions = {}, uint64_t seed = 1);

    void set_conditions(const NetworkConditions& conditions) {
        conditions_ = conditions;
    }
    [[nodiscard]] const NetworkConditions& conditions() const {
        return conditions_;
    }

    void send(std::vector<uint8_t> packet, double now);
    [[nodiscard]] std::vector<std::vector<uint8_t>> receive(double now);

    [[nodiscard]] const NetworkStats& stats() const {
        return stats_;
    }
    [[nodiscard]] std::size_t in_flight() const {
        return queue_.size();
    }

  private:
    struct Packet {
        double deliver_at = 0.0;
        uint64_t order = 0;
        std::vector<uint8_t> data;
    };

    NetworkConditions conditions_;
    Rng rng_;
    std::vector<Packet> queue_;
    NetworkStats stats_;
    uint64_t next_order_ = 0;
};

} // namespace ose::net
