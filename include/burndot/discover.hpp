#pragma once

// Finding log files: discovery options, results, and the per-source discover functions.

#include "burndot/record.hpp"
#include "burndot/source.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

struct DiscoverOptions {
    std::filesystem::path home;
    // Values of each source's environment variables, indexed by source and then by the row's
    // env0, env1, env2 (see SourceSpec). Empty means unset. read_source_env fills them.
    // Pi: the session dir (env0) wins, then the agent dir (env1) plus "/sessions", then env2 the same way.
    // DeepSeek Harness, Antigravity, Gemini CLI, Copilot CLI, Hermes, Qwen Code, Kimi, Amp, Droid,
    // Codebuff, Cline, Goose, OpenCode, Kilo, ZCode, OpenClaw and Devin: comma-separated; empty or whitespace
    // means unset. Qwen Code: the runtime dir (env0) wins, then the Qwen home (env1). OpenCode, Kilo and Devin:
    // the data dir (env0) wins, then the XDG data home (env1) plus "/opencode", "/kilo" or "/devin".
    // Mux: comma-separated like those; XUM_ROOT (env0) wins, then MUX_ROOT (env1).
    // Zed: comma-separated like those; the data dir (env0) wins, then the XDG data home (env1) plus "/zed".
    // Forge: comma-separated like those (env0).
    // Mistral Vibe: comma-separated like those (env0).
    // MiniMax Code: comma-separated like those; MINIMAX_DATA_DIR (env0) wins, then MAVIS_DATA_DIR (env1).
    std::string env[kSourceCount][3];
    // Windows' roaming application data folder, or empty. read_source_env fills it. Cline, Goose and Devin
    // look for their Windows default folders under it when their own variable is unset.
    std::filesystem::path roaming;
    // Windows' local application data folder, or empty. read_source_env fills it. For sources whose Windows
    // default folder is there.
    std::filesystem::path local_app_data;
    // When non-empty, these replace environment and home discovery for that source.
    std::vector<std::filesystem::path> roots[kSourceCount];
    // Sources to leave out.
    bool skip[kSourceCount] = {};
    // Called on the discover thread. The view is valid only for that call.
    std::function<void(std::string_view)> on_status;

    std::vector<std::filesystem::path>& roots_of(Source source) { return roots[static_cast<int>(source)]; }
    const std::vector<std::filesystem::path>& roots_of(Source source) const { return roots[static_cast<int>(source)]; }
    std::string& env_of(Source source, int slot) { return env[static_cast<int>(source)][slot]; }
    const std::string& env_of(Source source, int slot) const { return env[static_cast<int>(source)][slot]; }
    bool loads(Source source) const { return !skip[static_cast<int>(source)]; }
    void set_loaded(Source source, bool on) { skip[static_cast<int>(source)] = !on; }
};

// Fills options.env from each registry row's variable names, and options.roaming and local_app_data; get
// reads one variable (empty if unset).
void read_source_env(DiscoverOptions& options, const std::function<std::string(const char*)>& get);

// The roaming application data folder from get, or empty when unset, blank or relative (src/roaming.cpp).
std::filesystem::path roaming_folder(const std::function<std::string(const char*)>& get);
// The local application data folder the same way (src/roaming.cpp).
std::filesystem::path local_app_data_folder(const std::function<std::string(const char*)>& get);

struct LogFile {
    std::filesystem::path path;
    std::string project;
    std::string session_id;
    Source source = Source::Claude;
    std::uintmax_t size = 0;
    std::int64_t mtime_ns = 0;
    std::int64_t mtime_unix_ms = 0;
    // A small side file the parser also needs (Mistral Vibe 3: the session's meta.json, for the model). Discovery
    // folds its size and mtime into size and mtime_ns, so the cache sees it change, but not into mtime_unix_ms;
    // parse_log_file reads it, the same way it reads the log, into companion_text. Empty when there is none.
    std::filesystem::path companion;
    std::string companion_text;
};

struct SearchedDir {
    Source source = Source::Claude;
    std::string path;
    bool exists = false;
    int files = 0;
};

struct DiscoverResult {
    std::vector<LogFile> files;
    std::vector<Warning> warnings;
    std::vector<SearchedDir> searched;
    std::string home;
    bool home_missing = false;
    double discover_ms[kSourceCount] = {};
    // Log-like files or empty session folders that were listed and not read.
    int not_opened[kSourceCount] = {};
};

// Counts entries walked during discovery and reports every 128th through status as "<label> <count>".
struct WalkTick {
    int seen = 0;
    const std::function<void(std::string_view)>* status = nullptr;
    const char* label = "";
};

// What one source's discover function works with. It appends to result.files, result.warnings and
// result.not_opened[its source], and calls searched(shown folder, result.files.size() before that
// folder) once for each root it looked at, found or not.
struct SourceDiscovery {
    const DiscoverOptions& options;
    DiscoverResult& result;
    WalkTick* tick = nullptr;
    std::function<void(const std::filesystem::path& shown, int files_before)> searched;
};

// Finds one source's roots (DiscoverOptions roots, then its environment variables, then the defaults
// under home) and adds the log files under them.
using SourceDiscoverFn = void (*)(SourceDiscovery& discovery);
// The discover function of a source. Discovery walks folders, so it lives with the file IO
// (src/files.cpp), not in the core registry; every registry source has one.
SourceDiscoverFn discover_function(Source source);

// Runs each loaded source's discover function in registry order, then sorts the files by path.
DiscoverResult discover_logs(const DiscoverOptions& options);
void discover_claude_logs(SourceDiscovery& discovery);
void discover_codex_logs(SourceDiscovery& discovery);
void discover_grok_logs(SourceDiscovery& discovery);
void discover_pi_logs(SourceDiscovery& discovery);
void discover_dsh_logs(SourceDiscovery& discovery);
void discover_antigravity_logs(SourceDiscovery& discovery);
void discover_gemini_logs(SourceDiscovery& discovery);
void discover_copilot_logs(SourceDiscovery& discovery);
void discover_hermes_logs(SourceDiscovery& discovery);
void discover_qwen_logs(SourceDiscovery& discovery);
void discover_kimi_logs(SourceDiscovery& discovery);
void discover_amp_logs(SourceDiscovery& discovery);
void discover_droid_logs(SourceDiscovery& discovery);
void discover_codebuff_logs(SourceDiscovery& discovery);
void discover_cline_logs(SourceDiscovery& discovery);
void discover_goose_logs(SourceDiscovery& discovery);
void discover_opencode_logs(SourceDiscovery& discovery);
void discover_kilo_logs(SourceDiscovery& discovery);
void discover_zcode_logs(SourceDiscovery& discovery);
void discover_openclaw_logs(SourceDiscovery& discovery);
void discover_omp_logs(SourceDiscovery& discovery);
void discover_devin_logs(SourceDiscovery& discovery);
void discover_mux_logs(SourceDiscovery& discovery);
void discover_zed_logs(SourceDiscovery& discovery);
void discover_forge_logs(SourceDiscovery& discovery);
void discover_vibe_logs(SourceDiscovery& discovery);
void discover_minimax_logs(SourceDiscovery& discovery);

}  // namespace burndot
