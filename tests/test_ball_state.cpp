#include "test_runner.hpp"

#include "burndot/ball_state.hpp"

namespace {

using burndot::BallInput;
using burndot::BallSpot;
using burndot::BallState;
using burndot::BallStep;
using burndot::RestAction;
using burndot::RestPlan;
using burndot::ScreenEdge;
using burndot::TimerOp;

constexpr burndot::WorkArea kWork{0, 0, 1920, 1040};
constexpr int kSize = 64;

// Docked on the right edge, fully shown, not moving.
BallState docked_right() {
    BallState state;
    state.spot = burndot::dock_to(kWork, 1800, 400, kSize, ScreenEdge::Right);
    return state;
}

BallSpot hide_spot(const BallState& state) { return burndot::half_hide_ball(kWork, state.spot, kSize); }

// Idle pointer away from the ball, window at the rest spot, animation on.
BallInput idle_at(const BallState& state) {
    BallInput input;
    input.window_x = state.spot.x;
    input.window_y = state.spot.y;
    return input;
}

bool no_effects(const BallStep& step) {
    const auto& e = step.effects;
    return e.hide_timer == TimerOp::Keep && e.dwell_timer == TimerOp::Keep && e.anim_timer == TimerOp::Keep &&
           !e.move && !e.repaint && !e.remember_position;
}

// Run the animation timer until the slide ends. Returns the final step.
BallStep run_slide(BallState state, const BallInput& input) {
    BallStep step{state, {}};
    for (int i = 0; i < 100 && step.state.animating; ++i)
        step = burndot::animation_tick(step.state, input, burndot::kBallAnimStepMs);
    return step;
}

// Docked and half hidden after a finished hide slide.
BallState hidden_right() {
    const BallState shown = docked_right();
    const auto start = burndot::hide_elapsed(shown, idle_at(shown), hide_spot(shown));
    return run_slide(start.state, idle_at(shown)).state;
}

}  // namespace

// --- arming the hide timer ---

TEST(ball_start_arms_the_hide_timer_when_docked_and_idle) {
    const auto state = docked_right();
    const auto step = burndot::ball_started(state, idle_at(state));
    CHECK(step.effects.hide_timer == TimerOp::Start);
    CHECK(!step.effects.move);
    CHECK(!step.effects.repaint);
}

TEST(ball_start_stops_the_hide_timer_when_not_docked) {
    BallState state;
    state.spot = burndot::clamp_ball(kWork, 800, 400, kSize);
    const auto step = burndot::ball_started(state, idle_at(state));
    CHECK(step.effects.hide_timer == TimerOp::Stop);
}

TEST(pointer_left_arms_the_hide_timer) {
    const auto state = docked_right();
    CHECK(burndot::pointer_left(state, idle_at(state)).effects.hide_timer == TimerOp::Start);
}

TEST(no_hide_timer_while_hovering_dragging_panel_dialog_or_menu) {
    const auto state = docked_right();
    for (int blocker = 0; blocker < 5; ++blocker) {
        auto input = idle_at(state);
        input.hovering = blocker == 0;
        input.dragging = blocker == 1;
        input.panel_open = blocker == 2;
        input.dialog_open = blocker == 3;
        input.menu_open = blocker == 4;
        CHECK(burndot::pointer_left(state, input).effects.hide_timer == TimerOp::Stop);
    }
}

TEST(no_hide_timer_while_a_slide_runs) {
    auto state = docked_right();
    state.animating = true;
    CHECK(burndot::pointer_left(state, idle_at(state)).effects.hide_timer == TimerOp::Stop);
}

TEST(hide_timer_is_armed_even_when_already_hidden) {
    // Kept as is: the timer starts, and hide_elapsed then does nothing.
    const auto state = hidden_right();
    const auto step = burndot::pointer_left(state, idle_at(state));
    CHECK(step.effects.hide_timer == TimerOp::Start);
    const auto fired = burndot::hide_elapsed(state, idle_at(state), hide_spot(state));
    CHECK(fired.effects.hide_timer == TimerOp::Stop);
    CHECK(fired.effects.anim_timer == TimerOp::Keep);
    CHECK(!fired.effects.move);
}

// --- hide timer firing ---

TEST(hide_elapsed_starts_a_hide_slide_from_the_window_position) {
    const auto state = docked_right();
    const auto target = hide_spot(state);
    const auto step = burndot::hide_elapsed(state, idle_at(state), target);
    CHECK(step.effects.hide_timer == TimerOp::Stop);
    CHECK(step.effects.anim_timer == TimerOp::Start);
    CHECK(!step.effects.move);
    CHECK(step.state.animating);
    CHECK(step.state.anim_hide);
    CHECK(!step.state.hidden);  // hidden only once the slide ends
    CHECK_EQ(step.state.anim_elapsed, 0);
    CHECK_EQ(step.state.anim_x0, state.spot.x);
    CHECK_EQ(step.state.anim_y0, state.spot.y);
    CHECK_EQ(step.state.anim_x1, target.x);
    CHECK_EQ(step.state.anim_y1, target.y);
}

TEST(hide_elapsed_does_nothing_while_hovering_dragging_or_panel_open) {
    const auto state = docked_right();
    for (int blocker = 0; blocker < 3; ++blocker) {
        auto input = idle_at(state);
        input.hovering = blocker == 0;
        input.dragging = blocker == 1;
        input.panel_open = blocker == 2;
        const auto step = burndot::hide_elapsed(state, input, hide_spot(state));
        CHECK(step.effects.hide_timer == TimerOp::Stop);
        CHECK(step.effects.anim_timer == TimerOp::Keep);
        CHECK(!step.effects.move);
        CHECK(!step.state.animating);
        CHECK(!step.state.hidden);
    }
}

TEST(hide_elapsed_does_nothing_when_not_docked) {
    BallState state;
    state.spot = burndot::clamp_ball(kWork, 800, 400, kSize);
    const auto step = burndot::hide_elapsed(state, idle_at(state), hide_spot(state));
    CHECK(!step.state.animating);
    CHECK(step.effects.anim_timer == TimerOp::Keep);
}

TEST(hide_elapsed_does_nothing_while_a_dialog_or_the_menu_is_open) {
    // A timer armed before the dialog or menu opened must not hide the ball under it.
    const auto state = docked_right();
    for (int blocker = 0; blocker < 2; ++blocker) {
        auto input = idle_at(state);
        input.dialog_open = blocker == 0;
        input.menu_open = blocker == 1;
        const auto step = burndot::hide_elapsed(state, input, hide_spot(state));
        CHECK(!step.state.animating);
        CHECK(!step.state.hidden);
        CHECK(step.effects.hide_timer == TimerOp::Stop);
        CHECK(step.effects.anim_timer == TimerOp::Keep);
        CHECK(!step.effects.move);
    }
}

TEST(hide_without_animation_jumps_and_does_not_save) {
    const auto state = docked_right();
    auto input = idle_at(state);
    input.animate = false;
    const auto target = hide_spot(state);
    const auto step = burndot::hide_elapsed(state, input, target);
    CHECK(step.state.hidden);
    CHECK(!step.state.animating);
    CHECK(step.effects.anim_timer == TimerOp::Keep);
    CHECK(step.effects.move);
    CHECK(step.effects.repaint);
    CHECK_EQ(step.effects.x, target.x);
    CHECK_EQ(step.effects.y, target.y);
    CHECK(!step.effects.remember_position);
}

// --- animation ticks ---

TEST(animation_ticks_ease_toward_the_target) {
    const auto state = docked_right();
    const auto target = hide_spot(state);
    auto step = burndot::hide_elapsed(state, idle_at(state), target);
    step = burndot::animation_tick(step.state, idle_at(state), burndot::kBallAnimStepMs);
    CHECK(step.state.animating);
    CHECK_EQ(step.state.anim_elapsed, burndot::kBallAnimStepMs);
    CHECK(step.effects.move);
    CHECK(step.effects.repaint);
    CHECK(step.effects.anim_timer == TimerOp::Keep);
    CHECK_EQ(step.effects.x,
             burndot::ease_position(state.spot.x, target.x, burndot::kBallAnimStepMs, burndot::kBallAnimMs));
    CHECK(step.effects.x > state.spot.x);
    CHECK(step.effects.x < target.x);
    CHECK_EQ(step.effects.y, state.spot.y);
}

TEST(hide_slide_ends_exactly_on_the_target_and_hides) {
    const auto state = docked_right();
    const auto target = hide_spot(state);
    const auto start = burndot::hide_elapsed(state, idle_at(state), target);
    int ticks = 0;
    BallStep step = start;
    while (step.state.animating) {
        step = burndot::animation_tick(step.state, idle_at(state), burndot::kBallAnimStepMs);
        ++ticks;
    }
    CHECK_EQ(ticks, (burndot::kBallAnimMs + burndot::kBallAnimStepMs - 1) / burndot::kBallAnimStepMs);
    CHECK(step.state.hidden);
    CHECK(step.effects.anim_timer == TimerOp::Stop);
    CHECK(step.effects.move);
    CHECK_EQ(step.effects.x, target.x);
    CHECK_EQ(step.effects.y, target.y);
    CHECK(!step.effects.remember_position);
    CHECK(step.effects.hide_timer == TimerOp::Keep);
}

TEST(the_tucked_face_shows_from_the_start_of_a_hide_slide_until_the_reveal) {
    const auto shown = docked_right();
    CHECK(!burndot::ball_tucked(shown));
    const auto sliding = burndot::hide_elapsed(shown, idle_at(shown), hide_spot(shown)).state;
    CHECK(burndot::ball_tucked(sliding));
    const auto hidden = run_slide(sliding, idle_at(shown)).state;
    CHECK(burndot::ball_tucked(hidden));
    // The reveal repaints at once, before its slide moves the window, and shows the full face.
    const auto reveal = burndot::pointer_entered(hidden, idle_at(hidden));
    CHECK(reveal.effects.repaint);
    CHECK(!burndot::ball_tucked(reveal.state));
    // A hover during the hide slide turns it round, with the full face.
    CHECK(!burndot::ball_tucked(burndot::pointer_entered(sliding, idle_at(shown)).state));
    // Without animation the ball jumps and is tucked at once.
    auto still = idle_at(shown);
    still.animate = false;
    CHECK(burndot::ball_tucked(burndot::hide_elapsed(shown, still, hide_spot(shown)).state));
}

TEST(show_slide_end_saves_the_position_and_rearms_hiding) {
    const auto hidden = hidden_right();
    const auto start = burndot::show_requested(hidden, idle_at(hidden));
    const auto end = run_slide(start.state, idle_at(hidden));
    CHECK(!end.state.hidden);
    CHECK(!end.state.animating);
    CHECK_EQ(end.effects.x, hidden.spot.x);
    CHECK_EQ(end.effects.y, hidden.spot.y);
    CHECK(end.effects.remember_position);
    CHECK(end.effects.hide_timer == TimerOp::Start);
}

TEST(show_slide_end_does_not_rearm_while_hovering) {
    const auto hidden = hidden_right();
    auto input = idle_at(hidden);
    input.hovering = true;
    const auto end = run_slide(burndot::pointer_entered(hidden, input).state, input);
    CHECK(end.effects.remember_position);
    CHECK(end.effects.hide_timer == TimerOp::Stop);
}

TEST(tick_after_the_end_does_nothing_but_stop_the_timer) {
    const auto state = hidden_right();
    const auto step = burndot::animation_tick(state, idle_at(state), burndot::kBallAnimStepMs);
    CHECK(step.effects.anim_timer == TimerOp::Stop);
    CHECK(!step.effects.move);
    CHECK(!step.effects.repaint);
    CHECK(!step.effects.remember_position);
    CHECK(step.effects.hide_timer == TimerOp::Keep);
    CHECK_EQ(step.state.anim_elapsed, state.anim_elapsed);
    CHECK(step.state.hidden);
}

TEST(a_long_tick_jumps_to_the_end) {
    const auto state = docked_right();
    const auto target = hide_spot(state);
    const auto start = burndot::hide_elapsed(state, idle_at(state), target);
    const auto step = burndot::animation_tick(start.state, idle_at(state), 1000);
    CHECK(!step.state.animating);
    CHECK(step.state.hidden);
    CHECK_EQ(step.effects.x, target.x);
}

// --- pointer enter ---

TEST(pointer_entering_a_hidden_ball_slides_it_out) {
    const auto hidden = hidden_right();
    auto input = idle_at(hidden);
    const auto parked = hide_spot(docked_right());
    input.window_x = parked.x;
    input.window_y = parked.y;
    input.hovering = true;
    const auto step = burndot::pointer_entered(hidden, input);
    CHECK(!step.state.hidden);
    CHECK(step.state.animating);
    CHECK(!step.state.anim_hide);
    CHECK_EQ(step.state.anim_x0, parked.x);
    CHECK_EQ(step.state.anim_x1, hidden.spot.x);
    CHECK_EQ(step.state.anim_y1, hidden.spot.y);
    CHECK(step.effects.hide_timer == TimerOp::Stop);
    CHECK(step.effects.anim_timer == TimerOp::Start);
    CHECK(step.effects.repaint);  // opaque at once
}

TEST(pointer_entering_a_shown_ball_does_nothing) {
    const auto state = docked_right();
    CHECK(no_effects(burndot::pointer_entered(state, idle_at(state))));
}

TEST(pointer_entering_during_a_hide_slide_reverses_it) {
    const auto state = docked_right();
    auto step = burndot::hide_elapsed(state, idle_at(state), hide_spot(state));
    step = burndot::animation_tick(step.state, idle_at(state), burndot::kBallAnimStepMs * 3);
    auto input = idle_at(state);
    input.hovering = true;
    input.window_x = step.effects.x;
    input.window_y = step.effects.y;
    const auto entered = burndot::pointer_entered(step.state, input);
    CHECK(entered.state.animating);
    CHECK(!entered.state.anim_hide);
    CHECK(!entered.state.hidden);
    CHECK_EQ(entered.state.anim_elapsed, 0);
    CHECK_EQ(entered.state.anim_x0, step.effects.x);
    CHECK_EQ(entered.state.anim_x1, state.spot.x);
    CHECK(entered.effects.hide_timer == TimerOp::Stop);
    CHECK(entered.effects.anim_timer == TimerOp::Start);
    // The ball ends fully shown under the pointer and does not re-arm hiding while hovered.
    const auto end = run_slide(entered.state, input);
    CHECK(!end.state.hidden);
    CHECK_EQ(end.effects.x, state.spot.x);
    CHECK_EQ(end.effects.y, state.spot.y);
    CHECK(end.effects.hide_timer == TimerOp::Stop);
}

TEST(pointer_entering_during_a_show_slide_does_not_restart_it) {
    const auto hidden = hidden_right();
    auto out = burndot::show_requested(hidden, idle_at(hidden));
    out = burndot::animation_tick(out.state, idle_at(hidden), burndot::kBallAnimStepMs);
    auto input = idle_at(hidden);
    input.hovering = true;
    const auto entered = burndot::pointer_entered(out.state, input);
    CHECK(no_effects(entered));
    CHECK_EQ(entered.state.anim_elapsed, out.state.anim_elapsed);
}

TEST(show_request_during_a_hide_slide_reverses_it) {
    const auto state = docked_right();
    auto step = burndot::hide_elapsed(state, idle_at(state), hide_spot(state));
    step = burndot::animation_tick(step.state, idle_at(state), burndot::kBallAnimStepMs * 3);
    auto input = idle_at(state);
    input.window_x = step.effects.x;
    input.window_y = step.effects.y;
    const auto shown = burndot::show_requested(step.state, input);
    CHECK(shown.state.animating);
    CHECK(!shown.state.anim_hide);
    CHECK_EQ(shown.state.anim_elapsed, 0);
    CHECK_EQ(shown.state.anim_x0, step.effects.x);
    CHECK_EQ(shown.state.anim_x1, state.spot.x);
    const auto end = run_slide(shown.state, input);
    CHECK(!end.state.hidden);
    CHECK_EQ(end.effects.x, state.spot.x);
}

// --- show requests and the panel ---

TEST(show_request_on_a_shown_ball_only_repaints) {
    const auto state = docked_right();
    const auto step = burndot::show_requested(state, idle_at(state));
    CHECK(step.effects.repaint);
    CHECK(step.effects.hide_timer == TimerOp::Stop);
    CHECK(step.effects.anim_timer == TimerOp::Keep);
    CHECK(!step.effects.move);
    CHECK(!step.state.animating);
}

TEST(show_without_animation_jumps_saves_and_does_not_rearm) {
    // Kept as is: the animated path re-arms hiding when the slide ends; the instant path does not.
    const auto hidden = hidden_right();
    auto input = idle_at(hidden);
    input.animate = false;
    const auto step = burndot::show_requested(hidden, input);
    CHECK(!step.state.hidden);
    CHECK(!step.state.animating);
    CHECK(step.effects.move);
    CHECK_EQ(step.effects.x, hidden.spot.x);
    CHECK(step.effects.remember_position);
    CHECK(step.effects.hide_timer == TimerOp::Stop);
    CHECK(step.effects.anim_timer == TimerOp::Keep);
}

TEST(panel_open_while_half_hidden_slides_the_ball_out) {
    const auto hidden = hidden_right();
    auto input = idle_at(hidden);
    input.panel_open = true;
    const auto step = burndot::panel_opened(hidden, input);
    CHECK(!step.state.hidden);
    CHECK(step.state.animating);
    CHECK(step.effects.hide_timer == TimerOp::Stop);
    const auto end = run_slide(step.state, input);
    CHECK(end.effects.hide_timer == TimerOp::Stop);  // never hides while the card is open
}

TEST(panel_close_repaints_and_arms_hiding) {
    const auto state = docked_right();
    const auto step = burndot::panel_closed(state, idle_at(state));
    CHECK(step.effects.repaint);
    CHECK(step.effects.hide_timer == TimerOp::Start);
}

TEST(menu_close_rearms_the_hide_timer) {
    // The window layer reports a closed context menu through dialog_closed with menu_open false.
    const auto state = docked_right();
    auto open = idle_at(state);
    open.menu_open = true;
    CHECK(burndot::pointer_left(state, open).effects.hide_timer == TimerOp::Stop);
    const auto closed = burndot::dialog_closed(state, idle_at(state));
    CHECK(closed.effects.hide_timer == TimerOp::Start);
    const auto hidden = burndot::hide_elapsed(closed.state, idle_at(state), hide_spot(state));
    CHECK(hidden.state.animating);
    CHECK(hidden.state.anim_hide);
}

TEST(dialog_close_rearms_only_without_the_panel) {
    const auto state = docked_right();
    const auto closed = burndot::dialog_closed(state, idle_at(state));
    CHECK(closed.effects.repaint);
    CHECK(closed.effects.hide_timer == TimerOp::Start);
    auto input = idle_at(state);
    input.panel_open = true;
    const auto with_panel = burndot::dialog_closed(state, input);
    CHECK(with_panel.effects.repaint);
    CHECK(with_panel.effects.hide_timer == TimerOp::Keep);
}

// --- dragging ---

TEST(drag_start_stops_everything_and_unhides_without_repaint) {
    auto state = hidden_right();
    state.animating = true;
    state.anim_hide = true;
    const auto step = burndot::drag_started(state, idle_at(state));
    CHECK(step.effects.hide_timer == TimerOp::Stop);
    CHECK(step.effects.dwell_timer == TimerOp::Stop);
    CHECK(step.effects.anim_timer == TimerOp::Stop);
    CHECK(!step.state.animating);
    CHECK(!step.state.anim_hide);
    CHECK(!step.state.hidden);
    CHECK(step.effects.move);
    CHECK(!step.effects.repaint);
    CHECK_EQ(step.effects.x, state.spot.x);
    CHECK_EQ(step.effects.y, state.spot.y);
}

TEST(drag_start_on_a_shown_ball_does_not_move_it) {
    const auto state = docked_right();
    const auto step = burndot::drag_started(state, idle_at(state));
    CHECK(!step.effects.move);
    CHECK(step.effects.anim_timer == TimerOp::Stop);
}

TEST(drag_end_far_from_an_edge_stays_and_saves) {
    const auto state = docked_right();
    const auto plan = burndot::plan_rest(kWork, 800, 400, kSize, 0);
    CHECK(plan.action == RestAction::Stay);
    const auto step = burndot::drag_ended(state, plan);
    CHECK(!step.state.spot.docked);
    CHECK_EQ(step.state.spot.x, 800);
    CHECK(step.effects.move);
    CHECK(step.effects.repaint);
    CHECK_EQ(step.effects.x, 800);
    CHECK(step.effects.remember_position);
    CHECK(step.effects.dwell_timer == TimerOp::Stop);
    CHECK(step.effects.hide_timer == TimerOp::Stop);
}

TEST(drag_end_near_an_edge_waits_for_the_dwell) {
    const auto state = docked_right();
    const auto plan = burndot::plan_rest(kWork, 10, 400, kSize, 0);
    CHECK(plan.action == RestAction::Wait);
    const auto step = burndot::drag_ended(state, plan);
    CHECK(step.effects.dwell_timer == TimerOp::Start);
    CHECK(!step.effects.remember_position);
    CHECK_EQ(step.effects.x, 10);
    CHECK(!step.state.hidden);
}

TEST(dwell_end_near_an_edge_slides_onto_it) {
    BallState state;
    state.spot = burndot::plan_rest(kWork, 10, 400, kSize, 0).spot;
    auto input = idle_at(state);
    const auto plan = burndot::plan_rest(kWork, 10, 400, kSize, burndot::kSnapDwellMs);
    CHECK(plan.action == RestAction::Snap);
    const auto step = burndot::dwell_elapsed(state, input, plan);
    CHECK(step.effects.dwell_timer == TimerOp::Stop);
    CHECK(step.state.spot.docked);
    CHECK(step.state.spot.edge == ScreenEdge::Left);
    CHECK(step.state.animating);
    CHECK_EQ(step.state.anim_x0, 10);
    CHECK_EQ(step.state.anim_x1, 0);
    const auto end = run_slide(step.state, input);
    CHECK_EQ(end.effects.x, 0);
    CHECK(end.effects.remember_position);
    CHECK(end.effects.hide_timer == TimerOp::Start);
}

TEST(dwell_end_away_from_the_edge_stays_and_saves) {
    BallState state;
    const auto plan = burndot::plan_rest(kWork, 800, 400, kSize, burndot::kSnapDwellMs);
    const auto step = burndot::dwell_elapsed(state, idle_at(state), plan);
    CHECK(!step.state.animating);
    CHECK(step.effects.move);
    CHECK_EQ(step.effects.x, 800);
    CHECK(step.effects.remember_position);
}

TEST(dwell_end_while_dragging_does_nothing_else) {
    const auto state = docked_right();
    auto input = idle_at(state);
    input.dragging = true;
    const auto plan = burndot::plan_rest(kWork, 10, 400, kSize, burndot::kSnapDwellMs);
    const auto step = burndot::dwell_elapsed(state, input, plan);
    CHECK(step.effects.dwell_timer == TimerOp::Stop);
    CHECK(!step.effects.move);
    CHECK(!step.state.animating);
    CHECK_EQ(step.state.spot.x, state.spot.x);
}

// --- reset and layout changes ---

TEST(position_reset_slides_home_and_unhides) {
    const auto hidden = hidden_right();
    const auto home = burndot::default_ball(kWork, kSize);
    const auto step = burndot::position_reset(hidden, idle_at(hidden), home);
    CHECK(!step.state.hidden);
    CHECK(step.state.animating);
    CHECK_EQ(step.state.spot.y, home.y);
    CHECK_EQ(step.state.anim_y1, home.y);
    CHECK(step.effects.hide_timer == TimerOp::Stop);
    CHECK(step.effects.dwell_timer == TimerOp::Stop);
    CHECK(step.effects.anim_timer == TimerOp::Start);
}

TEST(layout_change_keeps_a_hidden_ball_hidden_on_the_new_spot) {
    const auto hidden = hidden_right();
    const burndot::WorkArea wide{0, 0, 2560, 1400};
    const auto spot = burndot::restore_ball(wide, 2496, 400, kSize);
    const auto parked = burndot::half_hide_ball(wide, spot, kSize);
    const auto step = burndot::layout_changed(hidden, spot, parked);
    CHECK(step.state.hidden);
    CHECK_EQ(step.state.spot.x, spot.x);
    CHECK(step.effects.move);
    CHECK(step.effects.repaint);
    CHECK_EQ(step.effects.x, parked.x);
    CHECK(step.effects.hide_timer == TimerOp::Keep);
    CHECK(!step.effects.remember_position);
}

TEST(layout_change_puts_a_shown_ball_on_its_spot) {
    const auto state = docked_right();
    const auto spot = burndot::restore_ball(kWork, 500, 300, kSize);
    const auto step = burndot::layout_changed(state, spot, burndot::half_hide_ball(kWork, spot, kSize));
    CHECK(!step.state.hidden);
    CHECK_EQ(step.effects.x, 500);
    CHECK_EQ(step.effects.y, 300);
}

TEST(layout_change_to_an_undocked_spot_shows_a_hidden_ball_but_keeps_the_flag) {
    // Kept as is: the ball is placed fully on screen, but `hidden` stays true until something shows it.
    const auto hidden = hidden_right();
    const auto spot = burndot::restore_ball(kWork, 500, 300, kSize);
    const auto step = burndot::layout_changed(hidden, spot, burndot::half_hide_ball(kWork, spot, kSize));
    CHECK(step.state.hidden);
    CHECK_EQ(step.effects.x, 500);
}

// --- idle fade ---

TEST(the_ball_tucks_sooner_and_fades_after_four_seconds) {
    CHECK_EQ(burndot::kBallHideDelayMs, 800);
    CHECK_EQ(burndot::kBallIdleMs, 4000);
}

TEST(start_and_pointer_left_arm_the_idle_timer_even_off_an_edge) {
    BallState state;
    state.spot = BallSpot{600, 300, ScreenEdge::Right, false};
    for (const auto& step :
         {burndot::ball_started(state, idle_at(state)), burndot::pointer_left(state, idle_at(state))}) {
        CHECK(step.effects.idle_timer == TimerOp::Start);
        CHECK_EQ(step.effects.idle_ms, burndot::kBallIdleMs);
    }
}

TEST(no_idle_timer_while_hovering_dragging_or_with_the_card_or_a_menu) {
    const BallState state = docked_right();
    BallInput input = idle_at(state);
    input.hovering = true;
    CHECK(burndot::pointer_left(state, input).effects.idle_timer == TimerOp::Stop);
    input = idle_at(state);
    input.dragging = true;
    CHECK(burndot::pointer_left(state, input).effects.idle_timer == TimerOp::Stop);
    input = idle_at(state);
    input.panel_open = true;
    CHECK(burndot::pointer_left(state, input).effects.idle_timer == TimerOp::Stop);
    input = idle_at(state);
    input.menu_open = true;
    CHECK(burndot::pointer_left(state, input).effects.idle_timer == TimerOp::Stop);
}

TEST(idle_elapsed_fades_a_resting_ball_once) {
    const BallState state = docked_right();
    const auto step = burndot::idle_elapsed(state, idle_at(state));
    CHECK(step.state.idle);
    CHECK(step.effects.repaint);
    CHECK(step.effects.idle_timer == TimerOp::Stop);
    CHECK(!step.effects.move);
    const auto again = burndot::idle_elapsed(step.state, idle_at(state));
    CHECK(!again.effects.repaint);
}

TEST(idle_elapsed_waits_while_the_ball_is_in_use) {
    const BallState state = docked_right();
    for (int which = 0; which < 4; ++which) {
        BallInput input = idle_at(state);
        if (which == 0) input.hovering = true;
        if (which == 1) input.dragging = true;
        if (which == 2) input.panel_open = true;
        if (which == 3) input.menu_open = true;
        const auto step = burndot::idle_elapsed(state, input);
        CHECK(!step.state.idle);
        CHECK(!step.effects.repaint);
    }
}

TEST(hover_press_and_the_card_wake_an_idle_ball_at_once) {
    BallState idle = docked_right();
    idle.idle = true;
    BallInput hovering = idle_at(idle);
    hovering.hovering = true;
    const auto entered = burndot::pointer_entered(idle, hovering);
    CHECK(!entered.state.idle);
    CHECK(entered.effects.repaint);
    CHECK(entered.effects.idle_timer == TimerOp::Stop);
    const auto pressed = burndot::drag_started(idle, hovering);
    CHECK(!pressed.state.idle);
    CHECK(pressed.effects.idle_timer == TimerOp::Stop);
    BallInput open = idle_at(idle);
    open.panel_open = true;
    const auto opened = burndot::panel_opened(idle, open);
    CHECK(!opened.state.idle);
    CHECK(opened.effects.idle_timer == TimerOp::Stop);
    // Closing the card starts the countdown again.
    const auto closed = burndot::panel_closed(opened.state, idle_at(idle));
    CHECK(closed.effects.idle_timer == TimerOp::Start);
}

TEST(an_alert_wakes_the_ball_for_five_seconds) {
    BallState idle = docked_right();
    idle.idle = true;
    const auto step = burndot::alert_raised(idle, idle_at(idle));
    CHECK(!step.state.idle);
    CHECK(step.effects.repaint);
    CHECK(step.effects.idle_timer == TimerOp::Start);
    CHECK_EQ(step.effects.idle_ms, burndot::kBallWakeMs);
}

TEST(a_drop_rearms_the_idle_timer) {
    const BallState state = docked_right();
    const RestPlan plan{RestAction::Stay, BallSpot{600, 300, ScreenEdge::Right, false}};
    CHECK(burndot::drag_ended(state, plan).effects.idle_timer == TimerOp::Start);
}
