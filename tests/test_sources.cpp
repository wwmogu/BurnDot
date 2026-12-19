#include "test_runner.hpp"

#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include <zstd.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {

std::int64_t stamp(const char* text) {
    std::int64_t value = 0;
    CHECK(burndot::parse_timestamp_ms(text, value));
    return value;
}

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-src-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void write_file(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << body;
}

std::string compress_frame(const std::string& text) {
    std::string out(ZSTD_compressBound(text.size()), '\0');
    const std::size_t n = ZSTD_compress(out.data(), out.size(), text.data(), text.size(), 1);
    CHECK(!ZSTD_isError(n));
    out.resize(n);
    return out;
}

burndot::PriceTable prices() {
    burndot::PriceTable table;
    CHECK(table.load_embedded());
    return table;
}

}  // namespace

TEST(the_roaming_folder_is_read_once_and_must_be_absolute) {
    const auto absolute = std::filesystem::temp_directory_path() / "alice-roaming";
    std::vector<std::string> asked;
    auto from = [&](std::string value) {
        return [&asked, value](const char* name) {
            asked.push_back(name);
            return value;
        };
    };
    CHECK(burndot::roaming_folder(from(burndot::path_to_utf8(absolute))) == absolute);
    CHECK_EQ(asked.size(), 1u);
    CHECK(burndot::roaming_folder(from("")).empty());
    CHECK(burndot::roaming_folder(from("  ")).empty());
    CHECK(burndot::roaming_folder(from("relative/roaming")).empty());
    // The local folder follows the same rules, from its own variable.
    asked.clear();
    CHECK(burndot::local_app_data_folder(from(burndot::path_to_utf8(absolute))) == absolute);
    CHECK_EQ(asked.size(), 1u);
    if (!asked.empty()) CHECK(std::string(asked[0]) != "APPDATA");
    CHECK(burndot::local_app_data_folder(from("relative/local")).empty());
}

TEST(source_env_is_read_by_the_registry_names) {
    burndot::DiscoverOptions options;
    burndot::read_source_env(options, [](const char* name) { return std::string("value of ") + name; });
    CHECK_EQ(options.env_of(burndot::Source::Claude, 0), "value of CLAUDE_CONFIG_DIR");
    CHECK_EQ(options.env_of(burndot::Source::Codex, 0), "value of CODEX_HOME");
    CHECK_EQ(options.env_of(burndot::Source::Grok, 0), "value of GROK_HOME");
    CHECK_EQ(options.env_of(burndot::Source::Pi, 0), "value of PI_CODING_AGENT_SESSION_DIR");
    CHECK_EQ(options.env_of(burndot::Source::Pi, 1), "value of PI_CODING_AGENT_DIR");
    CHECK_EQ(options.env_of(burndot::Source::Pi, 2), "value of PI_AGENT_DIR");
    CHECK_EQ(options.env_of(burndot::Source::Dsh, 0), "value of DSH_HOME");
    CHECK_EQ(options.env_of(burndot::Source::Antigravity, 0), "value of ANTIGRAVITY_DATA_DIR");
    // A row with no second variable leaves that slot unset.
    CHECK(options.env_of(burndot::Source::Claude, 1).empty());
    // "value of ..." is relative, so neither app data folder is set.
    CHECK(options.roaming.empty());
    CHECK(options.local_app_data.empty());
    // Every source is loaded unless a caller turns it off.
    for (const auto& spec : burndot::source_registry()) CHECK(options.loads(spec.id));
    options.set_loaded(burndot::Source::Grok, false);
    CHECK(!options.loads(burndot::Source::Grok));
}

TEST(source_registry_keeps_the_022_mask_bits) {
    const auto registry = burndot::source_registry();
    CHECK_EQ(registry.size(), 26u);
    int mask = 0;
    for (const auto& spec : registry) {
        CHECK_EQ(spec.mask_bit, 1 << static_cast<int>(spec.id));
        mask |= spec.mask_bit;
        CHECK(burndot::source_spec(spec.id).key == spec.key);
        // Every row parses its own logs, its own SQLite rows or its own SQLite queries, exactly one of them,
        // and dedups them; only self-contained rows may be tail-read.
        // OpenClaw alone has JSONL transcripts and SQLite stores.
        CHECK_EQ((spec.parse != nullptr) + (spec.sqlite.parse != nullptr) + (spec.sqlite.read != nullptr),
                 spec.id == burndot::Source::OpenClaw ? 2 : 1);
        if (spec.sqlite.parse) CHECK(spec.sqlite.table && !spec.sqlite.columns.empty());
        CHECK(spec.dedup != nullptr);
        CHECK(burndot::discover_function(spec.id) != nullptr);
        CHECK_EQ(spec.tail_reads, spec.id == burndot::Source::Claude || spec.id == burndot::Source::Grok);
        // Only the six sources read before #246 start on; every later source starts off.
        CHECK_EQ(spec.on_by_default, static_cast<int>(spec.id) <= static_cast<int>(burndot::Source::Antigravity));
    }
    CHECK_EQ(mask, burndot::kAllSourceMask);
    CHECK_EQ(burndot::default_source_mask(), 0x3F);
    CHECK_EQ(std::string(burndot::source_name(burndot::Source::Claude)), "claude");
    CHECK_EQ(std::string(burndot::source_name(burndot::Source::Pi)), "pi");
    CHECK_EQ(std::string(burndot::source_name(burndot::Source::Dsh)), "dsh");
    CHECK_EQ(std::string(burndot::source_name(burndot::Source::Antigravity)), "antigravity");
    burndot::Source parsed;
    CHECK(burndot::source_from_name("DSH", parsed));
    CHECK(parsed == burndot::Source::Dsh);

    auto root = scratch("mask");
    write_file(root / "settings.json", "{\"ballSources\":7,\"ballFace\":\"weekCost\"}\n");
    auto saved = burndot::load_settings(root);
    CHECK_EQ(saved.ball_sources, 7);
    CHECK_EQ(saved.ball_face, "weekCost");
    CHECK(!saved.exclude_cn_holidays);
    write_file(root / "settings.json", "{\"language\":\"en\"}\n");
    auto missing = burndot::load_settings(root);
    CHECK_EQ(missing.ball_sources, burndot::default_source_mask());
    CHECK_EQ(burndot::Settings{}.ball_sources, burndot::default_source_mask());
    saved.exclude_cn_holidays = true;
    saved.ball_sources = 31;
    std::string error;
    CHECK(burndot::save_settings(root, saved, error));
    auto again = burndot::load_settings(root);
    CHECK_EQ(again.ball_sources, 31);
    CHECK(again.exclude_cn_holidays);
    std::filesystem::remove_all(root);
}

TEST(pi_counts_every_branch_and_dedupes_cloned_ids) {
    const char* branched =
        "{\"type\":\"session\",\"version\":3,\"id\":\"sess\",\"timestamp\":\"2026-12-01T00:00:00.000Z\",\"cwd\":\"/"
        "work\"}\n"
        "{\"type\":\"message\",\"id\":\"u\",\"parentId\":null,\"timestamp\":\"2026-12-01T00:00:01.000Z\","
        "\"message\":{\"role\":\"user\",\"content\":\"hi\"}}\n"
        "{\"type\":\"message\",\"id\":\"left\",\"parentId\":\"u\",\"timestamp\":\"2026-12-01T00:00:02.000Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"pi-model\",\"timestamp\":1764547202000,"
        "\"usage\":{\"input\":10,\"output\":4,\"cacheRead\":1,\"cacheWrite\":2,\"cacheWrite1h\":2,\"reasoning\":1,"
        "\"totalTokens\":17},\"cost\":{\"input\":0.3,\"output\":0.2,\"cacheRead\":0,\"cacheWrite\":0,\"total\":0.5}}}\n"
        "{\"type\":\"message\",\"id\":\"right\",\"parentId\":\"u\",\"timestamp\":\"2026-12-01T00:00:03.000Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"pi-model\","
        "\"usage\":{\"input\":7,\"output\":3,\"cacheRead\":0,\"cacheWrite\":0,\"totalTokens\":10},"
        "\"cost\":{\"total\":0.2}}}\n"
        "{\"type\":\"custom\",\"id\":\"note\",\"parentId\":\"right\"}\n"
        "{\"type\":\"message\",\"id\":\"nousage\",\"parentId\":\"right\",\"timestamp\":\"2026-12-01T00:00:04.000Z\","
        "\"message\":{\"role\":\"assistant\",\"content\":\"no usage\"}}\n"
        "{\"type\":\"message\",\"id\":\"torn\",\"parentId\":\"right\"";
    auto parsed = burndot::parse_pi_jsonl(branched, "--work--", "branched.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 2u);
    CHECK(!parsed.warnings.empty());
    std::int64_t input = 0;
    std::int64_t output = 0;
    double cost = 0;
    for (const auto& row : parsed.records) {
        input += row.input_tokens;
        output += row.output_tokens;
        CHECK(row.stored_cost_usd.has_value());
        cost += *row.stored_cost_usd;
        CHECK_EQ(row.timestamp_ms,
                 row.dedup_key == "left" ? stamp("2026-12-01T00:00:02.000Z") : stamp("2026-12-01T00:00:03.000Z"));
    }
    const char* message_time_only =
        "{\"type\":\"message\",\"id\":\"only\",\"timestamp\":\"not-a-date\","
        "\"message\":{\"role\":\"assistant\",\"timestamp\":1764547202000,"
        "\"usage\":{\"input\":1,\"output\":1},\"cost\":{\"total\":0.01}}}\n";
    auto fallback = burndot::parse_pi_jsonl(message_time_only, "p", "m.jsonl", 0);
    CHECK_EQ(fallback.records.size(), 1u);
    CHECK_EQ(fallback.records[0].timestamp_ms, 1764547202000LL);
    CHECK_EQ(input, 17);
    CHECK_EQ(output, 7);
    CHECK_NEAR(cost, 0.7, 1e-9);

    auto clone = burndot::parse_pi_jsonl(branched, "--work--", "clone.jsonl", 0);
    auto merged = parsed.records;
    merged.insert(merged.end(), clone.records.begin(), clone.records.end());
    auto kept = burndot::dedup_pi(std::move(merged));
    CHECK_EQ(kept.size(), 2u);
}

TEST(pi_calculate_falls_back_to_the_log_when_the_model_is_unknown) {
    burndot::UsageRecord row;
    row.source = burndot::Source::Pi;
    row.model = "not-in-the-table";
    row.timestamp_ms = stamp("2026-12-01T02:00:00Z");
    row.input_tokens = 100;
    row.output_tokens = 10;
    row.stored_cost_usd = 0.42;
    auto table = prices();
    burndot::ReportOptions options;
    options.timezone = "UTC";
    options.mode = burndot::CostMode::Auto;
    auto report = burndot::build_report({row}, table, options);
    CHECK_NEAR(report.totals.cost, 0.42, 1e-9);
    bool noted = false;
    for (const auto& note : report.notes) {
        if (note.find("Pi:") == 0) noted = true;
    }
    CHECK(noted);
    options.mode = burndot::CostMode::Display;
    report = burndot::build_report({row}, table, options);
    CHECK_NEAR(report.totals.cost, 0.42, 1e-9);
    options.mode = burndot::CostMode::Calculate;
    report = burndot::build_report({row}, table, options);
    CHECK_NEAR(report.totals.cost, 0.42, 1e-9);
    row.model = "claude-sonnet-4-5";
    row.stored_cost_usd = 99;
    report = burndot::build_report({row}, table, options);
    CHECK(report.totals.cost < 1.0);
}

TEST(dsh_keeps_the_newest_generation_and_an_opaque_folder_name) {
    auto root = scratch("dsh-gen");
    const auto session = root / "sessions" / "--Z-DeepSeek_Projects-dsh-purge-~5B9E~6218--" / "session-abc";
    write_file(session / "session.v2.jsonl",
               "{\"type\":\"session\",\"id\":\"abc\"}\n"
               "{\"type\":\"request/header\",\"seq\":1,\"time\":1764547200000,"
               "\"data\":{\"header\":{\"config\":{\"model\":\"deepseek-v4-pro\",\"provider\":\"deepseek\"}}}}\n"
               "{\"type\":\"assistant/message\",\"seq\":2,\"time\":1764547201000,"
               "\"data\":{\"turn\":1,\"step\":1,\"usage\":{\"inputTokens\":3,\"outputTokens\":1}}}\n");
    write_file(session / "session.v4.jsonl.zstd", compress_frame("{\"type\":\"not-a-full-file\"}\n"));
    write_file(session / "session.v4.jsonl",
               "{\"type\":\"session\",\"id\":\"abc\"}\n"
               "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1764547202000,"
               "\"data\":{\"turn\":1,\"step\":1,\"usage\":{\"inputTokens\":8,\"outputTokens\":2,"
               "\"cacheReadTokens\":4,\"cacheWriteTokens\":1,\"reasoningTokens\":6}}}\n");
    write_file(session / "session.v3.jsonl", "{\"type\":\"session\",\"id\":\"old\"}\n");
    write_file(root / "sessions" / "session-empty" / "state.sqlite", "not a log");
    burndot::DiscoverOptions options;
    options.home = root;
    options.roots_of(burndot::Source::Dsh) = {root};
    options.set_loaded(burndot::Source::Claude, false);
    options.set_loaded(burndot::Source::Codex, false);
    options.set_loaded(burndot::Source::Grok, false);
    options.set_loaded(burndot::Source::Pi, false);
    auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 1u);
    CHECK_EQ(found.files[0].path.filename().string(), "session.v4.jsonl");
    CHECK_EQ(found.files[0].project, "--Z-DeepSeek_Projects-dsh-purge-~5B9E~6218--");
    bool warned = false;
    for (const auto& warning : found.warnings) {
        if (warning.message.find("No jsonl") != std::string::npos) warned = true;
    }
    CHECK(warned);
    std::filesystem::remove_all(root);
}

TEST(dsh_counts_after_the_fork_marker_and_does_not_double_count) {
    const char* fork =
        "{\"type\":\"session\",\"id\":\"child\",\"isSeeded\":true,\"parentSession\":\"parent\"}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1764547200000,"
        "\"data\":{\"turn\":1,\"step\":1,\"usage\":{\"inputTokens\":9,\"outputTokens\":1}}}\n"
        "{\"type\":\"session/end-seed\",\"seq\":2,\"time\":1764547201000,\"data\":{\"inherited\":true}}\n"
        "{\"type\":\"request/header\",\"seq\":3,\"time\":1764547202000,"
        "\"data\":{\"header\":{\"config\":{\"model\":\"deepseek-flash\",\"provider\":\"deepseek\"}}}}\n"
        "{\"type\":\"assistant/message\",\"seq\":4,\"time\":1764547203000,"
        "\"data\":{\"turn\":2,\"step\":1,\"usage\":{\"inputTokens\":5,\"outputTokens\":2}}}\n";
    auto parsed = burndot::parse_dsh_jsonl(fork, "proj", "dir", "fork.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 5);
    CHECK_EQ(parsed.records[0].output_tokens, 2);
    CHECK_EQ(parsed.records[0].model, "deepseek-flash");

    const char* cut =
        "{\"type\":\"session\",\"id\":\"child\",\"isSeeded\":true}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":9,\"outputTokens\":1}}}\n";
    auto skipped = burndot::parse_dsh_jsonl(cut, "proj", "dir", "cut.jsonl", 0);
    CHECK(skipped.records.empty());
    CHECK(!skipped.warnings.empty());

    const char* both =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"assistant/attempt\",\"seq\":1,\"time\":1,\"data\":{\"turn\":1,\"step\":1,\"stream\":"
        "[{\"type\":\"usage\",\"usage\":{\"inputTokens\":100,\"outputTokens\":9}}]}}\n"
        "{\"type\":\"assistant/chunk\",\"seq\":2,\"time\":2,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":50,\"outputTokens\":4}}}\n"
        "{\"type\":\"assistant/message\",\"seq\":3,\"time\":3,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":4,\"outputTokens\":1}}}\n"
        "{\"type\":\"compaction/summary\",\"seq\":4,\"time\":4,\"data\":{\"model\":\"deepseek-v4-pro\","
        "\"usage\":{\"inputTokens\":2,\"outputTokens\":1}}}\n"
        "{\"type\":\"assistant/message\",\"seq\":5,\"time\":5,\"data\":{\"turn\":2,\"step\":1}}\n";
    auto once = burndot::parse_dsh_jsonl(both, "proj", "s", "both.jsonl", 0);
    CHECK_EQ(once.records.size(), 2u);
    CHECK_EQ(once.records[0].input_tokens, 4);
    CHECK_EQ(once.records[1].model, "deepseek-v4-pro");

    const char* restored =
        "{\"type\":\"session\",\"id\":\"plain\"}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":10,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":3,\"outputTokens\":1}}}\n"
        "{\"type\":\"session/end-seed\",\"seq\":2,\"time\":11,\"data\":{}}\n"
        "{\"type\":\"assistant/message\",\"seq\":3,\"time\":12,\"data\":{\"turn\":2,\"step\":1,"
        "\"usage\":{\"inputTokens\":6,\"outputTokens\":1}}}\n";
    auto kept = burndot::parse_dsh_jsonl(restored, "proj", "plain", "restored.jsonl", 0);
    CHECK_EQ(kept.records.size(), 2u);

    burndot::UsageRecord low = once.records[0];
    low.dedup_key = "s:3";
    low.input_tokens = 1;
    burndot::UsageRecord high = once.records[0];
    high.dedup_key = "s:3";
    high.input_tokens = 9;
    auto deduped = burndot::dedup_dsh({low, high});
    CHECK_EQ(deduped.size(), 1u);
    CHECK_EQ(deduped[0].input_tokens, 9);
}

TEST(dsh_prices_peak_and_unknown_models_are_not_guessed) {
    burndot::UsageRecord row;
    row.source = burndot::Source::Dsh;
    row.model = "deepseek-v4-pro";
    row.route_provider = "deepseek";
    row.timestamp_ms = stamp("2026-12-01T02:00:00Z");
    row.input_tokens = 1000000;
    row.output_tokens = 1000000;
    row.cache_read_tokens = 1000000;
    row.cache_creation_tokens = 1000000;
    auto table = prices();
    auto peak = table.cost_for(row, "standard", false);
    CHECK(peak.found);
    CHECK_NEAR(peak.usd, 1.32 + 3.96 + 0.044 + 1.32, 1e-9);
    row.timestamp_ms = stamp("2026-12-01T05:00:00Z");
    auto off = table.cost_for(row, "standard", false);
    CHECK_NEAR(off.usd, peak.usd / 2.0, 1e-9);
    row.route_provider = "openai";
    auto other = table.cost_for(row, "standard", false);
    CHECK(!other.found);
    row.route_provider = "deepseek";
    row.model = "deepseek-chat";
    auto unknown = table.cost_for(row, "standard", false);
    CHECK(!unknown.found);
    row.timestamp_ms = stamp("2026-12-01T02:00:00Z");
    burndot::ReportOptions options;
    options.timezone = "UTC";
    options.mode = burndot::CostMode::Auto;
    auto report = burndot::build_report({row}, table, options);
    CHECK_NEAR(report.totals.cost, 0.0, 1e-12);
    CHECK_EQ(report.unpriced_models.size(), 1u);
    options.mode = burndot::CostMode::Display;
    row.model = "deepseek-flash";
    row.stored_cost_usd.reset();
    report = burndot::build_report({row}, table, options);
    CHECK_NEAR(report.totals.cost, 0.0, 1e-12);
}

TEST(deepseek_peak_edges_weekends_and_the_holiday_list) {
    const auto at = [](const char* text) { return stamp(text); };
    CHECK(!burndot::deepseek_is_peak(at("2026-12-01T00:59:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-12-01T01:00:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-12-01T03:59:00Z"), false));
    CHECK(!burndot::deepseek_is_peak(at("2026-12-01T04:00:00Z"), false));
    CHECK(!burndot::deepseek_is_peak(at("2026-12-01T05:59:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-12-01T06:00:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-12-01T09:59:00Z"), false));
    CHECK(!burndot::deepseek_is_peak(at("2026-12-01T10:00:00Z"), false));
    CHECK(!burndot::deepseek_is_peak(at("2026-12-05T02:00:00Z"), false));
    CHECK(!burndot::deepseek_is_peak(at("2026-12-06T07:00:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-12-07T02:00:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-12-01T10:00:00+08:00"), false));
    CHECK(!burndot::deepseek_is_peak(at("2026-12-01T08:59:00+08:00"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-01-01T02:00:00Z"), false));
    CHECK(!burndot::deepseek_is_peak(at("2026-01-01T02:00:00Z"), true));
    CHECK(!burndot::deepseek_is_peak(at("2026-02-14T02:00:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2026-02-14T02:00:00Z"), true));
    CHECK(!burndot::deepseek_is_peak(at("2026-02-14T05:00:00Z"), true));
    // 2027: Dragon Boat Festival (Wed 9 Jun) is off; Sat 8 May is a make-up working day.
    CHECK(burndot::deepseek_is_peak(at("2027-06-09T02:00:00Z"), false));
    CHECK(!burndot::deepseek_is_peak(at("2027-06-09T02:00:00Z"), true));
    CHECK(!burndot::deepseek_is_peak(at("2027-05-08T02:00:00Z"), false));
    CHECK(burndot::deepseek_is_peak(at("2027-05-08T02:00:00Z"), true));
    CHECK(burndot::cn_holiday_last_year() >= 2027);
}

TEST(first_launch_language_follows_the_system_locale) {
    CHECK_EQ(burndot::language_for_locale("zh-CN"), std::string("zh"));
    CHECK_EQ(burndot::language_for_locale("zh_TW.UTF-8"), std::string("zh"));
    CHECK_EQ(burndot::language_for_locale("ZH"), std::string("zh"));
    CHECK_EQ(burndot::language_for_locale("en-US"), std::string("en"));
    CHECK_EQ(burndot::language_for_locale("zha"), std::string("en"));
    CHECK_EQ(burndot::language_for_locale(""), std::string("en"));
    const auto missing = std::filesystem::temp_directory_path() / "burndot-no-settings-here";
    CHECK_EQ(burndot::load_settings(missing, "zh").language, std::string("zh"));
    CHECK_EQ(burndot::load_settings(missing).language, std::string("en"));
}

TEST(zstd_keeps_a_complete_prefix_and_rejects_garbage) {
    const std::string first = compress_frame("{\"type\":\"session\",\"id\":\"ok\"}\n");
    const std::string second = compress_frame("{\"type\":\"assistant/message\"}\n");
    std::string torn = first + second.substr(0, second.size() / 2);
    auto decoded = burndot::decompress_zstd(torn);
    CHECK(decoded.ok);
    CHECK(decoded.text.find("\"ok\"") != std::string::npos);
    CHECK(decoded.dropped_bytes > 0);
    auto whole = burndot::decompress_zstd(first);
    CHECK(whole.ok);
    CHECK_EQ(whole.dropped_bytes, 0u);
    CHECK_EQ(whole.text, "{\"type\":\"session\",\"id\":\"ok\"}\n");
    auto garbage = burndot::decompress_zstd("this is not a zstd frame");
    CHECK(!garbage.ok);
    CHECK(garbage.text.empty());
}

TEST(iana_names_cover_adelaide_dst_and_a_month_boundary) {
    burndot::TimeZone adelaide;
    burndot::TimeZone utc;
    std::string error;
    CHECK(burndot::TimeZone::parse("Australia/Adelaide", adelaide, error));
    CHECK(burndot::TimeZone::parse("UTC+09:30", utc, error));
    CHECK_EQ(utc.offset_seconds(0), 9 * 3600 + 30 * 60);
    CHECK(!burndot::TimeZone::parse("Not/AZone", utc, error));
    CHECK(error.find("Not/AZone") != std::string::npos);
    CHECK(error.find("UTC") != std::string::npos);
    const auto names = burndot::iana_zone_names();
    CHECK(names.size() > 400);
    CHECK_EQ(adelaide.offset_seconds(stamp("2026-10-03T16:29:59Z")), 34200);
    CHECK_EQ(adelaide.offset_seconds(stamp("2026-10-03T16:30:00Z")), 37800);
    const auto before = adelaide.to_local_date(stamp("2026-09-30T14:29:59Z"));
    const auto after = adelaide.to_local_date(stamp("2026-09-30T14:30:00Z"));
    CHECK_EQ(before.year, 2026);
    CHECK_EQ(before.month, 9);
    CHECK_EQ(before.day, 30);
    CHECK_EQ(after.month, 10);
    CHECK_EQ(after.day, 1);

    burndot::UsageRecord row;
    row.source = burndot::Source::Claude;
    row.model = "claude-sonnet-4-5";
    row.timestamp_ms = stamp("2026-09-30T14:30:00Z");
    row.input_tokens = 10;
    row.output_tokens = 1;
    row.stored_cost_usd = 1.0;
    burndot::ReportOptions options;
    options.timezone = "Australia/Adelaide";
    options.mode = burndot::CostMode::Display;
    options.start_of_week = "monday";
    auto report = burndot::build_report({row}, prices(), options);
    CHECK(report.error.empty());
    CHECK_EQ(report.daily.size(), 1u);
    CHECK_EQ(report.daily[0].period, "2026-10-01");
    CHECK_EQ(report.monthly.size(), 1u);
    CHECK_EQ(report.monthly[0].period, "2026-10");
    CHECK_EQ(report.weekly.size(), 1u);
    CHECK_EQ(report.weekly[0].period, "2026-09-28");
}

TEST(pi_and_dsh_discovery_follow_env_and_skip_an_empty_home) {
    burndot::DiscoverOptions empty;
    auto none = burndot::discover_logs(empty);
    CHECK(none.files.empty());
    CHECK(none.searched.empty());
    auto root = scratch("pi-env");
    write_file(root / "sessions" / "--proj--" / "2026-12-01T00-00-00_abc.jsonl",
               "{\"type\":\"session\",\"id\":\"abc\",\"timestamp\":\"2026-12-01T00:00:00.000Z\"}\n"
               "{\"type\":\"usage\",\"id\":\"u1\",\"parentId\":null,\"timestamp\":\"2026-12-01T00:00:01.000Z\","
               "\"usage\":{\"input\":6,\"output\":1},\"cost\":{\"total\":0.1}}\n");
    burndot::DiscoverOptions pi;
    pi.home = "/tmp/burndot-missing-home-not-created";
    pi.env_of(burndot::Source::Pi, 2) = root.string();
    pi.set_loaded(burndot::Source::Claude, false);
    pi.set_loaded(burndot::Source::Codex, false);
    pi.set_loaded(burndot::Source::Grok, false);
    pi.set_loaded(burndot::Source::Dsh, false);
    auto found = burndot::discover_logs(pi);
    CHECK_EQ(found.files.size(), 1u);
    auto parsed = burndot::parse_log_file(found.files[0], 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 6);
    CHECK_EQ(parsed.records[0].project, "--proj--");
    std::filesystem::remove_all(root);
}

namespace {

// The kind of the first warning whose message contains needle; Info with found = false if none.
burndot::WarningKind kind_of(const std::vector<burndot::Warning>& warnings, const char* needle, bool& found) {
    for (const auto& warning : warnings) {
        if (warning.message.find(needle) != std::string::npos) {
            found = true;
            return warning.kind;
        }
    }
    found = false;
    return burndot::WarningKind::Info;
}

}  // namespace

TEST(each_warning_gets_its_kind_where_it_is_made) {
    using burndot::WarningKind;
    auto root = scratch("warning-kinds");
    bool found = false;
    auto parse = [&](const char* name, const std::string& body, burndot::Source source) {
        burndot::LogFile file;
        file.path = root / name;
        file.source = source;
        write_file(file.path, body);
        return burndot::parse_log_file(file, 0);
    };
    const std::string claude =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-03-11T02:40:21Z\",\"requestId\":\"req_a\","
        "\"sessionId\":\"sess_a\",\"message\":{\"id\":\"msg_a\",\"model\":\"claude-sonnet-4-20250514\","
        "\"usage\":{\"input_tokens\":10,\"output_tokens\":5}}}\n";

    // A torn zstd log keeps its complete prefix: Partial.
    const std::string frame = compress_frame(claude);
    auto torn = parse("torn.jsonl.zst", frame + frame.substr(0, frame.size() / 2), burndot::Source::Claude);
    CHECK(kind_of(torn.warnings, "dropped", found) == WarningKind::Partial);
    CHECK(found);
    // A zstd log with nothing usable is left out: Skipped, also when the only frame is cut short.
    auto garbage = parse("garbage.jsonl.zst", "not zstd", burndot::Source::Claude);
    CHECK(kind_of(garbage.warnings, "Could not decompress", found) == WarningKind::Skipped);
    CHECK(found);
    auto cut = parse("cut.jsonl.zst", frame.substr(0, frame.size() / 2), burndot::Source::Claude);
    CHECK(kind_of(cut.warnings, "Could not decompress", found) == WarningKind::Skipped);
    CHECK(found);
    // Lines that are not JSON are left out: Skipped.
    auto bad_lines = parse("bad.jsonl", "not json\n" + claude, burndot::Source::Claude);
    CHECK(kind_of(bad_lines.warnings, "unreadable JSON lines", found) == WarningKind::Skipped);
    CHECK(found);
    // Pi: a torn last line is Skipped, a non-JSON line in the middle stays Info.
    auto pi = parse("pi.jsonl", "not json\n{\"type\":\"session\",\"id\":\"s\"}\n{\"type\":", burndot::Source::Pi);
    CHECK(kind_of(pi.warnings, "Line 1: Line is not a JSON object", found) == WarningKind::Info);
    CHECK(found);
    CHECK(kind_of(pi.warnings, "Torn last line", found) == WarningKind::Skipped);
    CHECK(found);
    // Every warning from parse_log_file is tagged with the log's source.
    for (const auto& warning : pi.warnings) CHECK(warning.source_set && warning.source == burndot::Source::Pi);

    // A cache folder that cannot be made is a Cache warning.
    const auto base = root / "home";
    write_file(base / ".claude" / "projects" / "p" / "s.jsonl", "not json\n" + claude);
    write_file(root / "not-a-folder", "x");
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {base / ".claude"};
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Pi, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    options.data_dir = root / "not-a-folder" / "data";
    options.use_cache = true;
    options.write_cache = true;
    auto blocked = burndot::load_usage(options);
    CHECK(kind_of(blocked.warnings, "cache folder", found) == WarningKind::Cache);
    CHECK(found);

    // Kinds survive the usage cache: the second scan reads the log from the cache.
    options.data_dir = root / "data";
    auto first = burndot::load_usage(options);
    CHECK(first.scan.wrote_cache);
    auto second = burndot::load_usage(options);
    CHECK_EQ(second.records.size(), 1u);
    CHECK(kind_of(second.warnings, "unreadable JSON lines", found) == WarningKind::Skipped);
    CHECK(found);
    std::filesystem::remove_all(root);
}

TEST(plan_scan_counts_files_and_splits_recent_from_deferred) {
    burndot::DiscoverResult found;
    found.home = "/home/test";
    found.searched.push_back({burndot::Source::Claude, "/home/test/.claude/projects", true, 2});
    found.searched.push_back({burndot::Source::Codex, "/home/test/.codex", false, 0});
    found.discover_ms[0] = 1.5;
    found.not_opened[0] = 3;
    burndot::LogFile recent;
    recent.path = "/home/test/.claude/projects/p/new.jsonl";
    recent.size = 100;
    recent.mtime_unix_ms = 5000;
    burndot::LogFile old = recent;
    old.path = "/home/test/.claude/projects/p/old.jsonl";
    old.size = 50;
    old.mtime_unix_ms = 1000;
    found.files = {old, recent};

    const auto plan = burndot::plan_scan(found, 3000);
    const auto& claude = plan.scan.sources[0];
    CHECK_EQ(plan.scan.home, "/home/test");
    CHECK_EQ(plan.scan.searched.size(), 2u);
    CHECK_EQ(plan.scan.recent_cutoff_ms, 3000);
    CHECK_EQ(claude.files, 2);
    CHECK_EQ(claude.bytes, 150u);
    CHECK_EQ(claude.recent_files, 1);
    CHECK_EQ(claude.deferred_files, 1);
    CHECK_EQ(claude.not_opened, 3);
    CHECK(claude.status == burndot::SourceStatus::Ok);
    CHECK(claude.note == burndot::SourceNote::None);
    CHECK(plan.recent[0] == std::vector<int>{1});
    CHECK(plan.deferred[0] == std::vector<int>{0});
    const auto& codex = plan.scan.sources[1];
    CHECK(codex.source == burndot::Source::Codex);
    CHECK(codex.status == burndot::SourceStatus::FolderMissing);
    CHECK(codex.note == burndot::SourceNote::NoLogsFound);
    const auto& grok = plan.scan.sources[2];
    CHECK(grok.status == burndot::SourceStatus::NoHome);
    CHECK(grok.note == burndot::SourceNote::NoHome);
    // No cutoff: everything is recent.
    const auto all = burndot::plan_scan(found, 0);
    CHECK_EQ(all.recent[0].size(), 2u);
    CHECK(all.deferred[0].empty());
}

TEST(plan_cache_use_reuses_tails_or_parses) {
    using burndot::CacheUse;
    burndot::LogFile log;
    log.path = "/logs/a.jsonl";
    log.source = burndot::Source::Claude;
    log.size = 200;
    log.mtime_ns = 7;
    CHECK(burndot::plan_cache_use(log, false, 0, 0) == CacheUse::Parse);
    CHECK(burndot::plan_cache_use(log, true, 200, 7) == CacheUse::Reuse);
    CHECK(burndot::plan_cache_use(log, true, 120, 6) == CacheUse::Tail);
    CHECK(burndot::plan_cache_use(log, true, 0, 6) == CacheUse::Parse);
    CHECK(burndot::plan_cache_use(log, true, 300, 6) == CacheUse::Parse);
    auto zst = log;
    zst.path = "/logs/a.jsonl.zst";
    CHECK(burndot::plan_cache_use(zst, true, 120, 6) == CacheUse::Parse);
    auto pi = log;
    pi.source = burndot::Source::Pi;
    CHECK(burndot::plan_cache_use(pi, true, 120, 6) == CacheUse::Parse);
    CHECK(burndot::plan_cache_use(pi, true, 200, 7) == CacheUse::Reuse);
}

TEST(dedup_sources_joins_sources_in_registry_order) {
    auto row = [](burndot::Source source, const char* key, std::int64_t input) {
        burndot::UsageRecord record;
        record.source = source;
        record.dedup_key = key;
        record.input_tokens = input;
        return record;
    };
    std::vector<std::vector<burndot::UsageRecord>> by_source(burndot::kSourceCount);
    by_source[1].push_back(row(burndot::Source::Codex, "", 5));
    by_source[0].push_back(row(burndot::Source::Claude, "k", 10));
    by_source[0].push_back(row(burndot::Source::Claude, "k", 10));
    std::vector<burndot::Warning> warnings;
    const auto rows = burndot::dedup_sources(by_source, warnings);
    CHECK_EQ(rows.size(), 2u);
    CHECK(rows[0].source == burndot::Source::Claude);
    CHECK(rows[1].source == burndot::Source::Codex);
    CHECK(warnings.empty());
}

TEST(add_row_stats_sums_rows_and_marks_an_overflow) {
    burndot::ScanStats scan;
    burndot::UsageRecord a;
    a.source = burndot::Source::Grok;
    a.input_tokens = 10;
    a.output_tokens = 5;
    a.timestamp_ms = 2000;
    burndot::UsageRecord b = a;
    b.timestamp_ms = 1000;
    burndot::add_row_stats(scan, {a, b});
    const auto& grok = scan.sources[2];
    CHECK_EQ(grok.rows, 2);
    CHECK_EQ(grok.tokens, 30);
    CHECK_EQ(grok.latest_ms, 2000);
    CHECK(grok.note == burndot::SourceNote::None);
    burndot::UsageRecord huge = a;
    huge.input_tokens = INT64_MAX;
    burndot::add_row_stats(scan, {huge});
    CHECK(grok.note == burndot::SourceNote::TokenOverflow);
    // A note that is already there is kept.
    scan.sources[3].note = burndot::SourceNote::NoLogsFound;
    huge.source = burndot::Source::Pi;
    burndot::add_row_stats(scan, {huge, huge});
    CHECK(scan.sources[3].note == burndot::SourceNote::NoLogsFound);
}

namespace {

// Synthetic Antigravity transcript lines, shaped like transcript_full.jsonl.
std::string ag_model_step(int step, const char* created, const char* model, int input, int cache_read, int output) {
    return std::string("{\"step_index\":") + std::to_string(step) +
           ",\"source\":\"MODEL\",\"type\":\"PLANNER_RESPONSE\",\"status\":\"DONE\",\"created_at\":\"" + created +
           "\",\"model\":\"" + model + "\",\"input_tokens\":" + std::to_string(input) +
           ",\"cache_read_tokens\":" + std::to_string(cache_read) + ",\"output_tokens\":" + std::to_string(output) +
           ",\"content\":\"Done.\"}\n";
}

std::filesystem::path ag_transcript(const std::filesystem::path& store, const char* conversation) {
    return store / "brain" / conversation / ".system_generated" / "logs" / "transcript_full.jsonl";
}

}  // namespace

TEST(antigravity_counts_model_steps_and_keeps_the_last_copy_of_a_step) {
    const std::string text =
        "{\"step_index\":0,\"source\":\"USER_EXPLICIT\",\"type\":\"USER_INPUT\",\"status\":\"DONE\","
        "\"created_at\":\"2026-11-19T01:00:00Z\",\"content\":\"hello\"}\n" +
        ag_model_step(1, "2026-11-19T01:00:05Z", "gemini-3.8-flash-high", 100, 2000, 30) +
        // A tool step and a model step from an older build with no token fields are not usage.
        "{\"step_index\":2,\"source\":\"MODEL\",\"type\":\"PLANNER_RESPONSE\",\"status\":\"DONE\","
        "\"created_at\":\"2026-11-19T01:00:06Z\",\"model\":\"gemini-3.8-flash-high\"}\n"
        "{\"step_index\":3,\"source\":\"SYSTEM\",\"type\":\"RUN_COMMAND\",\"status\":\"DONE\","
        "\"created_at\":\"2026-11-19T01:00:07Z\",\"input_tokens\":5}\n" +
        // Step 4 is written while it runs and again when it finishes; the finished line wins.
        ag_model_step(4, "2026-11-19T01:00:08Z", "gemini-3.8-flash-high", 10, 0, 0) +
        ag_model_step(4, "2026-11-19T01:00:08Z", "gemini-3.8-flash-high", 50, 3000, 70) + "{\"step_index\":5,\"sou";
    const auto parsed = burndot::parse_antigravity_jsonl(text, "conv-a", "/home/alice/t.jsonl", 7);
    CHECK_EQ(parsed.records.size(), 2u);
    const auto& first = parsed.records[0];
    CHECK(first.source == burndot::Source::Antigravity);
    CHECK_EQ(first.session_id, "conv-a");
    CHECK_EQ(first.model, "gemini-3.8-flash-high");
    CHECK_EQ(first.input_tokens, 100);
    CHECK_EQ(first.cache_read_tokens, 2000);
    CHECK_EQ(first.output_tokens, 30);
    CHECK_EQ(first.cache_creation_tokens, 0);
    CHECK_EQ(first.timestamp_ms, stamp("2026-11-19T01:00:05Z"));
    CHECK_EQ(first.dedup_key, "conv-a:1");
    CHECK_EQ(parsed.records[1].input_tokens, 50);
    CHECK_EQ(parsed.records[1].output_tokens, 70);
    CHECK_EQ(parsed.warnings.size(), 1u);
    CHECK(parsed.warnings[0].kind == burndot::WarningKind::Skipped);  // the torn last line
}

TEST(antigravity_rejects_bad_counts_and_falls_back_to_the_file_time) {
    const std::string text =
        "{\"step_index\":1,\"source\":\"MODEL\",\"input_tokens\":-3,\"output_tokens\":1.5}\n"
        "{\"step_index\":2,\"source\":\"MODEL\",\"created_at\":\"yesterday\",\"input_tokens\":9,\"output_tokens\":1}\n";
    const auto parsed = burndot::parse_antigravity_jsonl(text, "conv-b", "t.jsonl", 1234);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].timestamp_ms, 1234);
    CHECK_EQ(parsed.records[0].model, "unknown");
    CHECK_EQ(parsed.warnings.size(), 1u);
}

TEST(antigravity_discovery_reads_only_transcripts_and_dedups_across_stores) {
    const auto home = scratch("antigravity");
    const auto gemini = home / ".gemini";
    write_file(ag_transcript(gemini / "antigravity", "conv-a"),
               ag_model_step(1, "2026-11-19T01:00:05Z", "gemini-3.8-flash-high", 100, 2000, 30) +
                   ag_model_step(2, "2026-11-19T01:01:05Z", "gemini-3.8-flash-high", 40, 2500, 20));
    // A migration backup holds an older copy of the same conversation: step 1 only.
    write_file(ag_transcript(gemini / "antigravity-backup", "conv-a"),
               ag_model_step(1, "2026-11-19T01:00:05Z", "gemini-3.8-flash-high", 100, 2000, 30));
    write_file(ag_transcript(gemini / "antigravity-cli", "conv-c"),
               ag_model_step(1, "2026-11-20T09:00:00Z", "gemini-3.1-pro-high", 500, 0, 80));
    // Files that must never be listed: credentials, the conversation databases, other brain files.
    write_file(gemini / "oauth_creds.json", "{\"access_token\":\"synthetic\"}");
    write_file(gemini / "antigravity" / "conversations" / "conv-a.db", "not a database");
    write_file(gemini / "antigravity" / "brain" / "conv-a" / "notes.jsonl", ag_model_step(9, "x", "m", 1, 1, 1));
    write_file(gemini / "antigravity" / "brain" / "conv-a" / ".system_generated" / "logs" / "transcript.jsonl",
               ag_model_step(9, "x", "m", 1, 1, 1));

    burndot::DiscoverOptions options;
    options.home = home;
    for (const auto& spec : burndot::source_registry())
        options.set_loaded(spec.id, spec.id == burndot::Source::Antigravity);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 3u);
    for (const auto& file : found.files) {
        CHECK(file.source == burndot::Source::Antigravity);
        CHECK_EQ(file.path.filename().string(), "transcript_full.jsonl");
    }
    int searched = 0;
    for (const auto& dir : found.searched) searched += dir.source == burndot::Source::Antigravity ? 1 : 0;
    CHECK_EQ(searched, 5);

    std::vector<burndot::UsageRecord> rows;
    for (const auto& file : found.files) {
        auto parsed = burndot::parse_log_file(file);
        CHECK(parsed.warnings.empty());
        rows.insert(rows.end(), parsed.records.begin(), parsed.records.end());
    }
    CHECK_EQ(rows.size(), 4u);
    rows = burndot::dedup_antigravity(std::move(rows));
    CHECK_EQ(rows.size(), 3u);
    std::int64_t input = 0;
    for (const auto& row : rows) input += row.input_tokens;
    CHECK_EQ(input, 640);

    // ANTIGRAVITY_DATA_DIR replaces the defaults; it may name a store or its brain folder.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Antigravity, 0) = burndot::path_to_utf8(gemini / "antigravity-cli" / "brain");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 1u);
    std::filesystem::remove_all(home);
}

TEST(antigravity_discovery_finds_the_stores_orca_runs_agy_with) {
    const auto home = scratch("antigravity-orca");
    const auto roaming = home / "roaming";
    // Orca gives each chat its own store under its data folder, plus the older built-in chat's store.
    write_file(ag_transcript(roaming / "orca" / "agy-sessions" / "slot-1", "conv-o1"),
               ag_model_step(1, "2026-12-19T01:00:05Z", "gemini-3.8-flash-high", 100, 0, 10));
    write_file(ag_transcript(roaming / "orca" / "agy-sessions" / "slot-2", "conv-o2"),
               ag_model_step(1, "2026-12-19T02:00:05Z", "gemini-3.8-flash-high", 200, 0, 20));
    write_file(ag_transcript(roaming / "orca" / "antigravity-chat" / "antigravity-acp", "conv-o3"),
               ag_model_step(1, "2026-12-19T03:00:05Z", "gemini-3.8-flash-high", 300, 0, 30));
    // The fallback slot folder under ~/.gemini, and Orca's folder on Linux.
    write_file(ag_transcript(home / ".gemini" / "sessions" / "slot-3", "conv-o4"),
               ag_model_step(1, "2026-12-19T04:00:05Z", "gemini-3.8-flash-high", 400, 0, 40));
    write_file(ag_transcript(home / ".config" / "orca" / "agy-sessions" / "slot-4", "conv-o5"),
               ag_model_step(1, "2026-12-19T05:00:05Z", "gemini-3.8-flash-high", 500, 0, 50));
    // A slot without brain/ is not a store, and Orca's other files are never listed.
    write_file(roaming / "orca" / "agy-sessions" / "slot-5" / "history.jsonl", "{}");
    write_file(roaming / "orca" / "codex-runtime-home" / "home" / "config.toml", "");

    burndot::DiscoverOptions options;
    options.home = home;
    options.roaming = roaming;
    for (const auto& spec : burndot::source_registry())
        options.set_loaded(spec.id, spec.id == burndot::Source::Antigravity);
    const auto found = burndot::discover_logs(options);
    CHECK_EQ(found.files.size(), 5u);
    for (const auto& file : found.files) CHECK_EQ(file.path.filename().string(), "transcript_full.jsonl");
    int searched = 0;
    for (const auto& dir : found.searched) searched += dir.source == burndot::Source::Antigravity ? 1 : 0;
    CHECK_EQ(searched, 10);

    // ANTIGRAVITY_DATA_DIR still replaces every default, Orca's stores included.
    burndot::DiscoverOptions custom = options;
    custom.env_of(burndot::Source::Antigravity, 0) =
        burndot::path_to_utf8(roaming / "orca" / "agy-sessions" / "slot-1");
    CHECK_EQ(burndot::discover_logs(custom).files.size(), 1u);
    std::filesystem::remove_all(home);
}

TEST(antigravity_prices_a_thinking_level_at_its_base_gemini_model) {
    const auto table = prices();
    burndot::UsageRecord record;
    record.source = burndot::Source::Antigravity;
    record.model = "gemini-3.8-flash-high";
    record.input_tokens = 1'000'000;
    record.cache_read_tokens = 1'000'000;
    record.output_tokens = 1'000'000;
    const auto quote = table.cost_for(record, "standard");
    CHECK(quote.found);
    // gemini-3.8-flash in the snapshot: $0.75 in, $0.075 cache read, $3.75 out per million.
    CHECK_NEAR(quote.usd, 0.75 + 0.075 + 3.75, 1e-9);
    record.model = "gemini-4-neon";  // listed only as gemini/gemini-4-neon
    CHECK(table.cost_for(record, "standard").found);
    record.model = "gemini-9-imaginary-high";
    CHECK(!table.cost_for(record, "standard").found);
    record.model = "gemini-9-imaginary-tiered-high";
    CHECK(!table.cost_for(record, "standard").found);
}

TEST(antigravity_prices_a_tiered_subagent_model_at_its_base_gemini_model) {
    const auto table = prices();
    burndot::UsageRecord record;
    record.source = burndot::Source::Antigravity;
    record.input_tokens = 1'000'000;
    record.cache_read_tokens = 1'000'000;
    record.output_tokens = 1'000'000;
    record.model = "gemini-4-hydrogen";
    const auto base = table.cost_for(record, "standard");
    CHECK(base.found);
    // Subagent aliases: flash -> "-tiered-high", pro -> "-tiered-xhigh"; older builds wrote "gemini-3.8-flash-tiered".
    for (const char* name : {"gemini-4-hydrogen-tiered-high", "gemini-4-hydrogen-tiered-xhigh"}) {
        record.model = name;
        const auto quote = table.cost_for(record, "standard");
        CHECK(quote.found);
        CHECK_NEAR(quote.usd, base.usd, 1e-9);
    }
    record.model = "gemini-3.8-flash-tiered";
    const auto flash = table.cost_for(record, "standard");
    CHECK(flash.found);
    CHECK_NEAR(flash.usd, 0.75 + 0.075 + 3.75, 1e-9);
}

TEST(antigravity_prices_claude_models_without_their_thinking_level) {
    const auto table = prices();
    burndot::UsageRecord record;
    record.source = burndot::Source::Antigravity;
    record.input_tokens = 1'000'000;
    record.output_tokens = 1'000'000;
    burndot::UsageRecord plain = record;
    plain.model = "claude-opus-5-5";
    const auto base = table.cost_for(plain, "standard");
    CHECK(base.found);
    for (const char* name : {"claude-opus-5-5-medium", "claude-opus-5-5-high", "claude-opus-5-5-thinking-low",
                             "claude-opus-5-5-xhigh", "claude-opus-5-5-max"}) {
        record.model = name;
        const auto quote = table.cost_for(record, "standard");
        CHECK(quote.found);
        CHECK_NEAR(quote.usd, base.usd, 1e-9);
    }
    // Devin names its models the same way.
    record.source = burndot::Source::Devin;
    record.model = "claude-opus-5-5-medium";
    CHECK(table.cost_for(record, "standard").found);
    // Other sources keep their exact names: a Claude Code row is not renamed.
    record.source = burndot::Source::Claude;
    record.model = "claude-opus-5-5-medium";
    CHECK(!table.cost_for(record, "standard").found);
}

namespace {

burndot::UsageRecord running(const char* key, std::int64_t input, std::int64_t at, const char* path = "a.db") {
    burndot::UsageRecord record;
    record.source = burndot::Source::Goose;
    record.dedup_key = key;
    record.session_id = key;
    record.input_tokens = input;
    record.timestamp_ms = at;
    record.source_path = path;
    return record;
}

}  // namespace

// date_by_scans on its own: growth on the file's time for a source whose rows carry the session start, a cost
// that grows with the counts, a key read twice, and keys gone or new (#319).
TEST(date_by_scans_splits_running_totals_by_the_scan_that_saw_them) {
    using burndot::ScanDating;
    std::vector<burndot::UsageRecord> before = {running("s1", 100, 1000), running("gone", 5, 1000)};
    before[0].unexplained_tokens = 3;
    std::vector<burndot::UsageRecord> now = {running("s1", 160, 1000), running("new", 7, 1000)};
    now[0].unexplained_tokens = 4;
    auto dated = burndot::date_by_scans(before, now, ScanDating::AtFileTime, 9000);
    CHECK_EQ(dated.size(), 3u);
    CHECK_EQ(dated[0].input_tokens, 100);
    CHECK_EQ(dated[0].timestamp_ms, 1000);
    CHECK_EQ(dated[1].input_tokens, 60);
    CHECK_EQ(dated[1].unexplained_tokens, 1);
    CHECK_EQ(dated[1].timestamp_ms, 9000);
    CHECK_EQ(dated[1].sequence, 1);
    CHECK_EQ(dated[2].dedup_key, "new");

    // AtRowTime uses the row's own time, never before the rows it follows; the logged cost grows too.
    before = {running("c", 10, 5000)};
    before[0].stored_cost_usd = 0.5;
    now = {running("c", 30, 4000)};
    now[0].stored_cost_usd = 2.0;
    dated = burndot::date_by_scans(before, now, ScanDating::AtRowTime, 0);
    CHECK_EQ(dated.size(), 2u);
    if (dated.size() == 2) {
        CHECK_EQ(dated[1].input_tokens, 20);
        CHECK_EQ(dated[1].timestamp_ms, 5000);
        CHECK(dated[1].stored_cost_usd.has_value() && *dated[1].stored_cost_usd == 1.5);
    }

    // The same key twice in one read (a file that repeats it) does not repeat the earlier rows.
    now = {running("c", 30, 6000), running("c", 30, 6000)};
    CHECK_EQ(burndot::date_by_scans(before, now, ScanDating::AtRowTime, 0).size(), 3u);
    // None leaves the rows alone.
    CHECK_EQ(burndot::date_by_scans(before, now, ScanDating::None, 0).size(), 2u);
}

// Two copies of one database (two roots): every row of the copy the source prefers is kept, and nothing from
// the other, also when it has fewer rows or the same file is listed twice.
TEST(keep_one_copy_keeps_all_rows_of_one_copy) {
    const auto newest = [](const burndot::CopyTotals& candidate, const burndot::CopyTotals& kept) {
        return candidate.latest_ms > kept.latest_ms;
    };
    std::vector<burndot::UsageRecord> rows = {running("t", 100, 1000, "a.db"), running("t", 50, 3000, "a.db"),
                                              running("t", 150, 2000, "b.db"), running("t", 100, 1000, "a.db"),
                                              running("t", 50, 3000, "a.db")};
    rows[1].sequence = 1;
    rows[4].sequence = 1;
    auto kept = burndot::keep_one_copy(rows, burndot::Source::Goose, newest);
    CHECK_EQ(kept.size(), 2u);
    if (kept.size() == 2) {
        CHECK_EQ(kept[0].input_tokens, 100);
        CHECK_EQ(kept[1].input_tokens, 50);
    }
    // Another source's rows pass through.
    rows[2].source = burndot::Source::Zed;
    CHECK_EQ(burndot::keep_one_copy(rows, burndot::Source::Goose, newest).size(), 3u);
}
