#pragma once
// Drawing helpers for the pixel style (SkinStyle::Pixel): square cells on whole device pixels, with
// anti-aliasing off. The shapes come from the pure core (burndot/pixel_shapes.hpp, pixel_font.hpp and
// the skin's mark); these functions only place them on device pixels. Shared by the ball and, later,
// the card.

#include "burndot/pixel_font.hpp"
#include "burndot/pixel_shapes.hpp"
#include "burndot/skin.hpp"

#include <algorithm>
#include <cmath>
#include <span>

#include <d2d1.h>

namespace ui::pixel {

// Device pixels per DIP on `rt`.
inline float scale_of(ID2D1RenderTarget& rt) {
    float dpi_x = 96, dpi_y = 96;
    rt.GetDpi(&dpi_x, &dpi_y);
    return dpi_y / 96.f;
}

// `dips` as a whole number of device pixels, rounded to the nearest, at least 1.
inline int whole_px(float dips, float scale) { return std::max(1, static_cast<int>(std::lround(dips * scale))); }

// `dips` as the largest whole number of device pixels that does not exceed it, at least 1.
inline int whole_px_down(float dips, float scale) {
    return std::max(1, static_cast<int>(std::floor(dips * scale + 1e-3f)));
}

// Turns anti-aliasing off for the lifetime of the object, so that cells fill whole pixels exactly.
class Aliased {
public:
    explicit Aliased(ID2D1RenderTarget& rt) : rt_(rt), previous_(rt.GetAntialiasMode()) {
        rt_.SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    }
    ~Aliased() { rt_.SetAntialiasMode(previous_); }
    Aliased(const Aliased&) = delete;
    Aliased& operator=(const Aliased&) = delete;

private:
    ID2D1RenderTarget& rt_;
    D2D1_ANTIALIAS_MODE previous_;
};

// Fills the device-pixel rectangle at (x, y), w x h pixels. The target's units are DIPs.
inline void fill_px(ID2D1RenderTarget& rt, ID2D1Brush* brush, int x, int y, int w, int h, float scale) {
    if (w <= 0 || h <= 0) return;
    const float k = 1.f / scale;
    rt.FillRectangle({static_cast<float>(x) * k, static_cast<float>(y) * k, static_cast<float>(x + w) * k,
                      static_cast<float>(y + h) * k},
                     brush);
}

// Fills cell runs. Cell (0, 0) has its top-left corner at device pixel (left, top).
inline void fill_runs(ID2D1RenderTarget& rt, ID2D1Brush* brush, std::span<const burndot::PixelRun> runs, int left,
                      int top, int cell, float scale) {
    for (const auto& run : runs)
        fill_px(rt, brush, left + run.x0 * cell, top + run.y * cell, (run.x1 - run.x0) * cell, cell, scale);
}

// The skin's mark mask, centred on `center` (DIPs) at about `diameter` DIPs across: each cell is the
// whole number of device pixels nearest to diameter / size, at least 1.
inline void draw_mark(ID2D1RenderTarget& rt, ID2D1Brush* brush, const burndot::SkinMark& mark, D2D1_POINT_2F center,
                      float diameter) {
    if (!brush || mark.empty()) return;
    const float scale = scale_of(rt);
    const int cell = whole_px(diameter / static_cast<float>(mark.size), scale);
    const int total = cell * mark.size;
    const int left = static_cast<int>(std::lround(center.x * scale - static_cast<float>(total) / 2));
    const int top = static_cast<int>(std::lround(center.y * scale - static_cast<float>(total) / 2));
    for (int y = 0; y < mark.size; ++y) {
        for (int x = 0; x < mark.size;) {
            if (!mark.on(x, y)) {
                ++x;
                continue;
            }
            int end = x;
            while (end < mark.size && mark.on(end, y)) ++end;
            fill_px(rt, brush, left + x * cell, top + y * cell, (end - x) * cell, cell, scale);
            x = end;
        }
    }
}

// The glyphs of a pixel text layout whose box has its top-left corner at device pixel (left, top).
inline void draw_glyphs(ID2D1RenderTarget& rt, ID2D1Brush* brush, const burndot::PixelTextLayout& layout, int left,
                        int top, float scale) {
    if (!brush || !layout.fits) return;
    const int cell = layout.cell;
    for (const auto& placed : layout.glyphs) {
        const burndot::PixelGlyph& g = *placed.glyph;
        for (int y = 0; y < burndot::kPixelGlyphHeight; ++y) {
            for (int x = 0; x < g.width;) {
                if (!g.on(x, y)) {
                    ++x;
                    continue;
                }
                int end = x;
                while (end < g.width && g.on(end, y)) ++end;
                fill_px(rt, brush, left + placed.x + x * cell, top + placed.y + y * cell, (end - x) * cell, cell,
                        scale);
                x = end;
            }
        }
    }
}

}  // namespace ui::pixel
