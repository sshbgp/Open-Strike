#include "engine/networking/simulated_network.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ose::net {

SimulatedNetwork::SimulatedNetwork(NetworkConditions conditions, uint64_t seed)
    : conditions_(conditions), rng_(seed) {}

void SimulatedNetwork::send(std::vector<uint8_t> packet, double now) {
    ++stats_.sent;

    if (conditions_.loss > 0.0 && rng_.next_float() < static_cast<float>(conditions_.loss)) {
        ++stats_.dropped;
        return;
    }

    double delay = conditions_.latency_ms / 1000.0;
    if (conditions_.jitter_ms > 0.0) {
        delay +=
            static_cast<double>(rng_.uniform(static_cast<float>(-conditions_.jitter_ms / 1000.0),
                                             static_cast<float>(conditions_.jitter_ms / 1000.0)));
    }
    delay = std::max(delay, 0.0);

    queue_.push_back(Packet{now + delay, next_order_++, std::move(packet)});
}

std::vector<std::vector<uint8_t>> SimulatedNetwork::receive(double now) {
    std::vector<Packet> ready;
    std::vector<Packet> remaining;
    ready.reserve(queue_.size());
    remaining.reserve(queue_.size());

    for (Packet& packet : queue_) {
        if (packet.deliver_at <= now) {
            ready.push_back(std::move(packet));
        } else {
            remaining.push_back(std::move(packet));
        }
    }
    queue_ = std::move(remaining);

    std::sort(ready.begin(), ready.end(), [](const Packet& a, const Packet& b) {
        if (a.deliver_at != b.deliver_at) {
            return a.deliver_at < b.deliver_at;
        }
        return a.order < b.order;
    });

    std::vector<std::vector<uint8_t>> result;
    result.reserve(ready.size());
    for (Packet& packet : ready) {
        result.push_back(std::move(packet.data));
    }
    stats_.delivered += result.size();
    return result;
}

} // namespace ose::net
