#include "ball_window.hpp"
#include "bite_mark.hpp"
#include "theme.hpp"
#include "utf.hpp"
#include "view_text.hpp"
#include <algorithm>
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
constexpr float kAttentionStroke = 1.5f;
constexpr float kAttentionRadius = 3.5f - kAttentionStroke / 2;  // outer radius 3.5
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

// The face while the ball is parked half outside a screen edge: no text that the edge would cut,
// only one sign in the middle of the visible half, upright at every edge. A failed scan, no logs
// and a first scan keep their sign; everything else shows the mark.
void paint_tucked(ID2D1RenderTarget& rt, ID2D1SolidColorBrush* brush, const burndot::PanelModel& model,
                  IDWriteTextFormat* font, std::wstring_view value) {
    using burndot::BallVisual;
    using burndot::ScreenEdge;
    const float near_edge = kCenter.x - kFaceRadius + kTuckedInset;
    const float far_edge = kCenter.x + kFaceRadius - kTuckedInset;
    const D2D1_POINT_2F spot = model.ball_tucked_edge == ScreenEdge::Right  ? D2D1_POINT_2F{near_edge, kCenter.y}
                               : model.ball_tucked_edge == ScreenEdge::Left ? D2D1_POINT_2F{far_edge, kCenter.y}
                                                                            : D2D1_POINT_2F{kCenter.x, far_edge};
    if (model.ball == BallVisual::Failed || model.ball == BallVisual::NoLogs || model.ball == BallVisual::Scanning) {
        brush->SetColor(D2D1::ColorF(theme::color(model.ball == BallVisual::Failed ? Role::Error : Role::Ink)));
        fitted_text(rt, brush, font, value, spot, kTuckedWidth, kValueMinSize);
        return;
    }
    brush->SetColor(D2D1::ColorF(theme::color(Role::Accent)));
    draw_bite_mark(rt, brush, spot, kTuckedMarkDiameter);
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
                if (!self->dragging && burndot::pointer_is_drag(dx, dy, 4)) self->dragging = true;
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
                       IDWriteTextFormat* caption_font, std::wstring_view value, std::wstring_view caption) {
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
        // Something needs a look (an unpriced model, partial logs): a small hollow ring in ink, inside
        // the face at the upper right, so it cannot be taken for a second mark.
        brush->SetColor(D2D1::ColorF(theme::color(Role::Ink)));
        rt.DrawEllipse({kAttentionCenter, kAttentionRadius, kAttentionRadius}, brush, kAttentionStroke);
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
