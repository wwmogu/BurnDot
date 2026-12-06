#include "burndot/i18n.hpp"
#include "burndot/pace.hpp"
#include "burndot/pricing.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <set>
#include <unordered_map>
#include <utility>

namespace burndot {
namespace {

struct Decision {
    bool use_stored = false;
    bool calculate = false;
    bool name_unpriced = false;
    PriceTable::Quote quote;
};

std::string tier_for(const UsageRecord& record, SpeedTier speed) {
    if (record.source != Source::Codex) return "standard";
    std::string selected = record.speed_tier;
    if (speed == SpeedTier::Fast)
        selected = "fast";
    else if (speed == SpeedTier::Flex)
        selected = "flex";
    else if (speed == SpeedTier::Ultrafast)
        selected = "ultrafast";
    else if (speed == SpeedTier::Standard)
        selected = "standard";
    if (selected == "priority") selected = "fast";
    if (selected != "fast" && selected != "flex" && selected != "ultrafast") return "standard";
    return selected;
}

Decision decide(const UsageRecord& record, const PriceTable& prices, const ReportOptions& options,
                PriceTable::QuoteParts* parts = nullptr) {
    Decision decision;
    const bool logged = source_spec(record.source).cost == SourceCost::Logged;
    if (options.mode == CostMode::Display) {
        if (logged && record.stored_cost_usd) decision.use_stored = true;
        return decision;
    }
    if (options.mode == CostMode::Auto && logged && record.stored_cost_usd) {
        const bool zero_but_billable = *record.stored_cost_usd == 0.0 &&
                                       (record.input_tokens || record.output_tokens || record.cache_creation_tokens ||
                                        record.cache_read_tokens || record.unexplained_tokens);
        if (!zero_but_billable) {
            decision.use_stored = true;
            return decision;
        }
        decision.calculate = true;
        decision.quote = prices.cost_for(record, tier_for(record, options.speed), options.exclude_cn_holidays, parts);
        if (decision.quote.found) return decision;
        // The log says $0 and the model has no price. Keep $0 and name the model.
        decision.calculate = false;
        decision.use_stored = true;
        decision.name_unpriced = true;
        return decision;
    }
    decision.calculate = true;
    decision.quote = prices.cost_for(record, tier_for(record, options.speed), options.exclude_cn_holidays, parts);
    if (!decision.quote.found && logged && record.stored_cost_usd) {
        decision.calculate = false;
        decision.use_stored = true;
    }
    return decision;
}

struct AgentAcc {
    AgentUsage usage;
    std::unordered_map<std::string, std::size_t> index;
};

struct Bucket {
    std::string period;
    Source source = Source::Claude;
    bool mixed = true;
    std::string project;
    std::int64_t first_ms = 0;
    std::int64_t last_ms = 0;
    bool have_time = false;
    std::unordered_map<int, AgentAcc> agents;
};

void add_field(std::int64_t& slot, std::int64_t amount, bool& overflow) {
    if (!checked_add(slot, amount)) overflow = true;
}

// Totals across sources and periods. Each input is already checked; a sum that
// would not fit stops at the limit instead of wrapping.
void add_sum(std::int64_t& slot, std::int64_t amount) {
    if (!checked_add(slot, amount)) {
        slot = amount > 0 ? std::numeric_limits<std::int64_t>::max() : std::numeric_limits<std::int64_t>::min();
    }
}

void add_tokens(AgentUsage& usage, const UsageRecord& record, bool& overflow) {
    add_field(usage.input_tokens, record.input_tokens, overflow);
    add_field(usage.output_tokens, record.output_tokens, overflow);
    add_field(usage.cache_creation_tokens, record.cache_creation_tokens, overflow);
    add_field(usage.cache_read_tokens, record.cache_read_tokens, overflow);
    add_field(usage.unexplained_tokens, record.unexplained_tokens, overflow);
    std::int64_t row = 0;
    if (!checked_add(row, record.input_tokens) || !checked_add(row, record.output_tokens) ||
        !checked_add(row, record.cache_creation_tokens) || !checked_add(row, record.cache_read_tokens) ||
        !checked_add(row, record.unexplained_tokens)) {
        overflow = true;
    } else {
        add_field(usage.total_tokens, row, overflow);
    }
}

void add_record(AgentAcc& agent, const UsageRecord& record, const Decision& decision, bool& overflow) {
    auto found = agent.index.find(record.model);
    if (found == agent.index.end()) {
        agent.usage.models_used.push_back(record.model);
        ModelBreakdown breakdown;
        breakdown.model_name = record.model;
        agent.usage.model_breakdowns.push_back(std::move(breakdown));
        found = agent.index.emplace(record.model, agent.usage.model_breakdowns.size() - 1).first;
    }
    ModelBreakdown& breakdown = agent.usage.model_breakdowns[found->second];
    add_field(breakdown.input_tokens, record.input_tokens, overflow);
    add_field(breakdown.output_tokens, record.output_tokens, overflow);
    add_field(breakdown.cache_creation_tokens, record.cache_creation_tokens, overflow);
    add_field(breakdown.cache_creation_1h_tokens, record.cache_creation_1h_tokens, overflow);
    add_field(breakdown.cache_read_tokens, record.cache_read_tokens, overflow);
    add_field(breakdown.unexplained_tokens, record.unexplained_tokens, overflow);
    add_tokens(agent.usage, record, overflow);
    if (decision.name_unpriced) breakdown.missing_pricing = true;
    if (decision.use_stored && record.stored_cost_usd) {
        breakdown.cost += *record.stored_cost_usd;
        breakdown.stored_cost += *record.stored_cost_usd;
        breakdown.has_stored_cost = true;
        agent.usage.cost += *record.stored_cost_usd;
    } else if (decision.calculate) {
        if (!decision.quote.found)
            breakdown.missing_pricing = true;
        else {
            breakdown.cost += decision.quote.usd;
            agent.usage.cost += decision.quote.usd;
            if (decision.quote.estimated) breakdown.estimated_pricing = true;
        }
    }
    if (record.model_fallback) breakdown.is_fallback = true;
    agent.usage.source = record.source;
}

void touch_time(Bucket& bucket, std::int64_t timestamp) {
    if (!bucket.have_time) {
        bucket.first_ms = timestamp;
        bucket.last_ms = timestamp;
        bucket.have_time = true;
    } else {
        bucket.first_ms = std::min(bucket.first_ms, timestamp);
        bucket.last_ms = std::max(bucket.last_ms, timestamp);
    }
}

AgentUsage merge_usage(const Bucket& bucket) {
    AgentUsage total;
    std::unordered_map<std::string, std::size_t> index;
    for (const auto& spec : source_registry()) {
        auto it = bucket.agents.find(static_cast<int>(spec.id));
        if (it == bucket.agents.end()) continue;
        const AgentUsage& agent = it->second.usage;
        add_sum(total.input_tokens, agent.input_tokens);
        add_sum(total.output_tokens, agent.output_tokens);
        add_sum(total.cache_creation_tokens, agent.cache_creation_tokens);
        add_sum(total.cache_read_tokens, agent.cache_read_tokens);
        add_sum(total.unexplained_tokens, agent.unexplained_tokens);
        add_sum(total.total_tokens, agent.total_tokens);
        total.cost += agent.cost;
        for (const auto& breakdown : agent.model_breakdowns) {
            auto found = index.find(breakdown.model_name);
            if (found == index.end()) {
                total.models_used.push_back(breakdown.model_name);
                total.model_breakdowns.push_back(breakdown);
                index.emplace(breakdown.model_name, total.model_breakdowns.size() - 1);
            } else {
                ModelBreakdown& dest = total.model_breakdowns[found->second];
                add_sum(dest.input_tokens, breakdown.input_tokens);
                add_sum(dest.output_tokens, breakdown.output_tokens);
                add_sum(dest.cache_creation_tokens, breakdown.cache_creation_tokens);
                add_sum(dest.cache_creation_1h_tokens, breakdown.cache_creation_1h_tokens);
                add_sum(dest.cache_read_tokens, breakdown.cache_read_tokens);
                add_sum(dest.unexplained_tokens, breakdown.unexplained_tokens);
                dest.cost += breakdown.cost;
                dest.stored_cost += breakdown.stored_cost;
                dest.has_stored_cost = dest.has_stored_cost || breakdown.has_stored_cost;
                dest.missing_pricing = dest.missing_pricing || breakdown.missing_pricing;
                dest.estimated_pricing = dest.estimated_pricing || breakdown.estimated_pricing;
                dest.is_fallback = dest.is_fallback || breakdown.is_fallback;
            }
        }
    }
    return total;
}

std::vector<AgentUsage> agent_list(const Bucket& bucket) {
    std::vector<AgentUsage> agents;
    for (const auto& spec : source_registry()) {
        auto it = bucket.agents.find(static_cast<int>(spec.id));
        if (it == bucket.agents.end()) continue;
        agents.push_back(it->second.usage);
    }
    return agents;
}

PeriodRow to_row(Bucket bucket) {
    PeriodRow row;
    row.period = bucket.period;
    row.source = bucket.source;
    row.mixed_sources = bucket.mixed;
    row.project = std::move(bucket.project);
    row.first_activity_ms = bucket.first_ms;
    row.last_activity_ms = bucket.last_ms;
    row.agents = agent_list(bucket);
    row.total = merge_usage(bucket);
    return row;
}

int ymd_of(CivilDate date) { return date.year * 10000 + date.month * 100 + date.day; }

// What one record adds to its period's cost, as add_record counts it.
double record_cost(const UsageRecord& record, const Decision& decision) {
    if (decision.use_stored && record.stored_cost_usd) return *record.stored_cost_usd;
    if (decision.calculate && decision.quote.found) return decision.quote.usd;
    return 0;
}

constexpr std::int64_t kDayMs = 86'400'000;

// Milliseconds since local midnight, on the wall clock.
std::int64_t local_time_of_day(const TimeZone& zone, std::int64_t epoch_ms) {
    const std::int64_t local = epoch_ms + static_cast<std::int64_t>(zone.offset_seconds(epoch_ms)) * 1000;
    return ((local % kDayMs) + kDayMs) % kDayMs;
}

// Fills a PaceHistory during build_report's pass over the records.
struct PaceAcc {
    PaceHistory* history = nullptr;
    std::int64_t now_ms = 0;
    CivilDate today;
    std::int64_t now_time_of_day = 0;
    // Local dates of history->previous, [0] is yesterday.
    std::array<CivilDate, kPaceHistoryDays> days{};

    void add(const TimeZone& zone, const UsageRecord& record, CivilDate date, const Decision& decision) {
        PaceSlice* slice = nullptr;
        bool counted = false;
        const auto source = static_cast<std::size_t>(record.source);
        if (source >= static_cast<std::size_t>(kSourceCount)) return;
        if (date == today) {
            if (record.timestamp_ms > now_ms) return;
            slice = &history->today.sources[source];
            counted = true;
        } else {
            for (std::size_t i = 0; i < days.size(); ++i) {
                if (!(days[i] == date)) continue;
                slice = &history->previous[i].sources[source];
                counted = local_time_of_day(zone, record.timestamp_ms) <= now_time_of_day;
                break;
            }
            if (!slice) return;
        }
        const double cost = record_cost(record, decision);
        const std::int64_t tokens = total_tokens(record);
        if (tokens != 0 || cost != 0.0) slice->used = true;
        if ((decision.calculate && !decision.quote.found) || decision.name_unpriced) {
            // Today counts only what happened so far; a previous day counts the whole day.
            if (counted || !(date == today)) slice->unpriced = true;
        }
        if (!counted) return;
        slice->cost += cost;
        if (!checked_add(slice->tokens, tokens)) slice->overflow = true;
    }
};

Report build_report_impl(const std::vector<UsageRecord>& records, const PriceTable& prices,
                         const ReportOptions& options, PaceAcc* pace) {
    Report report;
    report.mode = options.mode;
    report.start_of_week = options.start_of_week;
    TimeZone zone;
    std::string error;
    if (!TimeZone::parse(options.timezone, zone, error)) {
        report.error = error;
        return report;
    }
    report.timezone = zone.name();
    int week_start = 0;
    if (!parse_week_start(options.start_of_week, week_start)) {
        report.error = "Unknown week start '" + options.start_of_week + "'";
        return report;
    }
    report.start_of_week = week_start_name(week_start);
    if (pace) {
        pace->today = zone.to_local_date(pace->now_ms);
        pace->now_time_of_day = local_time_of_day(zone, pace->now_ms);
        for (std::size_t i = 0; i < pace->days.size(); ++i)
            pace->days[i] = add_days(pace->today, -static_cast<int>(i) - 1);
        pace->history->valid = true;
    }

    std::unordered_map<std::string, Bucket> daily;
    std::unordered_map<std::string, Bucket> weekly;
    std::unordered_map<std::string, Bucket> monthly;
    std::unordered_map<std::string, Bucket> sessions;
    AgentAcc totals;
    std::set<std::string> unpriced;
    std::set<std::string> estimated;
    bool any_fallback = false;
    int missing_time = 0;
    bool token_overflow = false;

    auto ensure = [](std::unordered_map<std::string, Bucket>& table, const std::string& key, bool mixed,
                     Source source) -> Bucket& {
        auto it = table.find(key);
        if (it == table.end()) {
            Bucket bucket;
            bucket.period = key;
            bucket.mixed = mixed;
            bucket.source = source;
            it = table.emplace(key, std::move(bucket)).first;
        }
        return it->second;
    };

    for (const auto& record : records) {
        if (record.timestamp_ms <= 0) {
            ++missing_time;
            continue;
        }
        const CivilDate date = zone.to_local_date(record.timestamp_ms);
        const int ymd = ymd_of(date);
        if (options.since_yyyymmdd && ymd < *options.since_yyyymmdd) continue;
        if (options.until_yyyymmdd && ymd > *options.until_yyyymmdd) continue;
        const Decision decision = decide(record, prices, options);
        const std::string day = format_date(date);
        const int delta = (weekday_monday0(date) - week_start + 7) % 7;
        const std::string week = format_date(add_days(date, -delta));
        const std::string month = format_month(date);
        const std::string session_key = std::string(source_name(record.source)) + "\t" + record.session_id;

        auto apply = [&](Bucket& bucket) {
            touch_time(bucket, record.timestamp_ms);
            if (bucket.project.empty()) bucket.project = record.project;
            add_record(bucket.agents[static_cast<int>(record.source)], record, decision, token_overflow);
        };
        apply(ensure(daily, day, true, record.source));
        daily[day].period = day;
        apply(ensure(weekly, week, true, record.source));
        weekly[week].period = week;
        apply(ensure(monthly, month, true, record.source));
        monthly[month].period = month;
        apply(ensure(sessions, session_key, false, record.source));
        sessions[session_key].period = record.session_id;
        add_record(totals, record, decision, token_overflow);
        if (pace) pace->add(zone, record, date, decision);

        const std::string& model = record.model;
        if ((decision.calculate && !decision.quote.found) || decision.name_unpriced) unpriced.insert(model);
        if (decision.calculate && decision.quote.estimated) estimated.insert(model);
        if (record.model_fallback) any_fallback = true;
    }

    auto emit = [](std::unordered_map<std::string, Bucket>& table) {
        std::vector<std::string> keys;
        keys.reserve(table.size());
        for (const auto& [key, bucket] : table) keys.push_back(key);
        std::sort(keys.begin(), keys.end());
        std::vector<PeriodRow> rows;
        for (const auto& key : keys) rows.push_back(to_row(std::move(table[key])));
        return rows;
    };
    report.daily = emit(daily);
    report.weekly = emit(weekly);
    report.monthly = emit(monthly);
    report.sessions = emit(sessions);
    report.totals = totals.usage;
    report.unpriced_models.assign(unpriced.begin(), unpriced.end());
    report.estimated_models.assign(estimated.begin(), estimated.end());
    if (missing_time > 0) {
        report.notes.push_back(std::to_string(missing_time) +
                               " entries had no timestamp and were left out of the report");
    }
    if (token_overflow) {
        report.notes.push_back(tr(options.language, "tokenOverflow"));
    }
    if (any_fallback) {
        report.notes.push_back("Some Codex rows used a fallback model for pricing and are marked isFallback");
    }
    bool saw_pi = false;
    bool saw_dsh = false;
    for (const auto& record : records) {
        if (record.source == Source::Pi) saw_pi = true;
        if (record.source == Source::Dsh) saw_dsh = true;
    }
    if (saw_pi) report.notes.push_back(tr(options.language, "piCostNote"));
    if (saw_dsh) report.notes.push_back(tr(options.language, "dshCostNote"));
    return report;
}

}  // namespace

Report build_report(const std::vector<UsageRecord>& records, const PriceTable& prices, const ReportOptions& options) {
    return build_report_impl(records, prices, options, nullptr);
}

RecordCost cost_of_record(const UsageRecord& record, const PriceTable& prices, const ReportOptions& options) {
    RecordCost out;
    PriceTable::QuoteParts parts;
    const Decision decision = decide(record, prices, options, &parts);
    out.usd = record_cost(record, decision);
    out.unpriced = (decision.calculate && !decision.quote.found) || decision.name_unpriced;
    if (decision.use_stored && record.stored_cost_usd) {
        out.logged = true;
    } else if (decision.calculate && decision.quote.found) {
        out.split = true;
        out.parts = parts;
    }
    return out;
}

Summary summarize_current(const std::vector<UsageRecord>& records, const PriceTable& prices,
                          const ReportOptions& options, std::int64_t now_ms) {
    Summary summary;
    summary.now_ms = now_ms;
    PaceAcc pace;
    pace.history = &summary.pace;
    pace.now_ms = now_ms;
    Report report = build_report_impl(records, prices, options, &pace);
    summary.error = report.error;
    summary.notes = report.notes;
    if (!report.error.empty()) return summary;
    TimeZone zone;
    std::string error;
    TimeZone::parse(report.timezone == "local" ? std::string_view("local") : std::string_view(report.timezone), zone,
                    error);
    int week_start = 0;
    parse_week_start(report.start_of_week, week_start);
    const CivilDate today = zone.to_local_date(now_ms);
    const std::string today_key = format_date(today);
    const std::string week_key = format_date(add_days(today, -((weekday_monday0(today) - week_start + 7) % 7)));
    const std::string month_key = format_month(today);

    auto take = [](const std::vector<PeriodRow>& rows, const std::string& key, SummaryBucket& bucket) {
        bucket.period = key;
        for (const auto& row : rows) {
            if (row.period != key) continue;
            bucket.total = row.total;
            bucket.agents = row.agents;
            return;
        }
    };
    take(report.daily, today_key, summary.today);
    take(report.weekly, week_key, summary.week);
    take(report.monthly, month_key, summary.month);

    bool token_overflow = false;
    auto add_usage = [&](AgentUsage& dst, const AgentUsage& src) {
        dst.source = src.source;
        add_field(dst.input_tokens, src.input_tokens, token_overflow);
        add_field(dst.output_tokens, src.output_tokens, token_overflow);
        add_field(dst.cache_creation_tokens, src.cache_creation_tokens, token_overflow);
        add_field(dst.cache_read_tokens, src.cache_read_tokens, token_overflow);
        add_field(dst.unexplained_tokens, src.unexplained_tokens, token_overflow);
        add_field(dst.total_tokens, src.total_tokens, token_overflow);
        dst.cost += src.cost;
        for (const auto& model : src.models_used) {
            if (std::find(dst.models_used.begin(), dst.models_used.end(), model) == dst.models_used.end()) {
                dst.models_used.push_back(model);
            }
        }
        for (const auto& model : src.model_breakdowns) {
            ModelBreakdown* found = nullptr;
            for (auto& existing : dst.model_breakdowns) {
                if (existing.model_name == model.model_name) found = &existing;
            }
            if (!found) {
                dst.model_breakdowns.push_back(model);
                continue;
            }
            add_field(found->input_tokens, model.input_tokens, token_overflow);
            add_field(found->output_tokens, model.output_tokens, token_overflow);
            add_field(found->cache_creation_tokens, model.cache_creation_tokens, token_overflow);
            add_field(found->cache_creation_1h_tokens, model.cache_creation_1h_tokens, token_overflow);
            add_field(found->cache_read_tokens, model.cache_read_tokens, token_overflow);
            add_field(found->unexplained_tokens, model.unexplained_tokens, token_overflow);
            found->cost += model.cost;
            found->stored_cost += model.stored_cost;
            found->has_stored_cost = found->has_stored_cost || model.has_stored_cost;
            found->missing_pricing = found->missing_pricing || model.missing_pricing;
            found->estimated_pricing = found->estimated_pricing || model.estimated_pricing;
            found->is_fallback = found->is_fallback || model.is_fallback;
        }
    };
    auto add_row = [&](SummaryBucket& bucket, const PeriodRow& row) {
        add_usage(bucket.total, row.total);
        for (const auto& agent : row.agents) {
            AgentUsage* dest = nullptr;
            for (auto& existing : bucket.agents) {
                if (existing.source == agent.source) dest = &existing;
            }
            if (!dest)
                bucket.agents.push_back(agent);
            else
                add_usage(*dest, agent);
        }
    };
    auto roll = [&](SummaryBucket& bucket, int days) {
        bucket.period = std::to_string(days);
        const std::string start = format_date(add_days(today, 1 - days));
        for (const auto& row : report.daily) {
            if (row.period >= start && row.period <= today_key) add_row(bucket, row);
        }
    };
    roll(summary.days7, 7);
    roll(summary.days30, 30);
    summary.recent_days.reserve(14);
    for (int age = 13; age >= 0; --age) {
        DayPoint point;
        point.date = format_date(add_days(today, -age));
        for (const auto& row : report.daily) {
            if (row.period != point.date) continue;
            point.cost = row.total.cost;
            point.tokens = row.total.total_tokens;
            break;
        }
        summary.recent_days.push_back(std::move(point));
    }

    std::set<std::string> unpriced;
    for (const SummaryBucket* bucket :
         {&summary.today, &summary.week, &summary.month, &summary.days7, &summary.days30}) {
        for (const auto& agent : bucket->agents) {
            for (const auto& breakdown : agent.model_breakdowns) {
                if (breakdown.missing_pricing) unpriced.insert(breakdown.model_name);
            }
        }
    }
    summary.unpriced_models.assign(unpriced.begin(), unpriced.end());
    if (token_overflow) summary.notes.push_back(tr(options.language, "tokenOverflow"));
    summary.anchor = today;
    summary.daily = report.daily;
    return summary;
}

namespace {

int period_ymd(std::string_view period) {
    int ymd = 0;
    if (!parse_ymd(period, ymd)) return -1;
    return ymd;
}

void add_agent_usage(AgentUsage& dst, const AgentUsage& src) {
    dst.source = src.source;
    add_sum(dst.input_tokens, src.input_tokens);
    add_sum(dst.output_tokens, src.output_tokens);
    add_sum(dst.cache_creation_tokens, src.cache_creation_tokens);
    add_sum(dst.cache_read_tokens, src.cache_read_tokens);
    add_sum(dst.unexplained_tokens, src.unexplained_tokens);
    add_sum(dst.total_tokens, src.total_tokens);
    dst.cost += src.cost;
    for (const auto& model : src.models_used) {
        if (std::find(dst.models_used.begin(), dst.models_used.end(), model) == dst.models_used.end()) {
            dst.models_used.push_back(model);
        }
    }
    for (const auto& model : src.model_breakdowns) {
        ModelBreakdown* found = nullptr;
        for (auto& existing : dst.model_breakdowns) {
            if (existing.model_name == model.model_name) found = &existing;
        }
        if (!found) {
            dst.model_breakdowns.push_back(model);
            continue;
        }
        add_sum(found->input_tokens, model.input_tokens);
        add_sum(found->output_tokens, model.output_tokens);
        add_sum(found->cache_creation_tokens, model.cache_creation_tokens);
        add_sum(found->cache_creation_1h_tokens, model.cache_creation_1h_tokens);
        add_sum(found->cache_read_tokens, model.cache_read_tokens);
        add_sum(found->unexplained_tokens, model.unexplained_tokens);
        found->cost += model.cost;
        found->stored_cost += model.stored_cost;
        found->has_stored_cost = found->has_stored_cost || model.has_stored_cost;
        found->missing_pricing = found->missing_pricing || model.missing_pricing;
        found->estimated_pricing = found->estimated_pricing || model.estimated_pricing;
        found->is_fallback = found->is_fallback || model.is_fallback;
    }
}

}  // namespace

SummaryBucket summarize_span(const std::vector<PeriodRow>& daily, DateSpan span) {
    SummaryBucket bucket;
    if (!span.unbounded && span.from_yyyymmdd > span.until_yyyymmdd) return bucket;
    for (const auto& row : daily) {
        const int key = period_ymd(row.period);
        if (key < 0) continue;
        if (!span.unbounded && (key < span.from_yyyymmdd || key > span.until_yyyymmdd)) continue;
        add_agent_usage(bucket.total, row.total);
        for (const auto& agent : row.agents) {
            AgentUsage* dest = nullptr;
            for (auto& existing : bucket.agents) {
                if (existing.source == agent.source) dest = &existing;
            }
            if (!dest) {
                bucket.agents.push_back(agent);
            } else {
                add_agent_usage(*dest, agent);
            }
        }
    }
    return bucket;
}

std::vector<std::string> collect_unpriced_models(const std::vector<UsageRecord>& records, const PriceTable& prices) {
    ReportOptions options;
    options.mode = CostMode::Auto;
    options.timezone = "UTC";
    options.section = "all";
    Report report = build_report(records, prices, options);
    std::vector<std::string> names;
    for (const auto& model : report.unpriced_models) {
        if (!model.empty()) names.push_back(model);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

}  // namespace burndot
