#include "burndot/refresh_state.hpp"

namespace burndot {

RefreshStep refresh_requested(const RefreshState& state, bool has_window) {
    RefreshStep step{state, {}};
    if (!has_window || state.closing) return step;
    if (state.loading) {
        step.state.queued = true;
        return step;
    }
    ++step.state.generation;
    step.state.loading = true;
    step.state.failed = false;
    step.effects.start_worker = true;
    step.effects.repaint = true;
    return step;
}

RefreshStep snapshot_arrived(const RefreshState& state, const SnapshotArrival& arrival) {
    RefreshStep step{state, {}};
    if (arrival.generation != state.generation || state.closing) return step;
    // A failed final scan keeps the numbers of the last good one.
    const bool keep_numbers = arrival.scan_failed && state.have_update && arrival.done;
    const bool shown_error = keep_numbers ? arrival.shown_summary_error : arrival.summary_error;
    RefreshState& next = step.state;
    next.scan_failed = arrival.scan_failed;
    next.failed = arrival.scan_failed || arrival.summary_error || shown_error;
    next.partial = arrival.recent && !arrival.done;
    if (arrival.done) {
        next.loading = false;
        if (!arrival.scan_failed && !arrival.summary_error) {
            next.have_update = true;
            step.effects.mark_updated = true;
        }
    }
    step.effects.accept_snapshot = true;
    step.effects.replace_numbers = !keep_numbers;
    step.effects.repaint = true;
    if (!next.loading && next.queued && !next.closing) {
        next.queued = false;
        step.effects.start_queued = true;
    }
    return step;
}

RefreshStep worker_start_failed(const RefreshState& state) {
    RefreshStep step{state, {}};
    step.state.loading = false;
    step.state.failed = true;
    step.effects.repaint = true;
    return step;
}

RefreshStep closing(const RefreshState& state) {
    RefreshStep step{state, {}};
    step.state.closing = true;
    return step;
}

}  // namespace burndot
