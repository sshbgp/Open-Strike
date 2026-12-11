#pragma once

#include <array>
#include <cstddef>

namespace ose::net {

// Robust client-side estimate of the server clock from ping/pong samples.
// Offset is server_time - client_time, corrected for one-way delay.
class ClockSync {
  public:
    void reset();
    void add_sample(double client_send_time, double client_receive_time, double server_time);

    [[nodiscard]] bool valid() const {
        return count_ > 0;
    }
    [[nodiscard]] double rtt_seconds() const;
    [[nodiscard]] double offset_seconds() const;
    [[nodiscard]] double estimated_server_time(double client_now) const {
        return client_now + offset_seconds();
    }
    [[nodiscard]] std::size_t sample_count() const {
        return count_;
    }

  private:
    static constexpr std::size_t kCapacity = 8;
    struct Sample {
        double rtt = 0.0;
        double offset = 0.0;
    };
    std::array<Sample, kCapacity> samples_{};
    std::size_t count_ = 0;
    std::size_t next_ = 0;
};

} // namespace ose::net
