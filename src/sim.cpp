#include "sim.hpp"
#include "rng.hpp"
#include <algorithm>
#include <cmath>
#include <thread>

namespace ff {

// 8-neighbourhood offsets and their unit direction vectors (diagonals / sqrt2).
namespace {
constexpr int   OX[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int   OY[8] = {-1,-1,-1,  0, 0,  1, 1, 1};
const float     NDX[8] = {-0.70710678f, 0.f, 0.70710678f, -1.f, 1.f,
                          -0.70710678f, 0.f, 0.70710678f};
const float     NDY[8] = {-0.70710678f,-1.f,-0.70710678f,  0.f, 0.f,
                           0.70710678f, 1.f, 0.70710678f};
constexpr float WIND_K = 1.6f;   // how hard wind skews spread probability
} // namespace

Simulation::Simulation()
    : pool_(std::max(1u, std::thread::hardware_concurrency() > 2
                             ? std::thread::hardware_concurrency() - 1
                             : 1u)) {
    scratch_.resize(pool_.size());
    for (unsigned i = 0; i < pool_.size(); ++i)
        scratch_[i].rng = seed_mix(0xBEEF + i, 1);
    generate_terrain(seed_);
}

// --- terrain --------------------------------------------------------------
// A cheap layered value-noise field for elevation, plus per-cell moisture and
// an initial forest. Not Perlin, but smooth enough to make slope behaviour and
// damp patches visible.
void Simulation::generate_terrain(uint32_t seed) {
    uint32_t s = seed_mix(seed, 0x51ED);
    auto* st = grid_.cstate();
    auto* fu = grid_.cfuel();
    auto* tm = grid_.ctimer();
    auto* mo = grid_.moisture;
    auto* el = grid_.elevation;

    // value-noise: random lattice at a coarse step, bilinearly interpolated.
    constexpr int STEP = 24;
    constexpr int LW = GRID_W / STEP + 2, LH = GRID_H / STEP + 2;
    std::vector<float> lat(size_t(LW) * LH);
    for (auto& v : lat) v = frand(s);

    auto sample = [&](int x, int y) {
        float fx = float(x) / STEP, fy = float(y) / STEP;
        int   ix = int(fx), iy = int(fy);
        float tx = fx - ix, ty = fy - iy;
        auto  L = [&](int a, int b) { return lat[size_t(b) * LW + a]; };
        float a = L(ix, iy)   * (1 - tx) + L(ix + 1, iy)   * tx;
        float b = L(ix, iy+1) * (1 - tx) + L(ix + 1, iy+1) * tx;
        return a * (1 - ty) + b * ty;
    };

    for (int y = 0; y < GRID_H; ++y)
        for (int x = 0; x < GRID_W; ++x) {
            size_t i = Grid::idx(x, y);
            float h = sample(x, y);
            el[i] = uint8_t(h * 255.0f);
            // wetter in the low ground (valleys) — anticorrelated with height.
            float m = std::clamp(0.65f - h * 0.5f + (frand(s) - 0.5f) * 0.25f,
                                 0.0f, 1.0f);
            mo[i] = uint8_t(m * 255.0f);
            // initial cover: mostly trees, some clearings, denser when damp.
            float r = frand(s);
            if (r < 0.72f) {
                st[i] = TREE;
                fu[i] = uint8_t(TREE_FUEL * (0.7f + 0.3f * frand(s)));
            } else if (r < 0.80f) {
                st[i] = SAPLING; fu[i] = SAPLING_FUEL; tm[i] = SAPLING_TIME;
            } else {
                st[i] = EMPTY; fu[i] = 0;
            }
        }
    stats_.tick = 0;
}

void Simulation::clear() {
    std::memset(grid_.cstate(), EMPTY, Grid::N);
    std::memset(grid_.cfuel(),  0,     Grid::N);
    std::memset(grid_.ctimer(), 0,     Grid::N);
}

void Simulation::fill_forest() {
    auto* st = grid_.cstate(); auto* fu = grid_.cfuel(); auto* tm = grid_.ctimer();
    for (size_t i = 0; i < Grid::N; ++i) {
        st[i] = TREE; fu[i] = TREE_FUEL; tm[i] = 0;
    }
}

// --- brushes (main-thread edits, safe because sim isn't ticking) ----------
void Simulation::ignite(int cx, int cy, int radius) {
    auto* st = grid_.cstate(); auto* fu = grid_.cfuel(); auto* tm = grid_.ctimer();
    for (int y = std::max(0, cy - radius); y <= std::min(GRID_H - 1, cy + radius); ++y)
        for (int x = std::max(0, cx - radius); x <= std::min(GRID_W - 1, cx + radius); ++x) {
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > radius * radius) continue;
            size_t i = Grid::idx(x, y);
            if (st[i] == TREE || st[i] == SAPLING) {
                st[i] = BURNING;
                if (fu[i] == 0) fu[i] = TREE_FUEL;
                tm[i] = uint8_t(BURN_MIN + (fu[i] / 255.0f) * BURN_RANGE);
            }
        }
}

void Simulation::plant(int cx, int cy, int radius) {
    auto* st = grid_.cstate(); auto* fu = grid_.cfuel(); auto* tm = grid_.ctimer();
    for (int y = std::max(0, cy - radius); y <= std::min(GRID_H - 1, cy + radius); ++y)
        for (int x = std::max(0, cx - radius); x <= std::min(GRID_W - 1, cx + radius); ++x) {
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > radius * radius) continue;
            size_t i = Grid::idx(x, y);
            st[i] = TREE; fu[i] = TREE_FUEL; tm[i] = 0;
        }
}

void Simulation::firebreak(int cx, int cy, int radius) {
    auto* st = grid_.cstate(); auto* fu = grid_.cfuel(); auto* tm = grid_.ctimer();
    for (int y = std::max(0, cy - radius); y <= std::min(GRID_H - 1, cy + radius); ++y)
        for (int x = std::max(0, cx - radius); x <= std::min(GRID_W - 1, cx + radius); ++x) {
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > radius * radius) continue;
            size_t i = Grid::idx(x, y);
            st[i] = EMPTY; fu[i] = 0; tm[i] = 0;
        }
}

// --- the tick -------------------------------------------------------------
void Simulation::update_band(unsigned w) {
    const unsigned n  = pool_.size();
    const int      r0 = int(uint64_t(w) * GRID_H / n);
    const int      r1 = int(uint64_t(w + 1) * GRID_H / n);

    const Params p = params_;            // local copy: read-only, register-friendly
    const float  wx = std::cos(p.windAngle) * p.windStrength;
    const float  wy = std::sin(p.windAngle) * p.windStrength;

    const uint8_t* cs = grid_.cstate();
    const uint8_t* cf = grid_.cfuel();
    const uint8_t* ct = grid_.ctimer();
    const uint8_t* mo = grid_.moisture;
    const uint8_t* el = grid_.elevation;
    uint8_t* ns = grid_.nstate();
    uint8_t* nf = grid_.nfuel();
    uint8_t* nt = grid_.ntimer();

    uint32_t rng = scratch_[w].rng;
    auto&    hist = scratch_[w].hist;
    hist.fill(0);

    for (int y = r0; y < r1; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            const size_t i = Grid::idx(x, y);
            uint8_t s = cs[i], fuel = cf[i], timer = ct[i];

            switch (s) {
            case BURNING: {
                fuel = (fuel > 12) ? uint8_t(fuel - 12) : 0;
                if (timer) --timer;
                if (fuel == 0 || timer == 0) { s = EMBER; timer = EMBER_TIME; }
                break;
            }
            case EMBER:
                if (timer) --timer; else { s = ASH; timer = ASH_TIME; }
                break;
            case ASH:
                if (timer) --timer; else { s = EMPTY; }
                break;
            case EMPTY:
                if (frand(rng) < p.regrowth) {
                    s = SAPLING; fuel = SAPLING_FUEL; timer = SAPLING_TIME;
                }
                break;
            case SAPLING:
            case TREE: {
                // Probability this cell survives contact with all burning
                // neighbours: product of per-neighbour (1 - p_ignite).
                const float moist = mo[i] / 255.0f * 0.6f + p.humidity * 0.6f;
                const float dryness = std::clamp(1.0f - moist, 0.02f, 1.0f);
                const float fuelF = fuel / 255.0f;
                float survive = 1.0f;
                for (int k = 0; k < 8; ++k) {
                    int nx = x + OX[k], ny = y + OY[k];
                    if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H) continue;
                    uint8_t nstate = cs[Grid::idx(nx, ny)];
                    if (nstate != BURNING && nstate != EMBER) continue;
                    // wind: alignment of propagation dir (toward this cell) w/ wind
                    float align = -(NDX[k] * wx + NDY[k] * wy);
                    float windM = 1.0f + WIND_K * align;
                    if (windM < 0.05f) windM = 0.05f;
                    // slope: fire climbs faster than it descends
                    int dz = int(el[i]) - int(el[Grid::idx(nx, ny)]);
                    float slopeM = 1.0f + p.slopeFactor * dz;
                    if (slopeM < 0.1f) slopeM = 0.1f;
                    float pi = p.spreadBase * fuelF * dryness * windM * slopeM;
                    if (nstate == EMBER) pi *= 0.4f;
                    if (pi > 0.98f) pi = 0.98f;
                    survive *= (1.0f - pi);
                }
                bool lit = frand(rng) > survive;
                if (!lit && s == TREE && p.randomMode && frand(rng) < p.lightning)
                    lit = true;
                if (lit) {
                    if (fuel == 0) fuel = (s == TREE) ? TREE_FUEL : SAPLING_FUEL;
                    s = BURNING;
                    timer = uint8_t(BURN_MIN + fuelF * BURN_RANGE);
                } else if (s == SAPLING) {
                    if (timer) --timer; else { s = TREE; fuel = TREE_FUEL; }
                }
                break;
            }
            default: break;
            }

            ns[i] = s; nf[i] = fuel; nt[i] = timer;
            ++hist[s];
        }
    }
    scratch_[w].rng = rng;
}

void Simulation::step() {
    pool_.run([this](unsigned w) { update_band(w); });
    grid_.flip();
    // Reduce the per-worker histograms into the public stats.
    stats_.count.fill(0);
    for (auto& sc : scratch_)
        for (int k = 0; k < STATE_COUNT; ++k) stats_.count[k] += sc.hist[k];
    ++stats_.tick;
}

} // namespace ff
