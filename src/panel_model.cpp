#include "burndot/panel_model.hpp"
#include "burndot/ball_readout.hpp"
#include "burndot/i18n.hpp"
#include "burndot/pace.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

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

namespace {
// Where a row's cost comes from, for the line in its expanded view.
const char* cost_line_key(Source source, const AgentUsage* agent, bool show_numbers) {
    if (!show_numbers) return nullptr;
    if (source == Source::Dsh) return "dshEstimateLine";
    if (!agent) return nullptr;
    double logged = 0, total = 0;
    for (const auto& breakdown : agent->model_breakdowns) {
        logged += breakdown.stored_cost;
        total += breakdown.cost;
    }
    if (total <= 0) return nullptr;
    if (logged <= 0) return "costEstimated";
    return logged >= total - 1e-9 ? "costLogged" : "costMixed";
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
        row.cost_line = cost_line_key(spec.id, agent, row.show_numbers);
        if (spec.id == Source::Codex && row.show_numbers) row.weekly_limit = input.scan.codex_weekly;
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
    model.ball_unpriced = readout.unpriced_count;
    for (const auto& agent : face_bucket.agents) {
        if (!masked(input.source_mask, agent.source)) continue;
        for (const auto& breakdown : agent.model_breakdowns) {
            if (breakdown.estimated_pricing) model.ball_approximate = true;
        }
    }
    for (const auto& warning : input.warnings) {
        if (!warning.source_set || !masked(input.source_mask, warning.source)) continue;
        if (warning.kind == WarningKind::Partial || warning.kind == WarningKind::Failed) model.ball_partial = true;
    }
    const bool attention = model.ball_unpriced > 0 || model.ball_partial;

    if (input.face != BallFace::WeekCost) {
        const PaceMetric metric = input.face == BallFace::TodayTokens ? PaceMetric::Tokens : PaceMetric::Cost;
        model.ball_pace = classify_pace(input.pace, metric, input.source_mask);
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
    if (model.ball == BallVisual::Failed || model.ball == BallVisual::Scanning || model.ball == BallVisual::NoLogs)
        model.ball_pace = Pace::Unknown;

    if (input.scan_failed) model.notices.push_back(PanelNotice{NoticeKind::ScanFailed, 0, {}});
    if (!input.error_text.empty()) model.notices.push_back(PanelNotice{NoticeKind::BadSetting, 0, input.error_text});
    if (partial_count > 0) model.notices.push_back(PanelNotice{NoticeKind::PartialLogs, partial_count, {}});
    if (skipped_count > 0) model.notices.push_back(PanelNotice{NoticeKind::SkippedLogs, skipped_count, {}});
    if (unpriced_models > 0) model.notices.push_back(PanelNotice{NoticeKind::UnpricedModels, unpriced_models, {}});
    if (!input.have_data_dir) model.notices.push_back(PanelNotice{NoticeKind::NotSaving, 0, {}});
    return model;
}

std::string notice_text(const PanelNotice& notice, std::string_view language) {
    const char* id = "notSaving";
    switch (notice.kind) {
        case NoticeKind::PartialLogs:
            id = "partialLogs";
            break;
        case NoticeKind::SkippedLogs:
            id = "skippedCount";
            break;
        case NoticeKind::UnpricedModels:
            id = "unpricedCount";
            break;
        case NoticeKind::ScanFailed:
            id = "scanFailedKeep";
            break;
        case NoticeKind::BadSetting:
            return notice.detail;
        case NoticeKind::NotSaving:
            break;
    }
    return tr_count(language, id, notice.count);
}

std::string token_share_text(std::int64_t part, std::int64_t total) {
    if (part <= 0 || total <= 0) return "0%";
    // long double keeps the ratio exact enough for counts far beyond any real total.
    const long double ratio = static_cast<long double>(part) / static_cast<long double>(total);
    const auto percent = static_cast<long long>(std::llround(ratio * 100.0L));
    if (percent < 1) return "<1%";
    return std::to_string(percent) + "%";
}

std::vector<int> token_share_widths(const std::vector<std::int64_t>& tokens, int width, int gap, int min_width) {
    std::vector<int> out(tokens.size(), 0);
    long double total = 0;
    int used = 0;
    for (const auto t : tokens) {
        if (t <= 0) continue;
        total += static_cast<long double>(t);
        ++used;
    }
    if (used == 0) return out;
    const int room = std::max(0, width - gap * (used - 1));
    // Proportional widths, rounded down; the DIPs that rounding leaves go to the largest remainders.
    std::vector<long double> exact(tokens.size(), 0);
    int given = 0;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i] <= 0) continue;
        exact[i] = static_cast<long double>(tokens[i]) / total * static_cast<long double>(room);
        out[i] = static_cast<int>(exact[i]);
        given += out[i];
    }
    while (given < room) {
        std::size_t best = tokens.size();
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i] <= 0) continue;
            if (best == tokens.size() || exact[i] - out[i] > exact[best] - out[best]) best = i;
        }
        ++out[best];
        exact[best] = static_cast<long double>(out[best]);  // one extra DIP each at most
        ++given;
    }
    // Lift tiny segments to the minimum and take that width from the widest one.
    std::size_t widest = tokens.size();
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (tokens[i] > 0 && (widest == tokens.size() || out[i] > out[widest])) widest = i;
    }
    int needed = 0;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (i == widest || tokens[i] <= 0 || out[i] >= min_width) continue;
        needed += min_width - out[i];
        out[i] = min_width;
    }
    out[widest] = std::max(0, out[widest] - needed);
    return out;
}

std::string ball_sentence(const PanelModel& model, std::string_view language, std::string_view value,
                          std::string_view age) {
    const char* const dot = " · ";
    std::string text;
    // The Attention sign has no words on the ball; its cause comes first in the tooltip and the name.
    if (model.ball == BallVisual::Attention) {
        if (model.ball_unpriced > 0) {
            std::string cause = tr(language, model.ball_unpriced == 1 ? "attnUnpricedOne" : "attnUnpriced");
            const auto at = cause.find("{n}");
            if (at != std::string::npos) cause.replace(at, 3, std::to_string(model.ball_unpriced));
            text += cause;
            text += dot;
        }
        if (model.ball_partial) {
            text += tr(language, "attnPartial");
            text += dot;
        }
    }
    std::string head = tr(language, model.show_caption ? model.ball_caption_key : "capToday");
    if (!head.empty() && head.front() >= 'a' && head.front() <= 'z') head.front() -= 'a' - 'A';
    text += head;
    text += dot;
    text += value;
    if (!model.ball_show_tokens && model.ball != BallVisual::Scanning && model.ball != BallVisual::Failed &&
        model.ball != BallVisual::NoLogs) {
        text += dot;
        text += compact_count(model.ball_tokens);
        text += " ";
        text += tr(language, "capTokens");
    }
    text += dot;
    text += tr(language, "updated");
    text += " ";
    text += age;
    if (const char* pace = pace_sentence_id(model.ball_pace)) {
        text += dot;
        text += tr(language, pace);
    }
    return text;
}

}  // namespace burndot
