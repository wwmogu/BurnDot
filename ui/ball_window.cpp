#include "ball_window.hpp"
#include "bite_mark.hpp"
#include "dpi.hpp"
#include "pixel_paint.hpp"
#include "pixel_text.hpp"
#include "theme.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <windowsx.h>
#include "burndot/geometry.hpp"

namespace ui {
namespace {
// The ball's layout, in DIPs inside its 64 DIP window.
constexpr D2D1_POINT_2F kCenter{32, 32};
constexpr float kFaceRadius = 30;
constexpr D2D1_POINT_2F kMarkCenter{32, 12};
constexpr float kMarkDiameter = 9;
constexpr D2D1_POINT_2F kValueCenter{32, 31};
constexpr D2D1_POINT_2F kLoneValueCenter{32, 34};  // the scan percent, which has no caption
constexpr D2D1_POINT_2F kCaptionCenter{32, 46};
constexpr float kValueWidth = 46;    // the face is at least 54 DIP wide from y 22 to 40
constexpr float kCaptionWidth = 40;  // and at least 46 DIP wide from y 40 to 51
constexpr float kValueMinSize = 9;
constexpr float kCaptionMinSize = 7;
constexpr float kArcRadius = 28;  // just inside the rim
constexpr float kArcWidth = 2;
constexpr D2D1_POINT_2F kAttentionCenter{47, 17};
constexpr float kAttentionRadius = 3.5f;  // a filled dot, 7 DIPs across
// Half hidden, the sign sits this far from the screen edge, in the middle of the visible half.
constexpr float kTuckedInset = 14;
constexpr float kTuckedWidth = 24;
constexpr float kTuckedMarkDiameter = 11;  // alone on the face, the mark can be a little larger
// Cap height of Segoe UI as a share of the font size (1434 / 2048 units). Microsoft YaHei UI is close.
constexpr float kCapHeight = 0.7f;
// x-height of Segoe UI as a share of the font size (1024 / 2048 units).
constexpr float kXHeight = 0.5f;
// The pace cue after the caption: a small arrow or level bar drawn as lines, not a glyph. It is
// centred on the middle of the caption's x-height, and the caption and cue are centred together.
constexpr float kCueHeight = 7;
constexpr float kCueWidth = 7;       // an arrow; its arms run at 45 degrees
constexpr float kLevelCueWidth = 5;  // the level bar, a little shorter than an arrow is wide
constexpr float kCueGap = 3;
constexpr float kCueStroke = 1.2f;  // rounded to whole device pixels

void progress_arc(ID2D1RenderTarget& rt, ID2D1Brush* brush, float radius, float degrees) {
    if (degrees <= 0.5f) return;
    ID2D1Factory* factory = nullptr;
    rt.GetFactory(&factory);
    ID2D1PathGeometry* path = nullptr;
    const HRESULT created = factory->CreatePathGeometry(&path);
    factory->Release();
    if (FAILED(created)) return;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(path->Open(&sink))) {
        const float sweep = std::min(degrees, 359.0f);
        const float angle = -1.5707963f + sweep * 3.14159265f / 180.0f;
        sink->BeginFigure({kCenter.x, kCenter.y - radius}, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment({kCenter.x + radius * std::cos(angle), kCenter.y + radius * std::sin(angle)},
                                      {radius, radius}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                      sweep > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (SUCCEEDED(sink->Close())) rt.DrawGeometry(path, brush, kArcWidth);
        sink->Release();
    }
    path->Release();
}

IDWriteFactory* text_factory() {
    static IDWriteFactory* const factory = [] {
        IDWriteFactory* created = nullptr;
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&created));
        return created;
    }();
    return factory;
}

// Where fitted_text put its line.
struct FittedLine {
    bool drawn = false;
    float right = 0;     // right edge of the text, clipped to its room
    float baseline = 0;  // on a whole device pixel
    float size = 0;      // the font size used
    float middle = 0;    // pixel text: where the pace cue's middle goes
};

// One line of text with its cap height centred on `center`. Text wider than `max_width` is drawn
// smaller, down to `min_size`, and only then clipped. The baseline sits on a whole device pixel.
// `trailer` DIPs at the right of `max_width` are kept free for something drawn after the text; the
// text and that space are centred on `center` together.
FittedLine fitted_text(ID2D1RenderTarget& rt, ID2D1Brush* brush, IDWriteTextFormat* font, std::wstring_view text,
                       D2D1_POINT_2F center, float max_width, float min_size, float trailer = 0) {
    FittedLine out;
    IDWriteFactory* factory = text_factory();
    if (!factory || !font || text.empty()) return out;
    constexpr float box = 400;  // the format centres the line in the box
    const auto length = static_cast<UINT32>(text.size());
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(factory->CreateTextLayout(text.data(), length, font, box, box, &layout))) return out;
    float size = font->GetFontSize();
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    const float room = max_width - trailer;
    if (metrics.width + trailer > max_width && size > min_size) {
        size = std::max(min_size, size * room / metrics.width);
        layout->SetFontSize(size, {0, length});
        layout->GetMetrics(&metrics);
    }
    const float text_center = center.x - trailer / 2;  // the text and the trailer centred as one group
    DWRITE_LINE_METRICS line{};
    UINT32 lines = 0;
    layout->GetLineMetrics(&line, 1, &lines);
    float dpi_x = 96, dpi_y = 96;
    rt.GetDpi(&dpi_x, &dpi_y);
    const float pixel = 96.f / dpi_y;
    const float baseline = std::round((center.y + kCapHeight * size / 2) / pixel) * pixel;
    const D2D1_POINT_2F origin{text_center - box / 2, baseline - metrics.top - line.baseline};
    const float clip_left = center.x - max_width / 2;
    const float clip_right = clip_left + room;
    rt.PushAxisAlignedClip({clip_left, center.y - 2 * size, clip_right, center.y + 2 * size},
                           D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt.DrawTextLayout(origin, layout, brush);
    rt.PopAxisAlignedClip();
    layout->Release();
    out.drawn = true;
    out.right = std::min(clip_right, text_center + metrics.width / 2);
    out.baseline = baseline;
    out.size = size;
    return out;
}

// Snaps a coordinate so that a line `stroke_px` device pixels wide centred on it covers whole pixels.
float snap_line(float at, float pixel, int stroke_px) {
    const float offset = stroke_px % 2 == 1 ? 0.5f : 0.f;
    return (std::floor(at / pixel) + offset) * pixel;
}

float cue_width(burndot::Pace pace) {
    if (pace == burndot::Pace::Unknown) return 0;
    return pace == burndot::Pace::Near ? kLevelCueWidth : kCueWidth;
}

// The pace cue: a small up arrow (above the usual pace) or down arrow (below), kCueWidth wide and
// kCueHeight tall, or a level bar (near), drawn as lines with the left edge at `left` and the middle at
// `middle_y`.
void pace_cue(ID2D1RenderTarget& rt, ID2D1Brush* brush, burndot::Pace pace, float left, float middle_y) {
    if (pace == burndot::Pace::Unknown) return;
    float dpi_x = 96, dpi_y = 96;
    rt.GetDpi(&dpi_x, &dpi_y);
    const float pixel = 96.f / dpi_y;
    const int stroke_px = std::max(1, static_cast<int>(std::lround(kCueStroke / pixel)));
    const float stroke = static_cast<float>(stroke_px) * pixel;
    if (pace == burndot::Pace::Near) {
        const float y = snap_line(middle_y, pixel, stroke_px);
        const float x = std::round(left / pixel) * pixel;
        rt.DrawLine({x, y}, {x + kLevelCueWidth, y}, brush, stroke);
        return;
    }
    const float x = snap_line(left + kCueWidth / 2, pixel, stroke_px);
    const float half = kCueWidth / 2;
    ID2D1Factory* factory = nullptr;
    rt.GetFactory(&factory);
    ID2D1StrokeStyle* style = nullptr;
    ID2D1PathGeometry* path = nullptr;
    const HRESULT made =
        factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                               D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                                   nullptr, 0, &style);
    const HRESULT made_path = SUCCEEDED(made) ? factory->CreatePathGeometry(&path) : made;
    factory->Release();
    if (FAILED(made_path)) {
        if (style) style->Release();
        return;
    }
    // The tip at one end, the tail at the other; the head's arms reach back half the width.
    const float inset = stroke / 2;  // keep the round caps inside the cue's box
    const float tip =
        pace == burndot::Pace::Above ? middle_y - kCueHeight / 2 + inset : middle_y + kCueHeight / 2 - inset;
    const float tail =
        pace == burndot::Pace::Above ? middle_y + kCueHeight / 2 - inset : middle_y - kCueHeight / 2 + inset;
    const float back = pace == burndot::Pace::Above ? half - inset : inset - half;
    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED(path->Open(&sink))) {
        sink->BeginFigure({x, tail}, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLine({x, tip});
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->BeginFigure({x - half + inset, tip + back}, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddLine({x, tip});
        sink->AddLine({x + half - inset, tip + back});
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (SUCCEEDED(sink->Close())) rt.DrawGeometry(path, brush, stroke, style);
        sink->Release();
    }
    path->Release();
    style->Release();
}

// Where the one sign of a tucked ball goes: the middle of the visible half.
D2D1_POINT_2F tucked_spot(const burndot::PanelModel& model) {
    using burndot::ScreenEdge;
    const float near_edge = kCenter.x - kFaceRadius + kTuckedInset;
    const float far_edge = kCenter.x + kFaceRadius - kTuckedInset;
    return model.ball_tucked_edge == ScreenEdge::Right  ? D2D1_POINT_2F{near_edge, kCenter.y}
           : model.ball_tucked_edge == ScreenEdge::Left ? D2D1_POINT_2F{far_edge, kCenter.y}
                                                        : D2D1_POINT_2F{kCenter.x, far_edge};
}

// The face while the ball is parked half outside a screen edge: no text that the edge would cut,
// only one sign in the middle of the visible half, upright at every edge. A failed scan, no logs
// and a first scan keep their sign; everything else shows the mark.
void paint_tucked(ID2D1RenderTarget& rt, ID2D1SolidColorBrush* brush, const burndot::PanelModel& model,
                  IDWriteTextFormat* font, std::wstring_view value) {
    using burndot::BallVisual;
    const D2D1_POINT_2F spot = tucked_spot(model);
    if (model.ball == BallVisual::Failed || model.ball == BallVisual::NoLogs || model.ball == BallVisual::Scanning) {
        brush->SetColor(D2D1::ColorF(theme::color(model.ball == BallVisual::Failed ? Role::Error : Role::Ink)));
        fitted_text(rt, brush, font, value, spot, kTuckedWidth, kValueMinSize);
        return;
    }
    brush->SetColor(D2D1::ColorF(theme::color(Role::Accent)));
    draw_bite_mark(rt, brush, spot, kTuckedMarkDiameter);
}

// The pixel style (SkinStyle::Pixel). The same layout as above, built from square cells on whole device
// pixels with anti-aliasing off. The face, rim, mark and Attention dot are on the style's 2 DIP cell
// (burndot::pixel_cell_px); the pace cue beside the caption keeps 1 DIP cells, and the value's glyph
// cells are up to 2 DIP.
constexpr float kPixelValueHeight = 16;     // the room for the value's seven cell rows
constexpr float kPixelGlyphCellDip = 2;     // the value's preferred cell
constexpr int kPixelAttentionDiameter = 4;  // cells: 8 DIPs, the smooth ring is 7
// The mark: 16 DIPs, so that an 8 x 8 mark is drawn on the 2 DIP cell. On the face its centre is a DIP
// lower than the smooth mark's, which keeps its top clear of the rim.
constexpr float kPixelMarkDiameter = 16;
constexpr D2D1_POINT_2F kPixelMarkCenter{kMarkCenter.x, kMarkCenter.y + 1};
// Glyph cells run to the edge of their box, where a font keeps side bearings, so a tucked ball's value
// gets a narrower box than kTuckedWidth to stay clear of the rim.
constexpr float kPixelTuckedWidth = 20;

// The mark: the skin's mask, or the BITE mark when the skin has none.
void pixel_mark(ID2D1RenderTarget& rt, ID2D1SolidColorBrush* brush, D2D1_POINT_2F center, float diameter) {
    brush->SetColor(D2D1::ColorF(theme::color(Role::Accent)));
    if (theme::skin.mark.empty())
        draw_bite_mark(rt, brush, center, diameter);
    else
        pixel::draw_mark(rt, brush, theme::skin.mark, center, diameter);
}

// The smallest capitals the value may have in pixel glyphs, in DIPs; a value that does not fit with larger
// ones is drawn in the system font, as the smooth style draws it.
constexpr float kPixelValueMinCap = 5;

// The value in pixel glyphs (burndot::fit_pixel_value), centred on `center` in a box `width` DIPs wide.
// False, with nothing drawn, when the value has a character without a glyph or does not fit.
bool pixel_value(ID2D1RenderTarget& rt, ID2D1Brush* brush, PixelText& text, std::wstring_view value,
                 D2D1_POINT_2F center, float width) {
    const float scale = pixel::scale_of(rt);
    const int box_width = static_cast<int>(std::floor(width * scale));
    const int box_height = static_cast<int>(std::floor(kPixelValueHeight * scale));
    std::u32string points;
    for (const wchar_t ch : value) points.push_back(static_cast<char32_t>(ch));
    const auto fit =
        burndot::fit_pixel_value(points, box_width, box_height, pixel::whole_px_down(kPixelGlyphCellDip, scale),
                                 static_cast<int>(std::ceil(kPixelValueMinCap * scale)));
    if (!fit.ok) return false;
    const auto line = text.prepare(value, fit.style);
    if (!line) return false;
    const int left = static_cast<int>(std::lround(center.x * scale - static_cast<float>(box_width) / 2));
    const int top = static_cast<int>(std::lround(center.y * scale - static_cast<float>(box_height) / 2));
    const auto& font = burndot::pixel_font(fit.style.font);
    text.draw(rt, brush, *line, left + fit.left, top + fit.top + font.ascent * fit.style.cell, scale);
    return true;
}

// The caption in pixel text, its capitals centred on `center` and, with the cue's `trailer` DIPs after it,
// centred in `max_width`. Not drawn (drawn = false) when it has no pixel layout or does not fit.
FittedLine pixel_caption(ID2D1RenderTarget& rt, ID2D1Brush* brush, PixelText& text, std::wstring_view caption,
                         D2D1_POINT_2F center, float max_width, float trailer, bool chinese) {
    FittedLine out;
    if (caption.empty()) return out;
    const float scale = pixel::scale_of(rt);
    const auto line = text.prepare(caption, burndot::PixelTextRole::Tag, scale, chinese);
    if (!line) return out;
    const float width = static_cast<float>(line->line.width) / scale;
    if (width + trailer > max_width) return out;
    const int left =
        static_cast<int>(std::lround((center.x - trailer / 2) * scale - static_cast<float>(line->line.width) / 2));
    const int cap_top = static_cast<int>(std::lround(center.y * scale - static_cast<float>(line->cap) / 2));
    text.draw(rt, brush, *line, left, cap_top + line->cap, scale);
    out.drawn = true;
    out.right = static_cast<float>(left + line->line.width) / scale;
    out.baseline = static_cast<float>(cap_top + line->cap) / scale;
    // The cue's middle: the middle of the x-height when the caption has lowercase letters, as in the smooth
    // style, else the middle of its capitals (Chinese sits on them too).
    const bool lowercase =
        std::any_of(caption.begin(), caption.end(), [](wchar_t ch) { return ch >= L'a' && ch <= L'z'; });
    const auto& font = burndot::pixel_font(line->style.font);
    const int middle_rows = lowercase ? font.x_height : font.cap;
    out.middle =
        (static_cast<float>(cap_top + line->cap) - static_cast<float>(middle_rows * line->style.cell) / 2) / scale;
    return out;
}

// The pace cue in cells: an arrow seven cells square (a shaft and two stepped arms, the shape of the
// smooth arrow) or a level bar five cells wide and one tall. `left` and `middle_y` are DIPs.
constexpr std::array<const char*, 7> kPixelArrowUp{"...#...", "..###..", ".#.#.#.", "#..#..#",
                                                   "...#...", "...#...", "...#..."};
constexpr int kPixelArrowCells = 7;
constexpr int kPixelLevelCells = 5;

float pixel_cue_width(burndot::Pace pace, int cell, float scale) {
    if (pace == burndot::Pace::Unknown) return 0;
    const int cells = pace == burndot::Pace::Near ? kPixelLevelCells : kPixelArrowCells;
    return static_cast<float>(cells * cell) / scale;
}

void pixel_cue(ID2D1RenderTarget& rt, ID2D1Brush* brush, burndot::Pace pace, float left, float middle_y, int cell) {
    if (pace == burndot::Pace::Unknown) return;
    const float scale = pixel::scale_of(rt);
    const int x = static_cast<int>(std::lround(left * scale));
    if (pace == burndot::Pace::Near) {
        const int y = static_cast<int>(std::lround(middle_y * scale - static_cast<float>(cell) / 2));
        pixel::fill_px(rt, brush, x, y, kPixelLevelCells * cell, cell, scale);
        return;
    }
    const int top = static_cast<int>(std::lround(middle_y * scale - static_cast<float>(kPixelArrowCells * cell) / 2));
    for (int row = 0; row < kPixelArrowCells; ++row) {
        // The down arrow is the up arrow upside down.
        const char* art = kPixelArrowUp[static_cast<std::size_t>(pace == burndot::Pace::Above ? row : 6 - row)];
        for (int col = 0; col < kPixelArrowCells; ++col) {
            if (art[col] == '#') pixel::fill_px(rt, brush, x + col * cell, top + row * cell, cell, cell, scale);
        }
    }
}

void paint_pixel(ID2D1RenderTarget& rt, const burndot::PanelModel& model, IDWriteTextFormat* font,
                 IDWriteTextFormat* caption_font, std::wstring_view value, std::wstring_view caption, PixelText& text,
                 bool chinese) {
    using burndot::BallVisual;
    ID2D1SolidColorBrush* brush = nullptr;
    if (FAILED(rt.CreateSolidColorBrush(D2D1::ColorF(theme::color(Role::Surface)), &brush))) return;
    const pixel::Aliased aliased(rt);
    const float scale = pixel::scale_of(rt);
    // The face and its rim, as one stepped disc centred in the window (burndot::pixel_ball_grid): its
    // outer edge is within a cell of where the smooth rim's outer edge is. The rim is ball_rim_width
    // (2 DIPs in high contrast, like the smooth rim) in whole cells, at least one.
    const float rim_dip = theme::high_contrast() ? 2.f : theme::skin.metrics.ball_rim_width;
    const auto grid =
        burndot::pixel_ball_grid(static_cast<int>(rt.GetPixelSize().width), scale, 2 * kFaceRadius + rim_dip, rim_dip);
    const int cell = grid.cell, diameter = grid.diameter, origin = grid.origin, rim = grid.rim;
    const int fine = pixel::whole_px(1, scale);  // the pace cue's cell
    const int inner = std::max(0, diameter - 2 * rim);
    pixel::fill_runs(rt, brush, burndot::stepped_disc(inner), origin + rim * cell, origin + rim * cell, cell, scale);
    // Scan progress: the rim cells clockwise from 12 o'clock up to the done share, in the accent.
    const bool scanning = model.ball == BallVisual::Scanning || model.ball == BallVisual::Refreshing;
    const double progress =
        !model.ball_tucked && scanning && model.progress_total > 0
            ? std::clamp(static_cast<double>(model.progress_done) / static_cast<double>(model.progress_total), 0.0, 1.0)
            : 0.0;
    const auto ring = burndot::stepped_ring(diameter, rim);
    const unsigned rim_rgb = theme::color(Role::BallRim);
    const unsigned accent_rgb = theme::color(Role::Accent);
    brush->SetColor(D2D1::ColorF(rim_rgb));
    if (progress <= 0) {
        pixel::fill_runs(rt, brush, ring, origin, origin, cell, scale);
    } else {
        for (const auto& run : ring) {
            for (int x = run.x0; x < run.x1; ++x) {
                const bool done = burndot::cell_turn(diameter, x, run.y) < progress;
                brush->SetColor(D2D1::ColorF(done ? accent_rgb : rim_rgb));
                pixel::fill_px(rt, brush, origin + x * cell, origin + run.y * cell, cell, cell, scale);
            }
        }
    }
    if (model.ball_tucked) {
        // As paint_tucked: one sign in the middle of the visible half.
        const D2D1_POINT_2F spot = tucked_spot(model);
        if (model.ball == BallVisual::Failed || model.ball == BallVisual::NoLogs ||
            model.ball == BallVisual::Scanning) {
            brush->SetColor(D2D1::ColorF(theme::color(model.ball == BallVisual::Failed ? Role::Error : Role::Ink)));
            if (!pixel_value(rt, brush, text, value, spot, kPixelTuckedWidth))
                fitted_text(rt, brush, font, value, spot, kTuckedWidth, kValueMinSize);
        } else {
            pixel_mark(rt, brush, spot, kPixelMarkDiameter);
        }
        brush->Release();
        return;
    }
    // Where a cell rounds up (3 px at 125%), the mark grows past 16 DIPs: it moves down just enough to
    // keep a pixel of face between its top and the rim.
    D2D1_POINT_2F mark_center = kPixelMarkCenter;
    if (!theme::skin.mark.empty()) {
        const int mark_px = pixel::whole_px(kPixelMarkDiameter / static_cast<float>(theme::skin.mark.size), scale) *
                            theme::skin.mark.size;
        const int lowest_top = origin + rim * cell + 1;
        mark_center.y =
            std::max(mark_center.y, (static_cast<float>(lowest_top) + static_cast<float>(mark_px) / 2) / scale);
    }
    pixel_mark(rt, brush, mark_center, kPixelMarkDiameter);
    if (model.ball == BallVisual::Attention) {
        // A small solid block of cells in the Warning colour (see the smooth dot below).
        brush->SetColor(D2D1::ColorF(theme::color(Role::Warning)));
        const int span = kPixelAttentionDiameter * cell;
        const int left = static_cast<int>(std::lround(kAttentionCenter.x * scale - static_cast<float>(span) / 2));
        const int top = static_cast<int>(std::lround(kAttentionCenter.y * scale - static_cast<float>(span) / 2));
        pixel::fill_runs(rt, brush, burndot::stepped_ring(kPixelAttentionDiameter, kPixelAttentionDiameter), left, top,
                         cell, scale);
    }
    brush->SetColor(D2D1::ColorF(theme::color(model.ball == BallVisual::Failed ? Role::Error : Role::Ink)));
    // The value in pixel glyphs, or in the system font, exactly as the smooth style draws it, when it has a
    // character without a glyph or does not fit.
    const D2D1_POINT_2F value_center = model.show_caption ? kValueCenter : kLoneValueCenter;
    if (!pixel_value(rt, brush, text, value, value_center, kValueWidth))
        fitted_text(rt, brush, font, value, value_center, kValueWidth, kValueMinSize);
    if (model.show_caption) {
        brush->SetColor(D2D1::ColorF(theme::color(Role::InkMuted)));
        const float cue = pixel_cue_width(model.ball_pace, fine, scale);
        const float trailer = cue > 0 ? kCueGap + cue : 0;
        // The caption in pixel text with the cue on the middle of its capitals, or, when it has no pixel
        // layout or does not fit, in the system font as the smooth style draws it.
        FittedLine line = pixel_caption(rt, brush, text, caption, kCaptionCenter, kCaptionWidth, trailer, chinese);
        float cue_middle = line.middle;
        if (!line.drawn) {
            line =
                fitted_text(rt, brush, caption_font, caption, kCaptionCenter, kCaptionWidth, kCaptionMinSize, trailer);
            cue_middle = line.baseline - kXHeight * line.size / 2;
        }
        if (cue > 0 && line.drawn) pixel_cue(rt, brush, model.ball_pace, line.right + kCueGap, cue_middle, fine);
    }
    brush->Release();
}
}  // namespace

LRESULT CALLBACK BallWindow::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<BallWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<BallWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
        case WM_LBUTTONDOWN: {
            self->begin_drag(hwnd);
            self->down = true;
            self->dragging = false;
            self->hovering = true;
            GetCursorPos(&self->pointer_origin);
            RECT window{};
            GetWindowRect(hwnd, &window);
            self->window_origin = {window.left, window.top};
            SetCapture(hwnd);
            self->repaint();
            return 0;
        }
        case WM_MOUSEMOVE:
            if (!self->hovering) {
                self->hovering = true;
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
                self->enter();
            }
            if (self->down) {
                POINT now{};
                GetCursorPos(&now);
                const int dx = now.x - self->pointer_origin.x, dy = now.y - self->pointer_origin.y;
                if (!self->dragging && past_drag_threshold(hwnd, dx, dy)) self->dragging = true;
                if (self->dragging) self->move(self->window_origin.x + dx, self->window_origin.y + dy);
            }
            return 0;
        case WM_MOUSELEAVE:
            self->hovering = false;
            if (!self->down) self->leave();
            return 0;
        case WM_LBUTTONUP:
            if (self->down) {
                const bool drag = self->dragging;
                self->down = self->dragging = false;
                ReleaseCapture();
                if (drag)
                    self->drop();
                else
                    self->click();
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (self->down) {
                self->down = self->dragging = false;
                self->drop();
            }
            return 0;
        case WM_NCHITTEST: {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &p);
            RECT client{};
            GetClientRect(hwnd, &client);
            return contains(p.x, p.y, client.right) ? HTCLIENT : HTTRANSPARENT;
        }
        default:
            return self->app_proc(hwnd, msg, wp, lp);
    }
}

void BallWindow::rebase_drag(HWND hwnd) {
    GetCursorPos(&pointer_origin);
    RECT window{};
    GetWindowRect(hwnd, &window);
    window_origin = {window.left, window.top};
}

bool BallWindow::contains(int x, int y, int extent) {
    const float r = static_cast<float>(extent) * 0.5f;
    const float dx = static_cast<float>(x) - r, dy = static_cast<float>(y) - r;
    return dx * dx + dy * dy <= r * r;
}

std::wstring ball_value_text(const burndot::PanelModel& model) {
    if (model.ball == burndot::BallVisual::Failed) return L"!";
    if (model.ball == burndot::BallVisual::NoLogs) return L"\u2013";  // en dash
    if (model.ball == burndot::BallVisual::Scanning) {
        if (model.progress_total <= 0) return L"\u2026";
        return std::to_wstring(model.progress_done * 100 / std::max(model.progress_total, 1)) + L"%";
    }
    if (model.ball_show_tokens) return widen(burndot::compact_count(model.ball_tokens));
    // Every cost is an estimate, so the cost face always says "about".
    return L"\u2248" + widen(money_short(model.ball_cost));
}

void BallWindow::paint(ID2D1RenderTarget& rt, const burndot::PanelModel& model, IDWriteTextFormat* font,
                       IDWriteTextFormat* caption_font, std::wstring_view value, std::wstring_view caption,
                       PixelText& text, bool chinese) {
    if (theme::skin.style == burndot::SkinStyle::Pixel) {
        paint_pixel(rt, model, font, caption_font, value, caption, text, chinese);
        return;
    }
    using burndot::BallVisual;
    ID2D1SolidColorBrush* brush = nullptr;
    if (FAILED(rt.CreateSolidColorBrush(D2D1::ColorF(theme::color(Role::Surface)), &brush))) return;
    // The face and its hairline. The state is told by the signs and words on the face, not by colour.
    const D2D1_ELLIPSE face{kCenter, kFaceRadius, kFaceRadius};
    rt.FillEllipse(face, brush);
    brush->SetColor(D2D1::ColorF(theme::color(Role::BallRim)));
    rt.DrawEllipse(face, brush, theme::high_contrast() ? 2.f : theme::skin.metrics.ball_rim_width);
    if (model.ball_tucked) {
        paint_tucked(rt, brush, model, font, value);
        brush->Release();
        return;
    }
    brush->SetColor(D2D1::ColorF(theme::color(Role::Accent)));
    draw_bite_mark(rt, brush, kMarkCenter, kMarkDiameter);
    const bool scanning = model.ball == BallVisual::Scanning || model.ball == BallVisual::Refreshing;
    if (scanning && model.progress_total > 0)
        progress_arc(rt, brush, kArcRadius,
                     359.f * static_cast<float>(model.progress_done) / static_cast<float>(model.progress_total));
    if (model.ball == BallVisual::Attention) {
        // Something needs a look (an unpriced model, partial logs): a small filled dot in the Warning
        // colour (a system colour in high contrast), inside the face at the upper right. A hollow ring
        // there read as a second logo. The tooltip and the accessible name start with the cause.
        brush->SetColor(D2D1::ColorF(theme::color(Role::Warning)));
        rt.FillEllipse({kAttentionCenter, kAttentionRadius, kAttentionRadius}, brush);
    }
    brush->SetColor(D2D1::ColorF(theme::color(model.ball == BallVisual::Failed ? Role::Error : Role::Ink)));
    fitted_text(rt, brush, font, value, model.show_caption ? kValueCenter : kLoneValueCenter, kValueWidth,
                kValueMinSize);
    if (model.show_caption) {
        brush->SetColor(D2D1::ColorF(theme::color(Role::InkMuted)));
        const float cue = cue_width(model.ball_pace);
        const FittedLine line = fitted_text(rt, brush, caption_font, caption, kCaptionCenter, kCaptionWidth,
                                            kCaptionMinSize, cue > 0 ? kCueGap + cue : 0);
        if (cue > 0 && line.drawn)
            pace_cue(rt, brush, model.ball_pace, line.right + kCueGap, line.baseline - kXHeight * line.size / 2);
    }
    brush->Release();
}

void BallWindow::present(HWND hwnd, HDC screen, HDC surface, int extent, int opacity_percent) {
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    POINT origin{rect.left, rect.top}, source{};
    SIZE size{extent, extent};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>((255 * opacity_percent + 50) / 100), AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, screen, &origin, &size, surface, &source, 0, &blend, ULW_ALPHA);
}
}  // namespace ui
