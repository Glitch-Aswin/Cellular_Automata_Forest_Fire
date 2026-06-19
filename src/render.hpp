// render.hpp — all SDL drawing. The grid is drawn the efficient way: we write
// one 32-bit pixel per cell into a CPU-side buffer, push it to a streaming
// texture once per frame, and let the GPU scale it to the viewport. That is one
// texture upload per frame instead of ~77k SDL_RenderFillRect calls.
#pragma once
#include "grid.hpp"
#include "types.hpp"
#include <SDL.h>
#include <cstdint>
#include <string>
#include <vector>

namespace ff {

constexpr uint32_t rgb(int r, int g, int b) {
    return 0xFF000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
}

class Renderer {
public:
    bool init();
    void shutdown();

    SDL_Renderer* sdl() const { return ren_; }
    SDL_Window*   window() const { return win_; }

    void begin(uint32_t clear = 0xFF101216u);
    void present();

    // Grid: rebuild the pixel buffer from the simulation state and blit it into
    // the simulation viewport (left side of the window).
    void draw_grid(Grid& g, uint32_t frame);

    // UI primitives.
    void rect(int x, int y, int w, int h, uint32_t color);
    void rect_outline(int x, int y, int w, int h, uint32_t color);
    void text(int x, int y, const std::string& s, uint32_t color, int scale = 1);
    int  text_width(const std::string& s, int scale = 1) const;

private:
    SDL_Window*   win_ = nullptr;
    SDL_Renderer* ren_ = nullptr;
    SDL_Texture*  grid_tex_ = nullptr;
    std::vector<uint32_t> pix_;   // GRID_W * GRID_H scratch buffer
};

} // namespace ff
