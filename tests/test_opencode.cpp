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

// OpenCode itself, played by a writable connection.
struct OpenCode {
    sqlite3* db = nullptr;
    explicit OpenCode(const std::filesystem::path& path) {
        std::filesystem::create_directories(path.parent_path());
        sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    }
    ~OpenCode() { sqlite3_close(db); }
    void run(const char* sql) { CHECK_EQ(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), SQLITE_OK); }
    // The older tables.
    void older() {
        run("CREATE TABLE session (id TEXT PRIMARY KEY, parent_id TEXT, directory TEXT, title TEXT, "
            "time_created INTEGER, time_updated INTEGER)");
        run("CREATE TABLE message (id TEXT PRIMARY KEY, session_id TEXT, time_created INTEGER, "
            "time_updated INTEGER, data TEXT)");
    }
    // The current tables.
    void current() {
        run("CREATE TABLE session_v2 (id TEXT PRIMARY KEY, parent_id TEXT, fork_session_id TEXT, "
            "fork_boundary TEXT, directory TEXT, title TEXT, time_created INTEGER, time_updated INTEGER)");
        run("CREATE TABLE session_message (id TEXT PRIMARY KEY, session_id TEXT, type TEXT, seq INTEGER, "
            "time_created INTEGER, time_updated INTEGER, data TEXT)");
        run("CREATE TABLE session_part (message_id TEXT, session_id TEXT, ordinal INTEGER, type TEXT, data TEXT)");
    }
};

// 2026-11-20T01:00:00Z and later, in ms.
constexpr long long kT0 = 1795136400000LL;

std::vector<burndot::UsageRecord> read_all(const burndot::DiscoverResult& found,
                                           std::vector<burndot::Warning>* warnings = nullptr) {
    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        if (warnings) warnings->insert(warnings->end(), parsed.warnings.begin(), parsed.warnings.end());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    return rows;
}

burndot::DiscoverOptions opencode_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry())
        options.set_loaded(spec.id, spec.id == burndot::Source::OpenCode);
    return options;
}

const burndot::UsageRecord* find(const std::vector<burndot::UsageRecord>& rows, const std::string& key) {
    for (const auto& row : rows)
        if (row.dedup_key == key) return &row;
    return nullptr;
}

}  // namespace

TEST(opencode_reads_both_table_generations_and_never_writes_beside_the_database) {
    const auto home = scratch("opencode-home");
    const auto data = home / ".local" / "share" / "opencode";
    {
        OpenCode oc(data / "opencode.db");
        oc.older();
        oc.current();
        oc.run("PRAGMA journal_mode=WAL");
        oc.run("INSERT INTO session VALUES ('ses_1', NULL, '/home/alice/acme', 'secret title', 1795136400000, 0)");
        oc.run(
            "INSERT INTO message VALUES "
            // Migrated to session_message under the same id: counted once.
            "('msg_a','ses_1',1795136401000,0,'{\"role\":\"assistant\",\"modelID\":\"claude-sonnet-4-5\","
            "\"providerID\":\"anthropic\",\"cost\":0.01,\"tokens\":{\"input\":10,\"output\":20,\"reasoning\":0,"
            "\"cache\":{\"read\":300,\"write\":40}}}'),"
            // Only in the older table.
            "('msg_old','ses_1',1795136402000,0,'{\"role\":\"assistant\",\"modelID\":\"gpt-5\",\"providerID\":"
            "\"openai\",\"tokens\":{\"input\":5,\"output\":6,\"reasoning\":0,\"cache\":{\"read\":0,\"write\":0}}}'),"
            "('msg_u','ses_1',1795136400500,0,'{\"role\":\"user\",\"text\":\"secret prompt\"}'),"
            "('msg_bad','ses_1',1795136403000,0,'not json')");
        oc.run(
            "INSERT INTO session_v2 VALUES "
            "('ses_1',NULL,NULL,NULL,'/home/alice/acme','secret title',1795136400000,0),"
            // A fork made at T0+10s: the rows it copied keep their older times.
            "('ses_f',NULL,'ses_1','{\"type\":\"through\",\"messageID\":\"msg_b\"}','/home/alice/acme/',"
            "'fork',1795136410000,0)");
        oc.run(
            "INSERT INTO session_message VALUES "
            "('msg_a','ses_1','assistant',1,1795136401000,0,'{\"agent\":\"build\",\"model\":{\"id\":"
            "\"claude-sonnet-4-5\",\"providerID\":\"anthropic\"},\"content\":[{\"type\":\"text\",\"text\":"
            "\"secret answer\"}],\"cost\":0.01,\"tokens\":{\"input\":10,\"output\":20,\"reasoning\":0,"
            "\"cache\":{\"read\":300,\"write\":40}},\"time\":{\"created\":1795136401000}}'),"
            "('msg_b','ses_1','assistant',2,1795136404000,0,'{\"model\":{\"id\":\"gpt-5\",\"providerID\":"
            "\"openai\"},\"cost\":0.02,\"tokens\":{\"input\":100,\"output\":50,\"reasoning\":25,\"cache\":"
            "{\"read\":1000,\"write\":0}}}'),"
            "('msg_c','ses_1','compaction',3,1795136405000,0,'{\"status\":\"completed\",\"summary\":\"secret\","
            "\"model\":{\"id\":\"gpt-5\",\"providerID\":\"openai\"},\"tokens\":{\"input\":70,\"output\":30,"
            "\"reasoning\":0,\"cache\":{\"read\":0,\"write\":0}}}'),"
            // Run through Claude Code, which logs it for the Claude source.
            "('msg_d','ses_1','assistant',4,1795136406000,0,'{\"model\":{\"id\":\"sonnet\",\"providerID\":"
            "\"claude-agent\"},\"tokens\":{\"input\":1,\"output\":1,\"reasoning\":0,\"cache\":{\"read\":0,"
            "\"write\":0}}}'),"
            // Cut off before its usage arrived.
            "('msg_e','ses_1','assistant',5,1795136407000,0,'{\"model\":{\"id\":\"gpt-5\",\"providerID\":"
            "\"openai\"}}'),"
            "('msg_u2','ses_1','user',6,1795136408000,0,'{\"text\":\"secret prompt\"}'),"
            // The fork's copy of msg_b, and one step of its own.
            "('evt_1_2','ses_f','assistant',2,1795136404000,0,'{\"model\":{\"id\":\"gpt-5\",\"providerID\":"
            "\"openai\"},\"tokens\":{\"input\":100,\"output\":50,\"reasoning\":25,\"cache\":{\"read\":1000,"
            "\"write\":0}}}'),"
            "('msg_f','ses_f','assistant',3,1795136411000,0,'{\"model\":{\"id\":\"gpt-5\",\"providerID\":"
            "\"openai\"},\"tokens\":{\"input\":7,\"output\":8,\"reasoning\":0,\"cache\":{\"read\":0,\"write\":0}}}')");
    }
    const auto before = snapshot(data);
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(burndot::discover_logs(opencode_only(home)), &warnings);
    CHECK(snapshot(data) == before);
    rows = burndot::dedup_opencode(std::move(rows));
    CHECK_EQ(rows.size(), 5u);

    const auto* a = find(rows, "opencode:msg_a");
    CHECK(a != nullptr);
    if (a) {
        CHECK(a->source == burndot::Source::OpenCode);
        CHECK_EQ(a->session_id, "ses_1");
        CHECK_EQ(a->project, "acme");
        CHECK_EQ(a->model, "claude-sonnet-4-5");
        CHECK_EQ(a->route_provider, "anthropic");
        CHECK_EQ(a->timestamp_ms, kT0 + 1000);
        CHECK_EQ(a->input_tokens, 10);
        CHECK_EQ(a->output_tokens, 20);
        CHECK_EQ(a->cache_read_tokens, 300);
        CHECK_EQ(a->cache_creation_tokens, 40);
        CHECK(a->stored_cost_usd.has_value() && *a->stored_cost_usd == 0.01);
    }
    CHECK(find(rows, "opencode:msg_old") != nullptr);
    // Reasoning is added to output and kept as its subset.
    const auto* b = find(rows, "opencode:msg_b");
    CHECK(b != nullptr);
    if (b) {
        CHECK_EQ(b->output_tokens, 75);
        CHECK_EQ(b->reasoning_tokens, 25);
        CHECK_EQ(b->cache_read_tokens, 1000);
    }
    CHECK(find(rows, "opencode:msg_c") != nullptr);
    const auto* f = find(rows, "opencode:msg_f");
    CHECK(f != nullptr);
    if (f) CHECK_EQ(f->session_id, "ses_f");
    CHECK(find(rows, "opencode:evt_1_2") == nullptr);
    CHECK(find(rows, "opencode:msg_d") == nullptr);

    // One row that is not JSON, and one note for the Claude Code rows.
    CHECK_EQ(warnings.size(), 2u);
    int skipped = 0;
    int info = 0;
    for (const auto& warning : warnings) {
        skipped += warning.kind == burndot::WarningKind::Skipped;
        info += warning.kind == burndot::WarningKind::Info;
    }
    CHECK_EQ(skipped, 1);
    CHECK_EQ(info, 1);
    std::filesystem::remove_all(home);
}

// The fields of a message are read from one JSON array per row (#298); each must keep the type json_extract
// gives it on its own: true as 1, a whole REAL as a count, text and fractions refused, an object as its text.
TEST(opencode_reads_each_json_field_with_the_type_sqlite_gives_it) {
    const auto home = scratch("opencode-types");
    const auto data = home / ".local" / "share" / "opencode";
    {
        OpenCode oc(data / "opencode.db");
        oc.current();
        oc.run("INSERT INTO session_v2 VALUES ('ses_1',NULL,NULL,NULL,'/home/alice/acme','t',1795136400000,0)");
        oc.run(
            "INSERT INTO session_message VALUES "
            "('m_bool','ses_1','assistant',1,1795136401000,0,'{\"model\":{\"id\":\"gpt-5\",\"providerID\":"
            "\"openai\"},\"tokens\":{\"input\":true,\"output\":false,\"reasoning\":null,\"cache\":{\"read\":2.0,"
            "\"write\":-3}},\"cost\":2}'),"
            "('m_obj','ses_1','assistant',2,1795136402000,0,'{\"model\":{\"id\":{\"name\":\"x\"},\"providerID\":"
            "\" open\\u0061i \"},\"tokens\":{\"input\":1e2,\"output\":9007199254740993}}'),"
            // No time_created: the JSON's time.created is used.
            "('m_time','ses_1','assistant',3,NULL,0,'{\"model\":{\"id\":\"gpt-\\u00e9\"},\"time\":{\"created\":"
            "1795136403000},\"tokens\":{\"input\":4}}'),"
            "('m_frac','ses_1','assistant',4,1795136404000,0,'{\"tokens\":{\"input\":1.5}}'),"
            "('m_text','ses_1','assistant',5,1795136405000,0,'{\"tokens\":{\"input\":\"7\"}}'),"
            "('m_big','ses_1','assistant',6,1795136406000,0,'{\"tokens\":{\"input\":18446744073709551615}}'),"
            "('m_null','ses_1','assistant',7,1795136407000,0,NULL),"
            "('m_bad','ses_1','assistant',8,1795136408000,0,'{\"tokens\":')");
    }
    std::vector<burndot::Warning> warnings;
    const auto rows = read_all(burndot::discover_logs(opencode_only(home)), &warnings);
    CHECK_EQ(rows.size(), 3u);
    const auto* b = find(rows, "opencode:m_bool");
    CHECK(b != nullptr);
    if (b) {
        CHECK_EQ(b->input_tokens, 1);
        CHECK_EQ(b->output_tokens, 0);
        CHECK_EQ(b->reasoning_tokens, 0);
        CHECK_EQ(b->cache_read_tokens, 2);
        CHECK_EQ(b->cache_creation_tokens, 0);
        CHECK(b->stored_cost_usd.has_value() && *b->stored_cost_usd == 2.0);
        CHECK_EQ(b->timestamp_ms, kT0 + 1000);
    }
    const auto* o = find(rows, "opencode:m_obj");
    CHECK(o != nullptr);
    if (o) {
        CHECK_EQ(o->model, "{\"name\":\"x\"}");
        CHECK_EQ(o->route_provider, "openai");
        CHECK_EQ(o->input_tokens, 100);
        CHECK_EQ(o->output_tokens, 9007199254740993LL);
    }
    const auto* t = find(rows, "opencode:m_time");
    CHECK(t != nullptr);
    if (t) {
        CHECK_EQ(t->model, "gpt-\xC3\xA9");
        CHECK_EQ(t->timestamp_ms, kT0 + 3000);
        CHECK_EQ(t->input_tokens, 4);
    }
    // Two rows that are not JSON, three with a count that is not a whole number.
    CHECK_EQ(warnings.size(), 2u);
    bool not_json = false;
    bool bad = false;
    for (const auto& warning : warnings) {
        not_json = not_json || warning.message.starts_with("2 message(s) are not valid JSON");
        bad = bad || warning.message.starts_with("3 message(s) have an unsupported token count");
    }
    CHECK(not_json);
    CHECK(bad);
    std::filesystem::remove_all(home);
}

TEST(opencode_finds_channel_databases_and_reports_one_without_messages) {
    const auto home = scratch("opencode-dirs");
    const auto data = home / "oc-data";
    {
        OpenCode oc(data / "opencode-beta.db");
        oc.current();
        oc.run(
            "INSERT INTO session_message VALUES ('msg_1','ses_1','assistant',1,1795136401000,0,"
            "'{\"model\":{\"id\":\"gpt-5\",\"providerID\":\"openai\"},\"tokens\":{\"input\":3,\"output\":4,"
            "\"reasoning\":0,\"cache\":{\"read\":0,\"write\":0}}}')");
        // A fractional count is reported, not guessed.
        oc.run(
            "INSERT INTO session_message VALUES ('msg_2','ses_1','assistant',2,1795136402000,0,"
            "'{\"model\":{\"id\":\"gpt-5\"},\"tokens\":{\"input\":1.5,\"output\":4,\"reasoning\":0,"
            "\"cache\":{\"read\":0,\"write\":0}}}')");
    }
    {
        // Not an OpenCode database name: never listed.
        OpenCode other(data / "other.db");
        other.current();
    }
    auto options = opencode_only(home);
    options.env_of(burndot::Source::OpenCode, 0) = burndot::path_to_utf8(data);
    std::vector<burndot::Warning> warnings;
    auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 1u);
    auto rows = read_all(found, &warnings);
    CHECK_EQ(rows.size(), 1u);
    if (!rows.empty()) {
        CHECK_EQ(rows[0].input_tokens, 3);
        // No session table: no project; no cost: priced from the table.
        CHECK_EQ(rows[0].project, "");
        CHECK(!rows[0].stored_cost_usd.has_value());
    }
    CHECK_EQ(warnings.size(), 1u);

    // The XDG data home, when set, holds the opencode folder.
    const auto xdg = home / "xdg";
    { OpenCode empty(xdg / "opencode" / "opencode.db"); }
    options.env_of(burndot::Source::OpenCode, 0).clear();
    options.env_of(burndot::Source::OpenCode, 1) = burndot::path_to_utf8(xdg);
    found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 1u);
    warnings.clear();
    rows = read_all(found, &warnings);
    CHECK(rows.empty());
    CHECK_EQ(warnings.size(), 1u);
    std::filesystem::remove_all(home);
}
