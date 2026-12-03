#pragma once

// The pure part of the Settings control kit: what a key does to each kind of control, the slider's
// steps and geometry, how a segmented control splits its box, and the scroll area's arithmetic. No
// Win32 types, so the UI (ui/control_kit.*) and the tests share it. The mouse wheel is not an input
// here: in the kit it only ever scrolls, it never changes a value.

#include "burndot/panel_layout.hpp"

#include <cstdint>
#include <vector>

namespace burndot {

enum class KitKind : std::uint8_t {
    Toggle,      // on/off switch; value 0 or 1
    Segmented,   // 2-3 options side by side; value is the selected index
    MenuButton,  // shows the current choice and opens a popup list; value is the selected index
    Slider,      // whole numbers from min to max in steps; value is the number
    NavItem,     // one entry of the page navigation list; value 1 on the current page
    Tile,        // a preview tile in a group of tiles, chosen like a radio button; value 1 when chosen
    Button,      // plain push button
    Expander,    // shows or hides the rows under it; value 1 when open
    Header,      // section header; not focusable
};

// Whether keyboard focus can rest on a control of this kind.
inline constexpr bool kit_focusable(KitKind kind) { return kind != KitKind::Header; }

enum class KitKey : std::uint8_t { Left, Right, Up, Down, Home, End, PageUp, PageDown, Space, Enter };

// The range of a slider. `step` is at least 1; values lie on min + n * step, and max is always reachable.
struct KitRange {
    int min = 0;
    int max = 100;
    int step = 5;
};

// `value` clamped to the range and moved to the nearest step (halves up). max counts as a step even when
// max - min is not a multiple of step.
int kit_snap(KitRange range, int value);

enum class KitEffect : std::uint8_t {
    None,      // the key does nothing to this control
    Change,    // the control's value becomes `value`
    Activate,  // press the button, or choose the tile or page that has focus
    OpenMenu,  // open the menu button's popup list
    MoveFocus  // move focus `value` places within the control's group (-1, +1), or to its first
               // (kFirstInGroup) or last (kLastInGroup) member, and choose that member
};
inline constexpr int kFirstInGroup = -1000;
inline constexpr int kLastInGroup = 1000;

struct KitKeyResult {
    KitEffect effect = KitEffect::None;
    int value = 0;
    constexpr bool operator==(const KitKeyResult&) const = default;
};

// What `key` does to a focused control of `kind` whose value is `value`. `count` is the number of
// options of a segmented control; `range` is the slider's range. A result that would not change the
// value (an arrow at the end of a slider or of a segmented control) is None.
// - Toggle: Space and Enter flip it; Left sets off and Right sets on.
// - Segmented: Left/Up and Right/Down pick the neighbouring option (no wrap), Home/End the first and last.
// - MenuButton: Space, Enter, Down and Up open the list. It never changes the value from the keyboard
//   without the list, so a stray arrow key never picks a choice the person cannot see.
// - Slider: Left/Down and Right/Up move one step, PageDown/PageUp two steps, Home/End to min/max.
// - NavItem and Tile: arrows move to the neighbour in the group and choose it (as radio buttons and tab
//   lists do), Home/End to the first and last; Space and Enter choose the focused one.
// - Button: Space and Enter press it.
// - Expander: Space and Enter open or close it; Right opens and Left closes, as in a tree.
KitKeyResult kit_key(KitKind kind, int value, int count, KitRange range, KitKey key);

// ---- Slider geometry, in DIPs. The track runs from `left` to `left + width`. ----

// Where the knob's centre is for `value`.
float kit_slider_x(KitRange range, int value, float left, float width);

// The value for a pointer at `x`: the track position as a share of the range, snapped to a step.
int kit_slider_value(KitRange range, float x, float left, float width);

// The boxes of a segmented control's `count` options inside `box`: equal widths in whole DIPs that
// together fill the box exactly (the first `box.w % count` segments are one DIP wider). Empty for
// count < 1.
std::vector<DipRect> kit_segments(DipRect box, int count);

// The segment under `x`, or -1 outside the box.
int kit_segment_at(DipRect box, int count, int x);

// ---- The scroll area: one painted surface that moves its content by `offset` DIPs. ----

struct KitScroll {
    int viewport = 0;  // visible height
    int content = 0;   // full height of what scrolls
    int offset = 0;    // 0 .. maximum()
    int wheel_rest = 0;  // wheel input not yet turned into DIPs, in 1/120 DIP (touchpads send small deltas)

    int maximum() const { return content > viewport ? content - viewport : 0; }
    // Sets the sizes and keeps the offset in range.
    void measure(int viewport_height, int content_height);
    void scroll_by(int dips);
    // A WM_MOUSEWHEEL delta (120 per notch, positive away from the user): kWheelNotchDips per notch,
    // keeping the remainder of partial notches for the next call. Returns whether the offset moved.
    bool wheel(int delta);
    // Scrolls as little as possible to show [top, top + height); a box taller than the viewport shows its top.
    void reveal(int top, int height);
    // The knob of a scroll bar `track` DIPs long: its length (at least kMinThumbDips) and its top.
    int thumb_length(int track) const;
    int thumb_top(int track) const;
    // The offset for a thumb dragged so that its top is at `top` within the track.
    int offset_for_thumb(int track, int top) const;
};
inline constexpr int kWheelNotchDips = 48;
inline constexpr int kMinThumbDips = 16;

}  // namespace burndot
