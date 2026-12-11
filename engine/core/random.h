#pragma once

#include <cstdint>

namespace ose {

// Small deterministic PRNG (SplitMix64). Used for spread so shots are
// reproducible from a recorded seed; never use unseeded randomness in the
// authoritative simulation.
class Rng {
  public:
    explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ULL) : state_(seed) {}

    [[nodiscard]] uint64_t next_u64() {
        uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    // Uniform in [0, 1).
    [[nodiscard]] float next_float() {
        return static_cast<float>(next_u64() >> 40) * (1.0f / 16777216.0f);
    }

    [[nodiscard]] float uniform(float low, float high) {
        return low + (high - low) * next_float();
    }

  private:
    uint64_t state_;
};

} // namespace ose
