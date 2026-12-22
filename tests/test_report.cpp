#include "test_runner.hpp"

#include "burndot/ball_readout.hpp"
#include "burndot/diagnose.hpp"
#include "burndot/i18n.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/settings.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "../ui/ui_strings.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace {

burndot::UsageRecord record(burndot::Source source, const char* model, std::int64_t stamp, std::int64_t input,
                               std::int64_t output) {
    burndot::UsageRecord row;
    row.source = source;
    row.model = model;
    row.timestamp_ms = stamp;
    row.input_tokens = input;
    row.output_tokens = output;
    row.session_id = "s";
    return row;
}

std::int64_t stamp(const char* text) {
    std::int64_t value = 0;
    CHECK(burndot::parse_timestamp_ms(text, value));
    return value;
}

burndot::PriceTable prices() {
    burndot::PriceTable table;
    CHECK(table.load_embedded());
    CHECK(table.size() > 100);
    return table;
}

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void write_file(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << body;
}

}  // namespace

TEST(pricing_uses_the_embedded_snapshot) {
    auto table = prices();
    auto sonnet = record(burndot::Source::Claude, "claude-sonnet-4-5", stamp("2026-01-01T00:00:00Z"), 1000000, 0);
    auto quote = table.cost_for(sonnet, "standard");
    CHECK(quote.found);
    CHECK_NEAR(quote.usd, 3.0, 1e-9);
    sonnet.input_tokens = 0;
    sonnet.output_tokens = 1000000;
    CHECK_NEAR(table.cost_for(sonnet, "standard").usd, 15.0, 1e-9);
    sonnet.output_tokens = 0;
    sonnet.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(sonnet, "standard").usd, 0.30, 1e-9);
    sonnet.cache_read_tokens = 0;
    sonnet.cache_creation_tokens = 1000000;
    CHECK_NEAR(table.cost_for(sonnet, "standard").usd, 3.75, 1e-9);

    auto long_sonnet =
        record(burndot::Source::Claude, "claude-sonnet-4-20250514", stamp("2026-01-01T00:00:00Z"), 1000000, 0);
    CHECK_NEAR(table.cost_for(long_sonnet, "standard").usd, 6.0, 1e-9);
    long_sonnet.input_tokens = 1000;
    CHECK_NEAR(table.cost_for(long_sonnet, "standard").usd, 0.003, 1e-9);

    auto gpt = record(burndot::Source::Codex, "gpt-5", stamp("2026-01-01T00:00:00Z"), 1000000, 0);
    CHECK_NEAR(table.cost_for(gpt, "standard").usd, 1.25, 1e-9);
    CHECK_NEAR(table.cost_for(gpt, "fast").usd, 2.5, 1e-9);
    CHECK_NEAR(table.cost_for(gpt, "flex").usd, 0.625, 1e-9);

    auto review = record(burndot::Source::Codex, "codex-auto-review", stamp("2026-04-01T00:00:00Z"), 1000, 0);
    CHECK_NEAR(table.cost_for(review, "standard").usd, 0.0025, 1e-9);
    review.input_tokens = 1000000;
    CHECK_NEAR(table.cost_for(review, "standard").usd, 5.0, 1e-9);
    review.input_tokens = 1000;
    review.timestamp_ms = stamp("2026-08-01T00:00:00Z");
    CHECK_NEAR(table.cost_for(review, "standard").usd, 0.0002, 1e-9);
    auto reserve = record(burndot::Source::Codex, "gpt-reserve", stamp("2026-08-01T00:00:00Z"), 1000, 0);
    CHECK_NEAR(table.cost_for(reserve, "standard").usd, 0.0002, 1e-9);

    auto grok = record(burndot::Source::Grok, "grok-4.5-build", stamp("2026-01-01T00:00:00Z"), 1000000, 0);
    CHECK_NEAR(table.cost_for(grok, "standard").usd, 2.0, 1e-9);
}

TEST(minimax_models_use_minimaxs_list_prices) {
    auto table = prices();
    const auto day = stamp("2026-12-22T00:00:00Z");
    auto m4 = record(burndot::Source::MiniMax, "MiniMax-M4", day, 1000000, 1000000);
    CHECK_NEAR(table.cost_for(m4, "standard").usd, 0.8 + 3.1, 1e-9);
    m4.input_tokens = 0;
    m4.output_tokens = 0;
    m4.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(m4, "standard").usd, 0.05, 1e-9);
    CHECK_NEAR(table.cost_for(record(burndot::Source::OpenCode, "minimax-m3.1-flash", day, 1000000, 0), "standard").usd,
               0.15, 1e-9);
    // The whole request is billed at twice the rate above 512K input tokens.
    CHECK_NEAR(table.cost_for(record(burndot::Source::MiniMax, "MiniMax-M3", day, 512000, 1000), "standard").usd,
               0.1536 + 0.0012, 1e-9);
    CHECK_NEAR(table.cost_for(record(burndot::Source::MiniMax, "MiniMax-M3", day, 600000, 1000), "standard").usd,
               0.36 + 0.0024, 1e-9);
    // Not a text model.
    CHECK(!table.cost_for(record(burndot::Source::MiniMax, "MiniMax-H3-Image", day, 1, 1), "standard").found);
}

TEST(glm_qwen_and_kimi_use_their_vendors_list_prices) {
    auto table = prices();
    const auto day = stamp("2026-12-01T00:00:00Z");
    auto glm = record(burndot::Source::ZCode, "GLM-4.6", day, 1000000, 1000000);
    CHECK_NEAR(table.cost_for(glm, "standard").usd, 0.6 + 2.2, 1e-9);
    glm.input_tokens = 0;
    glm.output_tokens = 0;
    glm.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(glm, "standard").usd, 0.11, 1e-9);
    // Z.ai lists cache storage as free; the written tokens still cost input.
    glm.cache_read_tokens = 0;
    glm.cache_creation_tokens = 1000000;
    CHECK_NEAR(table.cost_for(glm, "standard").usd, 0.6, 1e-9);
    // GLM is resold on Alibaba at another cache price; the bare name takes Z.ai's own.
    auto glm52 = record(burndot::Source::Qwen, "glm-5.2", day, 0, 0);
    glm52.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(glm52, "standard").usd, 0.26, 1e-9);

    auto kimi = record(burndot::Source::Kimi, "kimi-k2.6", day, 1000000, 1000000);
    CHECK_NEAR(table.cost_for(kimi, "standard").usd, 0.95 + 4.0, 1e-9);
    // The Kimi Code plan alias has no list price and stays flagged.
    CHECK(!table.cost_for(record(burndot::Source::Kimi, "kimi-for-coding", day, 1, 1), "standard").found);

    // qwen3-coder-plus is billed by the prompt size of each request, the whole request at that band.
    auto qwen = record(burndot::Source::Qwen, "qwen3-coder-plus", day, 32000, 0);
    CHECK_NEAR(table.cost_for(qwen, "standard").usd, 0.032, 1e-9);
    qwen.input_tokens = 100000;
    qwen.output_tokens = 1000;
    CHECK_NEAR(table.cost_for(qwen, "standard").usd, 0.18 + 0.009, 1e-9);
    qwen.input_tokens = 200000;
    qwen.cache_read_tokens = 100000;
    qwen.output_tokens = 0;
    CHECK_NEAR(table.cost_for(qwen, "standard").usd, 1.2 + 0.06, 1e-9);
}

TEST(mistral_models_and_vibe_aliases_use_mistral_list_prices) {
    auto table = prices();
    const auto day = stamp("2026-12-01T00:00:00Z");
    auto medium = record(burndot::Source::MistralVibe, "mistral-medium-latest", day, 1000000, 1000000);
    CHECK_NEAR(table.cost_for(medium, "standard").usd, 1.5 + 7.5, 1e-9);
    auto large = record(burndot::Source::MistralVibe, "mistral-large-4-0", day, 0, 1000000);
    large.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(large, "standard").usd, 0.07 + 2.1, 1e-9);
    CHECK_NEAR(table.cost_for(record(burndot::Source::MistralVibe, "mistral-vibe-cli-latest", day, 1000000, 0),
                              "standard")
                   .usd,
               1.5, 1e-9);
    // Vibe 2 logs its aliases: devstral-2 ran Devstral 2, devstral-small Devstral Small 2.
    CHECK_NEAR(table.cost_for(record(burndot::Source::MistralVibe, "devstral-2", day, 1000000, 1000000), "standard")
                   .usd,
               0.4 + 2.0, 1e-9);
    CHECK_NEAR(
        table.cost_for(record(burndot::Source::MistralVibe, "devstral-small", day, 1000000, 1000000), "standard").usd,
        0.1 + 0.3, 1e-9);
    CHECK_NEAR(table.cost_for(record(burndot::Source::Pi, "codestral-latest", day, 1000000, 1000000), "standard").usd,
               0.3 + 0.9, 1e-9);
    // Mistral also resells GLM; a bare GLM id keeps Z.ai's own price, and Vibe's local alias stays unpriced.
    auto glm = record(burndot::Source::MistralVibe, "glm-5.3", day, 0, 0);
    glm.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(glm, "standard").usd, 0.26, 1e-9);
    CHECK(!table.cost_for(record(burndot::Source::MistralVibe, "local", day, 1, 1), "standard").found);
}

TEST(gpt_6_3_astra_uses_openais_list_price) {
    auto table = prices();
    const auto day = stamp("2026-12-12T00:00:00Z");
    // $8 input, $40 output, $0.40 cache read per million tokens, as GPT-6.2 Astra.
    auto astra = record(burndot::Source::Codex, "gpt-6.3-astra", day, 100000, 10000);
    CHECK_NEAR(table.cost_for(astra, "standard").usd, 0.8 + 0.4, 1e-9);
    astra.input_tokens = 0;
    astra.output_tokens = 0;
    astra.cache_read_tokens = 100000;
    CHECK_NEAR(table.cost_for(astra, "standard").usd, 0.04, 1e-9);
}

TEST(claude_opus_5_6_uses_anthropics_list_price) {
    auto table = prices();
    // $4 input, $20 output, $0.20 cache read, $5 five-minute cache write per million tokens, as Opus 5.5.
    auto opus = record(burndot::Source::Claude, "claude-opus-5-6", stamp("2026-12-22T00:00:00Z"), 1000000, 100000);
    auto quote = table.cost_for(opus, "standard");
    CHECK(quote.found);
    CHECK_NEAR(quote.usd, 4.0 + 2.0, 1e-9);
    opus.input_tokens = 0;
    opus.output_tokens = 0;
    opus.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(opus, "standard").usd, 0.20, 1e-9);
    opus.cache_read_tokens = 0;
    opus.cache_creation_tokens = 1000000;
    CHECK_NEAR(table.cost_for(opus, "standard").usd, 5.0, 1e-9);
}

TEST(claude_sonnet_5_6_uses_anthropics_list_price) {
    auto table = prices();
    // $2 input, $10 output, $0.10 cache read, $2.50 five-minute cache write per million tokens, as Sonnet 5.5.
    auto sonnet = record(burndot::Source::Claude, "claude-sonnet-5-6", stamp("2026-12-22T00:00:00Z"), 1000000, 100000);
    auto quote = table.cost_for(sonnet, "standard");
    CHECK(quote.found);
    CHECK_NEAR(quote.usd, 2.0 + 1.0, 1e-9);
    sonnet.input_tokens = 0;
    sonnet.output_tokens = 0;
    sonnet.cache_read_tokens = 1000000;
    CHECK_NEAR(table.cost_for(sonnet, "standard").usd, 0.10, 1e-9);
    sonnet.cache_read_tokens = 0;
    sonnet.cache_creation_tokens = 1000000;
    CHECK_NEAR(table.cost_for(sonnet, "standard").usd, 2.5, 1e-9);
}

TEST(a_tiered_price_needs_ordered_bands) {
    burndot::PriceTable table;
    std::string error;
    CHECK(table.load_json(R"({"dashscope/qwen-x":{"tiered_pricing":[)"
                          R"({"range":[0,1000],"input_cost_per_token":1,"output_cost_per_token":2},)"
                          R"({"range":[1000,5000],"input_cost_per_token":3,"output_cost_per_token":4}]},)"
                          R"("dashscope/qwen-bad":{"tiered_pricing":[)"
                          R"({"range":[1000,5000],"input_cost_per_token":3,"output_cost_per_token":4},)"
                          R"({"range":[0,1000],"input_cost_per_token":1,"output_cost_per_token":2}]}})",
                          error));
    const auto day = stamp("2026-12-01T00:00:00Z");
    CHECK_NEAR(table.cost_for(record(burndot::Source::Qwen, "qwen-x", day, 1000, 1), "standard").usd, 1002.0, 1e-9);
    CHECK_NEAR(table.cost_for(record(burndot::Source::Qwen, "qwen-x", day, 1001, 1), "standard").usd, 3007.0, 1e-9);
    CHECK(!table.cost_for(record(burndot::Source::Qwen, "qwen-bad", day, 1, 1), "standard").found);
}

TEST(cost_modes_follow_the_owner_rules) {
    auto table = prices();
    burndot::ReportOptions options;
    options.timezone = "UTC";
    auto claude = record(burndot::Source::Claude, "claude-sonnet-4-5", stamp("2026-01-01T12:00:00Z"), 1000000, 0);
    claude.stored_cost_usd = 1.25;
    auto codex = record(burndot::Source::Codex, "gpt-5", stamp("2026-01-01T12:00:00Z"), 1000000, 0);
    codex.stored_cost_usd = 99;
    codex.speed_tier = "fast";

    options.mode = burndot::CostMode::Auto;
    auto report = burndot::build_report({claude, codex}, table, options);
    CHECK(report.error.empty());
    CHECK_NEAR(report.totals.cost, 1.25 + 2.5, 1e-6);

    options.mode = burndot::CostMode::Calculate;
    report = burndot::build_report({claude}, table, options);
    CHECK_NEAR(report.totals.cost, 3.0, 1e-6);

    options.mode = burndot::CostMode::Display;
    claude.stored_cost_usd.reset();
    claude.model = "not-a-priced-model";
    report = burndot::build_report({claude}, table, options);
    CHECK_NEAR(report.totals.cost, 0.0, 1e-12);
    CHECK(report.unpriced_models.empty());
    auto json = burndot::report_to_json(report, nullptr, options);
    CHECK(json.find("missingPricing") == std::string::npos);
    CHECK(json.find("\"schemaVersion\":1") != std::string::npos);
    auto whole = record(burndot::Source::Grok, "grok-4.5", stamp("2026-05-01T00:00:00Z"), 1, 0);
    whole.stored_cost_usd = 1.0;
    options.mode = burndot::CostMode::Auto;
    report = burndot::build_report({whole}, table, options);
    json = burndot::report_to_json(report, nullptr, options);
    CHECK(json.find("\"totalCost\":1.0") != std::string::npos);
    CHECK(json.find("\"costIsEstimate\":true") != std::string::npos);

    options.mode = burndot::CostMode::Calculate;
    report = burndot::build_report({claude}, table, options);
    CHECK_EQ(report.unpriced_models.size(), 1u);
    json = burndot::report_to_json(report, nullptr, options);
    CHECK(json.find("\"missingPricing\":true") != std::string::npos);
    CHECK(json.find("not-a-priced-model") != std::string::npos);
}

TEST(timezone_buckets_and_week_start) {
    burndot::TimeZone utc;
    burndot::TimeZone york;
    burndot::TimeZone tokyo;
    std::string error;
    CHECK(burndot::TimeZone::parse("UTC", utc, error));
    CHECK(burndot::TimeZone::parse("America/New_York", york, error));
    CHECK(burndot::TimeZone::parse("Asia/Tokyo", tokyo, error));
    const auto evening = stamp("2026-01-01T23:00:00Z");
    CHECK_EQ(burndot::format_date(utc.to_local_date(evening)), "2026-01-01");
    CHECK_EQ(burndot::format_date(york.to_local_date(evening)), "2026-01-01");
    CHECK_EQ(burndot::format_date(tokyo.to_local_date(evening)), "2026-01-02");
    CHECK(!burndot::TimeZone::parse("Not/AZone", utc, error));
    CHECK(error.find("Not/AZone") != std::string::npos);

    auto table = prices();
    auto row = record(burndot::Source::Claude, "claude-haiku-4-5-20251001", stamp("2026-04-21T12:00:00Z"), 10, 1);
    burndot::ReportOptions options;
    options.timezone = "UTC";
    options.start_of_week = "monday";
    auto report = burndot::build_report({row}, table, options);
    CHECK_EQ(report.daily.size(), 1u);
    CHECK_EQ(report.daily[0].period, "2026-04-21");
    CHECK_EQ(report.weekly[0].period, "2026-04-20");
    options.start_of_week = "sunday";
    report = burndot::build_report({row}, table, options);
    CHECK_EQ(report.weekly[0].period, "2026-04-19");
    options.timezone = "Not/AZone";
    report = burndot::build_report({row}, table, options);
    CHECK(!report.error.empty());
}

TEST(today_week_and_month_differ_unless_every_row_is_today) {
    auto table = prices();
    burndot::ReportOptions options;
    options.timezone = "UTC";
    options.start_of_week = "monday";
    options.mode = burndot::CostMode::Display;
    const auto now = stamp("2026-12-01T15:00:00Z");
    burndot::UsageRecord today_row =
        record(burndot::Source::Claude, "claude-haiku-4-5-20251001", stamp("2026-12-01T12:00:00Z"), 1, 0);
    today_row.stored_cost_usd = 1;
    auto only_today = burndot::summarize_current({today_row}, table, options, now);
    CHECK_EQ(only_today.today.total.total_tokens, 1);
    CHECK_EQ(only_today.week.total.total_tokens, 1);
    CHECK_EQ(only_today.month.total.total_tokens, 1);
    CHECK_EQ(only_today.days7.total.total_tokens, 1);
    CHECK_EQ(only_today.days30.total.total_tokens, 1);
    CHECK_EQ(only_today.recent_days.size(), 14u);
    CHECK_EQ(only_today.recent_days.back().date, "2026-12-01");
    CHECK_EQ(only_today.recent_days.back().tokens, 1);

    burndot::UsageRecord monday =
        record(burndot::Source::Claude, "claude-haiku-4-5-20251001", stamp("2026-11-30T12:00:00Z"), 10, 0);
    monday.stored_cost_usd = 2;
    burndot::UsageRecord mid_month =
        record(burndot::Source::Claude, "claude-haiku-4-5-20251001", stamp("2026-11-20T12:00:00Z"), 100, 0);
    burndot::UsageRecord october =
        record(burndot::Source::Claude, "claude-haiku-4-5-20251001", stamp("2026-10-20T12:00:00Z"), 1000, 0);
    auto mixed = burndot::summarize_current({today_row, monday, mid_month, october}, table, options, now);
    CHECK_EQ(mixed.today.total.total_tokens, 1);
    CHECK_EQ(mixed.week.total.total_tokens, 11);
    CHECK_EQ(mixed.month.total.total_tokens, 1);
    CHECK_EQ(mixed.days7.total.total_tokens, 11);
    CHECK_EQ(mixed.days30.total.total_tokens, 111);
    CHECK(mixed.today.total.total_tokens != mixed.week.total.total_tokens);
    CHECK(mixed.week.total.total_tokens != mixed.month.total.total_tokens);
}

TEST(period_spans_keep_calendar_and_relative_ranges_apart) {
    const burndot::CivilDate today{2026, 12, 1};
    const auto monday = burndot::period_span(burndot::PanelPeriod::ThisWeek, today, 0, 0, 0);
    CHECK_EQ(monday.from_yyyymmdd, 20261130);
    CHECK_EQ(monday.until_yyyymmdd, 20261206);
    const auto sunday = burndot::period_span(burndot::PanelPeriod::ThisWeek, today, 6, 0, 0);
    CHECK_EQ(sunday.from_yyyymmdd, 20261129);
    CHECK_EQ(sunday.until_yyyymmdd, 20261205);
    const auto month = burndot::period_span(burndot::PanelPeriod::ThisMonth, today, 0, 0, 0);
    CHECK_EQ(month.from_yyyymmdd, 20261201);
    CHECK_EQ(month.until_yyyymmdd, 20261231);
    const auto yesterday = burndot::period_span(burndot::PanelPeriod::Yesterday, today, 0, 0, 0);
    CHECK_EQ(yesterday.from_yyyymmdd, 20261130);
    const auto last7 = burndot::period_span(burndot::PanelPeriod::Last7, today, 0, 0, 0);
    CHECK_EQ(last7.from_yyyymmdd, 20261125);
    CHECK_EQ(last7.until_yyyymmdd, 20261201);
    const auto last30 = burndot::period_span(burndot::PanelPeriod::Last30, today, 0, 0, 0);
    CHECK_EQ(last30.from_yyyymmdd, 20261102);
    const auto year = burndot::period_span(burndot::PanelPeriod::ThisYear, today, 0, 0, 0);
    CHECK_EQ(year.from_yyyymmdd, 20260101);
    CHECK_EQ(year.until_yyyymmdd, 20261231);
    CHECK(burndot::period_span(burndot::PanelPeriod::All, today, 0, 0, 0).unbounded);
    const auto swapped = burndot::period_span(burndot::PanelPeriod::Custom, today, 0, 20261201, 20261001);
    CHECK_EQ(swapped.from_yyyymmdd, 20261001);
    CHECK_EQ(swapped.until_yyyymmdd, 20261201);

    burndot::TimeZone shanghai;
    std::string error;
    CHECK(burndot::TimeZone::parse("Asia/Shanghai", shanghai, error));
    const auto evening = stamp("2026-11-30T18:00:00Z");
    CHECK_EQ(burndot::format_date(shanghai.to_local_date(evening)), "2026-12-01");

    auto table = prices();
    burndot::ReportOptions options;
    options.timezone = "UTC";
    options.start_of_week = "monday";
    options.mode = burndot::CostMode::Display;
    const auto now = stamp("2026-12-01T15:00:00Z");
    burndot::UsageRecord today_row =
        record(burndot::Source::Claude, "claude-haiku-4-5-20251001", stamp("2026-12-01T12:00:00Z"), 1, 0);
    today_row.stored_cost_usd = 1;
    burndot::UsageRecord monday_row =
        record(burndot::Source::Codex, "gpt-5", stamp("2026-11-30T12:00:00Z"), 10, 0);
    monday_row.stored_cost_usd = 2;
    burndot::UsageRecord october =
        record(burndot::Source::Grok, "grok-4", stamp("2026-10-20T12:00:00Z"), 1000, 0);
    october.stored_cost_usd = 4;
    auto summary = burndot::summarize_current({today_row, monday_row, october}, table, options, now);
    CHECK_EQ(summary.anchor.year, 2026);
    CHECK_EQ(summary.anchor.month, 12);
    CHECK_EQ(summary.anchor.day, 1);
    const auto today_sum = burndot::summarize_span(
        summary.daily, burndot::period_span(burndot::PanelPeriod::Today, summary.anchor, 0, 0, 0));
    CHECK_EQ(today_sum.total.total_tokens, 1);
    const auto week_sum = burndot::summarize_span(summary.daily, monday);
    CHECK_EQ(week_sum.total.total_tokens, 11);
    const auto month_sum = burndot::summarize_span(summary.daily, month);
    CHECK_EQ(month_sum.total.total_tokens, 1);
    const auto all_sum = burndot::summarize_span(
        summary.daily, burndot::period_span(burndot::PanelPeriod::All, summary.anchor, 0, 0, 0));
    CHECK_EQ(all_sum.total.total_tokens, 1011);
    const auto only_october = burndot::summarize_span(summary.daily, swapped);
    CHECK(only_october.total.total_tokens >= 1000);

    const auto readout = burndot::ball_readout(burndot::BallFace::TodayCost, 1, summary.today, summary.week);
    CHECK(!readout.show_tokens);
    CHECK_EQ(readout.tokens, summary.today.agents.empty() ? 0 : summary.today.agents[0].total_tokens);
    CHECK_EQ(burndot::ball_face_name(burndot::ball_face_from_name("icon")), "todayCost");
    CHECK_EQ(burndot::ball_face_name(burndot::ball_face_from_name("nope")), "todayCost");
}

TEST(diagnose_uses_crlf_and_the_problem_report_is_scrubbed) {
    burndot::ScanStats scan;
    scan.home = "/home/alice";
    scan.sources[0].source = burndot::Source::Claude;
    scan.sources[0].files = 3;
    scan.sources[0].discover_ms = 1.5;
    scan.sources[0].parse_ms = 4.0;
    scan.searched.push_back({burndot::Source::Claude, "/home/alice/.claude/projects", true, 3});
    burndot::Warning warning{"/home/alice/.claude/projects/chat.jsonl",
                             "alice said: please keep this transcript of the conversation",
                             burndot::WarningKind::Info};
    const std::string diagnose = burndot::format_diagnose(scan, {warning}, "en");
    CHECK(!diagnose.empty());
    CHECK(diagnose.find("\r\n") != std::string::npos);
    for (std::size_t i = 0; i < diagnose.size(); ++i) {
        if (diagnose[i] == '\n') CHECK(i > 0 && diagnose[i - 1] == '\r');
    }
    const std::string report = burndot::build_problem_report(scan, {warning}, "en", "test");
    CHECK(report.find("BurnDot ") != std::string::npos);
    CHECK(report.find("/home/alice") == std::string::npos);
    CHECK(report.find("alice") == std::string::npos);
    CHECK(report.find("transcript of the conversation") == std::string::npos);
    CHECK(report.find("<home>") != std::string::npos || report.find("<path>") != std::string::npos);
    CHECK(report.find("<omitted>") != std::string::npos);
    CHECK(report.find("files") != std::string::npos);

    const auto link = burndot::github_issue_link("https://example.test/issues/new", "Title", "short");
    CHECK(link.prefilled);
    CHECK(link.url.find("title=") != std::string::npos);
    CHECK(link.url.find("body=") != std::string::npos);
    const std::string huge(8000, 'x');
    const auto too_long = burndot::github_issue_link("https://example.test/issues/new", "Title", huge, 200);
    CHECK(!too_long.prefilled);
    CHECK_EQ(too_long.url, "https://example.test/issues/new");
    CHECK(too_long.url.find("body=") == std::string::npos);
}

TEST(cache_is_not_written_until_a_data_folder_is_chosen) {
    auto root = scratch("cache");
    const char* line =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\","
        "\"message\":{\"id\":\"m\",\"model\":\"claude-haiku-4-5-20251001\",\"usage\":{\"input_tokens\":4,\"output_"
        "tokens\":1}}}\n";
    write_file(root / "projects" / "p" / "a.jsonl", line);
    burndot::LoadOptions options;
    options.discover.roots_of(burndot::Source::Claude) = {root};
    options.discover.set_loaded(burndot::Source::Codex, false);
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.use_cache = true;
    auto first = burndot::load_usage(options);
    CHECK_EQ(first.records.size(), 1u);
    CHECK_EQ(first.records[0].input_tokens, 4);
    CHECK(!std::filesystem::exists(root / "usage-cache.json"));
    CHECK(!std::filesystem::exists(root / "settings.json"));
    std::string error;
    burndot::Settings settings;
    CHECK(!burndot::save_settings({}, settings, error));

    options.data_dir = root / "data";
    auto cached = burndot::load_usage(options);
    CHECK(std::filesystem::is_regular_file(options.data_dir / "usage-cache.json"));
    write_file(root / "projects" / "p" / "a.jsonl",
               std::string(line) +
                   "{\"type\":\"assistant\",\"timestamp\":\"2026-01-02T00:00:00Z\","
                   "\"message\":{\"id\":\"n\",\"model\":\"claude-haiku-4-5-20251001\",\"usage\":{\"input_tokens\":9,"
                   "\"output_tokens\":1}}}\n");
    auto again = burndot::load_usage(options);
    CHECK_EQ(again.records.size(), 2u);
    std::filesystem::remove_all(root);
}

TEST(settings_strings_exist_in_english_and_chinese) {
    const auto ids = burndot::settings_string_ids();
    CHECK(ids.size() >= 20);
    for (const char* id : ids) {
        CHECK(burndot::i18n_localized(id));
        const std::string en = burndot::tr("en", id);
        const std::string zh = burndot::tr("zh", id);
        CHECK(!en.empty());
        CHECK(!zh.empty());
        CHECK(en != id);
        CHECK(zh != id);
    }
    CHECK(!burndot::i18n_localized("faceIcon"));
    CHECK_EQ(std::string(burndot::tr("en", "faceIcon")), "faceIcon");
}

TEST(saved_icon_face_loads_as_today_cost) {
    auto root = scratch("face");
    write_file(root / "settings.json", "{\"language\":\"zh\",\"ballFace\":\"icon\",\"ballSources\":7}\n");
    auto icon = burndot::load_settings(root);
    CHECK_EQ(icon.ball_face, "todayCost");
    CHECK_EQ(icon.language, "zh");
    write_file(root / "settings.json", "{\"ballFace\":\"not-a-face\"}\n");
    auto unknown = burndot::load_settings(root);
    CHECK_EQ(unknown.ball_face, "todayCost");
    write_file(root / "settings.json", "{\"ballFace\":\"weekCost\"}\n");
    auto week = burndot::load_settings(root);
    CHECK_EQ(week.ball_face, "weekCost");
    std::string error;
    CHECK(burndot::save_settings(root, week, error));
    auto again = burndot::load_settings(root);
    CHECK_EQ(again.ball_face, "weekCost");
    std::filesystem::remove_all(root);
}

TEST(idle_opacity_defaults_to_70_and_carries_over_a_chosen_opacity) {
    auto root = scratch("idle");
    write_file(root / "settings.json", "{\"language\":\"en\"}\n");
    CHECK_EQ(burndot::load_settings(root).opacity_percent, 70);
    // The old key: 100 was its default, so it takes the new default; a lower choice carries over.
    write_file(root / "settings.json", "{\"opacity\":100}\n");
    CHECK_EQ(burndot::load_settings(root).opacity_percent, 70);
    write_file(root / "settings.json", "{\"opacity\":60}\n");
    CHECK_EQ(burndot::load_settings(root).opacity_percent, 60);
    write_file(root / "settings.json", "{\"opacity\":10}\n");
    CHECK_EQ(burndot::load_settings(root).opacity_percent, 40);
    // The new key wins and keeps 100 (never fade).
    write_file(root / "settings.json", "{\"opacity\":60,\"idleOpacity\":100}\n");
    CHECK_EQ(burndot::load_settings(root).opacity_percent, 100);
    burndot::Settings settings;
    settings.opacity_percent = 55;
    std::string error;
    CHECK(burndot::save_settings(root, settings, error));
    CHECK_EQ(burndot::load_settings(root).opacity_percent, 55);
    std::filesystem::remove_all(root);
}

TEST(theme_setting_round_trips_and_defaults_to_system) {
    auto root = scratch("theme");
    write_file(root / "settings.json", "{\"language\":\"en\"}\n");
    CHECK_EQ(burndot::load_settings(root).theme, "system");
    write_file(root / "settings.json", "{\"theme\":\"sepia\"}\n");
    CHECK_EQ(burndot::load_settings(root).theme, "system");
    write_file(root / "settings.json", "{\"theme\":7}\n");
    CHECK_EQ(burndot::load_settings(root).theme, "system");
    std::string error;
    for (const char* name : {"system", "dark", "light"}) {
        burndot::Settings settings;
        settings.theme = name;
        CHECK(burndot::save_settings(root, settings, error));
        CHECK_EQ(burndot::load_settings(root).theme, name);
    }
    burndot::Settings odd;
    odd.theme = "Dark";
    CHECK(burndot::save_settings(root, odd, error));
    CHECK_EQ(burndot::load_settings(root).theme, "system");
    std::filesystem::remove_all(root);
}

TEST(skin_setting_round_trips_and_defaults_to_bite) {
    auto root = scratch("skin");
    write_file(root / "settings.json", "{\"language\":\"en\"}\n");
    CHECK_EQ(burndot::load_settings(root).skin, "bite");
    write_file(root / "settings.json", "{\"skin\":\"vapor\"}\n");
    CHECK_EQ(burndot::load_settings(root).skin, "bite");
    write_file(root / "settings.json", "{\"skin\":3}\n");
    CHECK_EQ(burndot::load_settings(root).skin, "bite");
    std::string error;
    for (const char* name : {"bite", "pixel"}) {
        burndot::Settings settings;
        settings.skin = name;
        CHECK(burndot::save_settings(root, settings, error));
        CHECK_EQ(burndot::load_settings(root).skin, name);
    }
    burndot::Settings odd;
    odd.skin = "Pixel";
    CHECK(burndot::save_settings(root, odd, error));
    CHECK_EQ(burndot::load_settings(root).skin, "bite");
    std::filesystem::remove_all(root);
}

TEST(theme_choice_picks_the_palette) {
    using burndot::ThemeChoice;
    CHECK(!burndot::theme_is_light(ThemeChoice::System, false));
    CHECK(burndot::theme_is_light(ThemeChoice::System, true));
    CHECK(!burndot::theme_is_light(ThemeChoice::Dark, false));
    CHECK(!burndot::theme_is_light(ThemeChoice::Dark, true));
    CHECK(burndot::theme_is_light(ThemeChoice::Light, false));
    CHECK(burndot::theme_is_light(ThemeChoice::Light, true));
    CHECK(burndot::theme_choice_from_name("dark") == ThemeChoice::Dark);
    CHECK(burndot::theme_choice_from_name("light") == ThemeChoice::Light);
    CHECK(burndot::theme_choice_from_name("") == ThemeChoice::System);
    CHECK_EQ(std::string(burndot::theme_choice_name(ThemeChoice::System)), "system");
}

TEST(a_scan_exception_is_a_failed_warning) {
    burndot::ScanStats scan;
    std::vector<burndot::Warning> warnings;
    burndot::note_scan_exception(scan, warnings, "boom");
    CHECK(scan.failed);
    CHECK_EQ(warnings.size(), 1u);
    CHECK(warnings[0].kind == burndot::WarningKind::Failed);
}

TEST(source_status_and_diagnose_name_unpriced_models) {
    auto root = scratch("status");
    std::filesystem::create_directories(root / "empty-claude");
    const char* line =
        "{\"type\":\"assistant\",\"timestamp\":\"2026-01-01T00:00:00Z\","
        "\"message\":{\"id\":\"m\",\"model\":\"totally-unknown-model-xyz\",\"usage\":{\"input_tokens\":4,\"output_"
        "tokens\":1}}}\n";
    write_file(root / "projects" / "p" / "a.jsonl", line);
    burndot::LoadOptions options;
    options.discover.home = (root / "no-such-home").string();
    options.discover.roots_of(burndot::Source::Claude) = {root};
    options.discover.roots_of(burndot::Source::Codex) = {root / "empty-claude"};
    options.discover.set_loaded(burndot::Source::Grok, false);
    options.discover.set_loaded(burndot::Source::Pi, false);
    options.discover.set_loaded(burndot::Source::Dsh, false);
    options.use_cache = false;
    options.parse_threads = 1;
    auto loaded = burndot::load_usage(options);
    CHECK(loaded.scan.sources[static_cast<int>(burndot::Source::Claude)].status == burndot::SourceStatus::Ok);
    CHECK(loaded.scan.sources[static_cast<int>(burndot::Source::Codex)].status == burndot::SourceStatus::NoLogs);
    CHECK(loaded.scan.sources[static_cast<int>(burndot::Source::Grok)].status == burndot::SourceStatus::NoHome);
    CHECK(!loaded.scan.unpriced_models.empty());
    bool named = false;
    for (const auto& model : loaded.scan.unpriced_models) {
        if (model == "totally-unknown-model-xyz") named = true;
    }
    CHECK(named);
    const std::string diagnose = burndot::format_diagnose(loaded.scan, loaded.warnings, "en");
    CHECK(diagnose.find("totally-unknown-model-xyz") != std::string::npos);
    CHECK(diagnose.find("status") != std::string::npos);
    CHECK(!loaded.scan.failed);
    std::filesystem::remove_all(root);

    auto missing = scratch("missing-folder");
    burndot::LoadOptions gone;
    gone.discover.home = missing.string();
    gone.discover.set_loaded(burndot::Source::Codex, false);
    gone.discover.set_loaded(burndot::Source::Grok, false);
    gone.discover.set_loaded(burndot::Source::Pi, false);
    gone.discover.set_loaded(burndot::Source::Dsh, false);
    gone.use_cache = false;
    auto empty = burndot::load_usage(gone);
    CHECK(empty.scan.sources[0].status == burndot::SourceStatus::FolderMissing);
    std::filesystem::remove_all(missing);
}

TEST(counted_strings_use_the_singular_for_one) {
    CHECK_EQ(burndot::tr_count("en", "unpricedCount", 1), std::string("1 model has no price. Its cost shows as $0."));
    CHECK_EQ(burndot::tr_count("en", "unpricedCount", 2),
             std::string("2 models have no price. Their cost shows as $0."));
    CHECK_EQ(burndot::tr_count("en", "unpricedCount", 0),
             std::string("0 models have no price. Their cost shows as $0."));
    CHECK_EQ(burndot::tr_count("en", "skippedCount", 1), std::string("1 log was skipped"));
    CHECK_EQ(burndot::tr_count("en", "skippedCount", 4), std::string("4 logs were skipped"));
    CHECK_EQ(burndot::tr_count("en", "partialLogs", 1), std::string("1 log was only partly read"));
    CHECK_EQ(burndot::tr_count("en", "partialLogs", 3), std::string("3 logs were only partly read"));
    CHECK_EQ(burndot::tr_count("en", "filesCount", 1), std::string("1 file"));
    CHECK_EQ(burndot::tr_count("en", "filesCount", 12), std::string("12 files"));
    // Chinese has one form; the singular entries repeat it.
    CHECK_EQ(burndot::tr_count("zh", "skippedCount", 1), std::string("1 个日志被跳过"));
    CHECK_EQ(burndot::tr_count("zh", "skippedCount", 5), std::string("5 个日志被跳过"));
    CHECK_EQ(burndot::tr_count("zh", "unpricedCount", 1), std::string("1 个模型没有价格，费用显示为 $0。"));
    // A string without a singular entry, or without {n}, is used as it is.
    CHECK_EQ(burndot::tr_count("en", "inactiveCount", 1), std::string("Inactive (1)"));
    CHECK_EQ(burndot::tr_count("en", "scanFailedKeep", 1), std::string("Scan failed. Showing earlier numbers."));
    // Every singular entry sits in the same list as its plural, so the localization checks cover both.
    const auto listed = [](std::span<const char* const> ids, std::string_view id) {
        for (const char* listed_id : ids)
            if (id == listed_id) return true;
        return false;
    };
    for (const char* plural : {"partialLogs", "skippedCount", "unpricedCount", "attnUnpriced"}) {
        CHECK(listed(burndot::panel_string_ids(), plural));
        CHECK(listed(burndot::panel_string_ids(), std::string(plural) + "One"));
    }
    CHECK(listed(burndot::settings_string_ids(), "filesCount"));
    CHECK(listed(burndot::settings_string_ids(), "filesCountOne"));
}

TEST(every_string_table_row_has_a_unique_id_and_both_languages) {
    // Both tables: burndot::tr's rows and the window-only rows in ui/ui_strings.hpp.
    std::vector<std::string> seen;
    const auto ids = burndot::string_table_ids();
    CHECK(ids.size() >= 100);
    for (const char* id : ids) {
        seen.push_back(id);
        if (!burndot::i18n_localized(id)) throw test::Fail(std::string("missing English or Chinese: ") + id);
    }
    for (const auto& entry : ui::ui_string_entries()) {
        seen.emplace_back(entry.key);
        if (entry.en[0] == '\0' || entry.zh[0] == '\0')
            throw test::Fail("missing English or Chinese: " + std::string(entry.key));
    }
    std::sort(seen.begin(), seen.end());
    for (std::size_t i = 1; i < seen.size(); ++i)
        if (seen[i] == seen[i - 1]) throw test::Fail("string id used twice: " + seen[i]);
}

TEST(panel_strings_exist_in_english_and_chinese) {
    const auto ids = burndot::panel_string_ids();
    CHECK(ids.size() >= 20);
    for (const char* id : ids) {
        CHECK(burndot::i18n_localized(id));
        const std::string en = burndot::tr("en", id);
        const std::string zh = burndot::tr("zh", id);
        CHECK(!en.empty());
        CHECK(!zh.empty());
        CHECK(en != id);
        CHECK(zh != id);
    }
    CHECK_EQ(std::string(burndot::tr("zh", "pageSources")), "来源");
    CHECK_EQ(std::string(burndot::tr("en", "noPrice")), "no price");
    CHECK_EQ(std::string(burndot::tr("zh", "scanFailedKeep")), "扫描失败，显示的是之前的数据。");
}

TEST(text_summary_can_be_chinese) {
    CHECK_EQ(std::string(burndot::tr("en", "today")), "Today");
    CHECK_EQ(std::string(burndot::tr("zh", "today")), "今天");
    CHECK_EQ(std::string(burndot::tr("zh", "estimateTitle")), "估计");
    CHECK_EQ(std::string(burndot::tr("fr", "today")), "Today");
}

TEST(problem_report_scrubs_a_non_ascii_user_name_on_its_own) {
    // Placeholder name ("test user" in Chinese), not a real one.
    const std::string home = "C:\\Users\\\u6d4b\u8bd5\u7528\u6237";
    const std::string name = "\u6d4b\u8bd5\u7528\u6237";
    std::string text = "a signed in as " + name + "\n";
    text += "b (" + name + ")\n";
    text += "c \u7528\u6237" + name + "\u7684\u7b14\u8bb0\n";
    text += "d x" + name + " and " + name + "_2 stay\n";
    const std::string report = burndot::scrub_problem_report(text, home);
    CHECK(report.find("a signed in as <user>\n") != std::string::npos);
    CHECK(report.find("b (<user>)") != std::string::npos);
    // Chinese text has no spaces between words, so the name is replaced inside it.
    CHECK(report.find("c \u7528\u6237<user>\u7684\u7b14\u8bb0") != std::string::npos);
    // Joined to ASCII letters, digits or '_', it is part of a longer name and kept, as for ASCII names.
    CHECK(report.find("d x" + name + " and " + name + "_2 stay") != std::string::npos);
}

TEST(problem_report_scrubs_the_home_in_any_case_and_slash_direction) {
    const std::string home = "C:\\Users\\alice";
    const std::string text =
        "a C:\\Users\\alice\\.codex\r\n"
        "b c:\\users\\ALICE\\.claude\r\n"
        "c C:/Users/Alice/.pi\r\n"
        "d quoted \"c:/USERS/alice\" end\n"
        "e Logged in as Alice; alice's notes; malice and alicea stay\n";
    const std::string report = burndot::scrub_problem_report(text, home);
    std::string lower = report;
    for (char& c : lower) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    CHECK(lower.find("users") == std::string::npos);
    CHECK(report.find("c:") == std::string::npos);
    CHECK(report.find("C:") == std::string::npos);
    // Every line that held the home starts its scrubbed path at <home>, not only at the generic <path>.
    CHECK(report.find("a <home>") != std::string::npos);
    CHECK(report.find("b <home>") != std::string::npos);
    CHECK(report.find("c <home>") != std::string::npos);
    CHECK(report.find("d quoted \"<home>\" end") != std::string::npos);
    // The user name is replaced as a word in any case; longer words that contain it are kept.
    CHECK(report.find("as <user>;") != std::string::npos);
    CHECK(report.find("<user>'s notes") != std::string::npos);
    CHECK(report.find("malice") != std::string::npos);
    CHECK(report.find("alicea") != std::string::npos);
    // Line endings are kept as they were.
    CHECK(report.find("\r\nb ") != std::string::npos);
    CHECK(report.find("\nd ") != std::string::npos);
    CHECK(report.find("end\ne ") != std::string::npos);
    CHECK(report.find("\r\r") == std::string::npos);
}

TEST(details_diagnose_text_is_scrubbed_like_the_problem_report) {
    // The Details window shows and copies this text; it must not carry the home folder or the user name.
    for (const std::string& home : {std::string("C:\\Users\\alice"), std::string("/home/alice")}) {
        const char sep = home[0] == '/' ? '/' : '\\';
        burndot::ScanStats scan;
        scan.home = home;
        scan.sources[0].source = burndot::Source::Claude;
        scan.sources[0].files = 2;
        scan.searched.push_back({burndot::Source::Claude, home + sep + ".claude" + sep + "projects", true, 2});
        scan.searched.push_back({burndot::Source::Codex, std::string(sep == '/' ? "/srv/logs/alice" : "D:\\logs\\alice"), false, 0});
        burndot::Warning warning{home + sep + ".claude" + sep + "projects" + sep + "a.jsonl", "cannot read",
                                 burndot::WarningKind::Partial};
        const std::string raw = burndot::format_diagnose(scan, {warning}, "en");
        CHECK(raw.find("alice") != std::string::npos);  // the unscrubbed text does hold it
        for (const char* language : {"en", "zh"}) {
            const std::string text = burndot::format_diagnose_scrubbed(scan, {warning}, language);
            std::string lower = text;
            for (char& c : lower) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
            CHECK(lower.find("alice") == std::string::npos);
            CHECK(lower.find("users") == std::string::npos);
            CHECK(text.find("/home") == std::string::npos);
            CHECK(text.find("<home>") != std::string::npos);
            CHECK(text.find("cannot read") != std::string::npos);
        }
    }
}

TEST(problem_report_scrubs_a_posix_home_in_other_case) {
    const std::string report = burndot::scrub_problem_report("cache /HOME/Alice/data and /home/alice\n", "/home/alice");
    CHECK(report.find("lice") == std::string::npos);
    CHECK_EQ(report, "cache <home><path> and <home>\n");
}

TEST(problem_report_never_holds_the_home_user_or_project_names_in_any_language) {
    // What Report a problem shows, copies and saves: no home folder, user name or project folder name.
    for (const std::string& home : {std::string("C:\\Users\\alice"), std::string("/home/alice")}) {
        const char sep = home[0] == '/' ? '/' : '\\';
        const std::string projects = home + sep + ".claude" + sep + "projects";
        burndot::ScanStats scan;
        scan.home = home;
        scan.sources[0].source = burndot::Source::Claude;
        scan.sources[0].files = 2;
        scan.sources[0].status = burndot::SourceStatus::Ok;
        scan.searched.push_back({burndot::Source::Claude, projects, true, 2});
        scan.searched.push_back({burndot::Source::Codex, home + sep + "acme-launch" + sep + "sessions", false, 0});
        burndot::Warning partial{projects + sep + "acme-launch" + sep + "chat.jsonl", "line 3 is cut short",
                                 burndot::WarningKind::Partial};
        partial.source_set = true;
        burndot::Warning failed{home + sep + "acme-launch" + sep + "notes.txt",
                                "cannot open " + home + sep + "acme-launch", burndot::WarningKind::Failed};
        for (const char* language : {"en", "zh"}) {
            const std::string report = burndot::build_problem_report(scan, {partial, failed}, language, "Windows");
            std::string lower = report;
            for (char& c : lower) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
            CHECK(!report.empty());
            CHECK(lower.find("alice") == std::string::npos);
            CHECK(lower.find("users") == std::string::npos);
            CHECK(lower.find("/home") == std::string::npos);
            CHECK(lower.find("acme") == std::string::npos);
            CHECK(lower.find("launch") == std::string::npos);
        }
    }
}

TEST(the_builtin_price_date_and_model_vendors) {
    const std::string date = burndot::builtin_price_date();
    CHECK_EQ(date.size(), 10u);
    CHECK(date.rfind("20", 0) == 0);
    CHECK_EQ(burndot::model_vendor("deepseek-v4-flash"), std::string_view("DeepSeek"));
    CHECK_EQ(burndot::model_vendor("claude-sonnet-4-5"), std::string_view("Anthropic"));
    CHECK_EQ(burndot::model_vendor("anthropic.claude-3-5-haiku-20241022-v1:0"), std::string_view("Anthropic"));
    CHECK_EQ(burndot::model_vendor("gpt-5-codex"), std::string_view("OpenAI"));
    CHECK_EQ(burndot::model_vendor("o3-mini"), std::string_view("OpenAI"));
    CHECK_EQ(burndot::model_vendor("gemini-3-pro"), std::string_view("Google"));
    CHECK_EQ(burndot::model_vendor("grok-code-fast-1"), std::string_view("xAI"));
    CHECK_EQ(burndot::model_vendor("example-model"), std::string_view());
    CHECK_EQ(burndot::model_vendor("llama-4"), std::string_view());
    CHECK(burndot::cn_holiday_first_year() <= burndot::cn_holiday_last_year());
}

TEST(problem_report_drops_folder_names_that_are_not_plain_ascii_words) {
    // Paths whose folder names start with a non-ASCII letter or punctuation, or hold spaces (#201).
    struct Case {
        std::string home, path;
        std::vector<std::string> secrets;
    };
    const std::vector<Case> cases = {
        {"C:\\Users\\alice", "C:\\Users\\alice\\\xE9\xA1\xB9\xE7\x9B\xAE\\\xE5\xAE\xA2\xE6\x88\xB7\\a.jsonl",
         {"\xE9\xA1\xB9\xE7\x9B\xAE", "\xE5\xAE\xA2\xE6\x88\xB7"}},
        {"C:\\Users\\alice", "C:\\Users\\alice\\-draft\\a.jsonl", {"draft"}},
        {"C:\\Users\\alice", "C:\\Users\\alice\\(client)\\a.jsonl", {"client"}},
        {"C:\\Users\\alice", "C:\\Users\\alice\\My Projects\\secret app\\a.jsonl", {"Projects", "secret", "app"}},
        {"C:\\Users\\alice", "D:\\Client Work\\acme\\a.jsonl", {"Client", "Work", "acme"}},
        {"/home/alice", "/home/alice/My Projects/secret/a.jsonl", {"Projects", "secret"}},
    };
    for (const auto& c : cases) {
        burndot::ScanStats scan;
        scan.home = c.home;
        for (int i = 0; i < burndot::kSourceCount; ++i) scan.sources[i].source = static_cast<burndot::Source>(i);
        const std::string folder = c.path.substr(0, c.path.find_last_of("/\\"));
        scan.searched.push_back({burndot::Source::Claude, folder, true, 1});
        burndot::Warning in_path{c.path, "line 2 is cut short", burndot::WarningKind::Partial};
        burndot::Warning in_message{"", "cannot open " + c.path + " (access denied)", burndot::WarningKind::Failed};
        for (const char* language : {"en", "zh"}) {
            const std::string report =
                burndot::build_problem_report(scan, {in_path, in_message}, language, "Windows");
            const std::string details = burndot::format_diagnose_scrubbed(scan, {in_path, in_message}, language);
            for (const std::string* text : {&report, &details}) {
                for (const auto& secret : c.secrets) CHECK(text->find(secret) == std::string::npos);
                CHECK(text->find("alice") == std::string::npos);
                CHECK(text->find(".jsonl") != std::string::npos);  // the kind of file stays
                CHECK(text->find("access denied") != std::string::npos);
            }
        }
    }
}

TEST(scrub_known_path_keeps_only_the_home_marker_and_the_extension) {
    CHECK_EQ(burndot::scrub_known_path("C:\\Users\\alice\\.claude\\projects", "C:\\Users\\alice"),
             std::string("<home>\\<path>"));
    CHECK_EQ(burndot::scrub_known_path("c:/users/ALICE/x/chat.jsonl", "C:\\Users\\alice"),
             std::string("<home>/<path>.jsonl"));
    CHECK_EQ(burndot::scrub_known_path("/home/alice/a.zst", "/home/bob"), std::string("<path>.zst"));
    CHECK_EQ(burndot::scrub_known_path("D:\\logs\\run.my_odd_ext", "C:\\Users\\alice"), std::string("<path>"));
    CHECK_EQ(burndot::scrub_known_path("", "/home/alice"), std::string());
    // Only the kinds of file BurnDot reads keep their extension; a dot in a folder name is not one.
    CHECK_EQ(burndot::scrub_known_path("D:\\Work\\acme.client", "C:\\Users\\alice"), std::string("<path>"));
    CHECK_EQ(burndot::scrub_known_path("C:\\Users\\alice\\proj.secret", "C:\\Users\\alice"),
             std::string("<home>\\<path>"));
    CHECK_EQ(burndot::scrub_known_path("C:\\Users\\alice\\x\\s.JSONL", "C:\\Users\\alice"),
             std::string("<home>\\<path>.jsonl"));
}

TEST(problem_report_scrubs_dotted_folders_and_a_known_path_inside_a_longer_one) {
    burndot::ScanStats scan;
    scan.home = "C:\\Users\\alice";
    for (int i = 0; i < burndot::kSourceCount; ++i) scan.sources[i].source = static_cast<burndot::Source>(i);
    scan.searched.push_back({burndot::Source::Claude, "C:\\Users\\alice\\proj.secret", false, 0});
    scan.searched.push_back({burndot::Source::Codex, "C:\\Users\\alice\\proj", true, 1});
    burndot::Warning folder{"D:\\Work\\acme.client", "Could not read directory", burndot::WarningKind::Skipped};
    // A known folder that is the front of a longer path must not be replaced inside it.
    burndot::Warning longer{"C:/Users/alice/project secret/b c.jsonl", "cut short", burndot::WarningKind::Partial};
    for (const char* language : {"en", "zh"}) {
        const std::string report = burndot::build_problem_report(scan, {folder, longer}, language, "Windows");
        for (const char* secret : {"secret", "client", "acme", "ect ", "b c", "alice"})
            CHECK(report.find(secret) == std::string::npos);
        CHECK(report.find("<home>/<path>.jsonl") != std::string::npos);
        CHECK(report.find("Could not read directory") != std::string::npos);
    }
}
