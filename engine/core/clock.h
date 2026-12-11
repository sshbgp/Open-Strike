#pragma once

#include <chrono>

namespace ose {

// Monotonic, high-resolution wall-clock time in seconds since first use.
// Used for input timestamps and the fixed-step accumulator.
inline double now_seconds() {
    using Clock = std::chrono::steady_clock;
    static const Clock::time_point origin = Clock::now();
    return std::chrono::duration<double>(Clock::now() - origin).count();
}

} // namespace ose
