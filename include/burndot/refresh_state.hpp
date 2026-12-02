#pragma once

// The refresh cycle of the floating ball and card: when a scan starts, when a
// finished scan is shown, and when a request waits for the running scan. No Win32
// types and no threads. Each event is a pure function that returns the new state
// and the effects the window layer must perform (start the worker, repaint,
// start the queued refresh). The window layer owns the worker thread, the
// snapshot data, and the painting.

namespace burndot {

struct RefreshState {
    bool loading = false;      // a scan is running
    bool queued = false;       // a refresh was requested while loading; run one more when it ends
    bool failed = false;       // the last finished scan or its summary reported an error
    bool partial = false;      // the shown snapshot covers only recent logs and more is coming
    bool have_update = false;  // at least one scan finished without an error
    bool scan_failed = false;  // the last snapshot's scan failed
    bool closing = false;      // the program is shutting down; nothing starts any more
    int generation = 0;        // id of the newest started scan; older snapshots are stale
};

struct RefreshEffects {
    bool start_worker = false;     // start a scan with generation `state.generation`
    bool repaint = false;          // repaint the ball, the card, and the open details
    bool accept_snapshot = false;  // the snapshot is current; take its warnings (and maybe its numbers)
    bool replace_numbers = false;  // take the snapshot's summary and stats; otherwise keep the shown ones
    bool mark_updated = false;     // a good scan finished: record the update time
    bool start_queued = false;     // request the refresh that waited for this scan
};

struct RefreshStep {
    RefreshState state;
    RefreshEffects effects;
};

// What the window layer knows about an arrived snapshot.
struct SnapshotArrival {
    int generation = 0;
    bool done = false;                 // the scan finished (the final snapshot of its generation)
    bool recent = false;               // the snapshot covers the recent logs
    bool scan_failed = false;          // the scan itself failed
    bool summary_error = false;        // the snapshot's summary carries an error
    bool shown_summary_error = false;  // the summary shown now (before this snapshot) carries an error
};

// The user, a timer, or a settings change asks for fresh numbers. `has_window` is
// false before the ball window exists; nothing starts then.
RefreshStep refresh_requested(const RefreshState& state, bool has_window);

// The worker posted a snapshot.
RefreshStep snapshot_arrived(const RefreshState& state, const SnapshotArrival& arrival);

// The worker thread could not be created.
RefreshStep worker_start_failed(const RefreshState& state);

// The ball window is being destroyed or the message loop ended.
RefreshStep closing(const RefreshState& state);

}  // namespace burndot
