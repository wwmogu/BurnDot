#include "test_runner.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "burndot/i18n.hpp"
#include "burndot/panel_model.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"

namespace {

burndot::AgentUsage agent(burndot::Source source, const char* model, std::int64_t tokens, double cost,
                             bool missing, bool estimated) {
    burndot::AgentUsage row;
    row.source = source;
    row.total_tokens = tokens;
    row.input_tokens = tokens;
    row.cost = cost;
    burndot::ModelBreakdown line;
    line.model_name = model;
    line.input_tokens = tokens;
    line.cost = cost;
    line.missing_pricing = missing;
    line.estimated_pricing = estimated;
    row.model_breakdowns.push_back(line);
    return row;
}

burndot::PanelModelInput sample() {
    burndot::PanelModelInput input;
    input.scan.sources[static_cast<int>(burndot::Source::Claude)].status = burndot::SourceStatus::Ok;
    input.scan.sources[static_cast<int>(burndot::Source::Codex)].status = burndot::SourceStatus::Ok;
    input.scan.sources[static_cast<int>(burndot::Source::Grok)].status = burndot::SourceStatus::NoLogs;
    input.scan.sources[static_cast<int>(burndot::Source::Pi)].status = burndot::SourceStatus::FolderMissing;
    input.scan.sources[static_cast<int>(burndot::Source::Dsh)].status = burndot::SourceStatus::Ok;
    input.viewed.total.total_tokens = 100;
    input.viewed.total.cost = 1.5;
    input.viewed.agents.push_back(agent(burndot::Source::Claude, "claude-haiku", 40, 0.2, false, false));
    input.viewed.agents.push_back(agent(burndot::Source::Dsh, "deepseek-v4-flash", 60, 1.3, false, true));
    input.today = input.viewed;
    input.week = input.viewed;
    input.have_data_dir = true;
    input.range_begin = "2026-12-01";
    input.range_end = "2026-12-07";
    return input;
}

}  // namespace

TEST(deepseek_is_always_an_estimate_and_a_torn_log_is_partial) {
    auto input = sample();
    burndot::Warning torn;
    torn.message = "dropped trailing frame";
    torn.kind = burndot::WarningKind::Partial;
    torn.source = burndot::Source::Claude;
    torn.source_set = true;
    input.warnings.push_back(torn);
    burndot::ModelBreakdown mystery;
    mystery.model_name = "mystery-model";
    mystery.input_tokens = 8;
    mystery.missing_pricing = true;
    input.viewed.agents[0].model_breakdowns.push_back(mystery);
    input.today = input.viewed;

    const auto model = burndot::build_panel_model(input);
    CHECK_EQ(model.rows.size(), static_cast<std::size_t>(burndot::kSourceCount));
    CHECK(model.rows[4].estimate);
    CHECK_EQ(std::string(model.rows[4].cost_line), std::string("dshEstimateLine"));
    CHECK_EQ(std::string(model.rows[4].label_key), "dsh");
    CHECK(model.rows[0].partial);
    CHECK(!model.rows[1].partial);
    CHECK(model.rows[0].no_price);
    CHECK(model.ball_approximate);
    CHECK(model.hero_estimated);
    CHECK(model.ball == burndot::BallVisual::Attention);
    bool unpriced = false;
    for (const auto& notice : model.notices) {
        if (notice.kind == burndot::NoticeKind::UnpricedModels && notice.count == 1) unpriced = true;
        CHECK(notice.kind != burndot::NoticeKind::SkippedLogs);
    }
    CHECK(unpriced);
    bool partial = false;
    for (const auto& notice : model.notices) {
        if (notice.kind == burndot::NoticeKind::PartialLogs && notice.count == 1) partial = true;
    }
    CHECK(partial);
}

TEST(the_ball_tilde_follows_included_estimated_sources) {
    auto input = sample();
    input.source_mask = 1;
    input.viewed.agents.pop_back();
    input.today.agents.pop_back();
    input.week.agents.pop_back();
    auto model = burndot::build_panel_model(input);
    CHECK(!model.ball_approximate);
    CHECK(model.rows[4].estimate);

    input.source_mask = burndot::kAllSourceMask;
    input.today.agents.push_back(agent(burndot::Source::Dsh, "deepseek-v4-flash", 10, 0.1, false, true));
    model = burndot::build_panel_model(input);
    CHECK(model.ball_approximate);
}

TEST(the_ball_sentence_says_the_cost_is_approximate_once) {
    auto input = sample();
    input.today.agents.push_back(agent(burndot::Source::Dsh, "deepseek-v4-flash", 10, 0.1, false, true));
    const auto approximate = burndot::build_panel_model(input);
    CHECK(approximate.ball_approximate);
    auto exact = approximate;
    exact.ball_approximate = false;
    const std::string sign = "≈";
    for (const char* language : {"en", "zh"}) {
        const std::string said = burndot::ball_sentence(approximate, language, sign + "$1.60", "1m");
        CHECK_EQ(said, burndot::ball_sentence(exact, language, sign + "$1.60", "1m"));
        CHECK(said.find(sign) != std::string::npos);
        CHECK_EQ(said.find(sign), said.rfind(sign));
        CHECK(said.find(burndot::tr(language, "est")) == std::string::npos);
    }

    input.face = burndot::BallFace::TodayTokens;
    const auto tokens = burndot::build_panel_model(input);
    CHECK(tokens.ball_approximate);
    for (const char* language : {"en", "zh"}) {
        const std::string said = burndot::ball_sentence(tokens, language, "120", "1m");
        CHECK(said.find(sign) == std::string::npos);
        CHECK(said.find(burndot::tr(language, "est")) == std::string::npos);
    }
    CHECK_EQ(burndot::ball_sentence(tokens, "en", "120", "1m"), std::string("Tokens · 120 · Updated 1m"));
}

TEST(a_cache_warning_is_not_counted_as_a_skipped_log) {
    auto input = sample();
    burndot::Warning cache;
    cache.message = "Could not write the usage cache";
    cache.kind = burndot::WarningKind::Cache;
    input.warnings.push_back(cache);
    const auto model = burndot::build_panel_model(input);
    for (const auto& notice : model.notices) CHECK(notice.kind != burndot::NoticeKind::SkippedLogs);
    CHECK(model.ball == burndot::BallVisual::Ready);
}

TEST(each_notice_has_its_own_text_with_the_count_filled_in) {
    using K = burndot::NoticeKind;
    const auto text = [](K kind, int count, std::string_view language, std::string detail = {}) {
        return burndot::notice_text(burndot::PanelNotice{kind, count, std::move(detail)}, language);
    };
    CHECK_EQ(text(K::PartialLogs, 3, "en"), std::string("3 logs were only partly read"));
    CHECK_EQ(text(K::SkippedLogs, 4, "en"), std::string("4 logs were skipped"));
    CHECK_EQ(text(K::UnpricedModels, 5, "en"), std::string("5 models have no price. Their cost shows as $0."));
    // A count of one takes the singular.
    CHECK_EQ(text(K::UnpricedModels, 1, "en"), std::string("1 model has no price. Its cost shows as $0."));
    CHECK_EQ(text(K::SkippedLogs, 1, "en"), std::string("1 log was skipped"));
    CHECK_EQ(text(K::ScanFailed, 0, "en"), std::string(burndot::tr("en", "scanFailedKeep")));
    CHECK_EQ(text(K::NotSaving, 0, "en"), std::string(burndot::tr("en", "notSaving")));
    CHECK_EQ(text(K::BadSetting, 0, "en", "start_of_week is not valid"), std::string("start_of_week is not valid"));
    // Every kind follows the language and leaves no placeholder behind.
    for (const K kind : {K::PartialLogs, K::SkippedLogs, K::UnpricedModels, K::ScanFailed, K::NotSaving}) {
        const auto en = text(kind, 7, "en");
        const auto zh = text(kind, 7, "zh");
        CHECK(en != zh);
        for (const auto& said : {en, zh}) CHECK(said.find('{') == std::string::npos);
    }
    for (const K kind : {K::PartialLogs, K::SkippedLogs, K::UnpricedModels})
        CHECK(text(kind, 7, "zh").find('7') != std::string::npos);
}

TEST(no_logs_and_a_failed_scan_choose_the_ball_face) {
    burndot::PanelModelInput input;
    for (int i = 0; i < burndot::kSourceCount; ++i) {
        input.scan.sources[i].status = burndot::SourceStatus::FolderMissing;
    }
    auto model = burndot::build_panel_model(input);
    CHECK(model.no_logs_anywhere);
    CHECK(model.ball == burndot::BallVisual::NoLogs);
    CHECK_EQ(std::string(model.ball_caption_key), "noLogs");
    CHECK(!model.rows[3].show_numbers);
    CHECK(model.rows[3].status == burndot::SourceStatus::FolderMissing);

    input.scan_failed = true;
    input.have_update = true;
    model = burndot::build_panel_model(input);
    CHECK(model.ball == burndot::BallVisual::Failed);
    CHECK(model.show_caption);
    CHECK_EQ(std::string(model.ball_caption_key), "capFailed");
    CHECK(!model.ball_tucked);
    CHECK(!model.notices.empty());
    CHECK(model.notices[0].kind == burndot::NoticeKind::ScanFailed);

    input.scan_failed = false;
    input.loading = true;
    input.have_update = false;
    input.progress_done = 4;
    input.progress_total = 10;
    model = burndot::build_panel_model(input);
    CHECK(model.ball == burndot::BallVisual::Scanning);
    CHECK(!model.show_caption);
    CHECK_EQ(model.progress_done, 4);

    input.have_update = true;
    model = burndot::build_panel_model(input);
    CHECK(model.ball == burndot::BallVisual::Refreshing);
    CHECK(model.show_caption);
}

TEST(token_share_text_rounds_to_whole_percent) {
    CHECK_EQ(burndot::token_share_text(56, 100), std::string("56%"));
    CHECK_EQ(burndot::token_share_text(2, 3), std::string("67%"));
    CHECK_EQ(burndot::token_share_text(1, 200), std::string("1%"));
    CHECK_EQ(burndot::token_share_text(1, 201), std::string("<1%"));
    CHECK_EQ(burndot::token_share_text(1, 1'000'000'000'000), std::string("<1%"));
    CHECK_EQ(burndot::token_share_text(0, 100), std::string("0%"));
    CHECK_EQ(burndot::token_share_text(0, 0), std::string("0%"));
    CHECK_EQ(burndot::token_share_text(100, 100), std::string("100%"));
    CHECK_EQ(burndot::token_share_text(9'000'000'000'000'000'000, 9'100'000'000'000'000'000), std::string("99%"));
}

namespace {
int sum_with_gaps(const std::vector<int>& widths, int gap) {
    int sum = 0, used = 0;
    for (const int w : widths) {
        sum += w;
        used += w > 0 ? 1 : 0;
    }
    return sum + gap * std::max(0, used - 1);
}
}  // namespace

TEST(token_share_widths_fill_the_bar_in_proportion) {
    const auto even = burndot::token_share_widths({100, 100, 0, 100, 0}, 368);
    CHECK_EQ(even.size(), 5u);
    CHECK_EQ(even[2], 0);
    CHECK_EQ(even[4], 0);
    CHECK_EQ(sum_with_gaps(even, 2), 368);
    CHECK(even[0] >= 121 && even[0] <= 122);
    CHECK(even[3] >= 121 && even[3] <= 122);

    // 56% / 27% / 15% / 2% of 362 DIPs (368 less three gaps).
    const auto shares = burndot::token_share_widths({5600, 2700, 0, 200, 1500}, 368);
    CHECK_EQ(sum_with_gaps(shares, 2), 368);
    CHECK(shares[0] >= 202 && shares[0] <= 203);
    CHECK(shares[1] >= 97 && shares[1] <= 98);
    CHECK(shares[3] >= 7 && shares[3] <= 8);
    CHECK(shares[4] >= 54 && shares[4] <= 55);

    const auto none = burndot::token_share_widths({0, 0, 0, 0, 0}, 368);
    for (const int w : none) CHECK_EQ(w, 0);
    CHECK(burndot::token_share_widths({}, 368).empty());

    const auto one = burndot::token_share_widths({0, 0, 42, 0, 0}, 368);
    CHECK_EQ(one[2], 368);
}

TEST(token_share_widths_give_tiny_shares_two_dips_from_the_largest) {
    const auto plain = burndot::token_share_widths({1'000'000, 0, 0, 0, 0}, 368);
    const auto tiny = burndot::token_share_widths({1'000'000, 1, 0, 1, 2}, 368);
    CHECK_EQ(tiny[1], 2);
    CHECK_EQ(tiny[3], 2);
    CHECK_EQ(tiny[4], 2);
    CHECK_EQ(sum_with_gaps(tiny, 2), 368);
    // The largest gives up the three minimums and the three gaps.
    CHECK_EQ(tiny[0], plain[0] - 3 * 2 - 3 * 2);

    // The minimum comes from the largest segment, not the first one.
    const auto later = burndot::token_share_widths({300, 1, 900, 0, 0}, 368);
    CHECK_EQ(later[1], 2);
    CHECK_EQ(sum_with_gaps(later, 2), 368);
    CHECK(later[0] >= 90 && later[0] <= 91);
}

TEST(a_row_is_inactive_without_tokens_or_cost) {
    burndot::PanelModelRow row;
    CHECK(!burndot::row_active(row));
    row.tokens = 1;
    CHECK(burndot::row_active(row));
    row.tokens = 0;
    row.cost = 0.01;
    CHECK(burndot::row_active(row));
}

TEST(the_ball_sentence_starts_with_the_cause_of_the_attention_sign) {
    auto input = sample();
    burndot::ModelBreakdown mystery;
    mystery.model_name = "mystery-model";
    mystery.input_tokens = 8;
    mystery.missing_pricing = true;
    input.today.agents[0].model_breakdowns.push_back(mystery);
    auto model = burndot::build_panel_model(input);
    CHECK(model.ball == burndot::BallVisual::Attention);
    CHECK_EQ(model.ball_unpriced, 1);
    CHECK(!model.ball_partial);
    CHECK_EQ(burndot::ball_sentence(model, "en", "$1.50", "1m").rfind("Estimate incomplete: 1 model has no price · ", 0),
             0u);
    CHECK_EQ(burndot::ball_sentence(model, "zh", "$1.50", "1m").rfind("估算不完整：1 个模型没有价格 · ", 0), 0u);

    mystery.model_name = "other-model";
    input.today.agents[0].model_breakdowns.push_back(mystery);
    burndot::Warning torn;
    torn.kind = burndot::WarningKind::Partial;
    torn.source = burndot::Source::Claude;
    torn.source_set = true;
    input.warnings.push_back(torn);
    model = burndot::build_panel_model(input);
    CHECK_EQ(model.ball_unpriced, 2);
    CHECK(model.ball_partial);
    const std::string both = burndot::ball_sentence(model, "en", "$1.50", "1m");
    CHECK_EQ(both.rfind("Estimate incomplete: 2 models have no price · Some logs were only partly read · Today · ", 0),
             0u);

    // Without the sign, nothing is added in front.
    const auto plain = burndot::build_panel_model(sample());
    CHECK(plain.ball != burndot::BallVisual::Attention);
    CHECK_EQ(burndot::ball_sentence(plain, "en", "$1.50", "1m").rfind("Today · ", 0), 0u);
}

TEST(an_expanded_row_says_whether_its_cost_was_logged_or_estimated) {
    const auto line_for = [](double logged, double cost) {
        auto input = sample();
        auto& row = input.viewed.agents[0];  // Claude
        row.model_breakdowns[0].cost = cost;
        row.model_breakdowns[0].stored_cost = logged;
        row.model_breakdowns[0].has_stored_cost = logged > 0;
        const auto model = burndot::build_panel_model(input);
        const char* key = model.rows[0].cost_line;
        return std::string(key ? key : "");
    };
    CHECK_EQ(line_for(0.2, 0.2), std::string("costLogged"));
    CHECK_EQ(line_for(0.0, 0.2), std::string("costEstimated"));
    CHECK_EQ(line_for(0.1, 0.2), std::string("costMixed"));
    CHECK_EQ(line_for(0.0, 0.0), std::string());  // no cost, no line
    // A source without logs has no expanded numbers, so no line either.
    const auto model = burndot::build_panel_model(sample());
    CHECK(model.rows[static_cast<int>(burndot::Source::Pi)].cost_line == nullptr);
}
