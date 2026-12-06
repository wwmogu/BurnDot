#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/scan.hpp"
#include "burndot/time.hpp"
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

struct Conversation {
    const char* id;
    std::string context;  // empty: NULL
    const char* created_at;
    const char* updated_at;  // nullptr: NULL
};

// Forge's .forge.db, played by a writable connection.
void make_forge(const std::filesystem::path& path, const std::vector<Conversation>& conversations) {
    std::filesystem::create_directories(path.parent_path());
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    CHECK_EQ(sqlite3_exec(db,
                          "PRAGMA journal_mode=WAL;"
                          "CREATE TABLE conversations (conversation_id TEXT PRIMARY KEY NOT NULL, title TEXT, "
                          "workspace_id BIGINT NOT NULL, context TEXT, created_at TIMESTAMP NOT NULL, updated_at "
                          "TIMESTAMP, metrics TEXT);",
                          nullptr, nullptr, nullptr),
             SQLITE_OK);
    sqlite3_stmt* insert = nullptr;
    sqlite3_prepare_v2(db, "INSERT INTO conversations VALUES (?, 'secret title', 7, ?, ?, ?, '{}')", -1, &insert,
                       nullptr);
    for (const auto& conversation : conversations) {
        sqlite3_bind_text(insert, 1, conversation.id, -1, SQLITE_TRANSIENT);
        if (conversation.context.empty())
            sqlite3_bind_null(insert, 2);
        else
            sqlite3_bind_text(insert, 2, conversation.context.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(insert, 3, conversation.created_at, -1, SQLITE_TRANSIENT);
        if (conversation.updated_at)
            sqlite3_bind_text(insert, 4, conversation.updated_at, -1, SQLITE_TRANSIENT);
        else
            sqlite3_bind_null(insert, 4);
        CHECK_EQ(sqlite3_step(insert), SQLITE_DONE);
        sqlite3_reset(insert);
    }
    sqlite3_finalize(insert);
    sqlite3_close(db);
}

// One stored message: its text (never read) and, when given, the usage Forge recorded for it.
std::string message(const char* role, const char* model, const char* usage) {
    std::string entry = std::string(R"({"message":{"text":{"role":")") + role + R"(","content":"secret text")" +
                        (model ? std::string(R"(,"model":")") + model + "\"" : "") + "}}";
    if (usage) entry += std::string(R"(,"usage":)") + usage;
    return entry + "}";
}

std::string context(const std::vector<std::string>& messages) {
    std::string body = R"({"conversation_id":"x","messages":[)";
    for (std::size_t i = 0; i < messages.size(); ++i) body += (i ? "," : "") + messages[i];
    return body + "]}";
}

burndot::DiscoverOptions forge_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry()) options.set_loaded(spec.id, spec.id == burndot::Source::Forge);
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

TEST(forge_reads_each_messages_usage_and_never_writes_beside_the_database) {
    const auto home = scratch("forge-home");
    const auto folder = home / ".forge";
    make_forge(folder / ".forge.db",
               {
                   {"c1",
                    context({message("User", nullptr, nullptr),
                             message("Assistant", "claude-sonnet-4-5",
                                     R"({"prompt_tokens":{"actual":5000},"completion_tokens":{"actual":300},)"
                                     R"("total_tokens":{"actual":5300},"cached_tokens":{"actual":4000},"cost":0.012})"),
                             // Older files wrote the variant capitalized; no cost; no model.
                             message("Assistant", nullptr,
                                     R"({"prompt_tokens":{"Actual":100},"completion_tokens":{"Actual":20},)"
                                     R"("total_tokens":{"Actual":120},"cached_tokens":{"Actual":0}})"),
                             // Forge's own estimate: not counted.
                             message("Assistant", "gpt-5",
                                     R"({"prompt_tokens":{"approx":900},"completion_tokens":{"approx":50},)"
                                     R"("total_tokens":{"approx":950},"cached_tokens":{"approx":0}})"),
                             // A count Forge never wrote: reported.
                             message("Assistant", "gpt-5", R"({"prompt_tokens":{"actual":-1.5}})")}),
                    "2026-11-30 08:00:00", "2026-12-01 10:00:00.123456"},
                   // Not updated yet: dated when created. A message without usage is nothing.
                   {"c2",
                    context({message("Assistant", "gpt-5",
                                     R"({"prompt_tokens":{"actual":10},"completion_tokens":{"actual":2}})"),
                             message("Assistant", "gpt-5", nullptr)}),
                    "2026-12-01 11:00:00", nullptr},
                   // No context, broken context: nothing, and the rest is still read.
                   {"c3", "", "2026-12-01 12:00:00", nullptr},
                   {"c4", "{not json", "2026-12-01 12:00:00", nullptr},
               });
    const auto before = snapshot(folder);
    std::vector<burndot::Warning> warnings;
    const auto found = burndot::discover_logs(forge_only(home));
    CHECK_EQ(found.files.size(), 1u);
    auto rows = read_all(found, warnings);
    CHECK(snapshot(folder) == before);
    CHECK_EQ(rows.size(), 3u);
    CHECK_EQ(warnings.size(), 2u);
    if (rows.size() == 3) {
        const auto& first = rows[0];
        CHECK(first.source == burndot::Source::Forge);
        CHECK_EQ(first.dedup_key, "forge:c1:1");
        CHECK_EQ(first.session_id, "c1");
        CHECK(first.project.empty());
        CHECK_EQ(first.model, "claude-sonnet-4-5");
        CHECK_EQ(first.timestamp_ms, 1796119200123LL);
        CHECK_EQ(first.input_tokens, 1000);
        CHECK_EQ(first.cache_read_tokens, 4000);
        CHECK_EQ(first.cache_creation_tokens, 0);
        CHECK_EQ(first.output_tokens, 300);
        CHECK(first.stored_cost_usd.has_value() && *first.stored_cost_usd == 0.012);
        CHECK_EQ(rows[1].dedup_key, "forge:c1:2");
        CHECK_EQ(rows[1].model, "unknown");
        CHECK_EQ(rows[1].input_tokens, 100);
        CHECK(!rows[1].stored_cost_usd.has_value());
        CHECK_EQ(rows[2].dedup_key, "forge:c2:0");
        CHECK_EQ(rows[2].timestamp_ms, 1796122800000LL);
        CHECK_EQ(rows[2].input_tokens, 10);
        CHECK_EQ(rows[2].output_tokens, 2);
    }
    for (const auto& warning : warnings) CHECK(warning.message.find("secret") == std::string::npos);
    std::filesystem::remove_all(home);
}

TEST(forge_reads_both_default_folders_once_and_reports_an_unknown_schema) {
    const auto home = scratch("forge-roots");
    const std::string usage = R"({"prompt_tokens":{"actual":10},"completion_tokens":{"actual":1}})";
    // An older Forge used ~/forge; a copy of the same conversation in both counts once.
    make_forge(home / "forge" / ".forge.db",
               {{"c1", context({message("Assistant", "m", usage.c_str())}), "2026-12-01 10:00:00", nullptr}});
    make_forge(home / ".forge" / ".forge.db",
               {{"c1", context({message("Assistant", "m", usage.c_str())}), "2026-12-01 10:00:00", nullptr},
                {"c2", context({message("Assistant", "m", usage.c_str())}), "2026-12-01 10:00:00", nullptr}});
    auto options = forge_only(home);
    std::vector<burndot::Warning> warnings;
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    auto rows = burndot::dedup_forge(read_all(found, warnings));
    CHECK_EQ(rows.size(), 2u);
    CHECK(warnings.empty());

    // FORGE_CONFIG replaces both defaults.
    const auto other = home / "other";
    std::filesystem::create_directories(other);
    sqlite3* db = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(other / ".forge.db").c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                    nullptr);
    sqlite3_exec(db, "CREATE TABLE conversations (conversation_id TEXT, title TEXT)", nullptr, nullptr, nullptr);
    sqlite3_close(db);
    options.env_of(burndot::Source::Forge, 0) = burndot::path_to_utf8(other);
    warnings.clear();
    const auto configured = burndot::discover_logs(options);
    CHECK_EQ(configured.files.size(), 1u);
    rows = read_all(configured, warnings);
    CHECK(rows.empty());
    CHECK_EQ(warnings.size(), 1u);
    std::filesystem::remove_all(home);
}

// Forge keeps no time per message: a message is dated by the scan that first sees it, so continuing a
// conversation no longer moves its earlier messages to the new day (#319).
TEST(forge_keeps_each_message_on_the_day_a_scan_first_saw_it) {
    const auto home = scratch("forge-growth");
    const auto db = home / ".forge" / ".forge.db";
    const std::string first =
        message("Assistant", "gpt-5", R"({"prompt_tokens":{"actual":10},"completion_tokens":{"actual":2}})");
    const std::string second =
        message("Assistant", "gpt-5", R"({"prompt_tokens":{"actual":30},"completion_tokens":{"actual":4}})");
    make_forge(db, {{"c1", context({first}), "2026-12-01 08:00:00", "2026-12-01 10:00:00"}});
    burndot::LoadOptions options;
    options.discover = forge_only(home);
    options.data_dir = home / "data";
    auto before = burndot::load_usage(options);
    CHECK_EQ(before.records.size(), 1u);

    sqlite3* handle = nullptr;
    sqlite3_open_v2(burndot::path_to_utf8(db).c_str(), &handle, SQLITE_OPEN_READWRITE, nullptr);
    const std::string sql = "UPDATE conversations SET updated_at = '2026-12-03 10:00:00', context = '" +
                            context({first, second}) + "' WHERE conversation_id = 'c1'";
    CHECK_EQ(sqlite3_exec(handle, sql.c_str(), nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(handle);

    auto after = burndot::load_usage(options);
    CHECK_EQ(after.records.size(), 2u);
    for (const auto& record : after.records) {
        std::int64_t expected = 0;
        CHECK(burndot::parse_timestamp_ms(record.input_tokens == 10 ? "2026-12-01T10:00:00Z" : "2026-12-03T10:00:00Z",
                                          expected));
        CHECK_EQ(record.timestamp_ms, expected);
    }
    std::filesystem::remove_all(home);
}
