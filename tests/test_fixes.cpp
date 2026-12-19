#include "test_runner.hpp"

#include "burndot/ball_readout.hpp"
#include "burndot/diagnose.hpp"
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
#include "burndot/version.hpp"

#include "zstd.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace {

std::int64_t stamp(const char* text) {
    std::int64_t value = 0;
    CHECK(burndot::parse_timestamp_ms(text, value));
    return value;
}

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-031-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void write_file(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << body;
}

const burndot::AgentUsage* agent_of(const burndot::SummaryBucket& bucket, burndot::Source source) {
    for (const auto& agent : bucket.agents) {
        if (agent.source == source) return &agent;
    }
    return nullptr;
}

std::string compress_frame(const std::string& body) {
    const std::size_t bound = ZSTD_compressBound(body.size());
    std::string compressed(bound, '\0');
    const std::size_t size = ZSTD_compress(compressed.data(), bound, body.data(), body.size(), 1);
    CHECK(!ZSTD_isError(size));
    compressed.resize(size);
    return compressed;
}

burndot::UsageRecord codex_row(const std::string& session, const std::string& parent, const std::string& fingerprint,
                                  std::int64_t ts, int sequence) {
    burndot::UsageRecord record;
    record.source = burndot::Source::Codex;
    record.session_id = session;
    record.parent_session_id = parent;
    record.model = "gpt-test";
    record.timestamp_ms = ts;
    record.sequence = sequence;
    record.input_tokens = 1;
    record.output_tokens = 1;
    record.fingerprint = fingerprint;
    record.verbatim_key = std::to_string(ts) + "|" + fingerprint;
    return record;
}

}  // namespace

TEST(pi_zero_logged_cost_uses_the_deepseek_table_and_names_an_unpriced_model) {
    // Synthetic Pi assistant lines: cost is nested in usage and is all zeros.
    const char* text =
        "{\"type\":\"session\",\"version\":1,\"id\":\"sess\",\"timestamp\":\"2026-10-17T15:00:00Z\",\"cwd\":\"/"
        "work\"}\n"
        "{\"type\":\"model_change\",\"provider\":\"acme\",\"modelId\":\"deepseek/deepseek-flash\"}\n"
        "{\"type\":\"message\",\"id\":\"old-flash\",\"parentId\":\"root\",\"timestamp\":\"2026-10-17T15:30:00.000Z\","
        "\"message\":{\"role\":\"assistant\",\"api\":\"openai-completions\",\"provider\":\"acme\","
        "\"model\":\"deepseek/deepseek-flash\",\"usage\":{\"input\":100,\"output\":10,\"cacheRead\":0,\"cacheWrite\":0,"
        "\"reasoning\":0,\"totalTokens\":110,\"cost\":{\"input\":0,\"output\":0,\"cacheRead\":0,\"cacheWrite\":0,"
        "\"total\":0}},"
        "\"stopReason\":\"stop\",\"timestamp\":1792251487000}}\n"
        "{\"type\":\"message\",\"id\":\"plain-flash\",\"parentId\":\"old-flash\",\"timestamp\":\"2026-10-17T16:00:"
        "00Z\","
        "\"message\":{\"role\":\"assistant\",\"provider\":\"acme\",\"model\":\"deepseek-flash\","
        "\"usage\":{\"input\":40,\"output\":4,\"cacheRead\":0,\"cacheWrite\":0,\"cost\":{\"total\":0}}}}\n"
        "{\"type\":\"message\",\"id\":\"side\",\"parentId\":\"root\",\"timestamp\":\"2026-12-01T01:30:00Z\","
        "\"message\":{\"role\":\"assistant\",\"api\":\"openai-completions\",\"provider\":\"other-gateway\","
        "\"model\":\"deepseek-v4-pro\",\"usage\":{\"input\":1600,\"output\":80,\"cacheRead\":0,\"cacheWrite\":0,"
        "\"reasoning\":30,\"totalTokens\":1680,\"cost\":{\"input\":0,\"output\":0,\"cacheRead\":0,\"cacheWrite\":0,"
        "\"total\":0}},"
        "\"stopReason\":\"toolUse\"}}\n"
        "{\"type\":\"message\",\"id\":\"user\",\"parentId\":\"side\",\"timestamp\":\"2026-12-01T01:31:00Z\","
        "\"message\":{\"role\":\"user\",\"content\":\"hi\"}}\n"
        "{\"type\":\"message\",\"id\":\"custom\",\"parentId\":\"side\",\"timestamp\":\"2026-12-01T01:32:00Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"my-router\","
        "\"usage\":{\"input\":8,\"output\":2,\"cost\":{\"total\":0}}}}\n";
    auto parsed = burndot::parse_pi_jsonl(text, "--C--Users-alice--", "session.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 4u);
    std::int64_t tokens = 0;
    for (const auto& row : parsed.records) tokens += row.input_tokens + row.output_tokens;
    CHECK(tokens > 0);

    burndot::PriceTable prices;
    CHECK(prices.load_embedded());
    burndot::ReportOptions options;
    options.mode = burndot::CostMode::Auto;
    options.timezone = "UTC";
    options.language = "en";
    const auto now = stamp("2026-12-01T12:00:00Z");
    auto summary = burndot::summarize_current(parsed.records, prices, options, now);
    const auto* today_pi = agent_of(summary.today, burndot::Source::Pi);
    CHECK(today_pi);
    CHECK(today_pi->total_tokens > 0);
    CHECK(today_pi->cost > 0.001);
    bool named = false;
    for (const auto& model : today_pi->model_breakdowns) {
        if (model.model_name == "my-router") {
            named = model.missing_pricing;
            CHECK_EQ(model.cost, 0.0);
        }
        if (model.model_name == "deepseek-v4-pro") CHECK(model.cost > 0.001);
    }
    CHECK(named);
    // 2026-10-17 is outside today, this week (Monday 2026-11-30), and this month.
    CHECK_EQ(summary.week.total.total_tokens, summary.today.total.total_tokens);
    CHECK_EQ(summary.month.total.total_tokens, summary.today.total.total_tokens);

    auto report = burndot::build_report(parsed.records, prices, options);
    const auto year = burndot::summarize_span(
        report.daily, burndot::period_span(burndot::PanelPeriod::ThisYear, summary.anchor, 0, 0, 0));
    const auto all = burndot::summarize_span(
        report.daily, burndot::period_span(burndot::PanelPeriod::All, summary.anchor, 0, 0, 0));
    const auto* year_pi = agent_of(year, burndot::Source::Pi);
    const auto* all_pi = agent_of(all, burndot::Source::Pi);
    CHECK(year_pi && all_pi);
    CHECK(year_pi->total_tokens > today_pi->total_tokens);
    CHECK_EQ(all_pi->total_tokens, year_pi->total_tokens);
    CHECK(all_pi->cost > today_pi->cost);

    // deepseek-flash row: hit 0.006, miss 0.30, output 1.20 per 1M, off-peak half on Saturday 2026-10-17.
    // deepseek/deepseek-flash uses that same row. deepseek-v4-pro uses hit 0.044, miss 1.32, output 3.96, peak on
    // Tuesday 01:30 UTC.
    const double flash = (100.0 * 0.30 + 10.0 * 1.20) / 1000000.0 * 0.5;
    const double plain = (40.0 * 0.30 + 4.0 * 1.20) / 1000000.0 * 0.5;
    const double pro = (1600.0 * 1.32 + 80.0 * 3.96) / 1000000.0;
    CHECK_NEAR(all_pi->cost, flash + plain + pro, 1e-9);

    const std::string card = burndot::report_to_text(summary, report, "en");
    CHECK(card.find("my-router") != std::string::npos);
    burndot::Summary only = summary;
    only.today.agents.clear();
    burndot::AgentUsage custom;
    custom.source = burndot::Source::Pi;
    custom.cost = 0;
    custom.total_tokens = 10;
    burndot::ModelBreakdown breakdown;
    breakdown.model_name = "my-router";
    breakdown.missing_pricing = true;
    custom.model_breakdowns.push_back(breakdown);
    only.today.agents.push_back(custom);
    const auto face = burndot::ball_readout(burndot::BallFace::TodayCost, 31, only.today, only.week);
    CHECK_EQ(face.cost, 0.0);
    CHECK(face.unpriced.find("my-router") != std::string::npos);

    const char* dsh =
        "{\"type\":\"session\",\"id\":\"dsh-1\"}\n"
        "{\"type\":\"request/header\",\"seq\":1,\"data\":{\"model\":\"deepseek-v4-pro\",\"provider\":\"deepseek\"}}\n"
        "{\"type\":\"assistant/message\",\"seq\":2,\"time\":1795046400000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":11,\"outputTokens\":3,\"cacheReadTokens\":0,\"cacheWriteTokens\":0}}}\n";
    auto dsh_parsed = burndot::parse_dsh_jsonl(dsh, "p", "dsh-1", "session.jsonl", 0);
    CHECK_EQ(dsh_parsed.records.size(), 1u);
    CHECK_EQ(dsh_parsed.records[0].input_tokens, 11);
    CHECK_EQ(dsh_parsed.records[0].timestamp_ms, stamp("2026-11-19T00:00:00Z"));
    auto dsh_summary = burndot::summarize_current(dsh_parsed.records, prices, options, now);
    const auto* today_dsh = agent_of(dsh_summary.today, burndot::Source::Dsh);
    const auto* week_dsh = agent_of(dsh_summary.week, burndot::Source::Dsh);
    const auto* month_dsh = agent_of(dsh_summary.month, burndot::Source::Dsh);
    CHECK(!today_dsh || today_dsh->total_tokens == 0);
    CHECK(!week_dsh || week_dsh->total_tokens == 0);
    CHECK(!month_dsh || month_dsh->total_tokens == 0);
    auto dsh_report = burndot::build_report(dsh_parsed.records, prices, options);
    const auto dsh_year = burndot::summarize_span(
        dsh_report.daily, burndot::period_span(burndot::PanelPeriod::ThisYear, dsh_summary.anchor, 0, 0, 0));
    const auto dsh_all = burndot::summarize_span(
        dsh_report.daily, burndot::period_span(burndot::PanelPeriod::All, dsh_summary.anchor, 0, 0, 0));
    const auto* year_dsh = agent_of(dsh_year, burndot::Source::Dsh);
    const auto* all_dsh = agent_of(dsh_all, burndot::Source::Dsh);
    CHECK(year_dsh && all_dsh);
    CHECK_EQ(year_dsh->total_tokens, 14);
    CHECK_EQ(all_dsh->total_tokens, 14);
}

TEST(the_window_executable_does_not_run_commands) {
    CHECK(!burndot::gui_exe_has_cli_args(0));
    CHECK(!burndot::gui_exe_has_cli_args(1));
    CHECK(burndot::gui_exe_has_cli_args(2));
    const std::string hint = burndot::kGuiCliHint;
    CHECK(hint.find("burndot-cli.exe") != std::string::npos);
    CHECK(hint.find("--diagnose") != std::string::npos);
    CHECK(hint.find("MessageBox") == std::string::npos);
    CHECK_EQ(hint.find('\n'), hint.size() - 1);
    CHECK(hint.size() >= 2 && hint[hint.size() - 2] == '\r');
}

TEST(one_instance_per_program_folder) {
    const std::string name = burndot::single_instance_name("C:\\Tools\\BurnDot");
    CHECK_EQ(name.rfind("Local\\BurnDot-", 0), 0u);
    CHECK_EQ(name.size(), std::string("Local\\BurnDot-").size() + 16);
    CHECK_EQ(name.find('\\', 6), std::string::npos);
    // The same folder, written another way, shares the name.
    CHECK_EQ(burndot::single_instance_name("c:/tools/burndot/"), name);
    CHECK_EQ(burndot::single_instance_name("C:\\TOOLS\\BurnDot\\"), name);
    // Another folder (a second copy, a worktree build) gets its own name.
    CHECK(burndot::single_instance_name("C:\\Tools\\BurnDot2") != name);
    CHECK(burndot::single_instance_name("D:\\Tools\\BurnDot") != name);
}

TEST(diagnose_reports_rows_tokens_and_the_latest_timestamp) {
    auto root = scratch("diagnose");
    const char* line =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"message\",\"id\":\"m\",\"timestamp\":\"2026-12-01T01:30:00Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"deepseek-flash\","
        "\"usage\":{\"input\":5,\"output\":1,\"cost\":{\"total\":0}}}}\n";
    write_file(root / "sessions" / "chat.jsonl", line);
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Pi) = {root / "sessions"};
    options.discover.set_loaded(burndot::Source::Claude, false);
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    options.use_cache = false;
    options.parse_threads = 1;
    auto loaded = burndot::load_usage(options);
    CHECK_EQ(loaded.records.size(), 1u);
    const auto& pi = loaded.scan.sources[static_cast<int>(burndot::Source::Pi)];
    CHECK_EQ(pi.files, 1);
    CHECK_EQ(pi.rows, 1);
    CHECK_EQ(pi.tokens, 6);
    CHECK_EQ(pi.latest_ms, stamp("2026-12-01T01:30:00Z"));
    const std::string diagnose = burndot::format_diagnose(loaded.scan, loaded.warnings, "en");
    CHECK(diagnose.find("rows") != std::string::npos);
    CHECK(diagnose.find("2026-12-01T01:30:00.000Z") != std::string::npos);
    CHECK(diagnose.find(root.string()) != std::string::npos || diagnose.find("sessions") != std::string::npos);
    for (std::size_t i = 0; i < diagnose.size(); ++i) {
        if (diagnose[i] == '\n') CHECK(i > 0 && diagnose[i - 1] == '\r');
    }
    std::filesystem::remove_all(root);
}

TEST(growing_pi_and_dsh_logs_match_a_full_scan) {
    auto root = scratch("tail");
    const auto pi_file = root / "pi" / "chat.jsonl";
    write_file(pi_file,
               "{\"type\":\"session\",\"id\":\"sess-keep\",\"timestamp\":\"2026-06-01T00:00:00Z\"}\n"
               "{\"type\":\"message\",\"id\":\"m1\",\"timestamp\":\"2026-06-01T00:00:01Z\","
               "\"message\":{\"role\":\"assistant\",\"model\":\"deepseek-flash\","
               "\"usage\":{\"input\":3,\"output\":1,\"cost\":{\"total\":0}}}}\n");
    const auto dsh_file = root / "dsh" / "sessions" / "session-a" / "session.jsonl";
    write_file(
        dsh_file,
        "{\"type\":\"session\",\"id\":\"d1\"}\n"
        "{\"type\":\"request/header\",\"seq\":1,\"data\":{\"model\":\"deepseek-v4-pro\",\"provider\":\"deepseek\"}}\n"
        "{\"type\":\"assistant/attempt\",\"seq\":2,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":2,\"outputTokens\":1}}}\n");
    burndot::LoadOptions options;
    options.data_dir = root / "data";
    options.use_cache = true;
    options.parse_threads = 1;
    options.discover.roots_of(burndot::Source::Pi) = {root / "pi"};
    options.discover.roots_of(burndot::Source::Dsh) = {root / "dsh"};
    options.discover.set_loaded(burndot::Source::Claude, false);
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    auto first = burndot::load_usage(options);
    CHECK_EQ(first.records.size(), 2u);

    std::ofstream pi_append(pi_file, std::ios::binary | std::ios::app);
    pi_append << "{\"type\":\"message\",\"id\":\"m2\",\"timestamp\":\"2026-06-01T00:00:02Z\","
                 "\"message\":{\"role\":\"assistant\",\"model\":\"deepseek-flash\","
                 "\"usage\":{\"input\":7,\"output\":1,\"cost\":{\"total\":0}}}}\n";
    pi_append.close();
    std::ofstream dsh_append(dsh_file, std::ios::binary | std::ios::app);
    dsh_append << "{\"type\":\"assistant/message\",\"seq\":3,\"time\":1717200001000,\"data\":{\"turn\":1,\"step\":1,"
                  "\"usage\":{\"inputTokens\":8,\"outputTokens\":1}}}\n";
    dsh_append.close();

    auto warm = burndot::load_usage(options);
    options.use_cache = false;
    options.data_dir.clear();
    auto cold = burndot::load_usage(options);
    CHECK_EQ(warm.records.size(), cold.records.size());
    std::int64_t warm_tokens = 0;
    std::int64_t cold_tokens = 0;
    bool warm_session = false;
    bool cold_session = false;
    bool warm_model = false;
    bool cold_model = false;
    for (const auto& row : warm.records) {
        warm_tokens += row.input_tokens + row.output_tokens;
        if (row.session_id == "sess-keep") warm_session = true;
        if (row.model == "deepseek-v4-pro" && row.input_tokens == 8) warm_model = true;
    }
    for (const auto& row : cold.records) {
        cold_tokens += row.input_tokens + row.output_tokens;
        if (row.session_id == "sess-keep") cold_session = true;
        if (row.model == "deepseek-v4-pro" && row.input_tokens == 8) cold_model = true;
    }
    CHECK_EQ(warm_tokens, cold_tokens);
    CHECK(warm_session && cold_session);
    CHECK(warm_model && cold_model);
    CHECK_EQ(warm_tokens, 3 + 1 + 7 + 1 + 8 + 1);
    std::filesystem::remove_all(root);
}

TEST(dsh_rank_follows_event_kind_and_the_fork_cut_happens_first) {
    const char* chunk_after =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":4,\"outputTokens\":1}}}\n"
        "{\"type\":\"assistant/chunk\",\"seq\":2,\"time\":1717200001000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":50,\"outputTokens\":1}}}\n";
    auto after = burndot::parse_dsh_jsonl(chunk_after, "p", "s", "a.jsonl", 0);
    CHECK_EQ(after.records.size(), 1u);
    CHECK_EQ(after.records[0].input_tokens, 4);

    const char* chunk_before =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"assistant/chunk\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":50,\"outputTokens\":1}}}\n"
        "{\"type\":\"assistant/message\",\"seq\":2,\"time\":1717200001000,\"data\":{\"turn\":1,\"step\":1,"
        "\"stream\":[{\"type\":\"text\",\"usage\":{\"inputTokens\":50,\"outputTokens\":9}},"
        "{\"type\":\"usage\",\"usage\":{\"inputTokens\":6,\"outputTokens\":1}}]}}\n";
    auto before = burndot::parse_dsh_jsonl(chunk_before, "p", "s", "b.jsonl", 0);
    CHECK_EQ(before.records.size(), 1u);
    CHECK_EQ(before.records[0].input_tokens, 6);

    const char* fork =
        "{\"type\":\"session\",\"id\":\"child\",\"isSeeded\":true}\n"
        "{\"type\":\"request/header\",\"seq\":1,\"data\":{\"model\":\"deepseek-v4-pro\",\"provider\":\"deepseek\"}}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":4,\"outputTokens\":1}}}\n"
        "{\"type\":\"session/end-seed\",\"seq\":2,\"data\":{\"inherited\":true}}\n"
        "{\"type\":\"assistant/message\",\"seq\":3,\"time\":1717200001000,\"data\":{\"turn\":1,\"step\":1,"
        "\"stream\":[{\"type\":\"usage\",\"usage\":{\"inputTokens\":9,\"outputTokens\":2}}]}}\n";
    auto cut = burndot::parse_dsh_jsonl(fork, "p", "child", "c.jsonl", 0);
    CHECK_EQ(cut.records.size(), 1u);
    CHECK_EQ(cut.records[0].input_tokens, 9);
    CHECK_EQ(cut.records[0].model, "deepseek-v4-pro");
    CHECK_EQ(cut.records[0].sequence, 3);
}

TEST(pi_one_hour_writes_use_the_ordinary_write_rate) {
    const char* text =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"message\",\"id\":\"both\",\"timestamp\":\"2026-06-01T00:00:00Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"pi-model\","
        "\"usage\":{\"input\":0,\"output\":0,\"cacheWrite\":10,\"cacheWrite1h\":4}}}\n"
        "{\"type\":\"message\",\"id\":\"zero\",\"timestamp\":\"2026-06-01T00:00:01Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"pi-model\","
        "\"usage\":{\"input\":0,\"output\":0,\"cacheWrite\":0,\"cacheWrite1h\":4}}}\n"
        "{\"type\":\"message\",\"id\":\"only\",\"timestamp\":\"2026-06-01T00:00:02Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"pi-model\","
        "\"usage\":{\"input\":0,\"output\":0,\"cacheWrite1h\":4}}}\n";
    auto parsed = burndot::parse_pi_jsonl(text, "p", "pi.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 3u);
    CHECK_EQ(parsed.records[0].cache_creation_tokens, 10);
    CHECK_EQ(parsed.records[0].cache_creation_1h_tokens, 4);
    CHECK_EQ(parsed.records[1].cache_creation_tokens, 0);
    CHECK_EQ(parsed.records[1].cache_creation_1h_tokens, 4);
    CHECK_EQ(parsed.records[2].cache_creation_tokens, 4);
    CHECK_EQ(parsed.records[2].cache_creation_1h_tokens, 4);
    burndot::PriceTable prices;
    std::string error;
    CHECK(
        prices.load_json("{\"pi-model\":{\"input_cost_per_token\":0,\"output_cost_per_token\":0,"
                         "\"cache_creation_input_token_cost\":1,\"cache_creation_input_token_cost_above_1hr\":2}}",
                         error));
    burndot::ReportOptions options;
    options.mode = burndot::CostMode::Calculate;
    options.timezone = "UTC";
    for (const auto& row : parsed.records) {
        auto report = burndot::build_report({row}, prices, options);
        if (row.dedup_key == "both") CHECK_NEAR(report.totals.cost, 10.0, 1e-9);
        if (row.dedup_key == "zero") CHECK_NEAR(report.totals.cost, 0.0, 1e-9);
        if (row.dedup_key == "only") CHECK_NEAR(report.totals.cost, 4.0, 1e-9);
    }
}

TEST(nested_codex_forks_strip_against_the_full_parent_history) {
    std::vector<burndot::UsageRecord> records;
    records.push_back(codex_row("A", "", "x", 1000, 1));
    records.push_back(codex_row("B", "A", "x", 2000, 1));
    records.push_back(codex_row("B", "A", "y", 2001, 2));
    records.push_back(codex_row("C", "B", "x", 3000, 1));
    records.push_back(codex_row("C", "B", "y", 3001, 2));
    records.push_back(codex_row("C", "B", "z", 3002, 3));
    std::vector<burndot::Warning> warnings;
    auto kept = burndot::dedup_codex(std::move(records), warnings);
    CHECK_EQ(kept.size(), 3u);
    std::string seen;
    for (const auto& row : kept) seen += row.fingerprint;
    CHECK_EQ(seen, "xyz");
}

TEST(grok_turn_cost_is_allocated_once_when_models_have_no_weight) {
    const char* text =
        "{\"params\":{\"update\":{\"sessionUpdate\":\"turn_completed\",\"turnId\":\"t\","
        "\"timestamp\":\"2026-05-01T00:00:00Z\",\"costUsdTicks\":10000000000,"
        "\"modelUsage\":{\"a\":{},\"b\":{}}}}}\n";
    auto parsed = burndot::parse_grok_jsonl(text, "sess", "updates.jsonl", 0);
    double sum = 0;
    int priced = 0;
    for (const auto& row : parsed.records) {
        if (!row.stored_cost_usd) continue;
        sum += *row.stored_cost_usd;
        ++priced;
    }
    CHECK_EQ(priced, 1);
    CHECK_NEAR(sum, 1.0, 1e-9);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].model, "unattributed");
}

TEST(a_torn_zstd_frame_warning_reaches_the_loader) {
    auto root = scratch("zstd");
    const std::string good =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":3,\"outputTokens\":1}}}\n";
    const std::string more =
        "{\"type\":\"assistant/message\",\"seq\":2,\"time\":1717200001000,\"data\":{\"turn\":2,\"step\":1,"
        "\"usage\":{\"inputTokens\":1,\"outputTokens\":1}}}\n";
    std::string torn = compress_frame(good);
    const std::string second = compress_frame(more);
    torn.append(second.data(), second.size() / 2);
    const auto path = root / "session.jsonl.zst";
    write_file(path, torn);
    burndot::LogFile file;
    file.path = path;
    file.source = burndot::Source::Dsh;
    file.session_id = "s";
    auto parsed = burndot::parse_log_file(file, 0);
    CHECK(!parsed.records.empty());
    bool warned = false;
    for (const auto& warning : parsed.warnings) {
        if (warning.message.find("dropped") != std::string::npos) {
            warned = true;
            CHECK(warning.kind == burndot::WarningKind::Partial);
            CHECK(warning.source_set);
            CHECK(warning.source == burndot::Source::Dsh);
        }
    }
    CHECK(warned);
    std::filesystem::remove_all(root);
}

TEST(unsupported_numbers_are_rejected_and_totals_do_not_wrap) {
    const char* huge =
        "{\"type\":\"message\",\"id\":\"bad\",\"timestamp\":\"2026-06-01T00:00:00Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"m\",\"usage\":{\"input\":1e30,\"output\":1}}}\n";
    auto pi = burndot::parse_pi_jsonl(huge, "p", "bad.jsonl", 0);
    CHECK(pi.records.empty());
    CHECK(!pi.warnings.empty());

    const char* overflow =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":9223372036854775807,\"outputTokens\":1}}}\n";
    auto dsh = burndot::parse_dsh_jsonl(overflow, "p", "s", "big.jsonl", 0);
    CHECK(dsh.records.empty());
    CHECK(!dsh.warnings.empty());

    burndot::UsageRecord left;
    left.source = burndot::Source::Codex;
    left.model = "gpt-test";
    left.timestamp_ms = stamp("2026-06-01T00:00:00Z");
    left.input_tokens = INT64_MAX / 2 + 10;
    burndot::UsageRecord right = left;
    right.timestamp_ms += 1000;
    burndot::PriceTable prices;
    CHECK(prices.load_embedded());
    burndot::ReportOptions options;
    options.mode = burndot::CostMode::Calculate;
    options.timezone = "UTC";
    auto report = burndot::build_report({left, right}, prices, options);
    CHECK(report.totals.total_tokens > 0);
    bool noted = false;
    for (const auto& note : report.notes) {
        if (note.find("overflow") != std::string::npos) noted = true;
    }
    CHECK(noted);
}

TEST(sequence_and_generation_keep_wide_integers) {
    auto root = scratch("gen");
    const auto dir = root / "sessions" / "session-wide";
    write_file(dir / "session.v1.jsonl",
               "{\"type\":\"session\",\"id\":\"s\"}\n"
               "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
               "\"usage\":{\"inputTokens\":1,\"outputTokens\":1}}}\n");
    write_file(dir / "session.v2147483648.jsonl",
               "{\"type\":\"session\",\"id\":\"s\"}\n"
               "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
               "\"usage\":{\"inputTokens\":42,\"outputTokens\":1}}}\n");
    burndot::DiscoverOptions discover;
    discover.roots_of(burndot::Source::Dsh) = {root};
    discover.set_loaded(burndot::Source::Claude, false);
    discover.set_loaded(burndot::Source::Codex, false);
    discover.set_loaded(burndot::Source::Grok, false);
    discover.set_loaded(burndot::Source::Pi, false);
    auto found = burndot::discover_logs(discover);
    CHECK_EQ(found.files.size(), 1u);
    CHECK(found.files[0].path.filename() == "session.v2147483648.jsonl");

    const char* wide =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
        "\"usage\":{\"inputTokens\":1,\"outputTokens\":1}}}\n"
        "{\"type\":\"assistant/message\",\"seq\":4294967297,\"time\":1717200001000,\"data\":{\"turn\":2,\"step\":1,"
        "\"usage\":{\"inputTokens\":2,\"outputTokens\":1}}}\n";
    auto parsed = burndot::parse_dsh_jsonl(wide, "p", "s", "wide.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 2u);
    bool saw = false;
    for (const auto& row : parsed.records) {
        if (row.input_tokens == 2) {
            CHECK_EQ(row.sequence, 4294967297LL);
            saw = true;
        }
    }
    CHECK(saw);
    std::filesystem::remove_all(root);
}

TEST(configured_paths_keep_spaces_and_json_lines_must_be_consumed) {
    auto root = scratch("space");
    const auto home = root / "Jane Doe" / ".dsh";
    write_file(home / "sessions" / "session-a" / "session.jsonl",
               "{\"type\":\"session\",\"id\":\"s\"}\n"
               "{\"type\":\"assistant/message\",\"seq\":1,\"time\":1717200000000,\"data\":{\"turn\":1,\"step\":1,"
               "\"usage\":{\"inputTokens\":5,\"outputTokens\":1}}}\n");
    burndot::DiscoverOptions discover;
    discover.env_of(burndot::Source::Dsh, 0) = std::string(" ") + home.string() + " ";
    discover.set_loaded(burndot::Source::Claude, false);
    discover.set_loaded(burndot::Source::Codex, false);
    discover.set_loaded(burndot::Source::Grok, false);
    discover.set_loaded(burndot::Source::Pi, false);
    auto found = burndot::discover_logs(discover);
    CHECK_EQ(found.files.size(), 1u);
    CHECK(found.files[0].path.string().find("Jane Doe") != std::string::npos);

    const char* junk =
        "{\"type\":\"message\",\"id\":\"ok\",\"timestamp\":\"2026-06-01T00:00:00Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"m\",\"usage\":{\"input\":1,\"output\":1}}}\n"
        "{\"type\":\"message\",\"id\":\"junk\",\"timestamp\":\"2026-06-01T00:00:01Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"m\",\"usage\":{\"input\":7,\"output\":1}}}garbage";
    auto parsed = burndot::parse_pi_jsonl(junk, "p", "j.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK_EQ(parsed.records[0].input_tokens, 1);
    CHECK(!parsed.warnings.empty());
    const char* final_row =
        "{\"type\":\"message\",\"id\":\"tail\",\"timestamp\":\"2026-06-01T00:00:02Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"m\",\"usage\":{\"input\":7,\"output\":1}}}";
    auto tail = burndot::parse_pi_jsonl(final_row, "p", "tail.jsonl", 0);
    CHECK_EQ(tail.records.size(), 1u);
    CHECK_EQ(tail.records[0].input_tokens, 7);
    CHECK(tail.warnings.empty());
    std::filesystem::remove_all(root);
}

TEST(listed_logs_that_are_not_opened_are_counted) {
    auto root = scratch("not-opened");
    const auto session = root / "dsh" / "sessions" / "proj" / "session-a";
    write_file(session / "session.v1.jsonl", "{\"type\":\"session\",\"id\":\"a\"}\n");
    write_file(session / "session.v2.jsonl", "{\"type\":\"session\",\"id\":\"a\"}\n");
    write_file(root / "dsh" / "sessions" / "proj" / "session-empty" / "notes.txt", "x");
    burndot::DiscoverOptions dsh;
    dsh.roots_of(burndot::Source::Dsh) = {root / "dsh"};
    dsh.set_loaded(burndot::Source::Claude, false);
    dsh.set_loaded(burndot::Source::Codex, false);
    dsh.set_loaded(burndot::Source::Grok, false);
    dsh.set_loaded(burndot::Source::Pi, false);
    auto found = burndot::discover_logs(dsh);
    CHECK_EQ(found.files.size(), 1u);
    CHECK_EQ(found.files[0].path.filename().string(), "session.v2.jsonl");
    CHECK_EQ(found.not_opened[static_cast<int>(burndot::Source::Dsh)], 2);

    write_file(root / "codex" / "sessions" / "2026" / "rollout.jsonl", "{}\n");
    write_file(root / "codex" / "archived_sessions" / "2026" / "rollout.jsonl", "{}\n");
    burndot::DiscoverOptions codex;
    codex.roots_of(burndot::Source::Codex) = {root / "codex"};
    codex.set_loaded(burndot::Source::Claude, false);
    codex.set_loaded(burndot::Source::Codex, true);
    codex.set_loaded(burndot::Source::Grok, false);
    codex.set_loaded(burndot::Source::Pi, false);
    codex.set_loaded(burndot::Source::Dsh, false);
    auto rolled = burndot::discover_logs(codex);
    CHECK_EQ(rolled.files.size(), 1u);
    CHECK_EQ(rolled.not_opened[static_cast<int>(burndot::Source::Codex)], 1);
}

TEST(a_read_only_cache_is_not_replaced) {
    auto root = scratch("cache-ro");
    const char* line =
        "{\"type\":\"session\",\"id\":\"s\"}\n"
        "{\"type\":\"message\",\"id\":\"m\",\"timestamp\":\"2026-12-01T01:30:00Z\","
        "\"message\":{\"role\":\"assistant\",\"model\":\"deepseek-flash\","
        "\"usage\":{\"input\":5,\"output\":1,\"cost\":{\"total\":0}}}}\n";
    write_file(root / "sessions" / "chat.jsonl", line);
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Pi) = {root / "sessions"};
    options.discover.set_loaded(burndot::Source::Claude, false);
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    options.data_dir = root / "data";
    options.use_cache = true;
    options.write_cache = true;
    auto first = burndot::load_usage(options);
    CHECK(first.scan.wrote_cache);
    const auto cache = root / "data" / "usage-cache.json";
    CHECK(std::filesystem::is_regular_file(cache));
    std::ifstream saved_in(cache, std::ios::binary);
    const std::string saved((std::istreambuf_iterator<char>(saved_in)), std::istreambuf_iterator<char>());
    CHECK(!saved.empty());
    options.write_cache = false;
    auto second = burndot::load_usage(options);
    CHECK(!second.scan.wrote_cache);
    CHECK_EQ(second.records.size(), first.records.size());
    CHECK_EQ(second.scan.sources[static_cast<int>(burndot::Source::Pi)].not_opened, 0);
    std::ifstream again_in(cache, std::ios::binary);
    const std::string again((std::istreambuf_iterator<char>(again_in)), std::istreambuf_iterator<char>());
    CHECK(again == saved);

    auto bare = scratch("cache-ro-bare");
    write_file(bare / "sessions" / "chat.jsonl", line);
    options.discover.roots_of(burndot::Source::Pi) = {bare / "sessions"};
    options.data_dir = bare / "data";
    options.use_cache = true;
    options.write_cache = false;
    auto third = burndot::load_usage(options);
    CHECK(!third.records.empty());
    CHECK(!third.scan.wrote_cache);
    CHECK(!std::filesystem::exists(bare / "data" / "usage-cache.json"));
    CHECK(!std::filesystem::exists(bare / "data"));
}

TEST(impossible_calendar_dates_are_rejected) {
    std::int64_t value = 0;
    CHECK(!burndot::parse_timestamp_ms("2026-02-29T02:00:00Z", value));
    CHECK(burndot::parse_timestamp_ms("2024-02-29T02:00:00Z", value));
    CHECK_EQ(value, stamp("2024-02-29T02:00:00Z"));
    CHECK(burndot::parse_timestamp_ms("2026-03-01T00:00:00Z", value));
}

namespace {

std::string claude_line(const char* id, int input, int output) {
    return std::string("{\"type\":\"assistant\",\"timestamp\":\"2026-03-11T02:40:21Z\",\"requestId\":\"req_") + id +
           "\",\"sessionId\":\"sess_" + id + "\",\"message\":{\"id\":\"msg_" + id +
           "\",\"model\":\"claude-sonnet-4-20250514\",\"usage\":{\"input_tokens\":" + std::to_string(input) +
           ",\"output_tokens\":" + std::to_string(output) + "}}}\n";
}

std::int64_t token_sum(const std::vector<burndot::UsageRecord>& records) {
    std::int64_t sum = 0;
    for (const auto& record : records) sum += burndot::total_tokens(record);
    return sum;
}

}  // namespace

TEST(credential_words_in_project_folders_do_not_hide_logs) {
    auto root = scratch("credential-folders");
    const auto projects = root / ".claude" / "projects";
    write_file(projects / "-home-alice-cookie-clicker" / "a.jsonl", claude_line("a", 1000, 500));
    write_file(projects / "-home-alice-password-manager" / "b.jsonl", claude_line("b", 1000, 500));
    write_file(projects / "-home-alice-acme" / "c.jsonl", claude_line("c", 1000, 500));
    // A credential-like file name is still refused, and the refusal is reported.
    write_file(projects / "-home-alice-acme" / "cookies.jsonl", claude_line("d", 1000, 500));
    write_file(projects / "-home-alice-acme" / "credentials.json", "{}");
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {root / ".claude"};
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Pi, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    auto loaded = burndot::load_usage(options);
    CHECK_EQ(loaded.records.size(), 3u);
    CHECK_EQ(token_sum(loaded.records), 4500);
    bool clicker = false;
    for (const auto& record : loaded.records) clicker = clicker || record.project == "-home-alice-cookie-clicker";
    CHECK(clicker);
    CHECK_EQ(loaded.scan.sources[static_cast<int>(burndot::Source::Claude)].not_opened, 1);
    int skipped = 0;
    for (const auto& warning : loaded.warnings) {
        if (warning.path.find("cookies.jsonl") == std::string::npos) continue;
        CHECK(warning.kind == burndot::WarningKind::Skipped);
        CHECK(warning.source == burndot::Source::Claude);
        ++skipped;
    }
    CHECK_EQ(skipped, 1);
    std::filesystem::remove_all(root);
}

TEST(non_ascii_folders_scan_and_reload_from_the_cache) {
    // "数据" and "项目" written as UTF-8 bytes so the source stays ASCII.
    const std::string data_name = "\xe6\x95\xb0\xe6\x8d\xae";
    const std::string project = "-home-alice-\xe9\xa1\xb9\xe7\x9b\xae";
    CHECK_EQ(burndot::path_to_utf8(burndot::path_from_utf8(project)), project);
    auto root = scratch("non-ascii");
    const auto base = root / burndot::path_from_utf8(data_name);
    const auto log = base / ".claude" / "projects" / burndot::path_from_utf8(project) / "s.jsonl";
    write_file(log, claude_line("a", 1000, 500));
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {base / ".claude"};
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Pi, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    options.data_dir = base / "data";
    options.use_cache = true;
    options.write_cache = true;
    auto first = burndot::load_usage(options);
    CHECK(first.scan.wrote_cache);
    for (const auto& warning : first.warnings) CHECK(warning.kind != burndot::WarningKind::Cache);
    CHECK_EQ(first.records.size(), 1u);
    CHECK_EQ(first.records[0].project, project);
    CHECK_EQ(first.records[0].source_path, burndot::path_to_utf8(log));
    std::ifstream cache_in(base / "data" / "usage-cache.json", std::ios::binary);
    const std::string cache((std::istreambuf_iterator<char>(cache_in)), std::istreambuf_iterator<char>());
    cache_in.close();  // Windows cannot remove a folder while a file in it is open.
    CHECK(cache.find(project) != std::string::npos);

    // Same size and time stamp with different bytes: only a cache hit still yields the old row.
    const auto stamp_before = std::filesystem::last_write_time(log);
    std::string body = claude_line("a", 1000, 500);
    std::fill(body.begin(), body.end() - 1, ' ');
    write_file(log, body);
    std::filesystem::last_write_time(log, stamp_before);
    options.write_cache = false;
    auto second = burndot::load_usage(options);
    CHECK_EQ(second.records.size(), 1u);
    CHECK_EQ(token_sum(second.records), 1500);
    CHECK_EQ(second.records[0].project, project);
    CHECK_EQ(second.records[0].source_path, burndot::path_to_utf8(log));
    std::filesystem::remove_all(root);
}

TEST(a_log_path_longer_than_max_path_is_read) {
    auto root = scratch("long-path");
    const std::string project = "-home-alice-" + std::string(150, 'p');
    const auto log = root / ".claude" / "projects" / project / (std::string(120, 's') + ".jsonl");
    CHECK(burndot::path_to_utf8(log).size() > 260);
#if defined(_WIN32)
    // The test itself needs the \\?\ prefix to create and remove a path this long on Windows.
    const std::filesystem::path made = L"\\\\?\\" + log.wstring();
    const std::filesystem::path cleanup = L"\\\\?\\" + root.wstring();
#else
    const auto made = log;
    const auto cleanup = root;
#endif
    write_file(made, claude_line("a", 1000, 500));
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {root / ".claude"};
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Pi, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    auto loaded = burndot::load_usage(options);
    CHECK(loaded.warnings.empty());
    CHECK_EQ(loaded.records.size(), 1u);
    CHECK_EQ(token_sum(loaded.records), 1500);
    if (!loaded.records.empty()) CHECK_EQ(loaded.records[0].source_path, burndot::path_to_utf8(log));
    std::filesystem::remove_all(cleanup);
}

TEST(codex_usage_written_before_the_first_task_is_a_carried_over_copy) {
    // A sub-agent rollout that starts from a compacted history repeats the last usage of the thread it came from
    // before its own first task. Only the row after task_started is a new model call.
    const char* text =
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"session_meta\",\"payload\":{\"id\":\"sub\","
        "\"parent_thread_id\":\"main\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"compacted\",\"payload\":{\"message\":\"\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"turn_context\",\"payload\":{\"model\":\"gpt-5\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
        "\"info\":{\"last_token_usage\":{\"input_tokens\":900,\"output_tokens\":90,\"total_tokens\":990}}}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:01Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"task_started\"}}\n"
        "{\"timestamp\":\"2026-04-01T00:00:05Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\","
        "\"info\":{\"last_token_usage\":{\"input_tokens\":100,\"output_tokens\":10,\"total_tokens\":110}}}}\n";
    auto parsed = burndot::parse_codex_jsonl(text, "sub.jsonl", 0);
    CHECK_EQ(parsed.records.size(), 1u);
    if (!parsed.records.empty()) {
        CHECK_EQ(parsed.records[0].input_tokens, 100);
        CHECK_EQ(parsed.records[0].parent_session_id, "main");
    }
}

TEST(codex_fork_copy_of_a_later_part_of_the_parent_is_stripped) {
    // The parent compacted before the fork, so the child copies the parent's rows from the middle on,
    // re-stamped with the fork time.
    std::vector<burndot::UsageRecord> records;
    records.push_back(codex_row("P", "", "a", 1000, 1));
    records.push_back(codex_row("P", "", "b", 1001, 2));
    records.push_back(codex_row("P", "", "c", 1002, 3));
    records.push_back(codex_row("P", "", "d", 1003, 4));
    records.push_back(codex_row("F", "P", "c", 5000, 1));
    records.push_back(codex_row("F", "P", "d", 5000, 2));
    records.push_back(codex_row("F", "P", "e", 5001, 3));
    std::vector<burndot::Warning> warnings;
    auto kept = burndot::dedup_codex(std::move(records), warnings);
    std::string seen;
    for (const auto& row : kept) seen += row.fingerprint;
    CHECK_EQ(seen, "abcde");
    CHECK(warnings.empty());
}

TEST(codex_fork_copy_aligns_when_the_parent_repeated_a_token_count) {
    // The parent wrote the same counts twice at different times. The copy re-stamps both with the fork time,
    // so the parser keeps one, and the copy is a row shorter than the parent run.
    std::vector<burndot::UsageRecord> records;
    records.push_back(codex_row("P", "", "a", 1000, 1));
    records.push_back(codex_row("P", "", "b", 1001, 2));
    records.push_back(codex_row("P", "", "b", 1002, 3));
    records.push_back(codex_row("P", "", "c", 1003, 4));
    records.push_back(codex_row("P", "", "c", 1004, 5));
    records.push_back(codex_row("P", "", "d", 1005, 6));
    records.push_back(codex_row("F", "P", "a", 5000, 1));
    records.push_back(codex_row("F", "P", "b", 5000, 2));
    records.push_back(codex_row("F", "P", "c", 5000, 3));
    records.push_back(codex_row("F", "P", "d", 5000, 4));
    records.push_back(codex_row("F", "P", "e", 5001, 5));
    std::vector<burndot::Warning> warnings;
    auto kept = burndot::dedup_codex(std::move(records), warnings);
    std::string seen;
    for (const auto& row : kept) seen += row.fingerprint;
    CHECK_EQ(seen, "abbccde");
    CHECK(warnings.empty());
}

TEST(codex_sub_agent_without_copied_usage_is_not_flagged) {
    std::vector<burndot::UsageRecord> records;
    records.push_back(codex_row("P", "", "a", 1000, 1));
    records.push_back(codex_row("S", "P", "x", 2000, 1));
    records.push_back(codex_row("S", "P", "y", 2001, 2));
    std::vector<burndot::Warning> warnings;
    auto kept = burndot::dedup_codex(records, warnings);
    CHECK_EQ(kept.size(), 3u);
    CHECK(warnings.empty());

    // A row that repeats the parent's counts but cannot be aligned is still counted and still flagged.
    records.push_back(codex_row("S", "P", "a", 2002, 3));
    warnings.clear();
    kept = burndot::dedup_codex(std::move(records), warnings);
    CHECK_EQ(kept.size(), 4u);
    CHECK_EQ(warnings.size(), 1u);
}

namespace {

std::string read_all(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

}  // namespace

TEST(atomic_write_replaces_whole_file_and_leaves_no_temp) {
    auto root = scratch("atomic");
    const auto file = root / "settings.json";
    write_file(file, "old content that is longer than the new one\n");
    write_file(root / "settings.json.tmp", "stale temp from an earlier crash");
    std::string error;
    CHECK(burndot::write_file_atomic(file, "new\n", error));
    CHECK_EQ(read_all(file), "new\n");
    CHECK(!std::filesystem::exists(root / "settings.json.tmp"));
    CHECK(burndot::write_file_atomic(file, "", error));
    CHECK_EQ(read_all(file), "");
    std::filesystem::remove_all(root);
}

// Names in a folder other than keep: temp files a write left behind.
static std::vector<std::string> leftovers(const std::filesystem::path& root, const std::string& keep) {
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        const std::string name = entry.path().filename().string();
        if (name != keep) names.push_back(name);
    }
    return names;
}

TEST(atomic_write_two_writers_in_a_row_leave_no_temp) {
    // #237: each write uses its own temp name; neither may leave it behind.
    auto root = scratch("atomic-two");
    const auto file = root / "account-limits.json";
    std::string error;
    CHECK(burndot::write_file_atomic(file, "first\n", error));
    CHECK(burndot::write_file_atomic(file, "second\n", error));
    CHECK_EQ(read_all(file), "second\n");
    CHECK_EQ(leftovers(root, "account-limits.json").size(), 0u);
    std::filesystem::remove_all(root);
}

TEST(atomic_write_concurrent_writers_leave_a_whole_file) {
    // #237: writers running at the same time never share a temp file, so the file always holds one
    // writer's whole text and no temp file is left. Each writer's text is long, so an interleaved
    // write through one shared temp file would show as a mix.
    auto root = scratch("atomic-concurrent");
    const auto file = root / "account-limits.json";
    constexpr int kWriters = 8;
    constexpr int kWrites = 20;
    std::vector<std::string> texts;
    for (int i = 0; i < kWriters; ++i) texts.push_back(std::string(64 * 1024, static_cast<char>('a' + i)));
    std::atomic<int> failed{0};
    std::vector<std::thread> writers;
    for (int i = 0; i < kWriters; ++i) {
        writers.emplace_back([&, i] {
            for (int n = 0; n < kWrites; ++n) {
                std::string error;
                if (!burndot::write_file_atomic(file, texts[i], error)) failed.fetch_add(1);
            }
        });
    }
    for (auto& writer : writers) writer.join();
#if !defined(_WIN32)
    // rename() replaces atomically on POSIX. On Windows a replace can still be refused while another
    // writer's replace holds the target; that write fails cleanly and the next one heals it.
    CHECK_EQ(failed.load(), 0);
#endif
    CHECK(failed.load() < kWriters * kWrites);
    const std::string final_text = read_all(file);
    CHECK(std::find(texts.begin(), texts.end(), final_text) != texts.end());
    CHECK_EQ(leftovers(root, "account-limits.json").size(), 0u);
    std::filesystem::remove_all(root);
}

TEST(atomic_write_failure_keeps_the_old_file) {
    auto root = scratch("atomic-fail");
    // The target is a non-empty directory, so the rename must fail and nothing may change.
    const auto blocked = root / "usage-cache.json";
    write_file(blocked / "keep.txt", "keep");
    std::string error;
    CHECK(!burndot::write_file_atomic(blocked, "new", error));
    CHECK(!error.empty());
    CHECK_EQ(read_all(blocked / "keep.txt"), "keep");
    CHECK(!std::filesystem::exists(root / "usage-cache.json.tmp"));
    error.clear();
    CHECK(!burndot::write_file_atomic(root / "missing" / "settings.json", "new", error));
    CHECK(!error.empty());
    std::filesystem::remove_all(root);
}

TEST(save_settings_writes_through_a_temp_file) {
    auto root = scratch("atomic-settings");
    burndot::Settings settings;
    settings.language = "zh";
    std::string error;
    CHECK(burndot::save_settings(root, settings, error));
    CHECK(!std::filesystem::exists(root / "settings.json.tmp"));
    CHECK_EQ(burndot::load_settings(root).language, "zh");
    std::filesystem::remove_all(root);
}

TEST(plain_log_over_512mb_is_skipped_with_a_warning) {
    auto root = scratch("huge-log");
    const auto path = root / "huge.jsonl";
    write_file(path, "");
    // resize_file makes a sparse file on Linux, so the test does not write 512 MB.
    std::filesystem::resize_file(path, 512ull * 1024ull * 1024ull + 1);
    burndot::LogFile file;
    file.path = path;
    file.source = burndot::Source::Claude;
    auto parsed = burndot::parse_log_file(file, 0);
    CHECK(parsed.records.empty());
    CHECK_EQ(parsed.warnings.size(), 1u);
    if (!parsed.warnings.empty()) {
        const auto& warning = parsed.warnings[0];
        CHECK(warning.message.find("larger than 512MB") != std::string::npos);
        CHECK(warning.kind == burndot::WarningKind::Skipped);
    }
    std::filesystem::remove_all(root);
}

TEST(a_log_that_could_not_be_read_is_retried_not_cached) {
    auto root = scratch("unread-retry");
    const auto projects = root / ".claude" / "projects" / "-home-alice-acme";
    write_file(projects / "small.jsonl", claude_line("s", 10, 5));
    const auto huge = projects / "huge.jsonl";
    write_file(huge, claude_line("a", 1000, 500));
    // 512 MB + 1 byte ending in a newline, so a later tail read would start on a line boundary.
    std::filesystem::resize_file(huge, 512ull * 1024ull * 1024ull);
    {
        std::ofstream append(huge, std::ios::binary | std::ios::app);
        append << "\n";
    }
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {root / ".claude"};
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Pi, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    options.data_dir = root / "data";
    auto first = burndot::load_usage(options);
    CHECK_EQ(first.records.size(), 1u);
    CHECK(first.scan.wrote_cache);
    std::string cache;
    {
        // Closed before the next scan: Windows cannot replace or delete a file that is still open.
        std::ifstream cache_in(root / "data" / "usage-cache.json", std::ios::binary);
        cache.assign(std::istreambuf_iterator<char>(cache_in), std::istreambuf_iterator<char>());
    }
    CHECK(cache.find("small.jsonl") != std::string::npos);
    CHECK(cache.find("huge.jsonl") == std::string::npos);

    // The skipped log grows. It must be read in full again (and skipped again), never tail-read.
    {
        std::ofstream append(huge, std::ios::binary | std::ios::app);
        append << claude_line("b", 1000, 500);
    }
    auto second = burndot::load_usage(options);
    CHECK_EQ(second.records.size(), 1u);
    CHECK_EQ(token_sum(second.records), 15);
    bool skipped = false;
    for (const auto& warning : second.warnings) {
        if (warning.path.find("huge.jsonl") != std::string::npos) skipped = true;
    }
    CHECK(skipped);

    // Once the log is readable, every row in it is counted.
    std::filesystem::resize_file(huge, 0);
    write_file(huge, claude_line("a", 1000, 500) + claude_line("b", 1000, 500));
    auto third = burndot::load_usage(options);
    CHECK_EQ(third.records.size(), 3u);
    CHECK_EQ(token_sum(third.records), 3015);
    std::filesystem::remove_all(root);
}

TEST(the_done_snapshot_carries_the_finished_rows) {
    auto root = scratch("done-snapshot");
    const auto projects = root / ".claude" / "projects" / "-home-alice-acme";
    write_file(projects / "a.jsonl", claude_line("a", 10, 5) + claude_line("b", 20, 5));
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {root / ".claude"};
    for (auto source : {burndot::Source::Codex, burndot::Source::Grok, burndot::Source::Pi, burndot::Source::Dsh})
        options.discover.set_loaded(source, false);
    int done_snapshots = 0;
    std::size_t done_rows = 0;
    std::int64_t done_tokens = 0;
    options.on_snapshot = [&](const std::vector<burndot::UsageRecord>& rows, const burndot::PriceTable&,
                              const burndot::ScanStats&, burndot::ScanUpdate update) {
        if (!update.done) return;
        ++done_snapshots;
        done_rows = rows.size();
        done_tokens = token_sum(rows);
    };
    const auto output = burndot::load_usage(options);
    CHECK_EQ(output.records.size(), 2u);
    CHECK_EQ(done_snapshots, 1);
    CHECK_EQ(done_rows, output.records.size());
    CHECK_EQ(done_tokens, token_sum(output.records));
    std::filesystem::remove_all(root);
}

TEST(a_cancelled_scan_stops_and_writes_no_cache) {
    auto root = scratch("cancel");
    const auto projects = root / ".claude" / "projects" / "-home-alice-acme";
    write_file(projects / "a.jsonl", claude_line("a", 10, 5));
    write_file(root / "sessions" / "chat.jsonl",
               "{\"type\":\"session\",\"id\":\"s\"}\n"
               "{\"type\":\"message\",\"id\":\"m\",\"timestamp\":\"2026-12-01T01:30:00Z\","
               "\"message\":{\"role\":\"assistant\",\"model\":\"deepseek-flash\","
               "\"usage\":{\"input\":5,\"output\":1,\"cost\":{\"total\":0}}}}\n");
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {root / ".claude"};
    options.discover.roots_of(burndot::Source::Pi) = {root / "sessions"};
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    options.data_dir = root / "data";
    std::atomic<bool> stop{true};
    options.cancel = &stop;
    auto before = burndot::load_usage(options);
    CHECK(before.cancelled);
    CHECK(before.records.empty());
    CHECK(!std::filesystem::exists(root / "data" / "usage-cache.json"));

    // Stopped after the first source batch: the later source is not parsed and no cache is written.
    stop.store(false);
    int snapshots = 0;
    options.on_snapshot = [&](const std::vector<burndot::UsageRecord>&, const burndot::PriceTable&,
                              const burndot::ScanStats&, burndot::ScanUpdate) {
        ++snapshots;
        stop.store(true);
    };
    auto midway = burndot::load_usage(options);
    CHECK(midway.cancelled);
    CHECK_EQ(snapshots, 1);
    CHECK(midway.records.empty());
    CHECK(!std::filesystem::exists(root / "data" / "usage-cache.json"));

    stop.store(false);
    options.on_snapshot = nullptr;
    auto full = burndot::load_usage(options);
    CHECK(!full.cancelled);
    CHECK_EQ(full.records.size(), 2u);
    CHECK(std::filesystem::exists(root / "data" / "usage-cache.json"));
    std::filesystem::remove_all(root);
}
