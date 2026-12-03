#include "burndot/pace.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace burndot {
namespace {

struct DayValue {
    double value = 0;
    bool used = false;
    bool unknown = false;  // unpriced (cost) or too large to add up (tokens)
};

DayValue day_value(const PaceDay& day, PaceMetric metric, int source_mask) {
    DayValue out;
    std::int64_t tokens = 0;
    for (int i = 0; i < kSourceCount; ++i) {
        if ((source_mask & (1 << i)) == 0) continue;
        const PaceSlice& slice = day.sources[static_cast<std::size_t>(i)];
        if (slice.used) out.used = true;
        if (metric == PaceMetric::Cost) {
            out.value += slice.cost;
            if (slice.unpriced) out.unknown = true;
        } else if (slice.overflow || !checked_add(tokens, slice.tokens)) {
            out.unknown = true;
        }
    }
    if (metric == PaceMetric::Tokens) out.value = static_cast<double>(tokens);
    return out;
}

}  // namespace

Pace classify_pace(const PaceHistory& history, PaceMetric metric, int source_mask) {
    if (!history.valid) return Pace::Unknown;
    const DayValue today = day_value(history.today, metric, source_mask);
    if (today.unknown) return Pace::Unknown;
    std::vector<double> baseline;
    baseline.reserve(history.previous.size());
    for (const PaceDay& day : history.previous) {
        const DayValue value = day_value(day, metric, source_mask);
        if (!value.used) continue;
        if (value.unknown) return Pace::Unknown;
        baseline.push_back(value.value);
    }
    if (baseline.size() < static_cast<std::size_t>(kPaceMinBaselineDays)) return Pace::Unknown;
    std::sort(baseline.begin(), baseline.end());
    const std::size_t mid = baseline.size() / 2;
    const double median = baseline.size() % 2 == 1 ? baseline[mid] : (baseline[mid - 1] + baseline[mid]) / 2;
    if (median <= 0) return today.value > 0 ? Pace::Above : Pace::Near;
    const double ratio = today.value / median;
    if (ratio >= kPaceAboveRatio) return Pace::Above;
    if (ratio <= kPaceBelowRatio) return Pace::Below;
    return Pace::Near;
}

}  // namespace burndot
