// types.hpp — global constants, cell states, simulation parameters.
//
// Design note: cell state is a single byte (uint8_t). The whole simulation is
// built around a Structure-of-Arrays (SoA) layout so that a single sweep over
// one attribute streams linearly through memory, one cache line (64 B) at a
// time, instead of dragging unrelated fields along for the ride.
#pragma once
#include <cstdint>

namespace ff {

// ---- World geometry (compile-time so the hot loop can be fully optimized) ----
inline constexpr int   GRID_W   = 320;   // cells across
inline constexpr int   GRID_H   = 240;   // cells down
inline constexpr int   CELL_PX  = 3;     // on-screen pixels per cell
inline constexpr int   PANEL_W  = 320;   // control panel width in pixels
inline constexpr int   SIM_W    = GRID_W * CELL_PX;       // 960
inline constexpr int   SIM_H    = GRID_H * CELL_PX;       // 720
inline constexpr int   WIN_W    = SIM_W + PANEL_W;        // 1280
inline constexpr int   WIN_H    = SIM_H;                  // 720
inline constexpr int   CACHELINE = 64;

// ---- Cell life cycle ----
// Ordered along the natural progression of a patch of ground.
enum State : uint8_t {
    EMPTY   = 0,   // bare soil
    SAPLING = 1,   // young growth, low fuel, flammable
    TREE    = 2,   // mature fuel
    BURNING = 3,   // actively on fire
    EMBER   = 4,   // smouldering, still hot but spreading weakly
    ASH     = 5,   // burnt out, cooling before it can regrow
    STATE_COUNT = 6
};

// ---- Tunable simulation parameters, edited live from the UI ----
// Plain struct (no atomics): the main thread only writes these *between* ticks,
// while workers only read them *during* a tick. The pool join is the barrier.
struct Params {
    float windAngle    = 0.0f;    // radians, 0 = +x (east)
    float windStrength = 0.35f;   // 0..1
    float humidity     = 0.30f;   // 0..1 global moisture, suppresses ignition
    float spreadBase   = 0.55f;   // base neighbour ignition probability
    float regrowth     = 0.0025f; // EMPTY -> SAPLING per tick
    float lightning    = 6e-5f;   // TREE self-ignition per tick (random mode)
    float slopeFactor  = 0.06f;   // uphill spread boost per elevation unit
    bool  randomMode   = true;    // true = lightning storms; false = you ignite
};

// Transition timing, in ticks. uint8 countdowns keep the per-cell footprint tiny.
inline constexpr uint8_t BURN_MIN   = 4;    // shortest burn (low fuel)
inline constexpr uint8_t BURN_RANGE = 18;   // extra burn scaled by fuel
inline constexpr uint8_t EMBER_TIME = 6;    // smouldering duration
inline constexpr uint8_t ASH_TIME   = 40;   // cooling before regrowth allowed
inline constexpr uint8_t SAPLING_TIME = 90; // SAPLING -> TREE maturation

inline constexpr uint8_t TREE_FUEL    = 230;
inline constexpr uint8_t SAPLING_FUEL = 70;

} // namespace ff
