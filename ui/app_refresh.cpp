// The refresh cycle: starts the scan worker and takes its snapshot on the UI thread.

#include "app.hpp"

namespace app {

void apply_snapshot() {
    Snapshot* snapshot = g.pending.exchange(nullptr, std::memory_order_acq_rel);
    if (!snapshot) return;
    burndot::SnapshotArrival arrival;
    arrival.generation = snapshot->generation;
    arrival.done = snapshot->done;
    arrival.scan_failed = snapshot->stats.failed;
    arrival.summary_error = !snapshot->summary.error.empty();
    arrival.shown_summary_error = !g.summary.error.empty();
    const auto step = burndot::snapshot_arrived(g.refresh, arrival);
    g.refresh = step.state;
    if (!step.effects.accept_snapshot) {
        delete snapshot;
        return;
    }
    if (step.effects.replace_numbers) {
        g.summary = std::move(snapshot->summary);
        g.stats = std::move(snapshot->stats);
        g.have_stats = !arrival.scan_failed;
    }
    g.warnings = std::move(snapshot->warnings);
    if (step.effects.mark_updated) g.updated_at = std::chrono::steady_clock::now();
    delete snapshot;
    if (step.effects.repaint) {
        paint_ball();
        if (g.panel_open) paint_panel();
        if (g.detail_edit && IsWindowVisible(g.detail)) fill_detail();
    }
    if (step.effects.start_queued) start_refresh();
}

burndot::LoadOptions make_load_options() {
    burndot::LoadOptions options;
    wchar_t profile[32768];
    DWORD length = GetEnvironmentVariableW(L"USERPROFILE", profile, 32768);
    if (length == 0 || length >= 32768) length = GetEnvironmentVariableW(L"HOME", profile, 32768);
    if (length > 0 && length < 32768) options.discover.home = profile;
    auto env = [](const wchar_t* name) {
        wchar_t buffer[32768];
        const DWORD n = GetEnvironmentVariableW(name, buffer, 32768);
        if (n == 0 || n >= 32768) return std::string();
        return narrow(std::wstring(buffer, n));
    };
    options.discover.claude_config_dir_env = env(L"CLAUDE_CONFIG_DIR");
    options.discover.codex_home_env = env(L"CODEX_HOME");
    options.discover.grok_home_env = env(L"GROK_HOME");
    options.discover.pi_session_dir_env = env(L"PI_CODING_AGENT_SESSION_DIR");
    options.discover.pi_agent_dir_env = env(L"PI_CODING_AGENT_DIR");
    options.discover.pi_agent_alias_env = env(L"PI_AGENT_DIR");
    options.discover.dsh_home_env = env(L"DSH_HOME");
    options.data_dir = g.data_dir;
    options.use_cache = !g.data_dir.empty();
    options.language = g.settings_data.language;
    const auto now =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    options.recent_cutoff_ms = now - 40LL * 24 * 60 * 60 * 1000;
    return options;
}

burndot::ReportOptions make_report_options() {
    burndot::ReportOptions options;
    burndot::cost_mode_from_name(g.settings_data.cost_mode, options.mode);
    options.timezone = g.settings_data.timezone.empty() ? "local" : g.settings_data.timezone;
    options.start_of_week = g.settings_data.start_of_week.empty() ? "monday" : g.settings_data.start_of_week;
    options.by_agent = true;
    options.language = g.settings_data.language;
    options.exclude_cn_holidays = g.settings_data.exclude_cn_holidays;
    return options;
}

void start_refresh() {
    const auto step = burndot::refresh_requested(g.refresh, g.ball != nullptr);
    if (!step.effects.start_worker) {
        g.refresh = step.state;
        return;
    }
    if (g.worker.joinable()) g.worker.join();
    g.refresh = step.state;
    g.live_generation.store(g.refresh.generation);
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        g.prog_done[i].store(0);
        g.prog_total[i].store(0);
    }
    if (step.effects.repaint) {
        paint_ball();
        if (g.panel_open) paint_panel();
        if (g.detail && IsWindowVisible(g.detail)) fill_detail();
    }
    const int generation = g.refresh.generation;
    HWND window = g.ball;
    auto load = make_load_options();
    // Quitting sets scan_stop; the scan then stops between files instead of finishing first.
    load.cancel = &g.scan_stop;
    auto report = make_report_options();
    const auto now =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    load.on_progress = [](const burndot::FileProgress& progress) {
        for (int i = 0; i < burndot::kSourceCount; ++i) {
            g.prog_done[i].store(progress.done_by_source[i]);
            g.prog_total[i].store(progress.total_by_source[i]);
        }
    };
    // Progress is live, but totals, diagnostics and warnings are one publication
    // from the finished load. A source-prefix scan is not a usable UI snapshot.
    try {
        g.worker = std::thread([load, report, now, generation, window]() mutable {
            burndot::LoadOutput loaded;
            try {
                loaded = burndot::load_usage(load);
            } catch (const std::exception& ex) {
                burndot::note_scan_exception(loaded.scan, loaded.warnings, ex.what());
            } catch (...) {
                burndot::note_scan_exception(loaded.scan, loaded.warnings,
                                                burndot::tr(report.language, "scanFailed"));
            }
            if (g.scan_stop.load() || generation != g.live_generation.load()) return;
            auto* snapshot = new Snapshot;
            snapshot->generation = generation;
            snapshot->done = true;
            snapshot->stats = loaded.scan;
            snapshot->warnings = loaded.warnings;
            snapshot->summary = burndot::summarize_current(loaded.records, loaded.prices, report, now);
            snapshot->failed = loaded.scan.failed || !snapshot->summary.error.empty();
            Snapshot* previous = g.pending.exchange(snapshot, std::memory_order_acq_rel);
            delete previous;
            PostMessageW(window, kMsgLoaded, 0, 0);
        });
    } catch (...) {
        const auto failed = burndot::worker_start_failed(g.refresh);
        g.refresh = failed.state;
        g.summary.error = burndot::tr(g.settings_data.language, "scanFailed");
        if (failed.effects.repaint) paint_ball();
    }
}

}  // namespace app
