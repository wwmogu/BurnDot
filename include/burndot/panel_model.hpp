#pragma once

// What the card and the ball show. No Win32 types. Strings are ids or numbers, except the ball's
// sentence; the window layer translates and draws.

#include "burndot/ball_readout.hpp"
#include "burndot/geometry.hpp"
#include "burndot/pace.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

enum class BallVisual { Ready, Scanning, Refreshing, Attention, Failed, NoLogs };

enum class NoticeKind { PartialLogs, SkippedLogs, UnpricedModels, ScanFailed, BadSetting, NotSaving };

struct PanelNotice {
    NoticeKind kind = NoticeKind::SkippedLogs;
    int count = 0;
    std::string detail;
};

struct PanelModelLine {
    std::string name;
    std::int64_t tokens = 0;
    double cost = 0;
    bool no_price = false;
    bool estimate = false;
};

struct PanelModelRow {
    Source source = Source::Claude;
    const char* label_key = "";
    SourceStatus status = SourceStatus::NoLogs;
    bool show_numbers = false;
    std::int64_t tokens = 0;
    double cost = 0;
    bool estimate = false;
    bool no_price = false;
    bool partial = false;
    std::int64_t input_tokens = 0;
    std::int64_t output_tokens = 0;
    std::int64_t cache_read_tokens = 0;
    std::int64_t cache_write_tokens = 0;
    std::vector<PanelModelLine> models;
    int more_models = 0;
    // The expanded row's line on where its cost comes from (a string id), or null for none: logged by the
    // agent, estimated from the price table, both, or DeepSeek's peak/off-peak table.
    const char* cost_line = nullptr;
    // Codex: the latest weekly-limit snapshot from its logs, for a line in the expanded view. The window
    // layer writes it with weekly_limit_text at paint time, so the countdown is current.
    std::optional<LimitSnapshot> weekly_limit;
};

struct PanelModel {
    BallVisual ball = BallVisual::Ready;
    bool ball_approximate = false;
    double ball_cost = 0;
    std::int64_t ball_tokens = 0;
    bool ball_show_tokens = false;
    const char* ball_caption_key = "capToday";
    bool show_caption = true;
    // Today against the usual pace, for the value the ball shows. Unknown (nothing drawn or said) on
    // the week face and while the ball shows a scan, a failure or no logs instead of a value.
    Pace ball_pace = Pace::Unknown;
    // Why the ball shows the Attention sign: models on the ball's face without a price, and logs of the
    // ball's sources read only in part. ball_sentence starts with them.
    int ball_unpriced = 0;
    bool ball_partial = false;
    int progress_done = 0;
    int progress_total = 0;
    // Set by the window layer, not by build_panel_model: the ball is parked (or sliding to park) half
    // outside `ball_tucked_edge`, so it shows only its mark or state sign, in the half that stays visible.
    bool ball_tucked = false;
    ScreenEdge ball_tucked_edge = ScreenEdge::Right;
    double hero_cost = 0;
    std::int64_t hero_tokens = 0;
    bool hero_estimated = false;
    std::string range_begin;
    std::string range_end;
    bool show_no_usage = false;
    bool no_logs_anywhere = false;
    std::vector<PanelModelRow> rows;
    std::vector<PanelNotice> notices;
};

struct PanelModelInput {
    SummaryBucket viewed;
    SummaryBucket today;
    SummaryBucket week;
    PaceHistory pace;  // Summary::pace
    ScanStats scan;
    std::vector<Warning> warnings;
    BallFace face = BallFace::TodayCost;
    int source_mask = kAllSourceMask;
    bool loading = false;
    bool have_update = false;
    bool scan_failed = false;
    std::string error_text;
    bool have_data_dir = true;
    int progress_done = 0;
    int progress_total = 0;
    std::string range_begin;
    std::string range_end;
};

PanelModel build_panel_model(const PanelModelInput& input);

// The ball's sentence for its tooltip, the tray tip and the screen-reader name, in `language`.
// `value` is the text the face shows (a cost there already carries the approximate sign, so the
// sentence says the approximation once, through that sign) and `age` says when the numbers were updated.
std::string ball_sentence(const PanelModel& model, std::string_view language, std::string_view value,
                          std::string_view age);

// The text the card shows for `notice`, in `language`, with its count filled in. The card draws it and
// gives it to screen readers as the notice's name.
std::string notice_text(const PanelNotice& notice, std::string_view language);

// Whether a source row is listed on its own in the card. A row with no tokens and no cost in the
// period is inactive: it folds into the one "Inactive (N)" row.
inline bool row_active(const PanelModelRow& row) { return row.tokens != 0 || row.cost != 0.0; }

// A source's share of the period's tokens as the card writes it: whole percent rounded from the
// counts ("56%"), "<1%" for a non-zero share that rounds to 0, and "0%" when `part` is zero.
std::string token_share_text(std::int64_t part, std::int64_t total);

// Widths, in DIPs, of the segments of the token share bar, one per entry of `tokens` (source order).
// Segments sit `gap` apart and fill `width` exactly. A source with tokens gets at least `min_width`;
// the width that minimum needs is taken from the widest segment. Otherwise widths follow the token
// counts. A source with no tokens gets 0. All widths are 0 when there are no tokens at all.
std::vector<int> token_share_widths(const std::vector<std::int64_t>& tokens, int width, int gap = 2, int min_width = 2);

}  // namespace burndot
