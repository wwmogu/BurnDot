#pragma once
#include "draw.hpp"
#include "pixel_paint.hpp"
#include "theme.hpp"
#include "widgets.hpp"
#include <array>
#include <memory>

namespace ui {
using Labels = std::array<std::wstring, 9>;
class Button {
public:
    Button(int action, burndot::DipRect bounds, std::wstring_view title = {})
        : id(action), rect(bounds), caption(title) {}
    virtual ~Button() = default;
    int id;
    burndot::DipRect rect;
    virtual bool hit(float x, float y) const { return contains(rect, x, y); }
    D2D1_RECT_F bounds() const {
        return D2D1::RectF(static_cast<float>(rect.x), static_cast<float>(rect.y), static_cast<float>(rect.right()),
                           static_cast<float>(rect.bottom()));
    }
    virtual void paint(Canvas& canvas, D2D1_RECT_F r, IDWriteTextFormat* font, const Labels&, bool selected) const {
        if (!caption.empty()) face(canvas, r, font, caption, selected, theme::skin.metrics.control_radius);
    }
    // `card`: the ring is on the card, where the pixel style draws on its 2 DIP cell.
    void overlay(Canvas& canvas, D2D1_RECT_F r, const Interaction& state, bool card = false) const {
        if (id == state.focus || id == state.press || id == state.hover) {
            const Role color = id == state.press ? Role::Accent : id == state.focus ? Role::Focus : Role::InkMuted;
            // The pixel style draws the ring on whole device pixels: one notched cell thick on the card,
            // square and 1 DIP (2 in high contrast) in the other windows.
            if (pixel::active() && card)
                pixel::outline(*canvas.target(), canvas.brush(color), r);
            else if (pixel::active())
                pixel::frame(*canvas.target(), canvas.brush(color), r, pixel::line_width());
            else
                canvas.round(r, 5, color, true);
        }
    }

protected:
    static void face(Canvas& canvas, D2D1_RECT_F r, IDWriteTextFormat* font, std::wstring_view text, bool selected,
                     float radius) {
        canvas.round(r, radius, selected ? Role::Accent : Role::Border, !selected);
        r.left += 2;
        r.right -= 2;
        canvas.centered(text, font, r, selected ? Role::Surface : Role::Ink);
    }

private:
    std::wstring caption;
};
class PillGroup {
public:
    std::vector<int> order;
    bool navigate(Interaction& input, bool backwards) const {
        if (std::find(order.begin(), order.end(), input.focus) == order.end()) return false;
        input.tab(order, backwards);
        return true;
    }
};
class Chip : public Button {
public:
    Chip(int action, burndot::DipRect slot, size_t index) : Button(action, measure(slot)), index_(index) {}
    bool hit(float x, float y) const override {
        if (!contains(rect, x, y)) return false;
        const auto box = bounds();
        const float radius = std::min({5.f, (box.right - box.left) / 2, (box.bottom - box.top) / 2});
        const float dx = x - std::clamp(x, box.left + radius, box.right - radius);
        const float dy = y - std::clamp(y, box.top + radius, box.bottom - radius);
        return dx * dx + dy * dy <= radius * radius;
    }
    void paint(Canvas& c, D2D1_RECT_F r, IDWriteTextFormat* font, const Labels& labels, bool) const override {
        badge(c, r, font, text_.empty() ? std::wstring_view(labels[index_]) : std::wstring_view(text_), color_);
    }
    Chip(burndot::DipRect slot, std::wstring text, Role color)
        : Button(0, measure(slot)), index_(0), text_(std::move(text)), color_(color) {}
    static burndot::DipRect measure(burndot::DipRect slot) {
        slot.h = std::min(slot.h, 22);
        return slot;
    }

private:
    static void badge(Canvas& c, D2D1_RECT_F r, IDWriteTextFormat* font, std::wstring_view text, Role color) {
        if (pixel::active())
            pixel::fill_rect(*c.target(), c.brush(Role::Border), r);
        else
            c.round(r, 5, Role::Border);
        r.left += 5;
        c.text(text, font, r, color);
    }

private:
    size_t index_;
    std::wstring text_;
    Role color_ = Role::Accent;
};

class ScrollArea : public Button {
public:
    // `card`: the card's row scroll bar, which the pixel style draws on its 2 DIP cell.
    explicit ScrollArea(int action, bool card = false) : Button(action, {}), card_(card) {}
    void measure(burndot::DipRect view, int content) {
        viewport_ = view;
        content_ = std::max(content, 1);
        rect = {view.right() + 2, view.y, 10, view.h};
        scroll_by(0);
    }
    bool hit(float x, float y) const override { return maximum() > 0 && contains(rect, x, y); }
    void seek(float y) {
        const float height = static_cast<float>(rect.h);
        if (height <= 0) return;
        const float thumb = thumb_height(height);
        const float position =
            std::clamp((y - static_cast<float>(rect.y) - thumb / 2) / std::max(1.f, height - thumb), 0.f, 1.f);
        offset_ = static_cast<int>(position * static_cast<float>(maximum()) + 0.5f);
    }
    int offset() const { return offset_; }
    int maximum() const { return std::max(0, content_ - viewport_.h); }
    void scroll_by(int delta) { offset_ = std::clamp(offset_ + delta, 0, maximum()); }
    void wheel(int ticks, int divisor) { scroll_by(-ticks / divisor); }
    void page() { scroll_by(offset_ == maximum() ? -offset_ : viewport_.h); }
    void ensure_visible(int top, int height) {
        if (top < offset_ || height >= viewport_.h)
            scroll_by(top - offset_);
        else if (top + height > offset_ + viewport_.h)
            scroll_by(top + height - offset_ - viewport_.h);
    }
    burndot::DipRect clip(burndot::DipRect row) const {
        row.y += viewport_.y - offset_;
        int bottom = std::min(row.bottom(), viewport_.bottom());
        row.y = std::max(row.y, viewport_.y);
        row.h = std::max(0, bottom - row.y);
        return row;
    }
    void paint(Canvas& c, D2D1_RECT_F r, IDWriteTextFormat*, const Labels&, bool) const override {
        const float height = r.bottom - r.top;
        if (height <= 0 || !maximum()) return;
        const float thumb = thumb_height(height);
        const float travel = height - thumb;
        if (pixel::active() && card_) {
            paint_cells(c, r, thumb);
            return;
        }
        r.left += 3;
        r.right -= 3;
        // The pixel style draws the track and the thumb square, on whole device pixels.
        const bool square = pixel::active();
        if (square)
            pixel::fill_rect(*c.target(), c.brush(Role::Border), r);
        else
            c.round(r, 2, Role::Border);
        r.top += travel * static_cast<float>(offset_) / static_cast<float>(std::max(1, content_ - rect.h));
        r.bottom = r.top + thumb;
        if (square)
            pixel::fill_rect(*c.target(), c.brush(Role::InkMuted), r);
        else
            c.round(r, 2, Role::InkMuted);
    }

private:
    float thumb_height(float height) const {
        return std::min(height, std::max(4.f, height * height / static_cast<float>(content_)));
    }
    // The card's scroll bar in the pixel style: a track and a thumb two cells wide (less where the focus
    // ring, one cell thick on the edge of `r`, would leave no pixel of air), centred in `r`. The thumb is a
    // whole number of cells long and moves a cell at a time from the track's top; at the end of its
    // travel it meets the track's bottom.
    void paint_cells(Canvas& c, D2D1_RECT_F r, float thumb) const {
        auto& rt = *c.target();
        const pixel::Aliased aliased(rt);
        const float scale = pixel::scale_of(rt);
        const int cell = pixel::cell_px(scale);
        const auto p = pixel::snap(r, scale);
        const int width = std::clamp(p.x1 - p.x0 - 2 * cell - 2, cell, 2 * cell);
        const int left = p.x0 + (p.x1 - p.x0 - width) / 2;
        // The track's ends keep a pixel of air inside the ring's notched corners too.
        const int inset = p.y1 - p.y0 > 4 * (2 * cell + 1) ? 2 * cell + 1 : 0;
        const int y0 = p.y0 + inset, y1 = p.y1 - inset;
        const int height = y1 - y0;
        pixel::fill_px(rt, c.brush(Role::Border), left, y0, width, height, scale);
        const float share =
            std::clamp(static_cast<float>(offset_) / static_cast<float>(std::max(1, content_ - rect.h)), 0.f, 1.f);
        const int cells = std::max(1, height / cell);
        const int thumb_cells =
            std::clamp(static_cast<int>(std::lround(thumb * scale / static_cast<float>(cell))), 1, cells);
        const int top_cells = static_cast<int>(std::lround(static_cast<float>(cells - thumb_cells) * share));
        // The last position meets the track's end even when the track is not a whole number of cells.
        const int top = top_cells == cells - thumb_cells ? y1 - thumb_cells * cell : y0 + top_cells * cell;
        pixel::fill_px(rt, c.brush(Role::InkMuted), left, top, width, thumb_cells * cell, scale);
    }
    bool card_ = false;
    burndot::DipRect viewport_{};
    int content_ = 1;
    int offset_ = 0;
};
}  // namespace ui
