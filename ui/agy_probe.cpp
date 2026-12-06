// Antigravity's account quota (#234): runs the official `agy usage --json` on its own thread when the
// user turned "Antigravity account quota" on in Settings. agy signs in with its own stored login; this
// file never reads agy's token, keyring or any of its files. The parsing and the timing rules are in
// the core (burndot/agy_usage.hpp); this file only starts agy, hidden, and collects what it prints.

#include "app.hpp"
#include "burndot/account_limits.hpp"
#include "burndot/agy_usage.hpp"
#include "hidden_process.hpp"

namespace app {

namespace {

constexpr DWORD kVersionTimeoutMs = 10000;
constexpr DWORD kUsageTimeoutMs = 30000;

// Why the last run ended, for the line under the setting.
enum class AgyNote { None, Running, Ok, NoWeekly, NotFound, TooOld, SignIn, ModelTurn, Failed, NoFolder };

struct ProbeResult {
    AgyNote note = AgyNote::Failed;
};

burndot::QuotaProbeState state;
AgyNote last_note = AgyNote::None;
std::int64_t last_ok_ms = 0;
std::thread probe_thread;
std::atomic<bool> probe_stop{false};

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

ProbeResult probe(const std::filesystem::path& data_dir) {
    ProbeResult result;
    // Only PATH as BurnDot started with it: after installing agy, BurnDot needs a restart to see it, and
    // the "not found" line says so.
    const std::wstring agy = ui::find_on_path(L"agy.exe");
    if (agy.empty()) {
        result.note = AgyNote::NotFound;
        return result;
    }
    ui::HiddenRunOptions run;
    run.program = agy;
    run.arguments = L"--version";
    run.timeout_ms = kVersionTimeoutMs;
    // agy must not update itself or open a console while BurnDot asks it for the quota.
    run.environment = {L"AGY_CLI_DISABLE_AUTO_UPDATE=true"};
    run.stop = &probe_stop;
    const ui::HiddenRun version = ui::run_hidden(run);
    if (!version.started) {
        result.note = AgyNote::NotFound;
        return result;
    }
    if (!version.finished) return result;
    if (!burndot::agy_version_supports_usage(version.out + "\n" + version.err)) {
        result.note = AgyNote::TooOld;
        return result;
    }
    if (probe_stop.load()) return result;
    run.arguments = L"usage --json";
    run.timeout_ms = kUsageTimeoutMs;
    const ui::HiddenRun usage = ui::run_hidden(run);
    const auto parsed = burndot::parse_agy_usage(usage.out, usage.err, now_ms());
    switch (parsed.outcome) {
        case burndot::AgyUsageOutcome::SignIn:
            result.note = AgyNote::SignIn;
            return result;
        case burndot::AgyUsageOutcome::ModelTurn:
            result.note = AgyNote::ModelTurn;
            return result;
        case burndot::AgyUsageOutcome::Error:
            return result;
        case burndot::AgyUsageOutcome::Ok:
            break;
    }
    if (!parsed.weekly) {
        result.note = AgyNote::NoWeekly;
        return result;
    }
    std::string error;
    result.note = burndot::save_weekly_limit(data_dir, burndot::Source::Antigravity, *parsed.weekly, error)
                      ? AgyNote::Ok
                      : AgyNote::Failed;
    return result;
}

bool stops_until_toggled(AgyNote note) {
    return note == AgyNote::NotFound || note == AgyNote::TooOld || note == AgyNote::SignIn ||
           note == AgyNote::ModelTurn;
}

}  // namespace

void probe_agy(bool manual) {
    // A source turned off in Settings is not read at all, its quota included.
    const bool source_on =
        (g.settings_data.ball_sources & burndot::source_spec(burndot::Source::Antigravity).mask_bit) != 0;
    if (!g.settings_data.antigravity_quota || !source_on || !g.ball) return;
    if (g.data_dir.empty()) {
        last_note = AgyNote::NoFolder;
        return;
    }
    const std::int64_t now = now_ms();
    if (!burndot::quota_probe_due(state, now, manual)) return;
    if (probe_thread.joinable()) probe_thread.join();
    state.running = true;
    state.last_start_ms = now;
    last_note = AgyNote::Running;
    HWND window = g.ball;
    const std::filesystem::path data_dir = g.data_dir;
    try {
        probe_thread = std::thread([window, data_dir] {
            ProbeResult result;
            try {
                result = probe(data_dir);
            } catch (...) {
                result.note = AgyNote::Failed;
            }
            if (!probe_stop.load()) PostMessageW(window, kMsgAgyDone, static_cast<WPARAM>(result.note), 0);
        });
    } catch (...) {
        state.running = false;
        last_note = AgyNote::Failed;
    }
}

bool handle_agy_message(UINT message, WPARAM wparam) {
    if (message != kMsgAgyDone) return false;
    state.running = false;
    last_note = static_cast<AgyNote>(wparam);
    if (stops_until_toggled(last_note)) state.stopped = true;
    if (last_note == AgyNote::Ok || last_note == AgyNote::NoWeekly) {
        last_ok_ms = now_ms();
        start_refresh();
    }
    g.settings_ui.refresh();
    return true;
}

void agy_setting_changed(bool on) {
    state.stopped = false;
    state.last_start_ms = 0;
    last_note = AgyNote::None;
    if (on) probe_agy(true);
}

void stop_agy_probe() {
    probe_stop.store(true);
    if (probe_thread.joinable()) probe_thread.join();
}

std::wstring agy_status_text() {
    switch (last_note) {
        case AgyNote::None:
            return {};
        case AgyNote::Running:
            return trw("agyRunning");
        case AgyNote::Ok:
        case AgyNote::NoWeekly: {
            const std::int64_t minutes = last_ok_ms > 0 ? (now_ms() - last_ok_ms) / 60000 : 0;
            std::wstring text = trw(last_note == AgyNote::Ok ? "agyOk" : "agyNoWeekly");
            if (const auto at = text.find(L"{n}"); at != std::wstring::npos)
                text.replace(at, 3, std::to_wstring(std::max<std::int64_t>(0, minutes)));
            return text;
        }
        case AgyNote::NotFound:
            return trw("agyNotFound");
        case AgyNote::TooOld:
            return trw("agyTooOld");
        case AgyNote::SignIn:
            return trw("agySignIn");
        case AgyNote::ModelTurn:
            return trw("agyModelTurn");
        case AgyNote::NoFolder:
            return trw("agyNoFolder");
        case AgyNote::Failed:
            break;
    }
    return trw("agyFailed");
}

}  // namespace app
