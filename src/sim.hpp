// sim.hpp — the simulation engine: owns the grid, the thread pool, the params,
// and produces one tick at a time.
#pragma once
#include "grid.hpp"
#include "threadpool.hpp"
#include "types.hpp"
#include <array>
#include <cstdint>

namespace ff {

// Aggregate cell counts produced as a side effect of each tick (cheap: each
// worker keeps a private histogram, we sum 6 numbers at the join).
struct Stats {
    std::array<uint64_t, STATE_COUNT> count{};
    uint64_t tick = 0;
};

class Simulation {
public:
    Simulation();

    // Advance one tick. Reads `cur`, writes `next`, swaps. Fully parallel.
    void step();

    // World setup.
    void generate_terrain(uint32_t seed); // fresh forest + perlin-ish elevation
    void clear();                         // everything to EMPTY
    void fill_forest();                   // everything to TREE
    void ignite(int x, int y, int radius);// brush: light cells on fire
    void plant(int x, int y, int radius); // brush: plant trees
    void firebreak(int x, int y, int radius); // brush: cut to bare soil

    Grid&        grid()   { return grid_; }
    Params&      params() { return params_; }
    const Stats& stats() const { return stats_; }
    unsigned     threads() const { return pool_.size(); }

private:
    void update_band(unsigned worker);

    Grid       grid_;
    Params     params_;
    Stats      stats_;
    ThreadPool pool_;
    uint32_t   seed_ = 0x1234567u;

    // Per-worker scratch, cache-line padded to prevent false sharing.
    struct alignas(CACHELINE) WorkerScratch {
        uint32_t rng;
        std::array<uint64_t, STATE_COUNT> hist;
    };
    std::vector<WorkerScratch> scratch_;
};

} // namespace ff
