#include "burndot/control_kit.hpp"

#include <algorithm>
#include <cmath>

namespace burndot {
namespace {
KitRange normal(KitRange range) {
    if (range.max < range.min) range.max = range.min;
    range.step = std::max(1, range.step);
    return range;
}
KitKeyResult change(int from, int to) { return to == from ? KitKeyResult{} : KitKeyResult{KitEffect::Change, to}; }
}  // namespace

int kit_snap(KitRange range, int value) {
    range = normal(range);
    value = std::clamp(value, range.min, range.max);
    const int steps = (value - range.min + range.step / 2) / range.step;
    return std::min(range.max, range.min + steps * range.step);
}

KitKeyResult kit_key(KitKind kind, int value, int count, KitRange range, KitKey key) {
    using K = KitKey;
    switch (kind) {
        case KitKind::Toggle: {
            const int on = value != 0 ? 1 : 0;
            if (key == K::Space || key == K::Enter) return {KitEffect::Change, 1 - on};
            if (key == K::Left) return change(on, 0);
            if (key == K::Right) return change(on, 1);
            return {};
        }
        case KitKind::Segmented: {
            if (count < 1) return {};
            const int at = std::clamp(value, 0, count - 1);
            switch (key) {
                case K::Left:
                case K::Up:
                    return change(value, std::max(0, at - 1));
                case K::Right:
                case K::Down:
                    return change(value, std::min(count - 1, at + 1));
                case K::Home:
                    return change(value, 0);
                case K::End:
                    return change(value, count - 1);
                default:
                    return {};
            }
        }
        case KitKind::MenuButton:
            if (key == K::Space || key == K::Enter || key == K::Down || key == K::Up) return {KitEffect::OpenMenu, 0};
            return {};
        case KitKind::Slider: {
            range = normal(range);
            const int at = kit_snap(range, value);
            int to = at;
            switch (key) {
                case K::Left:
                case K::Down:
                    to = at - range.step;
                    break;
                case K::Right:
                case K::Up:
                    to = at + range.step;
                    break;
                case K::PageDown:
                    to = at - 2 * range.step;
                    break;
                case K::PageUp:
                    to = at + 2 * range.step;
                    break;
                case K::Home:
                    to = range.min;
                    break;
                case K::End:
                    to = range.max;
                    break;
                default:
                    return {};
            }
            // Moving up from a value just under max reaches max, never a step past it.
            to = std::clamp(to, range.min, range.max);
            if (to != range.max) to = kit_snap(range, to);
            return change(value, to);
        }
        case KitKind::NavItem:
        case KitKind::Tile:
            switch (key) {
                case K::Left:
                case K::Up:
                    return {KitEffect::MoveFocus, -1};
                case K::Right:
                case K::Down:
                    return {KitEffect::MoveFocus, 1};
                case K::Home:
                    return {KitEffect::MoveFocus, kFirstInGroup};
                case K::End:
                    return {KitEffect::MoveFocus, kLastInGroup};
                case K::Space:
                case K::Enter:
                    return {KitEffect::Activate, 0};
                default:
                    return {};
            }
        case KitKind::Expander: {
            const int open = value != 0 ? 1 : 0;
            if (key == K::Space || key == K::Enter) return {KitEffect::Change, 1 - open};
            if (key == K::Right) return change(open, 1);
            if (key == K::Left) return change(open, 0);
            return {};
        }
        case KitKind::Button:
            if (key == K::Space || key == K::Enter) return {KitEffect::Activate, 0};
            return {};
        case KitKind::Header:
            return {};
    }
    return {};
}

float kit_slider_x(KitRange range, int value, float left, float width) {
    range = normal(range);
    if (range.max == range.min) return left;
    const float share = static_cast<float>(std::clamp(value, range.min, range.max) - range.min) /
                        static_cast<float>(range.max - range.min);
    return left + share * width;
}

int kit_slider_value(KitRange range, float x, float left, float width) {
    range = normal(range);
    if (width <= 0) return range.min;
    const float share = std::clamp((x - left) / width, 0.f, 1.f);
    const int raw = range.min + static_cast<int>(std::lround(share * static_cast<float>(range.max - range.min)));
    return kit_snap(range, raw);
}

std::vector<DipRect> kit_segments(DipRect box, int count) {
    std::vector<DipRect> out;
    if (count < 1) return out;
    const int base = box.w / count, extra = box.w % count;
    int x = box.x;
    for (int i = 0; i < count; ++i) {
        const int w = base + (i < extra ? 1 : 0);
        out.push_back({x, box.y, w, box.h});
        x += w;
    }
    return out;
}

int kit_segment_at(DipRect box, int count, int x) {
    if (x < box.x || x >= box.right()) return -1;
    const auto segments = kit_segments(box, count);
    for (int i = 0; i < static_cast<int>(segments.size()); ++i) {
        if (x < segments[static_cast<std::size_t>(i)].right()) return i;
    }
    return -1;
}

void KitScroll::measure(int viewport_height, int content_height) {
    viewport = std::max(0, viewport_height);
    content = std::max(0, content_height);
    scroll_by(0);
}

void KitScroll::scroll_by(int dips) { offset = std::clamp(offset + dips, 0, maximum()); }

bool KitScroll::wheel(int delta) {
    // A change of direction drops what was left of a partial notch the other way.
    if ((wheel_rest > 0 && delta < 0) || (wheel_rest < 0 && delta > 0)) wheel_rest = 0;
    // wheel_rest is kept in 1/120 DIP, so no part of a delta is lost to rounding.
    wheel_rest += delta * kWheelNotchDips;
    const int dips = wheel_rest / 120;
    if (dips == 0) return false;
    wheel_rest -= dips * 120;
    const int before = offset;
    scroll_by(-dips);
    return offset != before;
}

void KitScroll::reveal(int top, int height) {
    if (top < offset || height >= viewport)
        scroll_by(top - offset);
    else if (top + height > offset + viewport)
        scroll_by(top + height - offset - viewport);
}

int KitScroll::thumb_length(int track) const {
    if (track <= 0) return 0;
    if (content <= 0 || maximum() == 0) return track;
    const long long length = static_cast<long long>(track) * viewport / content;
    return std::clamp(static_cast<int>(length), std::min(kMinThumbDips, track), track);
}

int KitScroll::thumb_top(int track) const {
    const int travel = track - thumb_length(track);
    if (travel <= 0 || maximum() == 0) return 0;
    return static_cast<int>(std::lround(static_cast<double>(travel) * offset / maximum()));
}

int KitScroll::offset_for_thumb(int track, int top) const {
    const int travel = track - thumb_length(track);
    if (travel <= 0) return 0;
    const double share = std::clamp(static_cast<double>(top) / travel, 0.0, 1.0);
    return static_cast<int>(std::lround(share * maximum()));
}

}  // namespace burndot
