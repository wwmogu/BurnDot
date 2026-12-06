#include "cli.hpp"

#include "burndot/account_limits.hpp"
#include "burndot/diagnose.hpp"
#include "burndot/discover.hpp"
#include "burndot/paths.hpp"
#include "burndot/price_update.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"
#include "burndot/version.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

struct Args {
    bool help = false;
    bool version = false;
    bool json = false;
    bool no_cost = false;
    bool by_agent = false;
    bool update_prices = false;
    bool remember = false;
    bool portable = false;
    bool no_cache = false;
    bool diagnose = false;
    bool statusline = false;
    bool quiet = false;
    bool language_set = false;
    std::string section = "all";
    std::string mode = "auto";
    std::string timezone = "local";
    std::string week = "monday";
    std::string language = "en";
    std::string speed = "auto";
    std::string data_dir;
    std::string price_url;
    std::string since;
    std::string until;
    std::vector<std::filesystem::path> claude;
    std::vector<std::filesystem::path> codex;
    std::vector<std::filesystem::path> grok;
    std::vector<std::filesystem::path> pi;
    std::vector<std::filesystem::path> dsh;
    std::vector<std::filesystem::path> antigravity;
    bool claude_set = false;
    bool codex_set = false;
    bool grok_set = false;
    bool pi_set = false;
    bool dsh_set = false;
    bool antigravity_set = false;
    bool exclude_cn_holidays = false;
};

// Claude Code runs a status line command after each update with the session's JSON on stdin (#233). Saves
// rate_limits.seven_day into the data folder when one is set, and prints one short line unless quiet. The
// payload is never stored or printed. Exit code 0 even without a weekly window, so the status line stays.
int run_statusline(std::istream& in, std::ostream& out, const std::filesystem::path& data_dir, std::int64_t now_ms,
                   const std::string& language, bool quiet) {
    constexpr std::size_t kMaxInput = 1024 * 1024;
    std::string payload;
    char buffer[4096];
    while (payload.size() < kMaxInput && in.read(buffer, sizeof buffer).gcount() > 0)
        payload.append(buffer, static_cast<std::size_t>(in.gcount()));
    const auto limit = burndot::statusline_weekly_limit(payload, now_ms);
    if (!limit) return 0;
    if (!data_dir.empty()) {
        std::string error;
        if (!burndot::save_weekly_limit(data_dir, burndot::Source::Claude, *limit, error))
            std::cerr << "Could not save the weekly limit: " << error << "\n";
    }
    if (!quiet) out << burndot::statusline_weekly_text(*limit, now_ms, language) << "\n";
    return 0;
}

void print_help() {
    std::cout << "BurnDot " << burndot::kVersion
              << "\nRead local Claude Code, Codex, Grok Build, Pi, and DeepSeek Harness logs\n"
                 "and report token usage and estimated cost. Nothing is uploaded.\n"
                 "Network is used only by --update-prices.\n"
                 "\n"
                 "Usage:\n"
                 "  burndot                       Text summary of today, this week, and this month\n"
                 "  burndot --json                Stable JSON (schemaVersion 1)\n"
                 "  burndot --json --report daily One period, for comparison with other tools\n"
                 "  burndot --diagnose            Show log folders, file counts, and scan time. No writes.\n"
                 "On Windows, run burndot-cli.exe. burndot.exe only opens the window.\n"
                 "  burndot --update-prices       Download a public price snapshot (explicit)\n"
                 "\n"
                 "Options:\n"
                 "  --json, -j                 Print JSON instead of text\n"
                 "  --report all|daily|weekly|monthly|session\n"
                 "  --mode auto|calculate|display\n"
                 "                             auto: Claude, Grok, and Pi prefer the cost in the log;\n"
                 "                             Codex uses the offline table. DeepSeek Harness is priced\n"
                 "                             from the DeepSeek peak table (estimate; may differ from your bill)\n"
                 "  --exclude-cn-holidays      Treat Chinese public holidays as off-peak\n"
                 "  --timezone ZONE            local, UTC, UTC+8, UTC+09:30, or any IANA name\n"
                 "  --start-of-week DAY        monday (default) through sunday\n"
                 "  --since YYYYMMDD           Inclusive start date in the selected timezone\n"
                 "  --until YYYYMMDD           Inclusive end date\n"
                 "  --by-agent                 Add a per-agent breakdown on each row\n"
                 "  --no-cost                  Omit cost fields\n"
                 "  --speed auto|standard|flex|fast|ultrafast\n"
                 "                             Codex tier. auto uses the tier recorded in the log,\n"
                 "                             never Codex config files\n"
                 "  --language en|zh           Language of the text summary\n"
                 "  --data-dir PATH            Folder for cache and prices.json. Not written unless set\n"
                 "  --portable                 Use burndot-data beside this program\n"
                 "  --remember-data-dir        Save the chosen folder beside the program\n"
                 "  --no-cache                 Do not read or write usage-cache.json\n"
                 "  --claude PATH              Read this Claude data or projects directory\n"
                 "  --codex PATH               Read this Codex home (repeatable)\n"
                 "  --grok PATH                Read this Grok home (repeatable)\n"
                 "  --pi PATH                  Read this Pi sessions directory (repeatable)\n"
                 "  --dsh PATH                 Read this DeepSeek Harness home (repeatable)\n"
                 "  --antigravity PATH         Read this Antigravity store or brain directory\n"
                 "                             (repeatable)\n"
                 "  --diagnose                 Print the home directory, each log folder, whether it\n"
                 "                             exists, file counts, and per-source scan time.\n"
                 "                             Does not write and does not use the network.\n"
                 "  --update-prices            Download prices into the data folder\n"
                 "  --statusline               Run as a Claude Code status line: read its JSON on stdin,\n"
                 "                             save Claude's weekly limit in the data folder, print it\n"
                 "  --quiet                    With --statusline, save only and print nothing\n"
                 "  --price-url URL            https URL for --update-prices\n"
                 "  --help, -h                 Show this help\n"
                 "  --version                  Show the version\n"
                 "\n"
                 "With no path flags, logs are read from CLAUDE_CONFIG_DIR or the default Claude\n"
                 "projects directories, CODEX_HOME or ~/.codex, GROK_HOME or ~/.grok,\n"
                 "PI_CODING_AGENT_SESSION_DIR or ~/.pi/agent/sessions, DSH_HOME or ~/.dsh, and\n"
                 "ANTIGRAVITY_DATA_DIR or ~/.gemini/antigravity*.\n"
                 "Credential, cookie, and auth files are never opened.\n"
                 "\n"
                 "With no --data-dir or --portable, the data folder is BURNDOT_DATA_DIR if set,\n"
                 "otherwise the folder saved beside the program. burndot.exe (the window) does\n"
                 "not read BURNDOT_DATA_DIR; it uses the folder chosen in its Settings.\n";
}

bool take_value(int argc, char** argv, int& index, std::string& out, const char* name) {
    if (index + 1 >= argc) {
        std::cerr << "Missing value for " << name << "\n";
        return false;
    }
    out = argv[++index];
    return true;
}

bool parse_date_flag(const std::string& text, int& ymd) {
    std::string digits;
    for (char c : text) {
        if (c == '-') continue;
        if (c < '0' || c > '9') return false;
        digits.push_back(c);
    }
    if (digits.size() != 8) return false;
    const int year = std::stoi(digits.substr(0, 4));
    const int month = std::stoi(digits.substr(4, 2));
    const int day = std::stoi(digits.substr(6, 2));
    if (month < 1 || month > 12 || day < 1 || day > 31) return false;
    ymd = year * 10000 + month * 100 + day;
    return true;
}

// Environment text as UTF-8. On Windows getenv returns the ANSI code page, so read the wide value.
std::string env_utf8(const char* name) {
#if defined(_WIN32)
    std::wstring wide_name;
    for (const char* c = name; *c; ++c) wide_name.push_back(static_cast<wchar_t>(*c));
    const DWORD size = GetEnvironmentVariableW(wide_name.c_str(), nullptr, 0);
    if (size == 0) return {};
    std::wstring value(static_cast<std::size_t>(size), L'\0');
    const DWORD length = GetEnvironmentVariableW(wide_name.c_str(), value.data(), size);
    if (length == 0 || length >= size) return {};
    value.resize(static_cast<std::size_t>(length));
    return burndot::path_to_utf8(std::filesystem::path(std::move(value)));
#else
    const char* value = std::getenv(name);
    return value ? value : "";
#endif
}

std::filesystem::path home_dir() {
    std::string home = env_utf8("USERPROFILE");
    if (home.empty()) home = env_utf8("HOME");
    return burndot::path_from_utf8(home);
}

}  // namespace

int burndot_main(int argc, char** argv, std::optional<std::int64_t> now_ms, int parse_threads) {
    Args args;
    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        if (flag == "--help" || flag == "-h")
            args.help = true;
        else if (flag == "--version")
            args.version = true;
        else if (flag == "--json" || flag == "-j")
            args.json = true;
        else if (flag == "--no-cost")
            args.no_cost = true;
        else if (flag == "--by-agent")
            args.by_agent = true;
        else if (flag == "--update-prices")
            args.update_prices = true;
        else if (flag == "--remember-data-dir")
            args.remember = true;
        else if (flag == "--statusline")
            args.statusline = true;
        else if (flag == "--quiet")
            args.quiet = true;
        else if (flag == "--portable")
            args.portable = true;
        else if (flag == "--no-cache")
            args.no_cache = true;
        else if (flag == "--diagnose")
            args.diagnose = true;
        else if (flag == "--report") {
            if (!take_value(argc, argv, i, args.section, "--report")) return 1;
        } else if (flag == "--mode") {
            if (!take_value(argc, argv, i, args.mode, "--mode")) return 1;
        } else if (flag == "--timezone" || flag == "-z") {
            if (!take_value(argc, argv, i, args.timezone, "--timezone")) return 1;
        } else if (flag == "--start-of-week") {
            if (!take_value(argc, argv, i, args.week, "--start-of-week")) return 1;
        } else if (flag == "--since") {
            if (!take_value(argc, argv, i, args.since, "--since")) return 1;
        } else if (flag == "--until") {
            if (!take_value(argc, argv, i, args.until, "--until")) return 1;
        } else if (flag == "--language") {
            if (!take_value(argc, argv, i, args.language, "--language")) return 1;
            args.language_set = true;
        } else if (flag == "--speed") {
            if (!take_value(argc, argv, i, args.speed, "--speed")) return 1;
        } else if (flag == "--data-dir") {
            if (!take_value(argc, argv, i, args.data_dir, "--data-dir")) return 1;
        } else if (flag == "--price-url") {
            if (!take_value(argc, argv, i, args.price_url, "--price-url")) return 1;
        } else if (flag == "--claude") {
            std::string path;
            if (!take_value(argc, argv, i, path, "--claude")) return 1;
            args.claude.push_back(burndot::path_from_utf8(path));
            args.claude_set = true;
        } else if (flag == "--codex") {
            std::string path;
            if (!take_value(argc, argv, i, path, "--codex")) return 1;
            args.codex.push_back(burndot::path_from_utf8(path));
            args.codex_set = true;
        } else if (flag == "--grok") {
            std::string path;
            if (!take_value(argc, argv, i, path, "--grok")) return 1;
            args.grok.push_back(burndot::path_from_utf8(path));
            args.grok_set = true;
        } else if (flag == "--pi") {
            std::string path;
            if (!take_value(argc, argv, i, path, "--pi")) return 1;
            args.pi.push_back(burndot::path_from_utf8(path));
            args.pi_set = true;
        } else if (flag == "--dsh") {
            std::string path;
            if (!take_value(argc, argv, i, path, "--dsh")) return 1;
            args.dsh.push_back(burndot::path_from_utf8(path));
            args.dsh_set = true;
        } else if (flag == "--antigravity") {
            std::string path;
            if (!take_value(argc, argv, i, path, "--antigravity")) return 1;
            args.antigravity.push_back(burndot::path_from_utf8(path));
            args.antigravity_set = true;
        } else if (flag == "--exclude-cn-holidays") {
            args.exclude_cn_holidays = true;
        } else {
            std::cerr << "Unknown argument: " << flag << "\n";
            return 1;
        }
    }
    if (args.help) {
        print_help();
        return 0;
    }
    if (args.version) {
        std::cout << "burndot " << burndot::kVersion << "\n";
        return 0;
    }
    if (args.section != "all" && args.section != "daily" && args.section != "weekly" && args.section != "monthly" &&
        args.section != "session") {
        std::cerr << "Unknown report '" << args.section << "'\n";
        return 1;
    }

    std::filesystem::path data_dir;
    if (!args.data_dir.empty())
        data_dir = burndot::path_from_utf8(args.data_dir);
    else if (args.portable)
        data_dir = burndot::portable_data_dir();
    else if (const std::string env = env_utf8("BURNDOT_DATA_DIR"); !env.empty()) {
        data_dir = burndot::path_from_utf8(env);
    } else
        data_dir = burndot::read_saved_data_dir();

    if (args.statusline) {
        if (!now_ms) {
            const auto elapsed = std::chrono::system_clock::now().time_since_epoch();
            now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
        }
        const std::string language =
            args.language_set ? args.language : burndot::load_settings(data_dir, args.language).language;
        return run_statusline(std::cin, std::cout, data_dir, *now_ms, language, args.quiet);
    }

    if (args.diagnose) {
        if (args.update_prices) {
            std::cerr << "--diagnose does not use the network\n";
            return 2;
        }
        burndot::LoadOptions load;
        load.parse_threads = parse_threads;
        load.discover.home = home_dir();
        burndot::read_source_env(load.discover, env_utf8);
        load.discover.roots_of(burndot::Source::Claude) = args.claude;
        load.discover.roots_of(burndot::Source::Codex) = args.codex;
        load.discover.roots_of(burndot::Source::Grok) = args.grok;
        load.discover.roots_of(burndot::Source::Pi) = args.pi;
        load.discover.roots_of(burndot::Source::Dsh) = args.dsh;
        load.discover.roots_of(burndot::Source::Antigravity) = args.antigravity;
        const bool named_source =
            args.claude_set || args.codex_set || args.grok_set || args.pi_set || args.dsh_set || args.antigravity_set;
        load.discover.set_loaded(burndot::Source::Claude, !named_source || args.claude_set);
        load.discover.set_loaded(burndot::Source::Codex, !named_source || args.codex_set);
        load.discover.set_loaded(burndot::Source::Grok, !named_source || args.grok_set);
        load.discover.set_loaded(burndot::Source::Pi, !named_source || args.pi_set);
        load.discover.set_loaded(burndot::Source::Dsh, !named_source || args.dsh_set);
        load.discover.set_loaded(burndot::Source::Antigravity, !named_source || args.antigravity_set);
        load.data_dir = data_dir;
        load.use_cache = !args.no_cache && !data_dir.empty();
        load.write_cache = false;
        std::mutex status_mu;
        auto say = [&](std::string_view line) {
            std::lock_guard<std::mutex> lock(status_mu);
            std::cerr << line << "\n";
            std::cerr.flush();
        };
        if (args.no_cache) {
            say("Scanning logs. --no-cache reads every selected file. This command does not write.");
        } else if (load.use_cache) {
            say("Scanning logs. Unchanged files come from the usage cache. This command does not write.");
        } else {
            say("Scanning logs. No data folder, so every selected file is read. This command does not write.");
        }
        load.discover.on_status = [&](std::string_view line) { say(line); };
        load.on_progress = [&](const burndot::FileProgress& progress) {
            say("parsing " + std::to_string(progress.done) + "/" + std::to_string(progress.total));
        };
        burndot::LoadOutput loaded = burndot::load_usage(load);
        std::string diagnose = burndot::format_diagnose(loaded.scan, loaded.warnings, args.language);
#if defined(_WIN32)
        // stdout is in text mode and turns each LF into CRLF, so drop the CR to avoid CR CR LF.
        std::erase(diagnose, '\r');
#endif
        std::cout << diagnose;
        std::cout.flush();
        return 0;
    }

    if (args.remember) {
        if (data_dir.empty()) {
            std::cerr << "Pass --data-dir or --portable with --remember-data-dir\n";
            return 1;
        }
        std::string error;
        if (!burndot::write_saved_data_dir(data_dir, error)) {
            std::cerr << error << "\n";
            return 1;
        }
    }

    if (args.update_prices) {
        auto updated = burndot::update_prices(data_dir, args.price_url);
        if (args.json) {
            std::cout << "{\"schemaVersion\":1,\"updated\":" << (updated.ok ? "true" : "false") << ",\"message\":";
            std::string escaped;
            for (char c : updated.message) {
                if (c == '"' || c == '\\') escaped.push_back('\\');
                escaped.push_back(c);
            }
            std::cout << "\"" << escaped << "\"}\n";
        } else {
            std::cout << updated.message << "\n";
        }
        return updated.ok ? 0 : 3;
    }

    burndot::CostMode mode;
    if (!burndot::cost_mode_from_name(args.mode, mode)) {
        std::cerr << "Unknown cost mode '" << args.mode << "'\n";
        return 2;
    }
    burndot::SpeedTier speed;
    if (!burndot::speed_from_name(args.speed, speed)) {
        std::cerr << "Unknown speed tier '" << args.speed << "'\n";
        return 2;
    }
    int week = 0;
    if (!burndot::parse_week_start(args.week, week)) {
        std::cerr << "Unknown week start '" << args.week << "'\n";
        return 2;
    }

    burndot::LoadOptions load;
    load.parse_threads = parse_threads;
    load.discover.home = home_dir();
    burndot::read_source_env(load.discover, env_utf8);
    load.discover.roots_of(burndot::Source::Claude) = args.claude;
    load.discover.roots_of(burndot::Source::Codex) = args.codex;
    load.discover.roots_of(burndot::Source::Grok) = args.grok;
    load.discover.roots_of(burndot::Source::Pi) = args.pi;
    load.discover.roots_of(burndot::Source::Dsh) = args.dsh;
    load.discover.roots_of(burndot::Source::Antigravity) = args.antigravity;
    const bool named_source =
        args.claude_set || args.codex_set || args.grok_set || args.pi_set || args.dsh_set || args.antigravity_set;
    load.discover.set_loaded(burndot::Source::Claude, !named_source || args.claude_set);
    load.discover.set_loaded(burndot::Source::Codex, !named_source || args.codex_set);
    load.discover.set_loaded(burndot::Source::Grok, !named_source || args.grok_set);
    load.discover.set_loaded(burndot::Source::Pi, !named_source || args.pi_set);
    load.discover.set_loaded(burndot::Source::Dsh, !named_source || args.dsh_set);
    load.discover.set_loaded(burndot::Source::Antigravity, !named_source || args.antigravity_set);
    load.data_dir = data_dir;
    load.use_cache = !args.no_cache && !data_dir.empty();

    burndot::LoadOutput loaded = burndot::load_usage(load);
    burndot::ReportOptions options;
    options.mode = mode;
    options.speed = speed;
    options.timezone = args.timezone;
    options.start_of_week = args.week;
    options.include_cost = !args.no_cost;
    options.by_agent = args.by_agent;
    options.section = args.section;
    options.language = args.language;
    options.exclude_cn_holidays = args.exclude_cn_holidays;
    if (!args.since.empty()) {
        int ymd = 0;
        if (!parse_date_flag(args.since, ymd)) {
            std::cerr << "Could not read --since " << args.since << "\n";
            return 1;
        }
        options.since_yyyymmdd = ymd;
    }
    if (!args.until.empty()) {
        int ymd = 0;
        if (!parse_date_flag(args.until, ymd)) {
            std::cerr << "Could not read --until " << args.until << "\n";
            return 1;
        }
        options.until_yyyymmdd = ymd;
    }

    burndot::Report report = burndot::build_report(loaded.records, loaded.prices, options);
    if (!report.error.empty()) {
        std::cerr << report.error << "\n";
        return 2;
    }
    for (const auto& warning : loaded.warnings) {
        const std::string text = warning.path.empty() ? warning.message : warning.path + ": " + warning.message;
        report.notes.push_back(text);
        if (!args.json) std::cerr << "warning: " << text << "\n";
    }
    if (!now_ms) {
        const auto elapsed = std::chrono::system_clock::now().time_since_epoch();
        now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    }
    burndot::Summary summary = burndot::summarize_current(loaded.records, loaded.prices, options, *now_ms);
    summary.notes = report.notes;
    for (int index = 0; index < burndot::kSourceCount; ++index)
        summary.weekly_limits[index] = loaded.scan.weekly_limits[index];
    if (args.json) {
        std::cout << burndot::report_to_json(report, args.section == "all" ? &summary : nullptr, options);
    } else {
        std::cout << burndot::report_to_text(summary, report, args.language);
    }
    return 0;
}
