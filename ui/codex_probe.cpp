// Codex's weekly limit read live (#235): when the user turned "Codex live weekly limit" on in Settings,
// starts the official `codex app-server` on its own thread, asks it account/rateLimits/read over stdin
// and ends it. Codex signs in with its own stored login; this file never opens auth.json or any other
// Codex file. The rollout value (#230) only changes after a local session, so Codex Cloud use shows here
// first. Parsing is in the core (burndot/codex_rpc.hpp); timing follows burndot::quota_probe_due.

#include "app.hpp"
#include "burndot/account_limits.hpp"
#include "burndot/agy_usage.hpp"
#include "burndot/codex_rpc.hpp"
#include "burndot/version.hpp"
#include "hidden_process.hpp"

namespace app {

namespace {

constexpr unsigned kTimeoutMs = 30000;

enum class CodexNote { None, Running, Ok, NoWeekly, NotFound, Refused, Failed, NoFolder };

burndot::QuotaProbeState state;
CodexNote last_note = CodexNote::None;
std::int64_t last_read_ms = 0;
std::thread probe_thread;
std::atomic<bool> probe_stop{false};

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

CodexNote probe(const std::filesystem::path& data_dir) {
    // The native build first; an npm install puts a codex.cmd shim on PATH instead.
    std::wstring codex = ui::find_on_path(L"codex.exe");
    if (codex.empty()) codex = ui::find_on_path(L"codex.cmd");
    if (codex.empty()) return CodexNote::NotFound;
    ui::HiddenRunOptions run;
    run.program = codex;
    run.arguments = L"app-server";
    run.input = burndot::codex_rate_limit_request(burndot::kVersion);
    run.timeout_ms = kTimeoutMs;
    // The app-server stops at the end of its input, so stdin stays open until the reply is read.
    run.keep_stdin_open = true;
    run.stop = &probe_stop;
    run.done = [](std::string_view out) {
        return burndot::parse_codex_rate_limits(out, 0).outcome != burndot::CodexRpcOutcome::Pending;
    };
    const ui::HiddenRun result = ui::run_hidden(run);
    if (!result.started) return CodexNote::NotFound;
    const auto parsed = burndot::parse_codex_rate_limits(result.out, now_ms());
    switch (parsed.outcome) {
        case burndot::CodexRpcOutcome::Pending:
            return CodexNote::Failed;
        case burndot::CodexRpcOutcome::Error:
            return CodexNote::Refused;
        case burndot::CodexRpcOutcome::Ok:
            break;
    }
    if (!parsed.weekly) return CodexNote::NoWeekly;
    std::string error;
    return burndot::save_weekly_limit(data_dir, burndot::Source::Codex, *parsed.weekly, error) ? CodexNote::Ok
                                                                                                 : CodexNote::Failed;
}

}  // namespace

void probe_codex(bool manual) {
    // A source turned off in Settings is not read at all, its quota included.
    const bool source_on = (g.settings_data.ball_sources & burndot::source_spec(burndot::Source::Codex).mask_bit) != 0;
    if (!g.settings_data.codex_quota || !source_on || !g.ball) return;
    if (g.data_dir.empty()) {
        last_note = CodexNote::NoFolder;
        return;
    }
    const std::int64_t now = now_ms();
    if (!burndot::quota_probe_due(state, now, manual)) return;
    if (probe_thread.joinable()) probe_thread.join();
    state.running = true;
    state.last_start_ms = now;
    last_note = CodexNote::Running;
    HWND window = g.ball;
    const std::filesystem::path data_dir = g.data_dir;
    try {
        probe_thread = std::thread([window, data_dir] {
            CodexNote note = CodexNote::Failed;
            try {
                note = probe(data_dir);
            } catch (...) {
                note = CodexNote::Failed;
            }
            if (!probe_stop.load()) PostMessageW(window, kMsgCodexDone, static_cast<WPARAM>(note), 0);
        });
    } catch (...) {
        state.running = false;
        last_note = CodexNote::Failed;
    }
}

bool handle_codex_message(UINT message, WPARAM wparam) {
    if (message != kMsgCodexDone) return false;
    state.running = false;
    last_note = static_cast<CodexNote>(wparam);
    // A missing codex, or one that refuses (signed out, an API key with no plan limits), stops until the
    // setting is turned off and on; a timeout tries again on the next turn.
    if (last_note == CodexNote::NotFound || last_note == CodexNote::Refused) state.stopped = true;
    if (last_note == CodexNote::Ok || last_note == CodexNote::NoWeekly) {
        last_read_ms = now_ms();
        start_refresh();
    }
    g.settings_ui.refresh();
    return true;
}

void codex_setting_changed(bool on) {
    state.stopped = false;
    state.last_start_ms = 0;
    last_note = CodexNote::None;
    if (on) probe_codex(true);
}

void stop_codex_probe() {
    probe_stop.store(true);
    if (probe_thread.joinable()) probe_thread.join();
}

std::wstring codex_status_text() {
    switch (last_note) {
        case CodexNote::None:
            return {};
        case CodexNote::Running:
            return trw("codexQuotaRunning");
        case CodexNote::Ok:
        case CodexNote::NoWeekly: {
            const std::int64_t minutes = last_read_ms > 0 ? (now_ms() - last_read_ms) / 60000 : 0;
            std::wstring text = trw(last_note == CodexNote::Ok ? "agyOk" : "codexQuotaNoWeekly");
            if (const auto at = text.find(L"{n}"); at != std::wstring::npos)
                text.replace(at, 3, std::to_wstring(std::max<std::int64_t>(0, minutes)));
            return text;
        }
        case CodexNote::NotFound:
            return trw("codexQuotaNotFound");
        case CodexNote::Refused:
            return trw("codexQuotaRefused");
        case CodexNote::NoFolder:
            return trw("agyNoFolder");
        case CodexNote::Failed:
            break;
    }
    return trw("codexQuotaFailed");
}

}  // namespace app
