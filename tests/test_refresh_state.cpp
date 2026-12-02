#include "test_runner.hpp"

#include "burndot/refresh_state.hpp"

namespace {

using burndot::RefreshState;
using burndot::RefreshStep;
using burndot::SnapshotArrival;

// The final snapshot of the scan with `generation`, as the worker posts it.
SnapshotArrival final_snapshot(int generation) {
    SnapshotArrival arrival;
    arrival.generation = generation;
    arrival.done = true;
    arrival.recent = true;
    return arrival;
}

bool no_effects(const RefreshStep& step) {
    const auto& e = step.effects;
    return !e.start_worker && !e.repaint && !e.accept_snapshot && !e.replace_numbers && !e.mark_updated &&
           !e.start_queued;
}

// Idle after one good scan.
RefreshState after_good_scan() {
    auto state = burndot::refresh_requested(RefreshState{}, true).state;
    return burndot::snapshot_arrived(state, final_snapshot(state.generation)).state;
}

}  // namespace

TEST(refresh_request_when_idle_starts_a_new_generation) {
    const auto step = burndot::refresh_requested(RefreshState{}, true);
    CHECK(step.effects.start_worker);
    CHECK(step.effects.repaint);
    CHECK(!step.effects.start_queued);
    CHECK(step.state.loading);
    CHECK(!step.state.queued);
    CHECK_EQ(step.state.generation, 1);
}

TEST(refresh_request_clears_the_previous_failure) {
    RefreshState state;
    state.failed = true;
    state.scan_failed = true;
    const auto step = burndot::refresh_requested(state, true);
    CHECK(step.effects.start_worker);
    CHECK(!step.state.failed);
    CHECK(step.state.scan_failed);  // the shown snapshot still failed until a new one arrives
}

TEST(refresh_request_without_a_window_does_nothing) {
    const auto step = burndot::refresh_requested(RefreshState{}, false);
    CHECK(no_effects(step));
    CHECK(!step.state.loading);
    CHECK_EQ(step.state.generation, 0);
}

TEST(refresh_requests_while_loading_queue_exactly_one_more) {
    auto state = burndot::refresh_requested(RefreshState{}, true).state;
    const int running = state.generation;
    for (int i = 0; i < 3; ++i) {
        const auto step = burndot::refresh_requested(state, true);
        CHECK(no_effects(step));
        state = step.state;
    }
    CHECK(state.queued);
    CHECK(state.loading);
    CHECK_EQ(state.generation, running);

    // The running scan ends: exactly one queued refresh starts.
    const auto done = burndot::snapshot_arrived(state, final_snapshot(running));
    CHECK(done.effects.start_queued);
    CHECK(!done.state.queued);
    CHECK(!done.state.loading);
    const auto next = burndot::refresh_requested(done.state, true);
    CHECK(next.effects.start_worker);
    CHECK_EQ(next.state.generation, running + 1);

    // The queued scan ends with nothing more queued.
    const auto last = burndot::snapshot_arrived(next.state, final_snapshot(next.state.generation));
    CHECK(!last.effects.start_queued);
    CHECK(!last.state.loading);
}

TEST(good_final_snapshot_is_shown_and_marks_an_update) {
    const auto started = burndot::refresh_requested(RefreshState{}, true).state;
    const auto step = burndot::snapshot_arrived(started, final_snapshot(started.generation));
    CHECK(step.effects.accept_snapshot);
    CHECK(step.effects.replace_numbers);
    CHECK(step.effects.mark_updated);
    CHECK(step.effects.repaint);
    CHECK(!step.effects.start_queued);
    CHECK(!step.state.loading);
    CHECK(step.state.have_update);
    CHECK(!step.state.failed);
    CHECK(!step.state.scan_failed);
    CHECK(!step.state.partial);
}

TEST(stale_generation_is_dropped) {
    auto state = after_good_scan();
    state = burndot::refresh_requested(state, true).state;
    const RefreshState before = state;
    auto stale = final_snapshot(state.generation - 1);
    stale.scan_failed = true;
    const auto step = burndot::snapshot_arrived(state, stale);
    CHECK(no_effects(step));
    CHECK(step.state.loading);
    CHECK_EQ(step.state.generation, before.generation);
    CHECK(!step.state.scan_failed);
    CHECK(!step.state.failed);
}

TEST(failed_final_scan_keeps_previous_numbers_after_a_good_update) {
    auto state = burndot::refresh_requested(after_good_scan(), true).state;
    auto arrival = final_snapshot(state.generation);
    arrival.scan_failed = true;
    const auto step = burndot::snapshot_arrived(state, arrival);
    CHECK(step.effects.accept_snapshot);  // warnings still come from the new scan
    CHECK(!step.effects.replace_numbers);
    CHECK(!step.effects.mark_updated);
    CHECK(step.effects.repaint);
    CHECK(step.state.scan_failed);
    CHECK(step.state.failed);
    CHECK(step.state.have_update);
    CHECK(!step.state.loading);
}

TEST(failed_final_scan_without_a_good_update_replaces_numbers) {
    const auto started = burndot::refresh_requested(RefreshState{}, true).state;
    auto arrival = final_snapshot(started.generation);
    arrival.scan_failed = true;
    const auto step = burndot::snapshot_arrived(started, arrival);
    CHECK(step.effects.replace_numbers);
    CHECK(!step.effects.mark_updated);
    CHECK(step.state.failed);
    CHECK(step.state.scan_failed);
    CHECK(!step.state.have_update);
    CHECK(!step.state.loading);
}

TEST(kept_numbers_carry_their_own_summary_error) {
    auto state = burndot::refresh_requested(after_good_scan(), true).state;
    auto arrival = final_snapshot(state.generation);
    arrival.scan_failed = true;
    arrival.shown_summary_error = true;
    CHECK(burndot::snapshot_arrived(state, arrival).state.failed);
    // When the numbers are replaced, the old summary's error no longer counts.
    RefreshState fresh = burndot::refresh_requested(RefreshState{}, true).state;
    auto good = final_snapshot(fresh.generation);
    good.shown_summary_error = true;
    CHECK(!burndot::snapshot_arrived(fresh, good).state.failed);
}

TEST(summary_error_fails_without_an_update) {
    const auto started = burndot::refresh_requested(RefreshState{}, true).state;
    auto arrival = final_snapshot(started.generation);
    arrival.summary_error = true;
    const auto step = burndot::snapshot_arrived(started, arrival);
    CHECK(step.effects.replace_numbers);
    CHECK(!step.effects.mark_updated);
    CHECK(step.state.failed);
    CHECK(!step.state.scan_failed);
    CHECK(!step.state.have_update);
    CHECK(!step.state.loading);
}

TEST(recent_snapshot_before_done_is_partial_and_keeps_loading) {
    auto state = burndot::refresh_requested(RefreshState{}, true).state;
    state = burndot::refresh_requested(state, true).state;  // queue one
    SnapshotArrival arrival;
    arrival.generation = state.generation;
    arrival.recent = true;
    const auto step = burndot::snapshot_arrived(state, arrival);
    CHECK(step.effects.accept_snapshot);
    CHECK(step.effects.replace_numbers);
    CHECK(!step.effects.mark_updated);
    CHECK(!step.effects.start_queued);
    CHECK(step.state.partial);
    CHECK(step.state.loading);
    CHECK(step.state.queued);
}

TEST(worker_start_failure_stops_loading_and_fails) {
    auto state = burndot::refresh_requested(RefreshState{}, true).state;
    const auto step = burndot::worker_start_failed(state);
    CHECK(step.effects.repaint);
    CHECK(!step.effects.start_worker);
    CHECK(!step.state.loading);
    CHECK(step.state.failed);
    CHECK_EQ(step.state.generation, state.generation);
}

TEST(nothing_starts_after_closing) {
    auto state = burndot::refresh_requested(RefreshState{}, true).state;
    state = burndot::refresh_requested(state, true).state;  // queue one
    const auto closed = burndot::closing(state);
    CHECK(no_effects(closed));
    CHECK(closed.state.closing);

    // The running scan's snapshot is dropped and the queued refresh does not start.
    const auto arrived = burndot::snapshot_arrived(closed.state, final_snapshot(state.generation));
    CHECK(no_effects(arrived));
    CHECK(!arrived.effects.start_queued);

    // A new request does nothing either.
    const auto requested = burndot::refresh_requested(arrived.state, true);
    CHECK(no_effects(requested));
    CHECK_EQ(requested.state.generation, state.generation);
}

TEST(refresh_request_after_closing_while_idle_starts_nothing) {
    const auto closed = burndot::closing(after_good_scan()).state;
    const auto step = burndot::refresh_requested(closed, true);
    CHECK(no_effects(step));
    CHECK(!step.state.loading);
    CHECK(!step.state.queued);
    CHECK_EQ(step.state.generation, closed.generation);
}
