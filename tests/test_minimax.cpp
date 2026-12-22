#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/source.hpp"

#include "sqlite3.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace {

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

std::map<std::string, std::string> snapshot(const std::filesystem::path& dir) {
    std::map<std::string, std::string> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        std::ifstream input(entry.path(), std::ios::binary);
        files[burndot::path_to_utf8(entry.path().filename())] =
            std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    }
    return files;
}

// MiniMax Code, played by a writable connection.
void make_minimax(const std::filesystem::path& root, const std::string& sql) {
    const auto folder = root / "v2" / "sqlite";
    std::filesystem::create_directories(folder);
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(folder / "runtime-state.sqlite").c_str(), &db,
                    SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    CHECK_EQ(sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(db);
}

// The tables as MiniMax Code 0.9.1 creates them, without the session columns BurnDot does not use.
const std::string kSchema =
    "PRAGMA journal_mode=WAL;"
    "CREATE TABLE local_runtime_sessions (session_id TEXT PRIMARY KEY, record_json TEXT, title TEXT, "
    "workspace_dir TEXT);"
    "CREATE TABLE local_runtime_token_usage (id INTEGER PRIMARY KEY AUTOINCREMENT, session_id TEXT NOT NULL, "
    "agent_name TEXT NOT NULL, framework_type TEXT NOT NULL, turn_id TEXT, model TEXT, ts INTEGER NOT NULL, "
    "input_tokens INTEGER NOT NULL, output_tokens INTEGER NOT NULL, reasoning_tokens INTEGER NOT NULL, "
    "cache_read_tokens INTEGER NOT NULL, cache_write_tokens INTEGER NOT NULL, cost_usd REAL, raw TEXT);"
    "INSERT INTO local_runtime_sessions VALUES ('session_a', '{}', 'secret title', 'C:\\Users\\alice\\acme\\');";

std::string usage(const char* session, const char* model, const char* counts, const char* ts = "1796212800000") {
    return std::string("INSERT INTO local_runtime_token_usage (session_id, agent_name, framework_type, turn_id, "
                       "model, ts, input_tokens, output_tokens, reasoning_tokens, cache_read_tokens, "
                       "cache_write_tokens, cost_usd, raw) VALUES ('") +
           session + "', 'mavis', 'pi-agent', 'turn', " + model + ", " + ts + ", " + counts +
           ", 0.0, 'secret raw');";
}

burndot::DiscoverOptions minimax_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry())
        options.set_loaded(spec.id, spec.id == burndot::Source::MiniMax);
    return options;
}

std::vector<burndot::UsageRecord> read_all(const burndot::DiscoverResult& found,
                                           std::vector<burndot::Warning>& warnings) {
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        warnings.insert(warnings.end(), parsed.warnings.begin(), parsed.warnings.end());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    return rows;
}

}  // namespace

TEST(minimax_reads_one_record_per_call_and_never_writes_beside_the_database) {
    const auto home = scratch("minimax-home");
    make_minimax(home / ".minimax",
                 kSchema + usage("session_a", "'custom_provider:deepseek/deepseek-flash'", "176, 1610, 0, 31104, 20") +
                     // Reasoning within output is part of it; more than output is on top of it.
                     usage("session_a", "'minimax/MiniMax-M3'", "100, 50, 30, 0, 0") +
                     usage("session_a", "'minimax/MiniMax-M3'", "100, 50, 80, 0, 0") +
                     // A gateway's model id keeps its own slash; the session is gone from the session table.
                     usage("session_b", "'openrouter/anthropic/claude-opus-5.5'", "10, 5, 0, 0, 0") +
                     // No model, and no usable time: dated by the database file.
                     usage("session_a", "NULL", "7, 3, 0, 0, 0", "0") +
                     // Nothing spent, a fractional count, no session.
                     usage("session_a", "'minimax/MiniMax-M3'", "0, 0, 0, 0, 0") +
                     usage("session_a", "'minimax/MiniMax-M3'", "1.5, 1, 0, 0, 0") +
                     usage("", "'minimax/MiniMax-M3'", "1, 1, 0, 0, 0"));
    const auto folder = home / ".minimax" / "v2" / "sqlite";
    const auto before = snapshot(folder);
    const auto found = burndot::discover_logs(minimax_only(home));
    CHECK_EQ(found.files.size(), 1u);
    std::vector<burndot::Warning> warnings;
    const auto rows = read_all(found, warnings);
    CHECK(snapshot(folder) == before);
    CHECK_EQ(warnings.size(), 2u);
    for (const auto& warning : warnings) CHECK(warning.message.find("secret") == std::string::npos);
    CHECK_EQ(rows.size(), 5u);
    if (rows.size() == 5) {
        const auto& first = rows[0];
        CHECK(first.source == burndot::Source::MiniMax);
        CHECK_EQ(first.model, "deepseek-flash");
        CHECK_EQ(first.route_provider, "deepseek");
        CHECK_EQ(first.project, "acme");
        CHECK_EQ(first.session_id, "session_a");
        CHECK_EQ(first.dedup_key, "minimax:session_a:1");
        CHECK_EQ(first.timestamp_ms, 1796212800000LL);
        CHECK_EQ(first.input_tokens, 176);
        CHECK_EQ(first.output_tokens, 1610);
        CHECK_EQ(first.cache_read_tokens, 31104);
        CHECK_EQ(first.cache_creation_tokens, 20);
        CHECK(!first.stored_cost_usd.has_value());
        CHECK_EQ(rows[1].model, "MiniMax-M3");
        CHECK_EQ(rows[1].route_provider, "minimax");
        CHECK_EQ(rows[1].output_tokens, 50);
        CHECK_EQ(rows[2].output_tokens, 130);
        CHECK_EQ(rows[3].model, "anthropic/claude-opus-5.5");
        CHECK_EQ(rows[3].route_provider, "openrouter");
        CHECK_EQ(rows[3].project, "");
        CHECK_EQ(rows[4].model, "unknown");
        CHECK_EQ(rows[4].timestamp_ms, found.files[0].mtime_unix_ms);
    }
    std::filesystem::remove_all(home);
}

TEST(minimax_roots_follow_its_variables_and_a_root_counts_once) {
    const auto home = scratch("minimax-roots");
    make_minimax(home / ".minimax", kSchema + usage("session_a", "'minimax/MiniMax-M3'", "1, 1, 0, 0, 0"));
    make_minimax(home / "new", kSchema + usage("session_n", "'minimax/MiniMax-M3'", "2, 1, 0, 0, 0"));
    make_minimax(home / "old", kSchema + usage("session_o", "'minimax/MiniMax-M3'", "3, 1, 0, 0, 0"));
    // Not usage: a database elsewhere in the folder, and transcripts.
    std::filesystem::create_directories(home / ".minimax" / "v2" / "sessions");
    std::ofstream(home / ".minimax" / "v2" / "sessions" / "messages.jsonl") << "{}\n";
    std::ofstream(home / ".minimax" / "sqlite.db") << "x";
    auto options = minimax_only(home);
    std::vector<burndot::Warning> warnings;
    const auto only_input = [&](std::int64_t expected) {
        const auto rows = burndot::dedup_minimax(read_all(burndot::discover_logs(options), warnings));
        CHECK_EQ(rows.size(), 1u);
        if (rows.size() == 1) CHECK_EQ(rows[0].input_tokens, expected);
    };
    only_input(1);
    options.env_of(burndot::Source::MiniMax, 1) = burndot::path_to_utf8(home / "old");
    only_input(3);
    const std::string current = burndot::path_to_utf8(home / "new");
    options.env_of(burndot::Source::MiniMax, 0) = current + "," + current;
    only_input(2);
    CHECK(warnings.empty());

    // A database without the usage table is reported, not counted.
    make_minimax(home / "other", "CREATE TABLE something (id INTEGER);");
    options.env_of(burndot::Source::MiniMax, 0) = burndot::path_to_utf8(home / "other");
    CHECK(read_all(burndot::discover_logs(options), warnings).empty());
    CHECK_EQ(warnings.size(), 1u);
    std::filesystem::remove_all(home);
}
