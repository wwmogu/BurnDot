#pragma once

// Whether today is above, near, or below the usual pace: today's usage so far against the same local
// time of day on recent days. Pure data and arithmetic; summarize_current fills the history in the
// same pass that builds the day totals, and classify_pace reads it.

#include "burndot/source.hpp"

#include <array>
#include <cstdint>

namespace burndot {

// How today is compared with the user's own recent days:
// - "so far today" sums the records whose local date is today and whose instant is not after now.
// - For each of the previous kPaceHistoryDays local days, "by this time" sums the records on that day
//   whose local wall-clock time of day is not after now's. Wall-clock time keeps a day with a DST
//   change comparable: 09:30 is 09:30 whatever the offset was.
// - Only previous days with any usage at all (over the whole day) form the baseline, so idle days
//   such as weekends do not pull it towards zero. Fewer than kPaceMinBaselineDays: no answer.
// - The baseline is the median of "by this time" over those days (the mean of the middle two for an
//   even count). With a zero baseline, nothing so far is Near and anything is Above.
// - Otherwise today / baseline >= kPaceAboveRatio is Above, <= kPaceBelowRatio is Below, else Near.
// - Cost only: a day in the comparison with usage from a model that has no price (today so far, or a
//   baseline day over the whole day) gives no answer; a cost is never guessed.
inline constexpr int kPaceHistoryDays = 14;
inline constexpr int kPaceMinBaselineDays = 5;
inline constexpr double kPaceAboveRatio = 1.3;
inline constexpr double kPaceBelowRatio = 0.7;

enum class Pace { Unknown, Below, Near, Above };
enum class PaceMetric { Cost, Tokens };

// One source on one local day.
struct PaceSlice {
    std::int64_t tokens = 0;  // today: so far; a previous day: by this time of day
    double cost = 0;          // the same records, in the report's cost mode
    bool used = false;        // the source had usage on this day (a previous day: at any time)
    bool unpriced = false;    // a counted record (a previous day: any record) had no price
    bool overflow = false;    // `tokens` did not fit
};

struct PaceDay {
    std::array<PaceSlice, kSourceCount> sources{};
};

struct PaceHistory {
    bool valid = false;  // filled from a scan; false means nothing is known
    PaceDay today;
    std::array<PaceDay, kPaceHistoryDays> previous{};  // [0] is yesterday
};

// source_mask bits as in BallReadout: 1 << Source.
Pace classify_pace(const PaceHistory& history, PaceMetric metric, int source_mask);

// The string id of the sentence that tells the pace, or nullptr for Unknown (nothing is said).
inline const char* pace_sentence_id(Pace pace) {
    switch (pace) {
        case Pace::Above:
            return "paceAbove";
        case Pace::Near:
            return "paceNear";
        case Pace::Below:
            return "paceBelow";
        case Pace::Unknown:
            break;
    }
    return nullptr;
}

}  // namespace burndot
