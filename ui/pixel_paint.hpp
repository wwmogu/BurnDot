#pragma once
// Drawing helpers for the pixel style (SkinStyle::Pixel): square cells on whole device pixels, with
// anti-aliasing off. The shapes come from the pure core (burndot/pixel_shapes.hpp, pixel_font.hpp,
// pixel_icons.hpp and the skin's mark); these functions only place them on device pixels. Shared by the
// ball, the card and the widgets they draw. The card and the ball draw on the style's 2 DIP cell
// (burndot::kPixelCellDips); the Details and Settings windows keep 1 DIP square outlines (frame).

#include "burndot/pixel_font.hpp"
#include "burndot/pixel_icons.hpp"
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

// The outline width of the Details and Settings windows' controls and rings: 1 DIP, 2 in high contrast,
// as in the smooth style.
inline float line_width() { return theme::high_contrast() ? 2.f : 1.f; }

// The card's and the ball's cell in whole device pixels (burndot::pixel_cell_px).
inline int cell_px(float scale) { return burndot::pixel_cell_px(scale); }

// The card's outlines (chips, buttons, notices, hover, focus and press rings): one cell thick inside the
// DIP rectangle `r` snapped to whole device pixels, each corner cut by one cell (burndot::notched_outline).
// One cell is 2 DIPs, as thick as the high-contrast outline of the smooth style, so high contrast
// draws the same.
inline void outline(ID2D1RenderTarget& rt, ID2D1Brush* brush, D2D1_RECT_F r) {
    if (!brush) return;
    const Aliased aliased(rt);
    const float scale = scale_of(rt);
    const auto p = snap(r, scale);
    fill_runs(rt, brush, burndot::notched_outline(p.x1 - p.x0, p.y1 - p.y0, cell_px(scale)), p.x0, p.y0, 1, scale);
}

// Fills the DIP rectangle `r` snapped to whole device pixels with the corners that outline() cuts, so
// that an outline drawn on the same rectangle covers its edge exactly.
inline void fill_notched(ID2D1RenderTarget& rt, ID2D1Brush* brush, D2D1_RECT_F r) {
    if (!brush) return;
    const Aliased aliased(rt);
    const float scale = scale_of(rt);
    const auto p = snap(r, scale);
    const int cell = cell_px(scale), w = p.x1 - p.x0, h = p.y1 - p.y0;
    const int steps = w >= 4 * cell && h >= 4 * cell ? 1 : 0;
    fill_runs(rt, brush, burndot::notched_rect(w, h, steps, cell), p.x0, p.y0, 1, scale);
}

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

// A chevron as a staircase of cells centred on `center` (DIPs), on the card's cell: arms 2 cells long and
// a stroke 1 cell along the long axis, so Right is 3 x 5 cells (6 x 10 DIPs at 100%). Right keeps its tip
// where the smooth chevron's tip is, 1.75 DIPs right of `center`, so that it stays as clear of the row's
// ring as the smooth one; it grows to the left, towards the cost column's free space.
inline void draw_chevron(ID2D1RenderTarget& rt, ID2D1Brush* brush, burndot::PixelChevron direction,
                         D2D1_POINT_2F center) {
    if (!brush) return;
    const Aliased aliased(rt);
    const float scale = scale_of(rt);
    const int cell = cell_px(scale);
    const auto mask = burndot::pixel_chevron(direction, 2, 1);
    const float right_tip = (center.x + 1.75f) * scale;
    const int left = static_cast<int>(std::lround(direction == burndot::PixelChevron::Right
                                                      ? right_tip - static_cast<float>(mask.width * cell)
                                                      : center.x * scale - static_cast<float>(mask.width * cell) / 2));
    const int top = static_cast<int>(std::lround(center.y * scale - static_cast<float>(mask.height * cell) / 2));
    fill_runs(rt, brush, mask.runs, left, top, cell, scale);
}

// An icon (burndot/pixel_icons.hpp) where the smooth style centres a font glyph about `glyph_dips` DIPs
// across on `center` (DIPs): the drawing and cell from burndot::fit_pixel_icon at the card's cell, its
// box centred on `center` rounded to whole device pixels.
inline void draw_icon(ID2D1RenderTarget& rt, ID2D1Brush* brush, burndot::PixelIcon icon, D2D1_POINT_2F center,
                      float glyph_dips) {
    if (!brush) return;
    const Aliased aliased(rt);
    const float scale = scale_of(rt);
    const auto fit = burndot::fit_pixel_icon(icon, cell_px(scale), glyph_dips * scale);
    if (!fit.mask) return;
    const auto& mask = *fit.mask;
    const int left = static_cast<int>(std::lround(center.x * scale - static_cast<float>(fit.px) / 2));
    const int top = static_cast<int>(std::lround(center.y * scale - static_cast<float>(fit.px) / 2));
    for (int y = 0; y < mask.size; ++y) {
        for (int x = 0; x < mask.size;) {
            if (!mask.on(x, y)) {
                ++x;
                continue;
            }
            int end = x;
            while (end < mask.size && mask.on(end, y)) ++end;
            fill_px(rt, brush, left + x * fit.cell, top + y * fit.cell, (end - x) * fit.cell, fit.cell, scale);
            x = end;
        }
    }
}

}  // namespace ui::pixel
