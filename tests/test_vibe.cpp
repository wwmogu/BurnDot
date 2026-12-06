#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void put(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// A Vibe 2 session folder: meta.json beside messages.jsonl (never read).
void legacy_session(const std::filesystem::path& sessions, const std::string& folder, const std::string& meta) {
    put(sessions / folder / "meta.json", meta);
    put(sessions / folder / "messages.jsonl", R"({"role":"user","content":"secret prompt"})"
                                              "\n");
}

// A Vibe 3 session: meta.json, chunks (never read) and a generation's checkpoint.json.
void unified_session(const std::filesystem::path& sessions, const std::string& id, const std::string& generation,
                     const std::string& checkpoint, const std::string& meta) {
    const auto root = sessions / "unified" / id;
    if (!meta.empty()) put(root / "meta.json", meta);
    put(root / "chunks" / "ab.json", R"(["secret reply"])");
    put(root / "journal" / "0000000000000001.jsonl", "");
    put(root / "generations" / generation / "checkpoint.json", checkpoint);
}

std::string checkpoint(const std::string& usage) {
    return R"({"checkpoint_version":1,"context":{"messages":null},"compaction_count":0)" +
           (usage.empty() ? std::string() : R"(,"committed_token_usage":)" + usage) + R"(,"turn":{"type":"idle"}})";
}

burndot::DiscoverOptions vibe_only(const std::filesystem::path& home) {
    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry())
        options.set_loaded(spec.id, spec.id == burndot::Source::MistralVibe);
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

const burndot::UsageRecord* find(const std::vector<burndot::UsageRecord>& rows, const std::string& key) {
    for (const auto& row : rows)
        if (row.dedup_key == key) return &row;
    return nullptr;
}

}  // namespace

TEST(vibe_reads_session_totals_from_both_layouts_and_only_the_latest_generation) {
    const auto home = scratch("vibe-home");
    const auto sessions = home / ".vibe" / "logs" / "session";
    legacy_session(sessions, "session_20261201_100000_aaaa1111",
                   R"({"session_id":"aaaa1111-full","start_time":"2026-12-01T10:00:00Z",)"
                   R"("end_time":"2026-12-01T11:00:00Z","stats":{"steps":2,"session_prompt_tokens":5000,)"
                   R"("session_completion_tokens":300,"session_cached_tokens":4000},)"
                   R"("system_prompt":{"content":"secret system","role":"system"},)"
                   R"("config":{"active_model":"devstral-2"}})");
    // An older Vibe 2: no cached count, no end time, no model.
    legacy_session(sessions, "session_20261201_120000_bbbb2222",
                   R"({"session_id":"bbbb2222","start_time":"2026-12-01T12:00:00Z","end_time":null,)"
                   R"("stats":{"session_prompt_tokens":10,"session_completion_tokens":2}})");
    // No stats yet; unreadable counts.
    legacy_session(sessions, "session_20261201_130000_cccc3333", R"({"session_id":"cccc3333"})");
    legacy_session(sessions, "session_20261201_140000_dddd4444",
                   R"({"session_id":"dddd4444","stats":{"session_prompt_tokens":1.5}})");
    // Vibe 3: the older generation is never read.
    unified_session(sessions, "s1", "0000000000000002",
                    checkpoint(R"({"input_tokens":9000,"output_tokens":700,"cached_input_tokens":8000})"),
                    R"({"session_id":"s1","title":"secret title","config":{"active_model":"medium",)"
                    R"("model_name":"mistral-medium-latest"}})");
    put(sessions / "unified" / "s1" / "generations" / "0000000000000001" / "checkpoint.json",
        checkpoint(R"({"input_tokens":1,"output_tokens":1,"cached_input_tokens":0})"));
    std::filesystem::create_directories(sessions / "unified" / "s1" / "generations" / ".staging-0000000000000003-ab");
    // No usage yet; no meta.json; a newer checkpoint version.
    unified_session(sessions, "s2", "0000000000000001", checkpoint(""), "");
    unified_session(sessions, "s3", "0000000000000001",
                    checkpoint(R"({"input_tokens":40,"output_tokens":4,"cached_input_tokens":0})"), "");
    unified_session(sessions, "s4", "0000000000000001", R"({"checkpoint_version":2})", "");
    // A newer layout without generations: nothing listed.
    put(sessions / "unified" / "s5" / "CURRENT", R"({"layout":"log"})");
    put(sessions / "unified" / "s5" / "logs" / "0000000000000001-00000000000000000000000000000000.jsonl", "{}\n");

    std::vector<burndot::Warning> warnings;
    const auto found = burndot::discover_logs(vibe_only(home));
    CHECK_EQ(found.files.size(), 8u);
    auto rows = read_all(found, warnings);
    CHECK_EQ(rows.size(), 4u);
    CHECK_EQ(warnings.size(), 2u);
    for (const auto& warning : warnings) CHECK(warning.message.find("secret") == std::string::npos);

    const auto* full = find(rows, "vibe-legacy:aaaa1111-full");
    CHECK(full != nullptr);
    if (full) {
        CHECK(full->source == burndot::Source::MistralVibe);
        CHECK_EQ(full->session_id, "aaaa1111-full");
        CHECK_EQ(full->model, "devstral-2");
        CHECK_EQ(full->timestamp_ms, 1796122800000LL);
        CHECK_EQ(full->input_tokens, 1000);
        CHECK_EQ(full->cache_read_tokens, 4000);
        CHECK_EQ(full->output_tokens, 300);
        CHECK(full->project.empty());
    }
    const auto* old = find(rows, "vibe-legacy:bbbb2222");
    CHECK(old != nullptr);
    if (old) {
        CHECK_EQ(old->model, "unknown");
        CHECK_EQ(old->timestamp_ms, 1796126400000LL);
        CHECK_EQ(old->input_tokens, 10);
    }
    const auto* unified = find(rows, "vibe:s1");
    CHECK(unified != nullptr);
    if (unified) {
        CHECK_EQ(unified->session_id, "s1");
        CHECK_EQ(unified->model, "mistral-medium-latest");
        CHECK_EQ(unified->input_tokens, 1000);
        CHECK_EQ(unified->cache_read_tokens, 8000);
        CHECK_EQ(unified->output_tokens, 700);
        for (const auto& file : found.files)
            if (file.session_id == "s1") CHECK_EQ(unified->timestamp_ms, file.mtime_unix_ms);
    }
    const auto* bare = find(rows, "vibe:s3");
    CHECK(bare != nullptr);
    if (bare) CHECK_EQ(bare->model, "unknown");
    std::filesystem::remove_all(home);
}

TEST(vibe_home_and_a_session_folder_are_roots_and_a_session_counts_once) {
    const auto home = scratch("vibe-roots");
    const auto vibe_home = home / "vh";
    const auto sessions = vibe_home / "logs" / "session";
    unified_session(sessions, "s1", "0000000000000001",
                    checkpoint(R"({"input_tokens":40,"output_tokens":4,"cached_input_tokens":0})"), "");
    auto options = vibe_only(home);
    // VIBE_HOME names the home; a root may also be the session folder itself (a save_dir).
    options.env_of(burndot::Source::MistralVibe, 0) =
        burndot::path_to_utf8(vibe_home) + "," + burndot::path_to_utf8(sessions);
    std::vector<burndot::Warning> warnings;
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 2u);
    CHECK_EQ(found.searched.size(), 2u);
    const auto rows = burndot::dedup_vibe(read_all(found, warnings));
    CHECK_EQ(rows.size(), 1u);
    CHECK(warnings.empty());

    // With VIBE_HOME set, ~/.vibe is not searched.
    put(home / ".vibe" / "logs" / "session" / "x" / "meta.json",
        R"({"stats":{"session_prompt_tokens":1,"session_completion_tokens":1}})");
    CHECK_EQ(burndot::discover_logs(options).files.size(), 2u);
    options.env_of(burndot::Source::MistralVibe, 0).clear();
    CHECK_EQ(burndot::discover_logs(options).files.size(), 1u);
    std::filesystem::remove_all(home);
}

TEST(vibe_a_changed_model_in_meta_json_misses_the_cache_and_keeps_the_checkpoint_date) {
    const auto home = scratch("vibe-meta");
    const auto sessions = home / ".vibe" / "logs" / "session";
    unified_session(sessions, "s1", "0000000000000001",
                    checkpoint(R"({"input_tokens":40,"output_tokens":4,"cached_input_tokens":0})"),
                    R"({"session_id":"s1","config":{"model_name":"devstral-small"}})");
    const auto options = vibe_only(home);
    const auto first = burndot::discover_logs(options);
    CHECK_EQ(first.files.size(), 1u);
    std::vector<burndot::Warning> warnings;
    auto rows = read_all(first, warnings);
    CHECK_EQ(rows.size(), 1u);
    if (rows.size() == 1) CHECK_EQ(rows[0].model, "devstral-small");

    // Only meta.json changes (the model was switched); the checkpoint is untouched.
    put(sessions / "unified" / "s1" / "meta.json",
        R"({"session_id":"s1","config":{"model_name":"mistral-medium-latest"}})");
    const auto second = burndot::discover_logs(options);
    CHECK_EQ(second.files.size(), 1u);
    if (first.files.size() == 1 && second.files.size() == 1) {
        const auto& before = first.files[0];
        const auto& after = second.files[0];
        CHECK(after.size != before.size || after.mtime_ns != before.mtime_ns);
        CHECK(burndot::plan_cache_use(after, true, before.size, before.mtime_ns) != burndot::CacheUse::Reuse);
        CHECK_EQ(after.mtime_unix_ms, before.mtime_unix_ms);
        CHECK(after.companion.filename() == "meta.json");
    }
    rows = read_all(second, warnings);
    CHECK_EQ(rows.size(), 1u);
    if (rows.size() == 1 && second.files.size() == 1) {
        CHECK_EQ(rows[0].model, "mistral-medium-latest");
        CHECK_EQ(rows[0].timestamp_ms, second.files[0].mtime_unix_ms);
    }
    CHECK(warnings.empty());
    std::filesystem::remove_all(home);
}
