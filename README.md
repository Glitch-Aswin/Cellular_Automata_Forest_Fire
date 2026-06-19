# Forest Fire Simulator

A real-time forest-fire cellular automaton written in C++20 with an SDL2
interface. It runs in two modes: a **random** mode where lightning ignites the
canopy on its own, and a **controlled** mode where you paint fire, plant trees,
and cut firebreaks with the mouse. The whole thing is built the way a systems
programmer would build it: a tight data layout that respects the cache, a
persistent thread pool that respects the cost of a syscall, a simulation clock
decoupled from the render clock, and a single GPU upload per frame.

This document explains how to build and run it, every control, the full
parameter set, and the design decisions behind the engine.


## Table of contents

1. [Features](#features)
2. [Requirements](#requirements)
3. [Building](#building)
4. [Running](#running)
5. [Controls](#controls)
6. [The control panel](#the-control-panel)
7. [The simulation model](#the-simulation-model)
8. [Architecture and design](#architecture-and-design)
9. [Performance notes](#performance-notes)
10. [Source layout](#source-layout)
11. [Tuning and configuration](#tuning-and-configuration)
12. [Troubleshooting](#troubleshooting)
13. [Possible extensions](#possible-extensions)


## Features

* Two operating modes, switchable live:
  * **Random / lightning.** Mature trees self-ignite at a tunable rate, so fires
    start and the forest cycles through burning, regrowth, and reburning on its
    own. This is the classic self-organising forest-fire behaviour.
  * **Controlled.** No lightning. You decide where fire starts and how the land
    is shaped, using the mouse brushes.
* Six-state cell life cycle: empty soil, sapling, mature tree, burning, ember,
  and ash, with regrowth closing the loop back to soil and saplings.
* A physically flavoured spread model that accounts for fuel load, local
  moisture, a global humidity control, a wind vector (fire runs faster
  downwind), and terrain slope (fire climbs faster than it descends).
* Procedurally generated terrain: a smooth elevation field with valleys that are
  wetter than ridges, and an initial mix of forest, saplings, and clearings.
* A live control panel with sliders, buttons, a wind compass, and a telemetry
  readout that reports milliseconds per tick, throughput in millions of cells
  per second, the active thread count, and a live census of every cell state.
* Mouse brushes for igniting, planting, and cutting firebreaks, with an
  adjustable radius and an on-screen cursor outline.
* Only one external dependency: SDL2. The UI font is a bitmap font embedded in
  the source, so SDL2_ttf is not required.


## Requirements

* A C++20 compiler. The project is developed and tested with `g++` 15.
* SDL2 development headers and library.
* A POSIX system (it uses `posix_memalign`). It is developed on Linux.
* `pkg-config` (the Makefile uses it to locate SDL2).

Installing SDL2:

```sh
# Fedora
sudo dnf install SDL2-devel

# Debian / Ubuntu
sudo apt install libsdl2-dev

# Arch
sudo pacman -S sdl2

# macOS (Homebrew)
brew install sdl2 pkg-config
```


## Building

A plain Makefile drives the build. There is no CMake dependency.

```sh
make            # optimised release build
make run        # build, then launch
make clean      # remove objects and the binary
make debug      # build with debug info and AddressSanitizer + UBSan
```

The release build uses `-O3 -march=native -flto`. The `-march=native` flag lets
the compiler use every instruction your CPU supports, including SIMD, which
matters for the per-cell inner loop. Link-time optimisation lets the spread
function inline across translation units.

The `debug` target adds `-fsanitize=address,undefined`. Those sanitizers need
their runtime libraries present. On Fedora that is:

```sh
sudo dnf install libasan libubsan
```

If those packages are missing the debug link step will fail; the release build
does not need them.


## Running

```sh
./forestfire
```

A 1280x720 window opens. The left 960x720 region is the forest viewport; the
right 320-pixel column is the control panel. The simulation begins paused at the
default 30 ticks per second with a freshly generated forest. Press `Space` to
run it, or in random mode just wait for lightning, or press `I` to ignite the
centre.


## Controls

### Mouse (inside the forest viewport)

| Input               | Action                                         |
| ------------------- | ---------------------------------------------- |
| Left button (drag)  | Ignite trees and saplings under the brush      |
| Shift + left button | Plant mature trees under the brush             |
| Right button (drag) | Cut a firebreak (clear cells to bare soil)     |

The brush shows an outline at the cursor. Its colour indicates the active
action: orange for ignite, green for plant, blue for firebreak.

### Keyboard

| Key       | Action                                          |
| --------- | ----------------------------------------------- |
| `Space`   | Pause or resume                                 |
| `S`       | Single step (only while paused)                 |
| `M`       | Toggle random and controlled mode               |
| `R`       | Regenerate terrain with a new seed              |
| `C`       | Clear the whole map to bare soil                |
| `F`       | Fill the whole map with mature forest           |
| `I`       | Ignite the centre of the map                    |
| `+` / `-` | Increase or decrease simulation speed           |
| `[` / `]` | Decrease or increase the brush radius           |
| `Esc`     | Quit                                            |

Every action available on the keyboard is also available as a button or slider
on the panel, and vice versa, so the two stay in sync.


## The control panel

The panel is drawn with an immediate-mode UI: there are no retained widget
objects, the layout and the input handling happen together each frame. From top
to bottom:

* **Mode button.** Shows the current mode and toggles it.
* **Pause / Resume and Step.** Step advances exactly one tick while paused, which
  is useful for watching the spread frontier move cell by cell.
* **Reset, Clear, Forest, Burn.** Regenerate terrain, empty the map, fill it
  with trees, or ignite the centre.
* **Sliders:**
  * **Wind direction** in degrees (0 to 359).
  * **Wind strength** (0 to 1). At zero, wind has no effect on spread.
  * **Humidity** (0 to 1). A global moisture term added on top of each cell's own
    moisture; higher humidity suppresses ignition everywhere.
  * **Spread rate** (0 to 1). The base probability factor for neighbour ignition.
  * **Regrowth** (0 to 0.02). Per-tick probability that bare soil sprouts a
    sapling.
  * **Lightning** (0 to 0.0006). Per-tick probability that a mature tree
    self-ignites. Only active in random mode.
  * **Slope effect** (0 to 0.2). How strongly elevation difference boosts or
    damps spread.
  * **Sim speed** (1 to 120 ticks per second). Remaps wall-clock time to ticks;
    it does not change the fire's behaviour, only how fast it plays.
  * **Brush radius** (1 to 40 cells).
* **Wind compass.** A small dial whose needle points downwind and whose length
  scales with wind strength, with a numeric readout.
* **Telemetry.** Current tick, frames per second, milliseconds per tick, thread
  count, throughput in millions of cells per second, and a live count of cells
  in each of the six states.
* **Help.** A compact reminder of the mouse and keyboard controls.


## The simulation model

Each cell holds five bytes of state: its life-cycle state, remaining fuel, a
generic countdown timer, local moisture, and elevation. Moisture and elevation
are fixed terrain properties; the rest evolve.

### Life cycle

```
EMPTY  ->  SAPLING  ->  TREE  ->  BURNING  ->  EMBER  ->  ASH  ->  EMPTY
  ^                                                                  |
  +------------------------------------------------------------------+
```

* **Empty** soil sprouts a **sapling** with the regrowth probability.
* A **sapling** matures into a **tree** after a fixed number of ticks. Saplings
  carry less fuel than trees but can still catch fire.
* A **tree** is the main fuel. It ignites when a burning neighbour reaches it, or
  in random mode by a rare lightning strike.
* A **burning** cell consumes fuel each tick. When its fuel or burn timer runs
  out it becomes an **ember**.
* An **ember** smoulders briefly. It can still ignite neighbours, but weakly.
  Then it becomes **ash**.
* **Ash** cools for a while, then returns to bare **empty** soil, where regrowth
  can begin again.

### Ignition probability

For a tree or sapling, each of the eight neighbours that is burning or
smouldering contributes an independent chance of ignition. The per-neighbour
probability combines four factors:

* **Fuel load** of the target cell. More fuel, easier to light.
* **Dryness.** One minus the combination of the cell's own moisture and the
  global humidity slider. Wet cells resist ignition.
* **Wind alignment.** The dot product of the wind vector with the direction from
  the burning source toward the target. A cell that is downwind of the flames
  lights much more readily than one upwind.
* **Slope.** The elevation difference between target and source. Fire spreads
  uphill faster than downhill.

The chances from all burning neighbours are combined as the probability that the
cell is *not* ignited by any of them, which is the product of one minus each
individual chance. The cell ignites if a single random draw beats that combined
survival probability. This is the standard independent-events composition and it
makes a cell surrounded by fire far more likely to catch than one touched by a
single flame.

### Terrain

Elevation is a smooth value-noise field: random values on a coarse lattice,
bilinearly interpolated. Moisture is anticorrelated with height, so valleys are
damp and ridges are dry, with a little random variation. The initial cover is
mostly mature trees with some saplings and bare clearings.


## Architecture and design

The engine is built around a few deliberate systems-level choices. Each one is
explained here and commented in the source.

### Structure of Arrays for cache behaviour

The world is not an array of cell structs. Instead each attribute lives in its
own contiguous `uint8_t` array (state, fuel, timer, moisture, elevation). A
sweep over one attribute therefore streams linearly through memory, so the
hardware prefetcher stays ahead of the loop and about 64 cells share a single
64-byte cache line. The buffers are allocated with `posix_memalign` to the cache
line so independent worker regions do not share a line at their boundaries and
so vector loads stay aligned.

### Double buffering for lock-free parallelism

There are two copies of the mutable arrays. A tick reads only from the current
buffers and writes only to the next buffers, then swaps the pointers. Because no
worker ever reads a value that another worker is in the middle of writing, the
update needs no locks at all inside the tick. This is what makes the simulation
trivially parallel and correct at the same time. Moisture and elevation are
fixed terrain, so they are single-buffered to save memory and bandwidth.

### A persistent thread pool

Spawning threads every tick would cost more than the work itself: thread
creation is a `clone` syscall plus a stack allocation. Instead the pool spawns
its workers once and parks them on a condition variable. Each tick the main
thread bumps a generation counter and wakes them; they run their slice and
report back. The synchronisation cost per tick is a couple of futex wakeups, not
one syscall per worker per frame. The grid rows are split into horizontal bands,
one band per worker, so the work divides evenly with no overlap.

### Per-worker random number generators

Each worker owns its own `xorshift32` generator, stored in a cache-line-padded
scratch slot. There is no shared RNG, so there is no contention and no false
sharing. `xorshift32` fits in a register and needs three shifts and three xors
per draw, which is far cheaper than a Mersenne Twister and more than random
enough for a stochastic model.

### Decoupled simulation and render clocks

Rendering runs at the display refresh rate through vsync. The simulation
advances on its own fixed timestep driven by a monotonic high-resolution
counter and an accumulator. Changing the sim-speed slider remaps how much
wall-clock time equals one tick; it never changes the fire's dynamics. If the
machine stalls, the accumulator is clamped and the number of catch-up steps per
frame is capped, which prevents a spiral where the simulation falls further and
further behind.

### One texture upload per frame

The grid is not drawn with one fill-rect per cell, which would be tens of
thousands of draw calls. Instead each cell is written as a single 32-bit pixel
into a CPU-side buffer, that buffer is pushed once to a streaming texture, and
the GPU scales the texture to the viewport with nearest-neighbour filtering. The
result is one `SDL_UpdateTexture` and one `SDL_RenderCopy` per frame.


## Performance notes

* The whole grid is 320x240, which is 76,800 cells. On a modern multicore
  machine a tick takes well under a millisecond, and the panel reports the exact
  figure live as milliseconds per tick and as millions of cells per second.
* The thread pool sizes itself to the number of hardware threads minus one, so
  it leaves a core for the render and OS while still parallelising the update.
* Because the update is memory-bound rather than compute-bound, the Structure of
  Arrays layout and the cache-line alignment are the changes that matter most
  for throughput. The thread pool then scales that bandwidth across cores.
* `-march=native` and link-time optimisation let the compiler vectorise and
  inline the hot path. If you need a portable binary, drop `-march=native`.


## Source layout

```
src/types.hpp        Constants, the six cell states, and the live Params struct.
src/rng.hpp          xorshift32 generator and a seed-mixing helper.
src/grid.hpp         The Structure-of-Arrays double-buffered world and the
                     cache-line-aligned allocator.
src/threadpool.hpp   The persistent fork/join thread pool.
src/sim.hpp          Simulation class interface.
src/sim.cpp          Terrain generation, the mouse brushes, the parallel tick,
                     and the spread model.
src/font.hpp         The embedded 5x7 bitmap font.
src/render.hpp       Renderer interface.
src/render.cpp       Streaming-texture grid blit and the UI drawing primitives.
src/main.cpp         Window setup, the timing loop, the control panel, and all
                     mouse and keyboard input.
Makefile             Release, debug, run, and clean targets.
README.md            This file.
```


## Tuning and configuration

A few things are compile-time constants in `src/types.hpp` rather than runtime
options, because fixing them at compile time lets the optimiser specialise the
hot loop:

* `GRID_W`, `GRID_H`: the world size in cells.
* `CELL_PX`: how many screen pixels each cell occupies.
* `PANEL_W`: the control-panel width.
* The transition timings (`BURN_MIN`, `BURN_RANGE`, `EMBER_TIME`, `ASH_TIME`,
  `SAPLING_TIME`) and the fuel values.

Change any of these and rebuild. The window size is derived from the grid size
and cell size, so it adjusts automatically.

Everything else (wind, humidity, spread, regrowth, lightning, slope, sim speed,
brush radius, mode) is a live runtime control on the panel.


## Troubleshooting

* **`pkg-config` cannot find SDL2.** Install the SDL2 development package for
  your distribution (see [Requirements](#requirements)). The headers, not just
  the runtime library, are required to build.
* **The window opens black and nothing happens.** The simulation starts paused.
  Press `Space`, or press `F` then `I` to fill the forest and ignite it.
* **The debug build fails to link.** Install the sanitizer runtimes
  (`libasan`, `libubsan`), or just use the release build, which does not need
  them.
* **No window appears at all.** Make sure you have a graphical session and that
  `DISPLAY` (X11) or the Wayland socket is set. SDL2 needs a display server.
* **The binary built with `-march=native` will not run on another machine.**
  Rebuild without that flag for portability.


## Possible extensions

The code is structured so these are local changes rather than rewrites:

* Spotting, where wind carries embers ahead of the front to start new fires.
* Multiple fuel types with different burn rates and ignition thresholds.
* Saving and loading a map, or recording a run to replay it.
* A history graph of the cell-state census over time.
* Heat diffusion as a separate field for a smoother fire front.
