#pragma once

// Where the floating ball sits and how it moves: the spot it rests on, the
// half-hidden edge state, the slide animation, and the decisions behind the
// hide, dwell, and animation timers. No Win32 types. Each event is a pure
// function that returns the new state and the effects the window layer must
// perform (start or stop a timer, move the window, repaint, save the position).
// The window layer owns the timers, the window, and the work-area lookups; it
// passes in what it knows at the moment of the event.

#include "burndot/geometry.hpp"

namespace burndot {

inline constexpr int kBallHideDelayMs = 800;  // still and docked this long: slide half out of view
inline constexpr int kBallIdleMs = 4000;      // no pointer interaction this long: fade to the idle opacity
inline constexpr int kBallWakeMs = 5000;      // a new failure or Attention sign keeps the ball opaque this long
inline constexpr int kBallFadeMs = 160;       // length of the fade to the idle opacity
inline constexpr int kBallAnimStepMs = 16;    // period of the animation timer
inline constexpr int kBallAnimMs = 180;       // length of one slide

struct BallState {
    BallSpot spot;           // where the ball rests when fully shown
    bool hidden = false;     // the ball is parked half outside its docked edge
    bool animating = false;  // a slide is running
    bool anim_hide = false;  // the running (or last) slide ends half hidden
    bool idle = false;       // no pointer interaction for kBallIdleMs: drawn at the idle opacity
    int anim_elapsed = 0;    // milliseconds into the running slide
    int anim_x0 = 0;         // slide start
    int anim_y0 = 0;
    int anim_x1 = 0;  // slide end
    int anim_y1 = 0;
};

// Whether the ball shows its tucked face: it is half hidden, or sliding there. A slide back out
// shows the full face from its first frame.
inline bool ball_tucked(const BallState& state) { return state.hidden || (state.animating && state.anim_hide); }

// What the window layer knows when an event happens.
struct BallInput {
    bool hovering = false;     // the pointer is over the ball
    bool dragging = false;     // the ball is being dragged
    bool panel_open = false;   // the card is open
    bool dialog_open = false;  // the Settings or folder-choice dialog is open
    bool menu_open = false;    // the ball's or the tray's context menu is open
    bool animate = true;       // client-area animation is on; off jumps straight to the end
    int window_x = 0;          // where the ball window is now
    int window_y = 0;
};

enum class TimerOp { Keep, Start, Stop };

struct BallEffects {
    TimerOp hide_timer = TimerOp::Keep;   // kBallHideDelayMs, one shot
    TimerOp dwell_timer = TimerOp::Keep;  // kSnapDwellMs, one shot
    TimerOp anim_timer = TimerOp::Keep;   // kBallAnimStepMs, repeating
    TimerOp idle_timer = TimerOp::Keep;   // idle_ms, one shot
    int idle_ms = kBallIdleMs;            // the idle timer's length when it starts
    bool move = false;                    // move the ball window to (x, y)
    int x = 0;
    int y = 0;
    bool repaint = false;            // repaint the ball (opacity follows `hidden`, `idle`); with `move`, after it
    bool remember_position = false;  // save `state.spot` to the settings
};

struct BallStep {
    BallState state;
    BallEffects effects;
};

// The ball was created and shown, or something that blocked hiding went away
// (the pointer left, a dialog closed): start the hide countdown if hiding is
// allowed now, otherwise stop it.
BallStep ball_started(const BallState& state, const BallInput& input);
BallStep pointer_left(const BallState& state, const BallInput& input);

// The pointer moved onto the ball. A hidden ball, or one sliding toward hidden,
// slides back out; a shown ball does nothing.
BallStep pointer_entered(const BallState& state, const BallInput& input);

// The left button went down on the ball (a drag may follow). Stops every
// timer and the slide; a hidden ball jumps back to its spot without a repaint.
BallStep drag_started(const BallState& state, const BallInput& input);

// The button came up after a drag, or capture was lost. `plan` is
// plan_rest(work under the cursor, window, size, 0).
BallStep drag_ended(const BallState& state, const RestPlan& plan);

// The dwell timer fired. `plan` is plan_rest(work, window, size, kSnapDwellMs).
BallStep dwell_elapsed(const BallState& state, const BallInput& input, const RestPlan& plan);

// The hide timer fired. `hide_spot` is half_hide_ball(work, state.spot, size).
// Does nothing while a dialog or the context menu is open; closing it re-arms.
BallStep hide_elapsed(const BallState& state, const BallInput& input, const BallSpot& hide_spot);

// The idle timer fired: the ball fades unless the pointer is on it, it is dragged, or the card or a
// menu is open. Any of those ending re-arms the timer.
BallStep idle_elapsed(const BallState& state, const BallInput& input);

// The ball started showing a failure or the Attention sign: opaque now, then idle after kBallWakeMs.
BallStep alert_raised(const BallState& state, const BallInput& input);

// The animation timer fired `elapsed_ms` after the previous tick.
BallStep animation_tick(const BallState& state, const BallInput& input, int elapsed_ms);

// The ball must be fully visible: the card opens, or the tray shows the ball.
BallStep show_requested(const BallState& state, const BallInput& input);
BallStep panel_opened(const BallState& state, const BallInput& input);

// The card closed. `input.panel_open` is false.
BallStep panel_closed(const BallState& state, const BallInput& input);

// The Settings dialog or the context menu closed: re-arm the hide countdown
// unless the card is open.
BallStep dialog_closed(const BallState& state, const BallInput& input);

// "Reset position": slide to `home` (default_ball on the ball's monitor).
BallStep position_reset(const BallState& state, const BallInput& input, const BallSpot& home);

// The monitors, the work area, or the DPI changed. `spot` is the restored rest
// spot; `hide_spot` is half_hide_ball(work, spot, size) on the new layout.
BallStep layout_changed(const BallState& state, const BallSpot& spot, const BallSpot& hide_spot);

}  // namespace burndot
