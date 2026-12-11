#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace ose {

// GPU timestamp delta, in milliseconds. Negative when the sample cannot be used:
// the disjoint query said the clock changed, the frequency is unknown, or the
// counters wrapped backwards.
[[nodiscard]] inline double gpu_elapsed_ms(std::uint64_t start, std::uint64_t end,
                                           std::uint64_t frequency_hz, bool disjoint) {
    if (disjoint || frequency_hz == 0 || end < start) {
        return -1.0;
    }
    return (static_cast<double>(end - start) * 1000.0) / static_cast<double>(frequency_hz);
}

// Fixed-size rolling frame-time statistics. No allocation in the hot path.
// Percentiles are computed on demand (e.g. once per second for the overlay).
class FrameStats {
  public:
    static constexpr std::size_t kCapacity = 600; // ~10 s at 60 FPS

    void add(double milliseconds) {
        samples_[next_] = milliseconds;
        next_ = (next_ + 1) % kCapacity;
        if (count_ < kCapacity) {
            ++count_;
        }
    }

    void clear() {
        next_ = 0;
        count_ = 0;
    }

    [[nodiscard]] std::size_t count() const {
        return count_;
    }

    [[nodiscard]] double average_ms() const {
        if (count_ == 0) {
            return 0.0;
        }
        double sum = 0.0;
        for (std::size_t i = 0; i < count_; ++i) {
            sum += samples_[i];
        }
        return sum / static_cast<double>(count_);
    }

    // p in [0, 1]; 0.99 = 99th percentile (a slow-tail frame time).
    [[nodiscard]] double percentile_ms(double p) const {
        if (count_ == 0) {
            return 0.0;
        }
        std::array<double, kCapacity> sorted{};
        std::copy_n(samples_.begin(), count_, sorted.begin());
        std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count_));

        const double clamped = std::clamp(p, 0.0, 1.0);
        const auto index = static_cast<std::size_t>(clamped * static_cast<double>(count_ - 1));
        return sorted[index];
    }

    // Approximate 1% low FPS from the 99th-percentile frame time.
    [[nodiscard]] double one_percent_low_fps() const {
        const double ms = percentile_ms(0.99);
        return ms > 0.0 ? 1000.0 / ms : 0.0;
    }

  private:
    std::array<double, kCapacity> samples_{};
    std::size_t next_ = 0;
    std::size_t count_ = 0;
};

} // namespace ose
