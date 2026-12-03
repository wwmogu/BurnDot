#pragma once
// Drawing helpers for the pixel style (SkinStyle::Pixel): square cells on whole device pixels, with
// anti-aliasing off. The shapes come from the pure core (burndot/pixel_shapes.hpp, pixel_font.hpp and
// the skin's mark); these functions only place them on device pixels. Shared by the ball, the card and
// the widgets they draw.

#include "burndot/pixel_font.hpp"
#include "burndot/pixel_shapes.hpp"
#include "burndot/skin.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <span>

#include <d2d1.h>

namespace ui::pixel {

// Whether the skin in use draws its shapes in the pixel style.
inline bool active() { return theme::skin.style == burndot::SkinStyle::Pixel; }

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

// A rectangle in device pixels: [x0, x1) x [y0, y1).
struct PxRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// The DIP rectangle `r` with each edge rounded to the nearest device pixel.
inline PxRect snap(D2D1_RECT_F r, float scale) {
    return {burndot::snap_px(r.left, scale), burndot::snap_px(r.top, scale), burndot::snap_px(r.right, scale),
            burndot::snap_px(r.bottom, scale)};
}

// Fills the DIP rectangle `r` snapped to whole device pixels (square corners).
inline void fill_rect(ID2D1RenderTarget& rt, ID2D1Brush* brush, D2D1_RECT_F r) {
    if (!brush) return;
    const Aliased aliased(rt);
    const float scale = scale_of(rt);
    const auto p = snap(r, scale);
    fill_px(rt, brush, p.x0, p.y0, p.x1 - p.x0, p.y1 - p.y0, scale);
}

// A square outline `width` DIPs thick (whole device pixels, at least 1) inside the DIP rectangle `r`
// snapped to whole device pixels. Where the smooth style strokes the edge of a rectangle inset by half a
// line, this fills the same pixels.
inline void frame(ID2D1RenderTarget& rt, ID2D1Brush* brush, D2D1_RECT_F r, float width) {
    if (!brush) return;
    const Aliased aliased(rt);
    const float scale = scale_of(rt);
    const auto p = snap(r, scale);
    const int w = p.x1 - p.x0, h = p.y1 - p.y0;
    if (w <= 0 || h <= 0) return;
    const int t = std::min({whole_px(width, scale), (w + 1) / 2, (h + 1) / 2});
    fill_px(rt, brush, p.x0, p.y0, w, t, scale);
    fill_px(rt, brush, p.x0, p.y1 - t, w, t, scale);
    fill_px(rt, brush, p.x0, p.y0 + t, t, h - 2 * t, scale);
    fill_px(rt, brush, p.x1 - t, p.y0 + t, t, h - 2 * t, scale);
}

// The outline width of controls, chips and rings: 1 DIP, 2 in high contrast, as in the smooth style.
inline float line_width() { return theme::high_contrast() ? 2.f : 1.f; }

// A horizontal line 1 DIP tall (whole device pixels) from `left` to `right` DIPs whose top edge is `y`
// DIPs rounded to a whole pixel. Returns the pixel rows it covers.
inline PxRect hairline(ID2D1RenderTarget& rt, ID2D1Brush* brush, float left, float right, float y) {
    const float scale = scale_of(rt);
    const int top = burndot::snap_px(y, scale);
    const PxRect p{burndot::snap_px(left, scale), top, burndot::snap_px(right, scale), top + whole_px(1, scale)};
    if (brush) {
        const Aliased aliased(rt);
        fill_px(rt, brush, p.x0, p.y0, p.x1 - p.x0, p.y1 - p.y0, scale);
    }
    return p;
}

// A chevron as a one-pixel staircase centred on `center` (DIPs), about the size of the smooth chevron
// (arms 3.5 DIPs, stroke 1.3 DIPs): the arm is 3.5 DIPs rounded down to whole pixels, and the stroke
// along the long axis is the smooth stroke's width across a 45 degree line, rounded.
inline void draw_chevron(ID2D1RenderTarget& rt, ID2D1Brush* brush, burndot::PixelChevron direction,
                         D2D1_POINT_2F center) {
    if (!brush) return;
    const Aliased aliased(rt);
    const float scale = scale_of(rt);
    const int arm = std::max(2, static_cast<int>(std::floor(3.5f * scale + 1e-3f)));
    const int run = std::max(2, static_cast<int>(std::lround(1.3f * 1.41421356f * scale)));
    const auto mask = burndot::pixel_chevron(direction, arm, run);
    const int left = static_cast<int>(std::lround(center.x * scale - static_cast<float>(mask.width) / 2));
    const int top = static_cast<int>(std::lround(center.y * scale - static_cast<float>(mask.height) / 2));
    fill_runs(rt, brush, mask.runs, left, top, 1, scale);
}

}  // namespace ui::pixel
