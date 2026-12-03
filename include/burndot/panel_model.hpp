#pragma once

// What the card and the ball show. No Win32 types. Strings are ids or numbers;
// the window layer translates and draws.

#include "burndot/ball_readout.hpp"
#include "burndot/geometry.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include <string>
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
    bool deepseek_line = false;
};

struct PanelModel {
    BallVisual ball = BallVisual::Ready;
    bool ball_approximate = false;
    double ball_cost = 0;
    std::int64_t ball_tokens = 0;
    bool ball_show_tokens = false;
    const char* ball_caption_key = "capToday";
    bool show_caption = true;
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

}  // namespace burndot
