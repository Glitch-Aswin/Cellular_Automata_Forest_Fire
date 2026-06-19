#include "render.hpp"
#include "font.hpp"
#include <algorithm>

namespace ff {

bool Renderer::init() {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) return false;
    win_ = SDL_CreateWindow("Forest Fire Simulator",
                            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                            WIN_W, WIN_H, SDL_WINDOW_SHOWN);
    if (!win_) return false;
    // Prefer vsync so we don't spin the GPU; fall back to unsynced if needed.
    ren_ = SDL_CreateRenderer(win_, -1,
                              SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren_) ren_ = SDL_CreateRenderer(win_, -1, SDL_RENDERER_ACCELERATED);
    if (!ren_) return false;

    grid_tex_ = SDL_CreateTexture(ren_, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING, GRID_W, GRID_H);
    if (!grid_tex_) return false;
    SDL_SetTextureScaleMode(grid_tex_, SDL_ScaleModeNearest);
    pix_.assign(size_t(GRID_W) * GRID_H, 0);
    return true;
}

void Renderer::shutdown() {
    if (grid_tex_) SDL_DestroyTexture(grid_tex_);
    if (ren_) SDL_DestroyRenderer(ren_);
    if (win_) SDL_DestroyWindow(win_);
    SDL_Quit();
}

void Renderer::begin(uint32_t c) {
    SDL_SetRenderDrawColor(ren_, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 0xFF);
    SDL_RenderClear(ren_);
}

void Renderer::present() { SDL_RenderPresent(ren_); }

// Map a cell to a colour. Elevation gives a subtle shade so terrain reads.
static inline uint32_t cell_color(uint8_t s, uint8_t fuel, uint8_t timer,
                                  uint8_t elev, uint32_t frame, size_t i) {
    float shade = 0.78f + 0.22f * (elev / 255.0f);
    auto mul = [&](int v) { return std::clamp(int(v * shade), 0, 255); };
    switch (s) {
        case EMPTY:   return rgb(mul(38), mul(30), mul(22));     // bare soil
        case ASH:     return rgb(mul(70), mul(68), mul(66));     // grey ash
        case SAPLING: return rgb(mul(90), mul(190), mul(70));    // bright young
        case TREE: {                                             // darker w/ fuel
            float f = fuel / 255.0f;
            return rgb(mul(int(40 + 30 * (1 - f))), mul(int(120 + 60 * f)), mul(40));
        }
        case BURNING: {
            // flicker via a cheap per-cell+frame hash; hotter when fresh.
            uint32_t h = uint32_t(i * 2654435761u) ^ (frame * 40503u);
            int flick = int((h >> 24) & 0x1F);
            int hot = std::min(255, 180 + timer * 3 + flick);
            return rgb(hot, std::clamp(40 + timer * 6 + flick, 0, 200), 10);
        }
        case EMBER:   return rgb(150, 45, 12);                   // dull glow
        default:      return rgb(0, 0, 0);
    }
}

void Renderer::draw_grid(Grid& g, uint32_t frame) {
    const uint8_t* st = g.cstate();
    const uint8_t* fu = g.cfuel();
    const uint8_t* tm = g.ctimer();
    const uint8_t* el = g.elevation;
    uint32_t* out = pix_.data();
    for (size_t i = 0; i < Grid::N; ++i)
        out[i] = cell_color(st[i], fu[i], tm[i], el[i], frame, i);

    SDL_UpdateTexture(grid_tex_, nullptr, pix_.data(), GRID_W * int(sizeof(uint32_t)));
    SDL_Rect dst{0, 0, SIM_W, SIM_H};
    SDL_RenderCopy(ren_, grid_tex_, nullptr, &dst);
}

void Renderer::rect(int x, int y, int w, int h, uint32_t c) {
    SDL_SetRenderDrawColor(ren_, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF,
                           (c >> 24) & 0xFF);
    SDL_Rect r{x, y, w, h};
    SDL_RenderFillRect(ren_, &r);
}

void Renderer::rect_outline(int x, int y, int w, int h, uint32_t c) {
    SDL_SetRenderDrawColor(ren_, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF,
                           (c >> 24) & 0xFF);
    SDL_Rect r{x, y, w, h};
    SDL_RenderDrawRect(ren_, &r);
}

int Renderer::text_width(const std::string& s, int scale) const {
    return int(s.size()) * (FONT_W + 1) * scale;
}

void Renderer::text(int x, int y, const std::string& s, uint32_t c, int scale) {
    SDL_SetRenderDrawColor(ren_, (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF,
                           (c >> 24) & 0xFF);
    int pen = x;
    for (char ch : s) {
        const uint8_t* gl = glyph(ch);
        for (int row = 0; row < FONT_H; ++row) {
            uint8_t bits = gl[row];
            for (int col = 0; col < FONT_W; ++col) {
                if (bits & (1 << (FONT_W - 1 - col))) {
                    SDL_Rect px{pen + col * scale, y + row * scale, scale, scale};
                    SDL_RenderFillRect(ren_, &px);
                }
            }
        }
        pen += (FONT_W + 1) * scale;
    }
}

} // namespace ff
