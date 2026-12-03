#include "burndot/ball_state.hpp"

namespace burndot {

namespace {

// Start the hide countdown when hiding is allowed, otherwise stop it. A hidden
// ball may still get the timer; hide_elapsed ignores it then.
void arm_hide(BallStep& step, const BallInput& input) {
    const BallState& s = step.state;
    const bool allowed = auto_hide_allowed(s.spot.docked, input.hovering, input.dragging, input.panel_open) &&
                         !input.dialog_open && !input.menu_open && !s.animating;
    step.effects.hide_timer = allowed ? TimerOp::Start : TimerOp::Stop;
}

// Start the idle countdown unless something keeps the ball opaque; otherwise stop it.
void arm_idle(BallStep& step, const BallInput& input, int ms = kBallIdleMs) {
    const bool busy = input.hovering || input.dragging || input.panel_open || input.menu_open;
    step.effects.idle_timer = busy ? TimerOp::Stop : TimerOp::Start;
    step.effects.idle_ms = ms;
}

// Back to full opacity at once, and no countdown until the interaction ends.
void wake(BallStep& step) {
    step.effects.idle_timer = TimerOp::Stop;
    if (!step.state.idle) return;
    step.state.idle = false;
    step.effects.repaint = true;
}

void move_to(BallStep& step, int x, int y) {
    step.effects.move = true;
    step.effects.x = x;
    step.effects.y = y;
    step.effects.repaint = true;
}

// Slide from where the window is now to (x, y). Without animation, jump there.
void animate_to(BallStep& step, const BallInput& input, int x, int y, bool hiding) {
    BallState& s = step.state;
    if (!input.animate) {
        s.animating = false;
        s.hidden = hiding;
        move_to(step, x, y);
        if (!hiding) step.effects.remember_position = true;
        return;
    }
    s.animating = true;
    s.anim_hide = hiding;
    s.anim_elapsed = 0;
    s.anim_x0 = input.window_x;
    s.anim_y0 = input.window_y;
    s.anim_x1 = x;
    s.anim_y1 = y;
    step.effects.anim_timer = TimerOp::Start;
}

void show_fully(BallStep& step, const BallInput& input) {
    BallState& s = step.state;
    step.effects.hide_timer = TimerOp::Stop;
    step.effects.repaint = true;
    if (!s.hidden && !s.anim_hide) return;
    s.hidden = false;
    animate_to(step, input, s.spot.x, s.spot.y, false);
}

}  // namespace

BallStep ball_started(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    arm_hide(step, input);
    arm_idle(step, input);
    return step;
}

BallStep pointer_left(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    arm_hide(step, input);
    arm_idle(step, input);
    return step;
}

BallStep pointer_entered(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    wake(step);
    // A hidden ball, or one still sliding toward hidden, slides back out from where it is now.
    if (state.hidden || (state.animating && state.anim_hide)) show_fully(step, input);
    return step;
}

BallStep drag_started(const BallState& state, const BallInput&) {
    BallStep step{state, {}};
    BallState& s = step.state;
    step.effects.hide_timer = TimerOp::Stop;
    step.effects.dwell_timer = TimerOp::Stop;
    step.effects.anim_timer = TimerOp::Stop;
    wake(step);
    s.animating = false;
    s.anim_hide = false;
    if (s.hidden) {
        s.hidden = false;
        step.effects.move = true;
        step.effects.x = s.spot.x;
        step.effects.y = s.spot.y;
    }
    return step;
}

BallStep drag_ended(const BallState& state, const RestPlan& plan) {
    BallStep step{state, {}};
    BallState& s = step.state;
    step.effects.dwell_timer = TimerOp::Stop;
    step.effects.hide_timer = TimerOp::Stop;
    // The pointer is usually still on the ball; idle_elapsed waits for it to leave.
    step.effects.idle_timer = TimerOp::Start;
    s.hidden = false;
    s.spot = plan.spot;
    move_to(step, plan.spot.x, plan.spot.y);
    if (plan.action == RestAction::Wait)
        step.effects.dwell_timer = TimerOp::Start;
    else
        step.effects.remember_position = true;
    return step;
}

BallStep dwell_elapsed(const BallState& state, const BallInput& input, const RestPlan& plan) {
    BallStep step{state, {}};
    step.effects.dwell_timer = TimerOp::Stop;
    if (input.dragging) return step;
    step.state.spot = plan.spot;
    if (plan.action == RestAction::Snap) {
        animate_to(step, input, plan.spot.x, plan.spot.y, false);
    } else {
        move_to(step, plan.spot.x, plan.spot.y);
        step.effects.remember_position = true;
    }
    return step;
}

BallStep hide_elapsed(const BallState& state, const BallInput& input, const BallSpot& hide_spot) {
    BallStep step{state, {}};
    step.effects.hide_timer = TimerOp::Stop;
    if (state.hidden || input.dialog_open || input.menu_open ||
        !auto_hide_allowed(state.spot.docked, input.hovering, input.dragging, input.panel_open))
        return step;
    animate_to(step, input, hide_spot.x, hide_spot.y, true);
    return step;
}

BallStep idle_elapsed(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    step.effects.idle_timer = TimerOp::Stop;
    if (state.idle || input.hovering || input.dragging || input.panel_open || input.menu_open) return step;
    step.state.idle = true;
    step.effects.repaint = true;
    return step;
}

BallStep alert_raised(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    wake(step);
    arm_idle(step, input, kBallWakeMs);
    return step;
}

BallStep animation_tick(const BallState& state, const BallInput& input, int elapsed_ms) {
    BallStep step{state, {}};
    BallState& s = step.state;
    if (!s.animating) {
        step.effects.anim_timer = TimerOp::Stop;
        return step;
    }
    s.anim_elapsed += elapsed_ms;
    if (s.anim_elapsed < kBallAnimMs) {
        move_to(step, ease_position(s.anim_x0, s.anim_x1, s.anim_elapsed, kBallAnimMs),
                ease_position(s.anim_y0, s.anim_y1, s.anim_elapsed, kBallAnimMs));
        return step;
    }
    step.effects.anim_timer = TimerOp::Stop;
    s.animating = false;
    s.hidden = s.anim_hide;
    move_to(step, s.anim_x1, s.anim_y1);
    if (!s.hidden) {
        step.effects.remember_position = true;
        arm_hide(step, input);
    }
    return step;
}

BallStep show_requested(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    show_fully(step, input);
    wake(step);
    // The tray can show the ball with the card closed; it fades again after a while.
    if (!input.panel_open) arm_idle(step, input);
    return step;
}

BallStep panel_opened(const BallState& state, const BallInput& input) { return show_requested(state, input); }

BallStep panel_closed(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    step.effects.repaint = true;
    arm_hide(step, input);
    arm_idle(step, input);
    return step;
}

BallStep dialog_closed(const BallState& state, const BallInput& input) {
    BallStep step{state, {}};
    step.effects.repaint = true;
    if (!input.panel_open) {
        arm_hide(step, input);
        arm_idle(step, input);
    }
    return step;
}

BallStep position_reset(const BallState& state, const BallInput& input, const BallSpot& home) {
    BallStep step{state, {}};
    BallState& s = step.state;
    s.spot = home;
    s.hidden = false;
    step.effects.hide_timer = TimerOp::Stop;
    step.effects.dwell_timer = TimerOp::Stop;
    wake(step);
    arm_idle(step, input);
    animate_to(step, input, home.x, home.y, false);
    return step;
}

BallStep layout_changed(const BallState& state, const BallSpot& spot, const BallSpot& hide_spot) {
    BallStep step{state, {}};
    step.state.spot = spot;
    const BallSpot& placed = state.hidden && spot.docked ? hide_spot : spot;
    move_to(step, placed.x, placed.y);
    return step;
}

}  // namespace burndot
