// main.cpp — window, fixed-timestep simulation loop, immediate-mode control
// panel, and mouse/keyboard interaction.
//
// Timing philosophy: rendering and simulation are decoupled. Rendering runs at
// the display's vsync rate; the simulation advances on its own fixed timestep
// (an accumulator), so changing "sim speed" never changes the fire's behaviour,
// only how fast wall-clock time maps to ticks. Every clock read uses the
// monotonic high-resolution performance counter.
#include "render.hpp"
#include "sim.hpp"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

using namespace ff;

namespace {

std::string fmt(const char* f, ...) {
    char buf[128];
    va_list ap; va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return std::string(buf);
}

// ---- immediate-mode widgets ----
struct Input {
    int  mx = 0, my = 0;
    bool lDown = false, rDown = false;
    bool lClick = false;   // left-button pressed *this frame* (rising edge)
    bool shift = false;
};
struct UIState { int activeSlider = -1; int idctr = 0; };

constexpr uint32_t COL_PANEL   = rgb(24, 26, 32);
constexpr uint32_t COL_TRACK   = rgb(48, 52, 62);
constexpr uint32_t COL_FILL    = rgb(90, 140, 220);
constexpr uint32_t COL_KNOB    = rgb(220, 226, 235);
constexpr uint32_t COL_TEXT    = rgb(205, 210, 220);
constexpr uint32_t COL_DIM     = rgb(130, 136, 148);
constexpr uint32_t COL_BTN     = rgb(46, 50, 60);
constexpr uint32_t COL_BTN_HI  = rgb(70, 110, 170);
constexpr uint32_t COL_ACCENT  = rgb(235, 120, 40);

bool slider(Renderer& r, UIState& ui, const Input& in, int x, int y, int w,
            const std::string& label, float& val, float mn, float mx,
            const std::string& valstr) {
    int id = ui.idctr++;
    r.text(x, y, label, COL_TEXT);
    r.text(x + w - r.text_width(valstr), y, valstr, COL_DIM);
    int ty = y + 11, th = 6;
    r.rect(x, ty, w, th, COL_TRACK);
    float t = (val - mn) / (mx - mn);
    int kx = x + int(t * w);
    bool over = in.mx >= x - 6 && in.mx <= x + w + 6 && in.my >= y - 2 && in.my <= ty + 12;
    if (in.lClick && over) ui.activeSlider = id;
    bool changed = false;
    if (ui.activeSlider == id) {
        if (!in.lDown) ui.activeSlider = -1;
        else {
            float nt = float(in.mx - x) / w;
            nt = nt < 0 ? 0 : (nt > 1 ? 1 : nt);
            val = mn + nt * (mx - mn);
            t = nt; kx = x + int(t * w);
            changed = true;
        }
    }
    r.rect(x, ty, int(t * w), th, COL_FILL);
    r.rect(kx - 3, ty - 3, 6, th + 6, COL_KNOB);
    return changed;
}

bool button(Renderer& r, UIState& ui, const Input& in, int x, int y, int w, int h,
            const std::string& label, bool active = false) {
    (void)ui;
    bool over = in.mx >= x && in.mx <= x + w && in.my >= y && in.my <= y + h;
    uint32_t bg = active ? COL_BTN_HI : (over ? COL_TRACK : COL_BTN);
    r.rect(x, y, w, h, bg);
    r.rect_outline(x, y, w, h, rgb(70, 75, 88));
    int tw = r.text_width(label);
    r.text(x + (w - tw) / 2, y + (h - 7) / 2, label, COL_TEXT);
    return in.lClick && over;
}

} // namespace

int main(int /*argc*/, char** /*argv*/) {
    Renderer rndr;
    if (!rndr.init()) {
        std::fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
        return 1;
    }
    Simulation sim;
    UIState ui;

    bool   running = true, paused = false;
    float  simHz = 30.0f;
    int    brushRadius = 5;
    uint32_t reseed = 7u;
    uint32_t frame = 0;

    // wind angle is stored in radians; expose degrees on the slider.
    float windDeg = 0.0f;

    const uint64_t pf = SDL_GetPerformanceFrequency();
    uint64_t prev = SDL_GetPerformanceCounter();
    double   acc = 0.0;
    double   fpsSmooth = 0.0;
    double   simMsSmooth = 0.0;

    bool paintWorld = false, breakWorld = false;

    while (running) {
        Input in;
        SDL_GetMouseState(&in.mx, &in.my);
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        in.shift = ks[SDL_SCANCODE_LSHIFT] || ks[SDL_SCANCODE_RSHIFT];

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: running = false; break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) {
                    in.lClick = true; in.lDown = true;
                    if (e.button.x < SIM_W && e.button.y < SIM_H) paintWorld = true;
                } else if (e.button.button == SDL_BUTTON_RIGHT) {
                    if (e.button.x < SIM_W && e.button.y < SIM_H) breakWorld = true;
                }
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_LEFT) paintWorld = false;
                if (e.button.button == SDL_BUTTON_RIGHT) breakWorld = false;
                break;
            case SDL_KEYDOWN:
                switch (e.key.keysym.sym) {
                case SDLK_ESCAPE: running = false; break;
                case SDLK_SPACE:  paused = !paused; break;
                case SDLK_m: sim.params().randomMode = !sim.params().randomMode; break;
                case SDLK_r: sim.generate_terrain(reseed += 0x9E37u); break;
                case SDLK_c: sim.clear(); break;
                case SDLK_f: sim.fill_forest(); break;
                case SDLK_i: sim.ignite(GRID_W / 2, GRID_H / 2, 6); break;
                case SDLK_s: if (paused) sim.step(); break;
                case SDLK_EQUALS: case SDLK_PLUS:  simHz = std::min(120.0f, simHz + 5); break;
                case SDLK_MINUS:  simHz = std::max(1.0f, simHz - 5); break;
                case SDLK_LEFTBRACKET:  brushRadius = std::max(1, brushRadius - 1); break;
                case SDLK_RIGHTBRACKET: brushRadius = std::min(40, brushRadius + 1); break;
                default: break;
                }
                break;
            default: break;
            }
        }
        Uint32 mb = SDL_GetMouseState(nullptr, nullptr);
        in.lDown = mb & SDL_BUTTON(SDL_BUTTON_LEFT);
        in.rDown = mb & SDL_BUTTON(SDL_BUTTON_RIGHT);
        if (!in.lDown) paintWorld = false;
        if (!in.rDown) breakWorld = false;

        // --- world brushes (safe: simulation is not mid-tick here) ---
        if (paintWorld && in.mx < SIM_W && in.my < SIM_H) {
            int cx = in.mx / CELL_PX, cy = in.my / CELL_PX;
            if (in.shift) sim.plant(cx, cy, brushRadius);
            else          sim.ignite(cx, cy, brushRadius);
        }
        if (breakWorld && in.mx < SIM_W && in.my < SIM_H)
            sim.firebreak(in.mx / CELL_PX, in.my / CELL_PX, brushRadius);

        // --- advance simulation with a fixed-timestep accumulator ---
        uint64_t now = SDL_GetPerformanceCounter();
        double dt = double(now - prev) / pf; prev = now;
        if (dt > 0.25) dt = 0.25;                 // clamp after a stall
        fpsSmooth = fpsSmooth * 0.9 + (1.0 / (dt > 1e-6 ? dt : 1e-6)) * 0.1;

        if (!paused) {
            acc += dt;
            double interval = 1.0 / simHz;
            int steps = 0;
            while (acc >= interval && steps < 8) {  // cap to avoid death spiral
                uint64_t t0 = SDL_GetPerformanceCounter();
                sim.step();
                uint64_t t1 = SDL_GetPerformanceCounter();
                double ms = double(t1 - t0) / pf * 1000.0;
                simMsSmooth = simMsSmooth * 0.9 + ms * 0.1;
                acc -= interval; ++steps;
            }
            if (steps == 8) acc = 0;  // we fell behind; drop the backlog
        }

        // --- render ---
        ++frame;
        rndr.begin();
        rndr.draw_grid(sim.grid(), frame);

        // brush cursor outline in the viewport
        if (in.mx < SIM_W && in.my < SIM_H) {
            int px = (in.mx / CELL_PX) * CELL_PX, py = (in.my / CELL_PX) * CELL_PX;
            int rp = brushRadius * CELL_PX;
            rndr.rect_outline(px - rp, py - rp, rp * 2, rp * 2,
                              breakWorld ? rgb(120, 160, 255)
                                         : (in.shift ? rgb(90, 220, 90)
                                                     : COL_ACCENT));
        }

        // ---- control panel ----
        const int PX = SIM_W;
        rndr.rect(PX, 0, PANEL_W, WIN_H, COL_PANEL);
        rndr.rect(PX, 0, 2, WIN_H, rgb(60, 64, 76));
        int x = PX + 16, w = PANEL_W - 32;
        ui.idctr = 0;

        rndr.text(x, 14, "FOREST FIRE", COL_ACCENT, 2);
        rndr.text(x, 36, "SYSTEMS CELLULAR-AUTOMATON SIM", COL_DIM);

        int y = 56;
        Params& p = sim.params();

        // mode + run controls
        if (button(rndr, ui, in, x, y, w, 24,
                   p.randomMode ? "MODE: RANDOM (LIGHTNING)" : "MODE: CONTROLLED",
                   p.randomMode))
            p.randomMode = !p.randomMode;
        y += 30;
        int bw = (w - 8) / 2;
        if (button(rndr, ui, in, x, y, bw, 22, paused ? "RESUME" : "PAUSE", paused))
            paused = !paused;
        if (button(rndr, ui, in, x + bw + 8, y, bw, 22, "STEP"))
            if (paused) sim.step();
        y += 28;
        int qw = (w - 24) / 4;
        if (button(rndr, ui, in, x + (qw + 8) * 0, y, qw, 22, "RESET"))
            sim.generate_terrain(reseed += 0x9E37u);
        if (button(rndr, ui, in, x + (qw + 8) * 1, y, qw, 22, "CLEAR")) sim.clear();
        if (button(rndr, ui, in, x + (qw + 8) * 2, y, qw, 22, "FOREST")) sim.fill_forest();
        if (button(rndr, ui, in, x + (qw + 8) * 3, y, qw, 22, "BURN"))
            sim.ignite(GRID_W / 2, GRID_H / 2, 8);
        y += 34;

        // sliders
        windDeg = p.windAngle * 57.2957795f;
        if (slider(rndr, ui, in, x, y, w, "WIND DIRECTION", windDeg, 0, 359,
                   fmt("%.0f DEG", windDeg)))
            p.windAngle = windDeg * 0.0174532925f;
        y += 30;
        slider(rndr, ui, in, x, y, w, "WIND STRENGTH", p.windStrength, 0, 1,
               fmt("%.2f", p.windStrength)); y += 30;
        slider(rndr, ui, in, x, y, w, "HUMIDITY", p.humidity, 0, 1,
               fmt("%.2f", p.humidity)); y += 30;
        slider(rndr, ui, in, x, y, w, "SPREAD RATE", p.spreadBase, 0, 1,
               fmt("%.2f", p.spreadBase)); y += 30;
        slider(rndr, ui, in, x, y, w, "REGROWTH", p.regrowth, 0, 0.02f,
               fmt("%.4f", p.regrowth)); y += 30;
        slider(rndr, ui, in, x, y, w, "LIGHTNING", p.lightning, 0, 0.0006f,
               fmt("%.5f", p.lightning)); y += 30;
        slider(rndr, ui, in, x, y, w, "SLOPE EFFECT", p.slopeFactor, 0, 0.2f,
               fmt("%.3f", p.slopeFactor)); y += 30;
        slider(rndr, ui, in, x, y, w, "SIM SPEED", simHz, 1, 120,
               fmt("%.0f HZ", simHz)); y += 30;
        float br = float(brushRadius);
        if (slider(rndr, ui, in, x, y, w, "BRUSH RADIUS", br, 1, 40,
                   fmt("%.0f", br)))
            brushRadius = int(br + 0.5f);
        y += 36;

        // wind compass
        {
            int cxp = x + 26, cyp = y + 24, R = 20;
            rndr.rect_outline(cxp - R, cyp - R, R * 2, R * 2, rgb(70, 75, 88));
            float ang = p.windAngle, len = R * (0.3f + 0.7f * p.windStrength);
            SDL_SetRenderDrawColor(rndr.sdl(), 235, 120, 40, 255);
            SDL_RenderDrawLine(rndr.sdl(), cxp, cyp,
                               cxp + int(std::cos(ang) * len),
                               cyp + int(std::sin(ang) * len));
            rndr.text(x + 58, y + 6, "WIND", COL_DIM);
            rndr.text(x + 58, y + 18, fmt("%.0f DEG  %.0f%%",
                      windDeg, p.windStrength * 100), COL_TEXT);
        }
        y += 56;

        // stats
        const Stats& st = sim.stats();
        double cellsPerSec = simMsSmooth > 1e-6 ? (double(Grid::N) / (simMsSmooth / 1000.0)) : 0;
        rndr.text(x, y, "------- TELEMETRY -------", COL_DIM); y += 12;
        rndr.text(x, y, fmt("TICK %llu   FPS %.0f", (unsigned long long)st.tick, fpsSmooth), COL_TEXT); y += 11;
        rndr.text(x, y, fmt("SIM %.3f MS/TICK  X%u THR", simMsSmooth, sim.threads()), COL_TEXT); y += 11;
        rndr.text(x, y, fmt("THROUGHPUT %.1f MCELL/S", cellsPerSec / 1e6), COL_TEXT); y += 14;

        rndr.text(x, y, fmt("TREE   %llu", (unsigned long long)st.count[TREE]), rgb(90,200,90)); y += 11;
        rndr.text(x, y, fmt("SAPLING %llu", (unsigned long long)st.count[SAPLING]), rgb(150,220,110)); y += 11;
        rndr.text(x, y, fmt("BURNING %llu", (unsigned long long)st.count[BURNING]), COL_ACCENT); y += 11;
        rndr.text(x, y, fmt("EMBER  %llu", (unsigned long long)st.count[EMBER]), rgb(190,80,40)); y += 11;
        rndr.text(x, y, fmt("ASH    %llu", (unsigned long long)st.count[ASH]), rgb(150,150,150)); y += 11;
        rndr.text(x, y, fmt("EMPTY  %llu", (unsigned long long)st.count[EMPTY]), COL_DIM); y += 16;

        // help
        rndr.text(x, y, "LMB IGNITE  SHIFT+LMB PLANT", COL_DIM); y += 11;
        rndr.text(x, y, "RMB FIREBREAK", COL_DIM); y += 11;
        rndr.text(x, y, "SPACE PAUSE  M MODE  S STEP", COL_DIM); y += 11;
        rndr.text(x, y, "R RESET  C CLEAR  F FOREST", COL_DIM); y += 11;
        rndr.text(x, y, "+/- SPEED  [ ] BRUSH", COL_DIM);

        rndr.present();
    }

    rndr.shutdown();
    return 0;
}
