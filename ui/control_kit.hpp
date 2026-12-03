#pragma once
// The Settings control kit: owner-drawn controls painted from the skin's roles and metrics, in the
// smooth and the pixel style, on one Direct2D surface per window. A Page holds the controls of one
// window, routes the mouse and the keyboard to them, scrolls the part of the page that scrolls, paints
// everything, and describes the controls for screen readers (access_publish). Native windows stay only
// for typed text (edit box), popup lists (show_menu) and the folder picker, which the host creates.
//
// The rules the kit keeps:
// - The mouse wheel only scrolls. It never changes a control's value, whatever is under the pointer.
// - Every focusable control is reached with Tab and Shift+Tab, operated with the keys in
//   burndot::kit_key, and shows a focus ring in the Focus role.
// - High contrast draws with the system colours (theme::color) and 2 px lines.
// - The pixel style draws its text with the card's pixel fonts (PixelText), falling back to the system
//   font for a string they cannot draw.
//
// The kit decides nothing about Settings: the host lays the controls out, applies the events it gets
// back, and sets the new values on the controls.

#include "access.hpp"
#include "draw.hpp"
#include "burndot/control_kit.hpp"
#include "burndot/panel_layout.hpp"

#include <functional>
#include <string>
#include <vector>

namespace ui::kit {

using burndot::DipRect;
using burndot::KitKind;

struct Fonts {
    IDWriteTextFormat* body = nullptr;    // labels, values, captions
    IDWriteTextFormat* strong = nullptr;  // section headers, the current page
    IDWriteTextFormat* detail = nullptr;  // tile notes ("small" is a macro in the Windows headers)
};

struct Control {
    KitKind kind = KitKind::Button;
    int id = 0;        // the host's id, unique on the page, not 0
    DipRect rect;      // where the control is, in page DIPs (content DIPs when `scrolls`)
    std::wstring text;  // Toggle (left of the switch), Button, MenuButton (empty: the current option),
                        // NavItem, Tile, Expander and Header text
    std::wstring name;  // the accessible name; empty: `text`
    std::vector<std::wstring> options;  // Segmented and MenuButton choices
    int value = 0;      // see burndot::KitKind
    burndot::KitRange range;    // Slider
    std::wstring value_text;    // Slider: what the value reads as, e.g. "70 %"; also its accessible value
    std::wstring note;          // Tile: a second line under the text, e.g. why a skin does not load
    bool note_is_error = false;  // draw `note` in the Error role
    bool enabled = true;
    bool scrolls = true;  // inside the page's scroll area; false: fixed (navigation, the Close button)
    int group = 0;        // NavItem and Tile: arrows move among the controls with the same group
    // Tile: draws the preview into its box (DIPs, already clipped to the tile).
    std::function<void(ID2D1RenderTarget&, D2D1_RECT_F)> preview;
};

// A line of text that is not a control: a row's label or a hint under a control.
struct Caption {
    DipRect rect;
    std::wstring text;
    bool muted = false;
    bool scrolls = true;
    bool error = false;  // in the Error role, e.g. a time zone that was not accepted
    Role role = Role::Ink;  // the colour when neither muted nor error, e.g. Success for a healthy source
    bool right = false;     // aligned to the right edge of `rect`, e.g. a column label over toggles
};

// None: nothing changed. Redraw: only what the page shows changed (hover, focus, scrolling).
enum class EventType { None, Redraw, Changed, Activated, OpenMenu };
struct Event {
    EventType type = EventType::None;
    int id = 0;
    int value = 0;  // Changed: the new value. The kit has already stored it in the control.
};

class Page {
public:
    std::vector<Control> controls;
    std::vector<Caption> captions;
    DipRect viewport;  // where the scrolling part shows, in page DIPs; the scroll bar sits on its right edge
    burndot::KitScroll scroll;

    // Call after changing controls, captions or the viewport: measures the scroll area from the
    // controls and captions that scroll, keeps the offset in range, and drops hover/press/focus ids
    // that no longer exist.
    void relayout();

    Control* find(int id);
    const Control* find(int id) const;
    int focus() const { return focus_; }
    void set_focus(int id);  // also scrolls the control into view; 0 clears

    // Mouse, in page DIPs. While pressed() the host keeps the mouse captured, so that a slider or the
    // scroll bar follows a drag outside the window.
    int hit(float x, float y) const;
    Event pointer_move(float x, float y);
    Event pointer_leave();
    Event pointer_down(float x, float y);
    Event pointer_up(float x, float y);
    void cancel_press();  // the capture was lost
    bool pressed() const { return press_ != 0; }
    // The wheel scrolls the page and nothing else.
    Event wheel(int delta) { return {scroll.wheel(delta) ? EventType::Redraw : EventType::None}; }

    // Keyboard. tab() moves focus; key() acts on the focused control.
    void tab(bool backwards);
    Event key(burndot::KitKey key);

    // The value a menu chose (show_menu); returns Changed, or None when nothing changed.
    Event choose(int id, int index);

    // Where a control is on the page now (scrolled), for anchoring its popup list.
    DipRect on_page(const Control&) const;

    // `pixel_text`: the window's pixel text, used while the skin draws in the pixel style (null: system
    // fonts only); `chinese`: the interface language is Chinese.
    void paint(ID2D1RenderTarget&, const Fonts&, PixelText* pixel_text = nullptr, bool chinese = false) const;
    std::vector<AccessItem> access() const;

    // The scroll bar's box, or an empty rect when nothing scrolls.
    DipRect scroll_bar() const;

private:
    int hover_ = 0, press_ = 0, focus_ = 0;
    bool thumb_drag_ = false;
    int thumb_grab_ = 0;  // DIPs from the thumb's top to the pointer while dragging
    Event slide(Control&, float x);
    Event act(Control&, burndot::KitKeyResult);
    std::vector<int> focus_order() const;
    bool visible(const Control&) const;
};

// Publishes the page's controls for screen readers as the client of `hwnd`, and raises the events
// they listen to: focus moved (when `focus_changed`), and a value or state change of `changed_id`
// (0: none).
void publish(HWND hwnd, std::wstring window_name, const Page& page, bool focus_changed, int changed_id);

// Shows `control`'s options as a native popup list under `anchor` (page DIPs) in `hwnd`'s client area,
// with the current option checked. Returns the chosen index, or -1 when dismissed.
int show_menu(HWND hwnd, const Control& control, DipRect anchor);

inline constexpr int kScrollBarId = -1;  // the scroll bar's hover/press id; never a host id

}  // namespace ui::kit
