#include "burndot/panel_model.hpp"
#include "burndot/ball_readout.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"

namespace burndot {
namespace {

const AgentUsage* find_agent(const SummaryBucket& bucket, Source source) {
    for (const auto& agent : bucket.agents) {
        if (agent.source == source) return &agent;
    }
    return nullptr;
}

bool masked(int mask, Source source) {
    const int bit = 1 << static_cast<int>(source);
    return (mask & bit) != 0;
}

}  // namespace

PanelModel build_panel_model(const PanelModelInput& input) {
    PanelModel model;
    model.range_begin = input.range_begin;
    model.range_end = input.range_end;
    model.progress_done = input.progress_done;
    model.progress_total = input.progress_total;
    model.hero_cost = input.viewed.total.cost;
    model.hero_tokens = input.viewed.total.total_tokens;

    int partial_count = 0;
    int skipped_count = 0;
    for (const auto& warning : input.warnings) {
        if (warning.kind == WarningKind::Partial)
            ++partial_count;
        else if (warning.kind == WarningKind::Skipped)
            ++skipped_count;
    }

    bool any_ok = false;
    int unpriced_models = 0;
    for (const auto& spec : source_registry()) {
        PanelModelRow row;
        row.source = spec.id;
        row.label_key = spec.label_key;
        const int slot = static_cast<int>(spec.id);
        if (slot >= 0 && slot < kSourceCount) row.status = input.scan.sources[slot].status;
        row.estimate = spec.id == Source::Dsh;
        if (row.status == SourceStatus::Ok) any_ok = true;
        const AgentUsage* agent = find_agent(input.viewed, spec.id);
        if (agent) {
            row.tokens = agent->total_tokens;
            row.cost = agent->cost;
            row.input_tokens = agent->input_tokens;
            row.output_tokens = agent->output_tokens;
            row.cache_read_tokens = agent->cache_read_tokens;
            row.cache_write_tokens = agent->cache_creation_tokens;
            for (const auto& breakdown : agent->model_breakdowns) {
                if (breakdown.estimated_pricing) row.estimate = true;
                if (breakdown.missing_pricing && !breakdown.model_name.empty()) {
                    row.no_price = true;
                    ++unpriced_models;
                }
                PanelModelLine line;
                line.name = breakdown.model_name;
                line.tokens = breakdown.input_tokens + breakdown.output_tokens + breakdown.cache_read_tokens +
                              breakdown.cache_creation_tokens;
                line.cost = breakdown.cost;
                line.no_price = breakdown.missing_pricing;
                line.estimate = breakdown.estimated_pricing;
                row.models.push_back(std::move(line));
            }
        }
        for (const auto& warning : input.warnings) {
            if (warning.kind == WarningKind::Partial && warning.source_set && warning.source == spec.id)
                row.partial = true;
        }
        if (row.models.size() > 3) {
            row.more_models = static_cast<int>(row.models.size() - 3);
            row.models.resize(3);
        }
        row.show_numbers = row.status == SourceStatus::Ok;
        row.deepseek_line = spec.id == Source::Dsh && row.show_numbers;
        if (row.estimate && row.show_numbers && (row.tokens != 0 || row.cost != 0.0)) model.hero_estimated = true;
        model.rows.push_back(std::move(row));
    }

    model.no_logs_anywhere = !input.loading && !any_ok;
    model.show_no_usage = any_ok && !input.loading && input.viewed.total.total_tokens == 0;

    const BallReadout readout = ball_readout(input.face, input.source_mask, input.today, input.week);
    model.ball_cost = readout.cost;
    model.ball_tokens = readout.tokens;
    model.ball_show_tokens = readout.show_tokens;
    if (input.face == BallFace::TodayTokens)
        model.ball_caption_key = "capTokens";
    else if (input.face == BallFace::WeekCost)
        model.ball_caption_key = "capWeek";
    else
        model.ball_caption_key = "capToday";

    const SummaryBucket& face_bucket = input.face == BallFace::WeekCost ? input.week : input.today;
    bool attention = !readout.unpriced.empty();
    for (const auto& agent : face_bucket.agents) {
        if (!masked(input.source_mask, agent.source)) continue;
        for (const auto& breakdown : agent.model_breakdowns) {
            if (breakdown.estimated_pricing) model.ball_approximate = true;
        }
    }
    for (const auto& warning : input.warnings) {
        if (!warning.source_set || !masked(input.source_mask, warning.source)) continue;
        if (warning.kind == WarningKind::Partial || warning.kind == WarningKind::Failed) attention = true;
    }

    if (input.scan_failed || !input.error_text.empty()) {
        model.ball = BallVisual::Failed;
        model.ball_caption_key = "capFailed";
    } else if (input.loading && !input.have_update) {
        model.ball = BallVisual::Scanning;
        model.show_caption = false;
    } else if (input.loading) {
        model.ball = BallVisual::Refreshing;
    } else if (model.no_logs_anywhere) {
        model.ball = BallVisual::NoLogs;
        model.ball_caption_key = "noLogs";
    } else if (attention) {
        model.ball = BallVisual::Attention;
    } else {
        model.ball = BallVisual::Ready;
    }

    if (input.scan_failed) model.notices.push_back(PanelNotice{NoticeKind::ScanFailed, 0, {}});
    if (!input.error_text.empty()) model.notices.push_back(PanelNotice{NoticeKind::BadSetting, 0, input.error_text});
    if (partial_count > 0) model.notices.push_back(PanelNotice{NoticeKind::PartialLogs, partial_count, {}});
    if (skipped_count > 0) model.notices.push_back(PanelNotice{NoticeKind::SkippedLogs, skipped_count, {}});
    if (unpriced_models > 0) model.notices.push_back(PanelNotice{NoticeKind::UnpricedModels, unpriced_models, {}});
    if (!input.have_data_dir) model.notices.push_back(PanelNotice{NoticeKind::NotSaving, 0, {}});
    return model;
}

}  // namespace burndot
