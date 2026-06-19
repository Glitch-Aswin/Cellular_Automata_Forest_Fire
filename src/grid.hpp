// grid.hpp — the world, stored Structure-of-Arrays and double buffered.
//
// Why SoA + double buffer:
//   * SoA: each attribute is a contiguous byte array, so a sweep over `state`
//     touches GRID_W*GRID_H bytes back-to-back — the hardware prefetcher loves
//     this, and 64 cells share one cache line.
//   * Double buffer: a tick reads exclusively from the "current" buffers and
//     writes exclusively to the "next" buffers, then swaps pointers. This makes
//     the update embarrassingly parallel: workers never read a value another
//     worker is writing, so no locks are needed inside the tick at all.
//
// Only the mutable fields (state/fuel/timer) are double buffered. Moisture and
// elevation are terrain — fixed at generation time — so they need just one copy.
#pragma once
#include "types.hpp"
#include <cstdlib>
#include <cstring>
#include <new>

namespace ff {

// Cache-line aligned allocation so independent worker row-bands don't share a
// line at their boundaries (avoids false sharing) and SIMD loads stay aligned.
template <class T>
inline T* alloc_aligned(size_t n) {
    void* p = nullptr;
    size_t bytes = ((n * sizeof(T) + CACHELINE - 1) / CACHELINE) * CACHELINE;
    if (posix_memalign(&p, CACHELINE, bytes) != 0) throw std::bad_alloc();
    std::memset(p, 0, bytes);
    return static_cast<T*>(p);
}

struct Grid {
    static constexpr int    W = GRID_W;
    static constexpr int    H = GRID_H;
    static constexpr size_t N = size_t(GRID_W) * GRID_H;

    // [2] = double buffer. `cur` indexes the readable buffer this tick.
    uint8_t* state[2];
    uint8_t* fuel[2];
    uint8_t* timer[2];
    uint8_t* moisture;   // single buffer (terrain)
    uint8_t* elevation;  // single buffer (terrain)
    int      cur = 0;

    Grid() {
        for (int b = 0; b < 2; ++b) {
            state[b] = alloc_aligned<uint8_t>(N);
            fuel[b]  = alloc_aligned<uint8_t>(N);
            timer[b] = alloc_aligned<uint8_t>(N);
        }
        moisture  = alloc_aligned<uint8_t>(N);
        elevation = alloc_aligned<uint8_t>(N);
    }
    ~Grid() {
        for (int b = 0; b < 2; ++b) { free(state[b]); free(fuel[b]); free(timer[b]); }
        free(moisture); free(elevation);
    }
    Grid(const Grid&) = delete;
    Grid& operator=(const Grid&) = delete;

    // Readable ("current") buffers.
    uint8_t* cstate() { return state[cur]; }
    uint8_t* cfuel()  { return fuel[cur]; }
    uint8_t* ctimer() { return timer[cur]; }
    // Writable ("next") buffers.
    uint8_t* nstate() { return state[cur ^ 1]; }
    uint8_t* nfuel()  { return fuel[cur ^ 1]; }
    uint8_t* ntimer() { return timer[cur ^ 1]; }

    void flip() { cur ^= 1; }

    static inline size_t idx(int x, int y) { return size_t(y) * W + x; }
};

} // namespace ff
