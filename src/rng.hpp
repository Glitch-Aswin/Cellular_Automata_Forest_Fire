// rng.hpp — tiny, branch-free PRNGs for the hot path.
//
// std::mt19937 is ~2.5 KB of state and dozens of instructions per draw; calling
// it once per cell per tick would dominate the simulation. xorshift fits in a
// register, needs three shifts and three xors, and is more than random enough
// for a stochastic fire model. Each worker thread owns its own state, so there
// is zero synchronization and zero false sharing on the RNG.
#pragma once
#include <cstdint>

namespace ff {

// Marsaglia xorshift32. Never seed with 0.
inline uint32_t xorshift32(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

// Uniform float in [0, 1). Uses the top 24 bits (the high bits have the best
// equidistribution) scaled by 2^-24.
inline float frand(uint32_t& s) {
    return (xorshift32(s) >> 8) * (1.0f / 16777216.0f);
}

// Mix a counter into a seed so each worker/tick stream is decorrelated without
// keeping per-cell state. Variant of the SplitMix64 finalizer, 32-bit.
inline uint32_t seed_mix(uint32_t a, uint32_t b) {
    uint32_t x = a * 0x9E3779B1u + b * 0x85EBCA77u + 0xC2B2AE3Du;
    x ^= x >> 15; x *= 0x2C1B3C6Du;
    x ^= x >> 12; x *= 0x297A2D39u;
    x ^= x >> 15;
    return x ? x : 0xA5A5A5A5u; // forbid the zero fixed point
}

} // namespace ff
