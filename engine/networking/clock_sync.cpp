#include "engine/networking/clock_sync.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ose::net {

void ClockSync::reset() {
    count_ = 0;
    next_ = 0;
}

void ClockSync::add_sample(double client_send_time, double client_receive_time,
                           double server_time) {
    if (!std::isfinite(client_send_time) || !std::isfinite(client_receive_time) ||
        !std::isfinite(server_time)) {
        return;
    }
    const double rtt = client_receive_time - client_send_time;
    if (rtt < 0.0 || rtt > 2.0) {
        return;
    }
    const double offset = server_time - (client_send_time + rtt * 0.5);
    samples_[next_] = {rtt, offset};
    next_ = (next_ + 1) % kCapacity;
    count_ = std::min(count_, kCapacity - 1) + 1;
}

double ClockSync::rtt_seconds() const {
    if (count_ == 0) {
        return 0.0;
    }
    std::vector<double> values;
    values.reserve(count_);
    for (std::size_t i = 0; i < count_; ++i) {
        values.push_back(samples_[i].rtt);
    }
    std::sort(values.begin(), values.end());
    return values[count_ / 2];
}

double ClockSync::offset_seconds() const {
    if (count_ == 0) {
        return 0.0;
    }
    std::vector<double> values;
    values.reserve(count_);
    for (std::size_t i = 0; i < count_; ++i) {
        values.push_back(samples_[i].offset);
    }
    std::sort(values.begin(), values.end());
    return values[count_ / 2];
}

} // namespace ose::net
