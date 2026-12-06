#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ose {

// Ring of recent tick-lateness samples, in seconds. percentile(0.99) is the sample at
// rank ceil(p * n) - 1 (one-based p99), so a handful of late ticks do not hide in the max.
class TickHistogram {
  public:
    void record(double late_seconds) {
        const float sample = static_cast<float>(late_seconds < 0.0 ? 0.0 : late_seconds);
        samples_[next_] = sample;
        next_ = (next_ + 1) % kCapacity;
        if (size_ < kCapacity) {
            ++size_;
        }
        if (static_cast<double>(sample) > max_) {
            max_ = sample;
        }
        ++count_;
    }

    void clear() {
        size_ = 0;
        next_ = 0;
        max_ = 0.0;
        count_ = 0;
    }

    [[nodiscard]] uint64_t count() const {
        return count_;
    }
    [[nodiscard]] double max_seconds() const {
        return max_;
    }

    [[nodiscard]] double percentile(double p) const {
        if (size_ == 0) {
            return 0.0;
        }
        std::array<float, kCapacity> copy{};
        for (std::size_t i = 0; i < size_; ++i) {
            const std::size_t index = (next_ + kCapacity - size_ + i) % kCapacity;
            copy[i] = samples_[index];
        }
        const double rank = std::ceil(p * static_cast<double>(size_)) - 1.0;
        const auto index = static_cast<std::size_t>(rank < 0.0 ? 0.0 : rank);
        const auto capped = std::min(index, size_ - 1);
        std::nth_element(copy.begin(), copy.begin() + static_cast<std::ptrdiff_t>(capped),
                         copy.begin() + static_cast<std::ptrdiff_t>(size_));
        return copy[capped];
    }

  private:
    static constexpr std::size_t kCapacity = 4096;
    std::array<float, kCapacity> samples_{};
    std::size_t size_ = 0;
    std::size_t next_ = 0;
    double max_ = 0.0;
    uint64_t count_ = 0;
};

} // namespace ose
