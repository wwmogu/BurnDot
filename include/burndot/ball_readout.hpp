#pragma once

// What the floating ball shows.

#include "burndot/report.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace burndot {

enum class BallFace { TodayCost, TodayTokens, WeekCost };

inline BallFace ball_face_from_name(std::string_view name) {
    if (name == "todayTokens") return BallFace::TodayTokens;
    if (name == "weekCost") return BallFace::WeekCost;
    return BallFace::TodayCost;
}

inline const char* ball_face_name(BallFace face) {
    switch (face) {
        case BallFace::TodayTokens:
            return "todayTokens";
        case BallFace::WeekCost:
            return "weekCost";
        case BallFace::TodayCost:
            break;
    }
    return "todayCost";
}

struct BallReadout {
    bool show_tokens = false;
    std::int64_t tokens = 0;
    double cost = 0;
    // Models that contributed tokens but had no price. Shown instead of a silent $0.
    std::string unpriced;
    int unpriced_count = 0;  // how many names `unpriced` lists
};

// source_mask bits: 1 Claude, 2 Codex, 4 Grok. The panel is unaffected.
inline BallReadout ball_readout(BallFace face, int source_mask, const SummaryBucket& today, const SummaryBucket& week) {
    BallReadout readout;
    const SummaryBucket& bucket = face == BallFace::WeekCost ? week : today;
    readout.show_tokens = face == BallFace::TodayTokens;
    for (const auto& agent : bucket.agents) {
        const int bit = 1 << static_cast<int>(agent.source);
        if ((source_mask & bit) == 0) continue;
        readout.tokens += agent.total_tokens;
        readout.cost += agent.cost;
        for (const auto& model : agent.model_breakdowns) {
            if (!model.missing_pricing || model.model_name.empty()) continue;
            if (!readout.unpriced.empty()) readout.unpriced += ", ";
            readout.unpriced += model.model_name;
            ++readout.unpriced_count;
        }
    }
    return readout;
}

}  // namespace burndot
