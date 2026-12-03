#include "test_runner.hpp"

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
    CHECK_EQ(model.rows.size(), 5u);
    CHECK(model.rows[4].estimate);
    CHECK(model.rows[4].deepseek_line);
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
