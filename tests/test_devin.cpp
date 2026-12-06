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

// Devin CLI, played by a writable connection.
void make_devin(const std::filesystem::path& path, const std::string& sql) {
    std::filesystem::create_directories(path.parent_path());
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    CHECK_EQ(sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(db);
}

const char* kSchema =
    "PRAGMA journal_mode=WAL;"
    "CREATE TABLE sessions (id TEXT PRIMARY KEY, working_directory TEXT NOT NULL, backend_type TEXT, model TEXT "
    "NOT NULL, agent_mode TEXT, created_at INTEGER NOT NULL, last_activity_at INTEGER NOT NULL, title TEXT, "
    "main_chain_id INTEGER, hidden INTEGER NOT NULL DEFAULT 0, metadata TEXT);"
    "CREATE TABLE prompt_history (id INTEGER PRIMARY KEY AUTOINCREMENT, content TEXT NOT NULL, timestamp INTEGER "
    "NOT NULL, session_id TEXT NOT NULL, is_shell INTEGER NOT NULL DEFAULT 0);"
    "CREATE TABLE message_nodes (row_id INTEGER PRIMARY KEY AUTOINCREMENT, session_id TEXT NOT NULL, node_id "
    "INTEGER NOT NULL, parent_node_id INTEGER, chat_message TEXT NOT NULL, created_at INTEGER NOT NULL, metadata "
    "TEXT, UNIQUE(session_id, node_id));"
    "INSERT INTO sessions (id, working_directory, model, created_at, last_activity_at, title, main_chain_id) VALUES "
    "('s1', '/home/alice/acme', 'swe-2-high', 1795150000, 1795150900, 'secret title', 7),"
    "('s2', 'C:\\Users\\alice\\acme\\', 'gpt-5', 1795150000000, 1795150950000, NULL, 1);"
    "INSERT INTO prompt_history (content, timestamp, session_id) VALUES ('secret prompt', 1795150000, 's1');";

// One assistant node with Devin's usage metadata.
std::string assistant(const char* request, const char* model, const char* created, const char* metrics) {
    std::string meta = "{";
    if (request) meta += std::string("\"request_id\":\"") + request + "\",";
    if (model) meta += std::string("\"generation_model\":\"") + model + "\",";
    if (created) meta += std::string("\"created_at\":") + created + ",";
    meta += std::string("\"metrics\":") + metrics + "}";
    return "{\"role\":\"assistant\",\"content\":\"secret reply\",\"tool_calls\":[{\"name\":\"exec\"}],\"metadata\":" +
           meta + "}";
}

std::string node(const char* session, int id, const std::string& message) {
    std::string escaped;
    for (char c : message) {
        escaped += c;
        if (c == '\'') escaped += '\'';
    }
    return std::string("INSERT INTO message_nodes (session_id, node_id, chat_message, created_at) VALUES ('") +
           session + "'," + std::to_string(id) + ",'" + escaped + "',1);";
}

burndot::DiscoverOptions devin_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Devin);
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

constexpr const char* kR1 =
    R"({"input_tokens":100,"output_tokens":20,"cache_read_tokens":400,"cache_creation_tokens":null})";

}  // namespace

TEST(devin_reads_each_request_once_and_never_writes_beside_the_database) {
    const auto home = scratch("devin-home");
    const auto folder = home / ".local" / "share" / "devin" / "cli";
    std::string sql = kSchema;
    sql += node("s1", 1, R"({"role":"system","content":"secret system"})");
    sql += node("s1", 2, R"({"role":"user","content":"secret prompt","metadata":{"is_user_input":true}})");
    sql += node("s1", 3, assistant("r1", "swe-2-high", "\"2026-11-20T05:00:01Z\"", kR1));
    // A retry of the same request: a sibling node with the same id and metrics counts once.
    sql += node("s1", 4, assistant("r1", "swe-2-high", "\"2026-11-20T05:00:01Z\"", kR1));
    sql += node("s1", 5, R"({"role":"tool","content":"secret output"})");
    // A branch off the main chain is another request; cache writes are kept apart from input.
    sql += node("s1", 6,
                assistant("r2", "claude-sonnet-4-5", "\"2026-11-20T05:00:03.500Z\"",
                          R"({"input_tokens":30,"output_tokens":5,"cache_read_tokens":null,"cache_creation_tokens":50})"));
    // No model and no time on the node: the session's model and last activity (seconds).
    sql += node("s1", 7, assistant("r3", nullptr, nullptr, R"({"input_tokens":7,"output_tokens":3})"));
    // No request id: keyed by its node. A time in milliseconds.
    sql += node("s1", 8, assistant(nullptr, "swe-2-high", "1795150805000", R"({"input_tokens":1,"output_tokens":1})"));
    // All zero: not a request.
    sql += node("s1", 9, assistant("r4", "swe-2-high", nullptr, R"({"input_tokens":0,"output_tokens":0})"));
    // Not JSON: left out without failing the query.
    sql += node("s1", 10, "{not json");
    // A fractional count: reported.
    sql += node("s1", 11, assistant("r5", "swe-2-high", nullptr, R"({"input_tokens":1.5,"output_tokens":1})"));
    // Another session with a Windows folder and only session times in milliseconds.
    sql += node("s2", 1, assistant("r6", nullptr, nullptr, R"({"input_tokens":9,"output_tokens":2})"));
    make_devin(folder / "sessions.db", sql);
    // Devin's other files are never listed.
    std::filesystem::create_directories(folder / "transcripts");
    std::ofstream(folder / "transcripts" / "s1.json") << R"({"steps":[{"metrics":{"prompt_tokens":999}}]})";
    const auto before = snapshot(folder);

    const auto found = burndot::discover_logs(devin_only(home));
    CHECK_EQ(found.files.size(), 1u);
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(found, warnings);
    CHECK(snapshot(folder) == before);
    CHECK_EQ(warnings.size(), 1u);
    CHECK_EQ(rows.size(), 5u);
    if (rows.size() == 5) {
        const auto& first = rows[0];
        CHECK(first.source == burndot::Source::Devin);
        CHECK_EQ(first.dedup_key, "devin:r1");
        CHECK_EQ(first.session_id, "s1");
        CHECK_EQ(first.project, "acme");
        CHECK_EQ(first.model, "swe-2-high");
        CHECK_EQ(first.timestamp_ms, 1795150801000LL);
        CHECK_EQ(first.input_tokens, 100);
        CHECK_EQ(first.output_tokens, 20);
        CHECK_EQ(first.cache_read_tokens, 400);
        CHECK_EQ(first.cache_creation_tokens, 0);
        CHECK(!first.stored_cost_usd.has_value());
        CHECK_EQ(rows[1].dedup_key, "devin:r2");
        CHECK_EQ(rows[1].model, "claude-sonnet-4-5");
        CHECK_EQ(rows[1].timestamp_ms, 1795150803500LL);
        CHECK_EQ(rows[1].input_tokens, 30);
        CHECK_EQ(rows[1].cache_creation_tokens, 50);
        CHECK_EQ(rows[1].cache_read_tokens, 0);
        CHECK_EQ(rows[2].model, "swe-2-high");
        CHECK_EQ(rows[2].timestamp_ms, 1795150900000LL);
        CHECK_EQ(rows[3].dedup_key, std::string("devin:node:s1\x1f") + "8");
        CHECK_EQ(rows[3].timestamp_ms, 1795150805000LL);
        CHECK_EQ(rows[4].session_id, "s2");
        CHECK_EQ(rows[4].project, "acme");
        CHECK_EQ(rows[4].model, "gpt-5");
        CHECK_EQ(rows[4].timestamp_ms, 1795150950000LL);
    }
    for (const auto& row : rows) {
        CHECK(row.model.find("secret") == std::string::npos);
        CHECK(row.project.find("secret") == std::string::npos);
    }
    std::filesystem::remove_all(home);
}

TEST(devin_finds_its_folders_and_counts_a_request_once_across_roots) {
    const auto home = scratch("devin-roots");
    std::string sql = kSchema;
    sql += node("s1", 1, assistant("r1", "swe-2-high", "\"2026-11-20T05:00:01Z\"", kR1));
    const auto roaming = home / "Roaming";
    make_devin(roaming / "devin" / "cli" / "sessions.db", sql);
    make_devin(home / "xdg" / "devin" / "cli" / "sessions.db", sql);

    // Windows: the roaming folder, beside the Linux default.
    auto options = devin_only(home);
    options.roaming = roaming;
    std::vector<burndot::Warning> warnings;
    auto rows = burndot::dedup_devin(read_all(burndot::discover_logs(options), warnings));
    CHECK_EQ(rows.size(), 1u);
    CHECK(warnings.empty());

    // XDG_DATA_HOME replaces ~/.local/share; a copy of the same request in two roots counts once.
    options.env_of(burndot::Source::Devin, 1) = burndot::path_to_utf8(home / "xdg");
    auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    rows = burndot::dedup_devin(read_all(found, warnings));
    CHECK_EQ(rows.size(), 1u);

    // DEVIN_DATA_DIR replaces every default, the roaming folder included.
    options.env_of(burndot::Source::Devin, 0) = burndot::path_to_utf8(home / "xdg" / "devin");
    found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 1u);
    if (!found.files.empty()) CHECK(found.files[0].path == home / "xdg" / "devin" / "cli" / "sessions.db");

    // Without a roaming folder or a variable, nothing outside ~/.local/share/devin is found.
    burndot::DiscoverOptions plain = devin_only(home);
    CHECK(burndot::discover_logs(plain).files.empty());
    std::filesystem::remove_all(home);
}

TEST(devin_reports_a_database_without_message_nodes) {
    const auto home = scratch("devin-old");
    const auto root = home / "dv";
    make_devin(root / "cli" / "sessions.db", "CREATE TABLE sessions (id TEXT PRIMARY KEY, model TEXT)");
    auto options = devin_only(home);
    options.env_of(burndot::Source::Devin, 0) = burndot::path_to_utf8(root);
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(burndot::discover_logs(options), warnings);
    CHECK(rows.empty());
    CHECK_EQ(warnings.size(), 1u);
    std::filesystem::remove_all(home);
}
