#include "control_kit.hpp"

#include "dpi.hpp"
#include "pixel_paint.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cmath>

namespace ui::kit {
namespace {
using burndot::KitEffect;
using burndot::KitKey;

constexpr float kRingGap = 3;     // focus ring: DIPs outside the control
constexpr float kRingWidth = 2;   // focus ring: thickness
constexpr int kScrollBarWidth = 6;
constexpr int kScrollBarInset = 3;  // from the viewport's right edge
constexpr float kSwitchWidth = 36, kSwitchHeight = 20;
constexpr int kSliderValueWidth = 52;  // the value text right of the track
constexpr float kSliderKnob = 16;
constexpr float kTrackHeight = 4;
constexpr float kPadding = 10;  // text inside a box

D2D1_RECT_F rf(DipRect r) {
    return D2D1::RectF(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.right()),
                       static_cast<float>(r.bottom()));
}
D2D1_RECT_F inflate(D2D1_RECT_F r, float by) { return {r.left - by, r.top - by, r.right + by, r.bottom + by}; }
float line() { return pixel::line_width(); }
float radius() { return theme::skin.metrics.control_radius; }

// Every shape below goes through these two, so the pixel style is square and on whole device pixels.
void fill(Canvas& c, D2D1_RECT_F r, Role role, float corner) {
    if (pixel::active())
        pixel::fill_rect(*c.target(), c.brush(role), r);
    else if (corner > 0)
        c.target()->FillRoundedRectangle(D2D1::RoundedRect(r, corner, corner), c.brush(role));
    else
        c.target()->FillRectangle(r, c.brush(role));
}
// An outline `width` DIPs thick inside `r`.
void stroke(Canvas& c, D2D1_RECT_F r, Role role, float corner, float width) {
    if (pixel::active()) {
        pixel::frame(*c.target(), c.brush(role), r, width);
        return;
    }
    const float half = width / 2;
    const auto inner = D2D1::RectF(r.left + half, r.top + half, r.right - half, r.bottom - half);
    const float k = std::max(0.f, corner - half);
    c.target()->DrawRoundedRectangle(D2D1::RoundedRect(inner, k, k), c.brush(role), width);
}
// A disc in the smooth style, a square in the pixel style.
void knob(Canvas& c, D2D1_POINT_2F center, float diameter, Role role) {
    const float h = diameter / 2;
    const auto box = D2D1::RectF(center.x - h, center.y - h, center.x + h, center.y + h);
    if (pixel::active())
        pixel::fill_rect(*c.target(), c.brush(role), box);
    else
        c.target()->FillEllipse(D2D1::Ellipse(center, h, h), c.brush(role));
}

// Every label goes through here; the Canvas draws it with the pixel fonts when the page has them.
void text(Canvas& c, std::wstring_view label, IDWriteTextFormat* font, D2D1_RECT_F r, Role role,
          DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
    if (!font || label.empty()) return;
    const auto trimming = DWRITE_TRIMMING{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    DWRITE_TRIMMING old_trimming{};
    IDWriteInlineObject* old_sign = nullptr;
    font->GetTrimming(&old_trimming, &old_sign);
    font->SetTrimming(&trimming, nullptr);
    c.aligned(label, font, r, role, align);
    font->SetTrimming(&old_trimming, old_sign);
    if (old_sign) old_sign->Release();
}

void chevron_down(Canvas& c, D2D1_POINT_2F center, Role role) {
    if (pixel::active()) {
        pixel::draw_chevron(*c.target(), c.brush(role), burndot::PixelChevron::Down, center);
        return;
    }
    auto* brush = c.brush(role);
    const float w = 1.5f * (theme::high_contrast() ? 1.4f : 1.f);
    c.target()->DrawLine({center.x - 4, center.y - 2}, {center.x, center.y + 2}, brush, w);
    c.target()->DrawLine({center.x, center.y + 2}, {center.x + 4, center.y - 2}, brush, w);
}

const std::wstring& shown_name(const Control& control) { return control.name.empty() ? control.text : control.name; }

std::wstring option(const Control& control, int index) {
    if (index < 0 || index >= static_cast<int>(control.options.size())) return {};
    return control.options[static_cast<std::size_t>(index)];
}

// Where the switch of a toggle sits: right-aligned and vertically centred in the control.
D2D1_RECT_F switch_box(D2D1_RECT_F r) {
    const float top = std::round((r.top + r.bottom - kSwitchHeight) / 2);
    return {r.right - kSwitchWidth, top, r.right, top + kSwitchHeight};
}
// The slider's track, in DIPs: left edge and width.
std::pair<float, float> track_of(DipRect r) {
    const float left = static_cast<float>(r.x) + kSliderKnob / 2;
    const float width = std::max(0.f, static_cast<float>(r.w - kSliderValueWidth) - kSliderKnob);
    return {left, width};
}
}  // namespace

// ---- Page: state ----

Control* Page::find(int id) {
    for (auto& c : controls)
        if (c.id == id) return &c;
    return nullptr;
}
const Control* Page::find(int id) const { return const_cast<Page*>(this)->find(id); }

void Page::relayout() {
    int bottom = viewport.y;
    for (const auto& c : controls)
        if (c.scrolls) bottom = std::max(bottom, c.rect.bottom());
    for (const auto& c : captions)
        if (c.scrolls) bottom = std::max(bottom, c.rect.bottom());
    // A little air under the last control, so that its focus ring is not cut by the viewport's edge.
    scroll.measure(viewport.h, bottom - viewport.y + 8);
    const auto gone = [&](int id) {
        if (id == kScrollBarId) return scroll.maximum() == 0;
        const Control* c = find(id);
        return !c || !c->enabled;
    };
    if (hover_ && gone(hover_)) hover_ = 0;
    if (press_ && gone(press_)) press_ = 0;
    if (focus_ && (gone(focus_) || !burndot::kit_focusable(find(focus_)->kind))) focus_ = 0;
}

DipRect Page::on_page(const Control& c) const {
    DipRect r = c.rect;
    if (c.scrolls) r.y -= scroll.offset;
    return r;
}

bool Page::visible(const Control& c) const {
    if (!c.scrolls) return true;
    const DipRect r = on_page(c);
    return r.bottom() > viewport.y && r.y < viewport.bottom();
}

DipRect Page::scroll_bar() const {
    if (scroll.maximum() == 0) return {};
    return {viewport.right() - kScrollBarInset - kScrollBarWidth, viewport.y + 2, kScrollBarWidth, viewport.h - 4};
}

std::vector<int> Page::focus_order() const {
    std::vector<int> order;
    for (const auto& c : controls)
        if (c.enabled && burndot::kit_focusable(c.kind)) order.push_back(c.id);
    return order;
}

void Page::set_focus(int id) {
    const Control* c = find(id);
    if (!c || !c->enabled || !burndot::kit_focusable(c->kind)) {
        focus_ = 0;
        return;
    }
    focus_ = id;
    // Room for the focus ring above and below.
    if (c->scrolls) scroll.reveal(c->rect.y - viewport.y - 4, c->rect.h + 8);
}

void Page::tab(bool backwards) {
    const auto order = focus_order();
    if (order.empty()) {
        focus_ = 0;
        return;
    }
    auto it = std::find(order.begin(), order.end(), focus_);
    int next;
    if (backwards)
        next = it == order.begin() || it == order.end() ? order.back() : *(it - 1);
    else
        next = it == order.end() || it + 1 == order.end() ? order.front() : *(it + 1);
    set_focus(next);
}

// ---- Page: mouse ----

int Page::hit(float x, float y) const {
    const DipRect bar = scroll_bar();
    if (bar.w && x >= static_cast<float>(bar.x - 2) && x < static_cast<float>(bar.right() + kScrollBarInset) &&
        y >= static_cast<float>(bar.y) && y < static_cast<float>(bar.bottom()))
        return kScrollBarId;
    const bool in_view = x >= static_cast<float>(viewport.x) && x < static_cast<float>(viewport.right()) &&
                         y >= static_cast<float>(viewport.y) && y < static_cast<float>(viewport.bottom());
    for (const auto& c : controls) {
        if (!c.enabled || c.kind == KitKind::Header) continue;
        if (c.scrolls && !in_view) continue;
        const DipRect r = on_page(c);
        if (x >= static_cast<float>(r.x) && x < static_cast<float>(r.right()) && y >= static_cast<float>(r.y) &&
            y < static_cast<float>(r.bottom()))
            return c.id;
    }
    return 0;
}

Event Page::slide(Control& c, float x) {
    const auto [left, width] = track_of(on_page(c));
    const int value = burndot::kit_slider_value(c.range, x, left, width);
    if (value == c.value) return {EventType::Redraw};
    c.value = value;
    return {EventType::Changed, c.id, value};
}

Event Page::pointer_move(float x, float y) {
    if (press_ == kScrollBarId && thumb_drag_) {
        const DipRect bar = scroll_bar();
        const int before = scroll.offset;
        scroll.offset = scroll.offset_for_thumb(bar.h, static_cast<int>(std::lround(y)) - bar.y - thumb_grab_);
        return {before == scroll.offset ? EventType::None : EventType::Redraw};
    }
    if (press_) {
        Control* c = find(press_);
        if (c && c->kind == KitKind::Slider) return slide(*c, x);
        return {};
    }
    const int id = hit(x, y);
    if (id == hover_) return {};
    hover_ = id;
    return {EventType::Redraw};
}

Event Page::pointer_leave() {
    if (!hover_ || press_) return {};
    hover_ = 0;
    return {EventType::Redraw};
}

Event Page::pointer_down(float x, float y) {
    const int id = hit(x, y);
    press_ = id;
    if (id == kScrollBarId) {
        const DipRect bar = scroll_bar();
        const int top = bar.y + scroll.thumb_top(bar.h);
        const int length = scroll.thumb_length(bar.h);
        const int at = static_cast<int>(std::lround(y));
        thumb_drag_ = true;
        if (at >= top && at < top + length) {
            thumb_grab_ = at - top;
            return {EventType::Redraw};
        }
        // A click on the track moves the thumb's middle there and keeps dragging from it.
        thumb_grab_ = length / 2;
        scroll.offset = scroll.offset_for_thumb(bar.h, at - bar.y - thumb_grab_);
        return {EventType::Redraw};
    }
    Control* c = find(id);
    if (!c) return {EventType::Redraw};
    if (burndot::kit_focusable(c->kind)) focus_ = id;
    if (c->kind == KitKind::Slider) {
        const Event e = slide(*c, x);
        return e.type == EventType::None ? Event{EventType::Redraw} : e;
    }
    return {EventType::Redraw};
}

Event Page::pointer_up(float x, float y) {
    const int pressed_id = press_;
    press_ = 0;
    thumb_drag_ = false;
    hover_ = hit(x, y);
    if (!pressed_id || pressed_id == kScrollBarId) return {EventType::Redraw};
    Control* c = find(pressed_id);
    // A click counts only when released over the control it started on. A slider has already moved.
    if (!c || hover_ != pressed_id || c->kind == KitKind::Slider) return {EventType::Redraw};
    switch (c->kind) {
        case KitKind::Toggle:
        case KitKind::Expander:
            c->value = c->value ? 0 : 1;
            return {EventType::Changed, c->id, c->value};
        case KitKind::Segmented: {
            const int index =
                burndot::kit_segment_at(on_page(*c), static_cast<int>(c->options.size()), static_cast<int>(x));
            if (index < 0 || index == c->value) return {EventType::Redraw};
            c->value = index;
            return {EventType::Changed, c->id, index};
        }
        case KitKind::MenuButton:
            return {EventType::OpenMenu, c->id};
        case KitKind::NavItem:
        case KitKind::Tile:
            return act(*c, {KitEffect::Activate, 0});
        case KitKind::Button:
            return {EventType::Activated, c->id};
        default:
            return {EventType::Redraw};
    }
}

void Page::cancel_press() {
    press_ = 0;
    thumb_drag_ = false;
}

// ---- Page: keyboard ----

Event Page::act(Control& c, burndot::KitKeyResult result) {
    switch (result.effect) {
        case KitEffect::None:
            return {};
        case KitEffect::Change:
            c.value = result.value;
            return {EventType::Changed, c.id, c.value};
        case KitEffect::OpenMenu:
            return {EventType::OpenMenu, c.id};
        case KitEffect::Activate:
            if (c.kind == KitKind::NavItem || c.kind == KitKind::Tile) {
                // Chosen like a radio button: one member of the group at a time.
                for (auto& other : controls)
                    if (other.kind == c.kind && other.group == c.group) other.value = &other == &c ? 1 : 0;
            }
            return {EventType::Activated, c.id};
        case KitEffect::MoveFocus: {
            std::vector<Control*> members;
            for (auto& other : controls)
                if (other.kind == c.kind && other.group == c.group && other.enabled) members.push_back(&other);
            const auto it = std::find(members.begin(), members.end(), &c);
            if (members.empty() || it == members.end()) return {};
            const int at = static_cast<int>(it - members.begin());
            const int last = static_cast<int>(members.size()) - 1;
            const int to = result.value == burndot::kFirstInGroup ? 0
                           : result.value == burndot::kLastInGroup
                               ? last
                               : std::clamp(at + result.value, 0, last);
            if (to == at) return {};
            Control& next = *members[static_cast<std::size_t>(to)];
            set_focus(next.id);
            return act(next, {KitEffect::Activate, 0});
        }
    }
    return {};
}

Event Page::key(KitKey k) {
    Control* c = find(focus_);
    if (c && c->enabled) {
        const auto result = burndot::kit_key(c->kind, c->value, static_cast<int>(c->options.size()), c->range, k);
        if (result.effect != KitEffect::None) {
            if (c->scrolls) set_focus(c->id);
            return act(*c, result);
        }
    }
    // Keys the focused control does not use scroll the page.
    const int before = scroll.offset;
    if (k == KitKey::PageDown) scroll.scroll_by(viewport.h - 40);
    if (k == KitKey::PageUp) scroll.scroll_by(-(viewport.h - 40));
    return {before == scroll.offset ? EventType::None : EventType::Redraw};
}

Event Page::choose(int id, int index) {
    Control* c = find(id);
    if (!c || index < 0 || index >= static_cast<int>(c->options.size()) || index == c->value) return {};
    c->value = index;
    return {EventType::Changed, id, index};
}

// ---- Page: painting ----

namespace {
struct Look {
    bool hover = false, press = false, focus = false, enabled = true;
};

// The outline of a box control: Border at rest, InkMuted under the mouse, Accent while pressed.
Role edge(const Look& look) {
    if (!look.enabled) return Role::Border;
    return look.press ? Role::Accent : look.hover ? Role::InkMuted : Role::Border;
}

void paint_toggle(Canvas& c, const Control& ctl, D2D1_RECT_F r, const Fonts& fonts, const Look& look) {
    const auto box = switch_box(r);
    const bool on = ctl.value != 0;
    const float h = box.bottom - box.top;
    const float corner = h / 2;
    const Role ink = look.enabled ? Role::Ink : Role::InkMuted;
    if (on && look.enabled) {
        fill(c, box, Role::Accent, corner);
    } else {
        fill(c, box, Role::SurfaceRaised, corner);
        stroke(c, box, look.enabled ? (look.hover ? Role::Ink : Role::InkMuted) : Role::Border, corner,
               std::max(line(), 1.f));
    }
    const float d = h - 8;
    const float cx = on ? box.right - 4 - d / 2 : box.left + 4 + d / 2;
    knob(c, {cx, (box.top + box.bottom) / 2}, d, on && look.enabled ? Role::Surface : ink);
    // The text, when the host gives one, sits left of the switch.
    if (!ctl.text.empty()) {
        auto label = r;
        label.right = box.left - 8;
        text(c, ctl.text, fonts.body, label, ink);
    }
}

void paint_segmented(Canvas& c, const Control& ctl, DipRect at, const Fonts& fonts, const Look& look) {
    const auto r = rf(at);
    fill(c, r, Role::SurfaceRaised, radius());
    const auto parts = burndot::kit_segments(at, static_cast<int>(ctl.options.size()));
    for (std::size_t i = 0; i < parts.size(); ++i) {
        auto box = rf(parts[i]);
        const bool chosen = static_cast<int>(i) == ctl.value;
        if (chosen) {
            fill(c, inflate(box, -2), look.enabled ? Role::Accent : Role::Border, std::max(0.f, radius() - 2));
        } else if (i > 0 && static_cast<int>(i) - 1 != ctl.value) {
            // A divider between two unchosen options.
            const float x = box.left;
            fill(c, {x, box.top + 6, x + line(), box.bottom - 6}, Role::Border, 0);
        }
        box.left += 4;
        box.right -= 4;
        const Role ink = !look.enabled ? Role::InkMuted : chosen ? Role::Surface : Role::Ink;
        // The accent fill marks the choice; the pixel style keeps it in the regular weight, where small bold
        // Chinese strikes run together.
        text(c, ctl.options[i], chosen && !pixel::active() ? fonts.strong : fonts.body, box, ink,
             DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    stroke(c, r, edge(look), radius(), line());
}

void paint_menu_button(Canvas& c, const Control& ctl, D2D1_RECT_F r, const Fonts& fonts, const Look& look) {
    fill(c, r, Role::SurfaceRaised, radius());
    stroke(c, r, edge(look), radius(), line());
    auto label = r;
    label.left += kPadding;
    label.right -= 28;
    const std::wstring shown = ctl.text.empty() ? option(ctl, ctl.value) : ctl.text;
    text(c, shown, fonts.body, label, look.enabled ? Role::Ink : Role::InkMuted);
    chevron_down(c, {r.right - 16, (r.top + r.bottom) / 2}, look.enabled ? Role::InkMuted : Role::Border);
}

void paint_slider(Canvas& c, const Control& ctl, DipRect at, const Fonts& fonts, const Look& look) {
    const auto [left, width] = track_of(at);
    const float mid = static_cast<float>(at.y) + static_cast<float>(at.h) / 2;
    const float top = std::round(mid - kTrackHeight / 2);
    const float x = burndot::kit_slider_x(ctl.range, ctl.value, left, width);
    const float corner = kTrackHeight / 2;
    fill(c, {left, top, left + width, top + kTrackHeight}, Role::Border, corner);
    if (look.enabled) fill(c, {left, top, x, top + kTrackHeight}, Role::Accent, corner);
    // The knob: a ring in the track's colour around a dot in the accent.
    const Role ring = !look.enabled ? Role::Border : look.press ? Role::Accent : look.hover ? Role::Ink : Role::InkMuted;
    knob(c, {x, mid}, kSliderKnob, ring);
    knob(c, {x, mid}, kSliderKnob - 2 * std::max(line(), 2.f), Role::SurfaceRaised);
    knob(c, {x, mid}, look.enabled ? 6.f : 0.f, Role::Accent);
    auto value = rf(at);
    value.left = value.right - static_cast<float>(kSliderValueWidth) + 8;
    text(c, ctl.value_text, fonts.body, value, look.enabled ? Role::Ink : Role::InkMuted, DWRITE_TEXT_ALIGNMENT_TRAILING);
}

void paint_nav_item(Canvas& c, const Control& ctl, D2D1_RECT_F r, const Fonts& fonts, const Look& look) {
    const bool current = ctl.value != 0;
    if (current || look.hover || look.press) fill(c, r, Role::SurfaceRaised, radius());
    if (current) {
        const float mid = (r.top + r.bottom) / 2;
        fill(c, {r.left + 4, mid - 8, r.left + 7, mid + 8}, Role::Accent, 1.5f);
    }
    auto label = r;
    label.left += 16;
    label.right -= 8;
    text(c, ctl.text, current ? fonts.strong : fonts.body, label,
         !look.enabled ? Role::Border : current ? Role::Ink : Role::InkMuted);
}

void paint_tile(Canvas& c, const Control& ctl, D2D1_RECT_F r, const Fonts& fonts, const Look& look) {
    const bool chosen = ctl.value != 0;
    const float caption = ctl.note.empty() ? 24.f : 40.f;
    fill(c, r, Role::SurfaceRaised, radius());
    D2D1_RECT_F preview{r.left + 6, r.top + 6, r.right - 6, r.bottom - caption};
    if (ctl.preview && preview.right > preview.left && preview.bottom > preview.top) {
        c.target()->PushAxisAlignedClip(preview, D2D1_ANTIALIAS_MODE_ALIASED);
        ctl.preview(*c.target(), preview);
        c.target()->PopAxisAlignedClip();
    }
    D2D1_RECT_F label{r.left + 6, r.bottom - caption, r.right - 6, r.bottom - caption + 22};
    text(c, ctl.text, chosen ? fonts.strong : fonts.body, label, look.enabled ? Role::Ink : Role::InkMuted,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    if (!ctl.note.empty()) {
        D2D1_RECT_F note{label.left, label.bottom - 4, label.right, r.bottom - 4};
        text(c, ctl.note, fonts.detail, note, ctl.note_is_error ? Role::Error : Role::InkMuted,
             DWRITE_TEXT_ALIGNMENT_CENTER);
    }
    // Chosen: a 2 DIP accent edge and a check in an accent badge at the top right. Otherwise the usual
    // box edge.
    if (chosen && look.enabled) {
        stroke(c, r, Role::Accent, radius(), 2);
        const D2D1_RECT_F badge{r.right - 22, r.top + 4, r.right - 6, r.top + 20};
        fill(c, badge, Role::Accent, pixel::active() ? 0.f : 8.f);
        auto* rt = c.target();
        auto* ink = c.brush(Role::Surface);
        rt->DrawLine({badge.left + 4, badge.top + 8.5f}, {badge.left + 7, badge.top + 11.5f}, ink, 2);
        rt->DrawLine({badge.left + 7, badge.top + 11.5f}, {badge.left + 12.5f, badge.top + 5}, ink, 2);
    } else
        stroke(c, r, edge(look), radius(), line());
}

void paint_button(Canvas& c, const Control& ctl, D2D1_RECT_F r, const Fonts& fonts, const Look& look) {
    fill(c, r, look.press ? Role::Border : Role::SurfaceRaised, radius());
    stroke(c, r, edge(look), radius(), line());
    auto label = inflate(r, -4);
    text(c, ctl.text, fonts.body, label, look.enabled ? Role::Ink : Role::InkMuted, DWRITE_TEXT_ALIGNMENT_CENTER);
}

// A disclosure row: a chevron (right when closed, down when open) and the text after it.
void paint_expander(Canvas& c, const Control& ctl, D2D1_RECT_F r, const Fonts& fonts, const Look& look) {
    if (look.hover || look.press) fill(c, r, Role::SurfaceRaised, radius());
    const D2D1_POINT_2F at{r.left + 12, (r.top + r.bottom) / 2};
    const Role mark = look.enabled ? Role::InkMuted : Role::Border;
    if (pixel::active()) {
        pixel::draw_chevron(*c.target(), c.brush(mark),
                            ctl.value ? burndot::PixelChevron::Down : burndot::PixelChevron::Right, at);
    } else if (ctl.value) {
        chevron_down(c, at, mark);
    } else {
        auto* brush = c.brush(mark);
        const float w = 1.5f * (theme::high_contrast() ? 1.4f : 1.f);
        c.target()->DrawLine({at.x - 2, at.y - 4}, {at.x + 2, at.y}, brush, w);
        c.target()->DrawLine({at.x + 2, at.y}, {at.x - 2, at.y + 4}, brush, w);
    }
    auto label = r;
    label.left += 26;
    label.right -= 4;
    text(c, ctl.text, fonts.body, label, look.enabled ? Role::Ink : Role::InkMuted);
}

void paint_header(Canvas& c, const Control& ctl, D2D1_RECT_F r, const Fonts& fonts) {
    auto label = r;
    label.bottom -= 2;
    text(c, ctl.text, fonts.strong, label, Role::Ink);
    if (pixel::active())
        pixel::hairline(*c.target(), c.brush(Role::Border), r.left, r.right, r.bottom - 1);
    else
        c.target()->FillRectangle({r.left, r.bottom - 1, r.right, r.bottom}, c.brush(Role::Border));
}

void paint_focus(Canvas& c, D2D1_RECT_F r) {
    const auto ring = inflate(r, kRingGap);
    stroke(c, ring, Role::Focus, radius() + kRingGap, kRingWidth);
}
}  // namespace

void Page::paint(ID2D1RenderTarget& rt, const Fonts& fonts, PixelText* pixel_text, bool chinese) const {
    Canvas c(&rt, pixel::active() ? pixel_text : nullptr, chinese);
    const auto draw = [&](const Control& ctl) {
        const DipRect at = on_page(ctl);
        const auto r = rf(at);
        const Look look{hover_ == ctl.id, press_ == ctl.id, focus_ == ctl.id, ctl.enabled};
        switch (ctl.kind) {
            case KitKind::Toggle:
                paint_toggle(c, ctl, r, fonts, look);
                break;
            case KitKind::Segmented:
                paint_segmented(c, ctl, at, fonts, look);
                break;
            case KitKind::MenuButton:
                paint_menu_button(c, ctl, r, fonts, look);
                break;
            case KitKind::Slider:
                paint_slider(c, ctl, at, fonts, look);
                break;
            case KitKind::NavItem:
                paint_nav_item(c, ctl, r, fonts, look);
                break;
            case KitKind::Tile:
                paint_tile(c, ctl, r, fonts, look);
                break;
            case KitKind::Button:
                paint_button(c, ctl, r, fonts, look);
                break;
            case KitKind::Expander:
                paint_expander(c, ctl, r, fonts, look);
                break;
            case KitKind::Header:
                paint_header(c, ctl, r, fonts);
                break;
        }
        if (look.focus) paint_focus(c, r);
    };
    const auto caption = [&](const Caption& cap) {
        DipRect at = cap.rect;
        if (cap.scrolls) at.y -= scroll.offset;
        text(c, cap.text, fonts.body, rf(at), cap.error ? Role::Error : cap.muted ? Role::InkMuted : cap.role,
             cap.right ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    };
    // The scrolling part, clipped to the viewport (with room for focus rings at the sides).
    rt.PushAxisAlignedClip(rf(viewport), D2D1_ANTIALIAS_MODE_ALIASED);
    for (const auto& cap : captions)
        if (cap.scrolls) caption(cap);
    for (const auto& ctl : controls)
        if (ctl.scrolls && visible(ctl)) draw(ctl);
    rt.PopAxisAlignedClip();
    for (const auto& cap : captions)
        if (!cap.scrolls) caption(cap);
    for (const auto& ctl : controls)
        if (!ctl.scrolls) draw(ctl);
    // The scroll bar: a thumb on a faint track, only when the page scrolls.
    const DipRect bar = scroll_bar();
    if (bar.w) {
        const auto track = rf(bar);
        const float corner = kScrollBarWidth / 2.f;
        const bool active = hover_ == kScrollBarId || press_ == kScrollBarId;
        if (active) fill(c, track, Role::SurfaceRaised, corner);
        const float top = track.top + static_cast<float>(scroll.thumb_top(bar.h));
        const float length = static_cast<float>(scroll.thumb_length(bar.h));
        fill(c, {track.left + 1, top, track.right - 1, top + length}, active ? Role::Ink : Role::InkMuted, corner);
    }
}

// ---- Accessibility ----

std::vector<AccessItem> Page::access() const {
    std::vector<AccessItem> items;
    for (const auto& ctl : controls) {
        AccessItem item;
        item.name = shown_name(ctl);
        switch (ctl.kind) {
            case KitKind::Toggle:
                item.role = ROLE_SYSTEM_CHECKBUTTON;
                if (ctl.value) item.state |= STATE_SYSTEM_CHECKED;
                break;
            case KitKind::Segmented:
                // One stop whose arrows change the choice, as a closed combo box does.
                item.role = ROLE_SYSTEM_COMBOBOX;
                item.value = option(ctl, ctl.value);
                break;
            case KitKind::MenuButton:
                item.role = ROLE_SYSTEM_BUTTONMENU;
                item.value = option(ctl, ctl.value);
                item.state |= STATE_SYSTEM_HASPOPUP | STATE_SYSTEM_COLLAPSED;
                break;
            case KitKind::Slider:
                item.role = ROLE_SYSTEM_SLIDER;
                item.value = ctl.value_text.empty() ? std::to_wstring(ctl.value) : ctl.value_text;
                break;
            case KitKind::NavItem:
                item.role = ROLE_SYSTEM_PAGETAB;
                if (ctl.value) item.state |= STATE_SYSTEM_SELECTED;
                break;
            case KitKind::Tile:
                item.role = ROLE_SYSTEM_RADIOBUTTON;
                if (ctl.value) item.state |= STATE_SYSTEM_CHECKED;
                if (!ctl.note.empty()) item.name += L", " + ctl.note;
                break;
            case KitKind::Button:
                item.role = ROLE_SYSTEM_PUSHBUTTON;
                break;
            case KitKind::Expander:
                item.role = ROLE_SYSTEM_OUTLINEBUTTON;
                item.state |= ctl.value ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
                break;
            case KitKind::Header:
                item.role = ROLE_SYSTEM_STATICTEXT;
                break;
        }
        if (!ctl.enabled) item.state |= STATE_SYSTEM_UNAVAILABLE;
        DipRect at = on_page(ctl);
        if (ctl.scrolls) {
            if (!visible(ctl)) item.state |= STATE_SYSTEM_OFFSCREEN;
            const int top = std::max(at.y, viewport.y), bottom = std::min(at.bottom(), viewport.bottom());
            at.y = top;
            at.h = std::max(0, bottom - top);
        }
        item.x = at.x;
        item.y = at.y;
        item.w = at.w;
        item.h = at.h;
        item.focused = ctl.id == focus_;
        items.push_back(std::move(item));
    }
    return items;
}

void publish(HWND hwnd, std::wstring window_name, const Page& page, bool focus_changed, int changed_id) {
    auto items = page.access();
    // access_publish places items relative to the window's outer edge; the page is in client DIPs.
    RECT window{};
    POINT origin{0, 0};
    if (GetWindowRect(hwnd, &window) && ClientToScreen(hwnd, &origin)) {
        const UINT dpi = window_dpi(hwnd);
        const int dx = static_cast<int>(std::lround(dips(origin.x - window.left, dpi)));
        const int dy = static_cast<int>(std::lround(dips(origin.y - window.top, dpi)));
        for (auto& item : items) {
            item.x += dx;
            item.y += dy;
        }
    }
    std::size_t focused = items.size(), changed = items.size();
    for (std::size_t i = 0; i < page.controls.size(); ++i) {
        if (page.controls[i].id == page.focus()) focused = i;
        if (changed_id && page.controls[i].id == changed_id) changed = i;
    }
    access_publish(hwnd, std::move(window_name), ROLE_SYSTEM_CLIENT, std::move(items));
    if (focus_changed && focused < page.controls.size() && GetFocus() == hwnd)
        access_notify(hwnd, EVENT_OBJECT_FOCUS, focused);
    if (changed < page.controls.size()) {
        const auto kind = page.controls[changed].kind;
        const bool state = kind == KitKind::Toggle || kind == KitKind::Tile || kind == KitKind::NavItem ||
                           kind == KitKind::Expander;
        access_notify(hwnd, state ? EVENT_OBJECT_STATECHANGE : EVENT_OBJECT_VALUECHANGE, changed);
    }
}

int show_menu(HWND hwnd, const Control& control, DipRect anchor) {
    if (control.options.empty()) return -1;
    HMENU menu = CreatePopupMenu();
    if (!menu) return -1;
    for (std::size_t i = 0; i < control.options.size(); ++i) {
        const UINT flags = MF_STRING | (static_cast<int>(i) == control.value ? MF_CHECKED : MF_UNCHECKED);
        AppendMenuW(menu, flags, static_cast<UINT_PTR>(i + 1), control.options[i].c_str());
    }
    const UINT dpi = window_dpi(hwnd);
    POINT top_left{pixels(anchor.x, dpi), pixels(anchor.y, dpi)};
    POINT bottom_right{pixels(anchor.right(), dpi), pixels(anchor.bottom(), dpi)};
    ClientToScreen(hwnd, &top_left);
    ClientToScreen(hwnd, &bottom_right);
    // The list opens under the button, or above it when there is no room below; it never covers the button.
    TPMPARAMS params{sizeof(params), {top_left.x, top_left.y, bottom_right.x, bottom_right.y}};
    const int chosen = static_cast<int>(TrackPopupMenuEx(
        menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_VERTICAL | TPM_LEFTBUTTON,
        top_left.x, bottom_right.y, hwnd, &params));
    DestroyMenu(menu);
    return chosen - 1;
}

}  // namespace ui::kit
