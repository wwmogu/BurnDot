// Claude's weekly limit read live (#322): when the user turned "Claude live weekly limit" on in Settings,
// starts the user's own Claude Code on its own thread in stream-json print mode, sends it two control
// requests (initialize, get_usage) and ends it. No prompt is ever sent, so no model turn runs. Claude Code
// signs in with its own login; this file never opens its credentials or any other Claude file. Unlike the
// status line (#233), this leaves the user's own status line alone. Parsing is in the core
// (burndot/claude_usage.hpp); timing follows burndot::quota_probe_due.

#include "app.hpp"
#include "burndot/account_limits.hpp"
#include "burndot/agy_usage.hpp"
#include "burndot/claude_usage.hpp"
#include "hidden_process.hpp"

namespace app {

namespace {

constexpr unsigned kTimeoutMs = 30000;

enum class ClaudeNote { None, Running, Ok, NoWeekly, NotFound, Unavailable, Refused, ModelTurn, Failed, NoFolder };

burndot::QuotaProbeState state;
ClaudeNote last_note = ClaudeNote::None;
std::int64_t last_read_ms = 0;
std::thread probe_thread;
std::atomic<bool> probe_stop{false};

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

ClaudeNote probe(const std::filesystem::path& data_dir) {
    // The native build first; an npm install puts a claude.cmd shim on PATH instead.
    std::wstring claude = ui::find_on_path(L"claude.exe");
    if (claude.empty()) claude = ui::find_on_path(L"claude.cmd");
    if (claude.empty()) return ClaudeNote::NotFound;
    ui::HiddenRunOptions run;
    run.program = claude;
    run.arguments = burndot::kClaudeUsageArguments;
    run.input = burndot::claude_usage_request();
    run.timeout_ms = kTimeoutMs;
    // Claude Code must not update itself while BurnDot asks it for the limit.
    run.environment = {L"DISABLE_AUTOUPDATER=1"};
    // The data folder holds no Claude project settings, so none load (see kClaudeUsageArguments).
    run.directory = data_dir.wstring();
    // Print mode ends at the end of its input, so stdin stays open until the answer is read.
    run.keep_stdin_open = true;
    run.stop = &probe_stop;
    run.done = [](std::string_view out) {
        return burndot::parse_claude_usage(out, 0).outcome != burndot::ClaudeUsageOutcome::Pending;
    };
    const ui::HiddenRun result = ui::run_hidden(run);
    if (!result.started) return ClaudeNote::NotFound;
    const auto parsed = burndot::parse_claude_usage(result.out, now_ms());
    switch (parsed.outcome) {
        case burndot::ClaudeUsageOutcome::Pending:
            return ClaudeNote::Failed;
        case burndot::ClaudeUsageOutcome::Unavailable:
            return ClaudeNote::Unavailable;
        case burndot::ClaudeUsageOutcome::Error:
            return ClaudeNote::Refused;
        case burndot::ClaudeUsageOutcome::ModelTurn:
            return ClaudeNote::ModelTurn;
        case burndot::ClaudeUsageOutcome::Ok:
            break;
    }
    if (!parsed.weekly) return ClaudeNote::NoWeekly;
    std::string error;
    return burndot::save_weekly_limit(data_dir, burndot::Source::Claude, *parsed.weekly, error) ? ClaudeNote::Ok
                                                                                                : ClaudeNote::Failed;
}

}  // namespace

void probe_claude(bool manual) {
    // A source turned off in Settings is not read at all, its quota included.
    const bool source_on = (g.settings_data.ball_sources & burndot::source_spec(burndot::Source::Claude).mask_bit) != 0;
    if (!g.settings_data.claude_quota || !source_on || !g.ball) return;
    if (g.data_dir.empty()) {
        last_note = ClaudeNote::NoFolder;
        return;
    }
    const std::int64_t now = now_ms();
    if (!burndot::quota_probe_due(state, now, manual)) return;
    if (probe_thread.joinable()) probe_thread.join();
    state.running = true;
    state.last_start_ms = now;
    last_note = ClaudeNote::Running;
    HWND window = g.ball;
    const std::filesystem::path data_dir = g.data_dir;
    try {
        probe_thread = std::thread([window, data_dir] {
            ClaudeNote note = ClaudeNote::Failed;
            try {
                note = probe(data_dir);
            } catch (...) {
                note = ClaudeNote::Failed;
            }
            if (!probe_stop.load()) PostMessageW(window, kMsgClaudeDone, static_cast<WPARAM>(note), 0);
        });
    } catch (...) {
        state.running = false;
        last_note = ClaudeNote::Failed;
    }
}

bool handle_claude_message(UINT message, WPARAM wparam) {
    if (message != kMsgClaudeDone) return false;
    state.running = false;
    last_note = static_cast<ClaudeNote>(wparam);
    // A missing claude, one without plan limits (signed out, an API key), one that refuses get_usage, or a
    // model turn stops until the setting is turned off and on; a timeout tries again on the next turn.
    if (last_note == ClaudeNote::NotFound || last_note == ClaudeNote::Unavailable || last_note == ClaudeNote::Refused ||
        last_note == ClaudeNote::ModelTurn)
        state.stopped = true;
    if (last_note == ClaudeNote::Ok || last_note == ClaudeNote::NoWeekly) {
        last_read_ms = now_ms();
        start_refresh();
    }
    g.settings_ui.refresh();
    return true;
}

void claude_setting_changed(bool on) {
    state.stopped = false;
    state.last_start_ms = 0;
    last_note = ClaudeNote::None;
    if (on) probe_claude(true);
}

void stop_claude_probe() {
    probe_stop.store(true);
    if (probe_thread.joinable()) probe_thread.join();
}

std::wstring claude_status_text() {
    switch (last_note) {
        case ClaudeNote::None:
            return {};
        case ClaudeNote::Running:
            return trw("claudeQuotaRunning");
        case ClaudeNote::Ok:
        case ClaudeNote::NoWeekly: {
            const std::int64_t minutes = last_read_ms > 0 ? (now_ms() - last_read_ms) / 60000 : 0;
            std::wstring text = trw(last_note == ClaudeNote::Ok ? "agyOk" : "claudeQuotaNoWeekly");
            if (const auto at = text.find(L"{n}"); at != std::wstring::npos)
                text.replace(at, 3, std::to_wstring(std::max<std::int64_t>(0, minutes)));
            return text;
        }
        case ClaudeNote::NotFound:
            return trw("claudeQuotaNotFound");
        case ClaudeNote::Unavailable:
            return trw("claudeQuotaUnavailable");
        case ClaudeNote::Refused:
            return trw("claudeQuotaRefused");
        case ClaudeNote::ModelTurn:
            return trw("claudeQuotaModelTurn");
        case ClaudeNote::NoFolder:
            return trw("agyNoFolder");
        case ClaudeNote::Failed:
            break;
    }
    return trw("claudeQuotaFailed");
}

}  // namespace app
