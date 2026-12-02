#include "burndot/burndot.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <unordered_map>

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

Decision decide(const UsageRecord& record, const PriceTable& prices, const ReportOptions& options) {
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
        decision.quote = prices.cost_for(record, tier_for(record, options.speed), options.exclude_cn_holidays);
        if (decision.quote.found) return decision;
        // The log says $0 and the model has no price. Keep $0 and name the model.
        decision.calculate = false;
        decision.use_stored = true;
        decision.name_unpriced = true;
        return decision;
    }
    decision.calculate = true;
    decision.quote = prices.cost_for(record, tier_for(record, options.speed), options.exclude_cn_holidays);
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

void json_escape(std::string& out, std::string_view text) {
    out.push_back('"');
    for (unsigned char c : text) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

void json_number(std::string& out, double value) {
    if (!std::isfinite(value)) value = 0;
    if (value == 0) {
        out += "0.0";
        return;
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.10f", value);
    char* dot = std::strchr(buf, '.');
    if (!dot) {
        out += buf;
        return;
    }
    char* end = buf + std::strlen(buf);
    while (end > dot + 2 && end[-1] == '0') --end;
    *end = '\0';
    out += buf;
}

struct Json {
    std::string& out;
    struct Frame {
        bool first = true;
    };
    std::vector<Frame> stack;
    bool key_pending = false;

    explicit Json(std::string& target) : out(target) {}

    void value_break() {
        if (key_pending) {
            key_pending = false;
            return;
        }
        if (stack.empty()) return;
        if (stack.back().first)
            stack.back().first = false;
        else
            out.push_back(',');
    }
    void begin(char mark) {
        value_break();
        out.push_back(mark);
        stack.push_back({});
    }
    void end(char mark) {
        out.push_back(mark);
        if (!stack.empty()) stack.pop_back();
    }
    void key(const char* name) {
        value_break();
        json_escape(out, name);
        out.push_back(':');
        key_pending = true;
    }
    void str(std::string_view text) {
        value_break();
        json_escape(out, text);
    }
    void integer(std::int64_t value) {
        value_break();
        out += std::to_string(value);
    }
    void number(double value) {
        value_break();
        json_number(out, value);
    }
    void boolean(bool value) {
        value_break();
        out += value ? "true" : "false";
    }
};

void write_breakdown(Json& json, const ModelBreakdown& breakdown, bool include_cost) {
    json.begin('{');
    if (breakdown.cache_creation_1h_tokens > 0) {
        json.key("cacheCreation1hTokens");
        json.integer(breakdown.cache_creation_1h_tokens);
    }
    json.key("cacheCreationTokens");
    json.integer(breakdown.cache_creation_tokens);
    json.key("cacheReadTokens");
    json.integer(breakdown.cache_read_tokens);
    if (include_cost) {
        json.key("cost");
        json.number(breakdown.cost);
    }
    if (breakdown.estimated_pricing) {
        json.key("estimatedPricing");
        json.boolean(true);
    }
    json.key("inputTokens");
    json.integer(breakdown.input_tokens);
    if (breakdown.is_fallback) {
        json.key("isFallback");
        json.boolean(true);
    }
    if (breakdown.missing_pricing) {
        json.key("missingPricing");
        json.boolean(true);
    }
    json.key("modelName");
    json.str(breakdown.model_name);
    json.key("outputTokens");
    json.integer(breakdown.output_tokens);
    if (include_cost && breakdown.has_stored_cost) {
        json.key("storedCost");
        json.number(breakdown.stored_cost);
    }
    json.end('}');
}

void write_usage_body(Json& json, const AgentUsage& usage, bool include_cost) {
    json.key("cacheCreationTokens");
    json.integer(usage.cache_creation_tokens);
    json.key("cacheReadTokens");
    json.integer(usage.cache_read_tokens);
    json.key("inputTokens");
    json.integer(usage.input_tokens);
    json.key("modelBreakdowns");
    json.begin('[');
    for (const auto& breakdown : usage.model_breakdowns) write_breakdown(json, breakdown, include_cost);
    json.end(']');
    json.key("modelsUsed");
    json.begin('[');
    for (const auto& model : usage.models_used) json.str(model);
    json.end(']');
    json.key("outputTokens");
    json.integer(usage.output_tokens);
    if (include_cost) {
        json.key("totalCost");
        json.number(usage.cost);
    }
    json.key("totalTokens");
    json.integer(usage.total_tokens);
}

void write_agent_object(Json& json, const AgentUsage& usage, bool include_cost) {
    json.begin('{');
    json.key("agent");
    json.str(source_name(usage.source));
    write_usage_body(json, usage, include_cost);
    json.end('}');
}

void write_row(Json& json, const PeriodRow& row, const ReportOptions& options) {
    json.begin('{');
    json.key("agent");
    json.str(row.mixed_sources ? "all" : source_name(row.source));
    if (options.by_agent) {
        json.key("agents");
        json.begin('[');
        for (const auto& agent : row.agents) write_agent_object(json, agent, options.include_cost);
        json.end(']');
    }
    json.key("cacheCreationTokens");
    json.integer(row.total.cache_creation_tokens);
    json.key("cacheReadTokens");
    json.integer(row.total.cache_read_tokens);
    json.key("inputTokens");
    json.integer(row.total.input_tokens);
    json.key("metadata");
    json.begin('{');
    if (row.mixed_sources) {
        json.key("agents");
        json.begin('[');
        for (const auto& agent : row.agents) json.str(source_name(agent.source));
        json.end(']');
    }
    if (!row.mixed_sources && row.last_activity_ms > 0) {
        json.key("lastActivity");
        json.str(format_rfc3339_utc(row.last_activity_ms));
    }
    if (!row.project.empty()) {
        json.key("projectPath");
        json.str(row.project);
    }
    json.end('}');
    json.key("modelBreakdowns");
    json.begin('[');
    for (const auto& breakdown : row.total.model_breakdowns) write_breakdown(json, breakdown, options.include_cost);
    json.end(']');
    json.key("modelsUsed");
    json.begin('[');
    for (const auto& model : row.total.models_used) json.str(model);
    json.end(']');
    json.key("outputTokens");
    json.integer(row.total.output_tokens);
    json.key("period");
    json.str(row.period);
    if (options.include_cost) {
        json.key("totalCost");
        json.number(row.total.cost);
    }
    json.key("totalTokens");
    json.integer(row.total.total_tokens);
    json.end('}');
}

void write_rows(Json& json, const char* name, const std::vector<PeriodRow>& rows, const ReportOptions& options) {
    json.key(name);
    json.begin('[');
    for (const auto& row : rows) write_row(json, row, options);
    json.end(']');
}

void write_summary_bucket(Json& json, const char* name, const SummaryBucket& bucket, bool include_cost) {
    json.key(name);
    json.begin('{');
    json.key("agents");
    json.begin('[');
    for (const auto& agent : bucket.agents) write_agent_object(json, agent, include_cost);
    json.end(']');
    json.key("period");
    json.str(bucket.period);
    if (include_cost) {
        json.key("totalCost");
        json.number(bucket.total.cost);
    }
    json.key("totalTokens");
    json.integer(bucket.total.total_tokens);
    json.end('}');
}

std::string group_number(std::int64_t value) {
    std::string digits = std::to_string(value < 0 ? -value : value);
    std::string out = value < 0 ? "-" : "";
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out.push_back(',');
        out.push_back(digits[i]);
    }
    return out;
}

std::string money(double value) {
    char buf[64];
    if (std::fabs(value) >= 100.0)
        std::snprintf(buf, sizeof(buf), "$%.2f", value);
    else
        std::snprintf(buf, sizeof(buf), "$%.4f", value);
    return buf;
}

void write_bucket_text(std::string& out, std::string_view language, const char* label, const SummaryBucket& bucket) {
    out += tr(language, label);
    out += "  ";
    out += bucket.period;
    out += "\n";
    auto line = [&](const char* name, const AgentUsage* usage) {
        out += "  ";
        out += tr(language, name);
        out += "  ";
        out += group_number(usage ? usage->total_tokens : 0);
        out += " ";
        out += tr(language, "tokens");
        out += "   ";
        out += tr(language, "est");
        out += " ";
        out += money(usage ? usage->cost : 0);
        if (usage) {
            std::string names;
            for (const auto& model : usage->model_breakdowns) {
                if (!model.missing_pricing || model.model_name.empty()) continue;
                if (!names.empty()) names += ", ";
                names += model.model_name;
            }
            if (!names.empty()) {
                out += "  ";
                out += names;
            }
        }
        out += "\n";
    };
    auto find_agent = [&](Source source) -> const AgentUsage* {
        for (const auto& agent : bucket.agents) {
            if (agent.source == source) return &agent;
        }
        return nullptr;
    };
    for (const auto& spec : source_registry()) line(spec.label_key, find_agent(spec.id));
    line("total", &bucket.total);
}

}  // namespace

Report build_report(const std::vector<UsageRecord>& records, const PriceTable& prices, const ReportOptions& options) {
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

Summary summarize_current(const std::vector<UsageRecord>& records, const PriceTable& prices,
                          const ReportOptions& options, std::int64_t now_ms) {
    Summary summary;
    Report report = build_report(records, prices, options);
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

bool contains_ci(std::string_view text, std::string_view needle) {
    if (needle.empty() || needle.size() > text.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= text.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            const char a = text[i + j];
            const char b = needle[j];
            const char al = a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a;
            const char bl = b >= 'A' && b <= 'Z' ? static_cast<char>(b - 'A' + 'a') : b;
            if (al != bl) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

void replace_all(std::string& text, std::string_view from, std::string_view to) {
    if (from.empty()) return;
    std::string out;
    out.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        if (i + from.size() <= text.size() && text.compare(i, from.size(), from) == 0) {
            out.append(to);
            i += from.size();
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    text.swap(out);
}

bool path_char(unsigned char c) { return c > 32 && c != '"' && c != '\'' && c != '<' && c != '>'; }

std::string replace_absolute_paths(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const bool drive = i + 2 < text.size() &&
                           ((text[i] >= 'A' && text[i] <= 'Z') || (text[i] >= 'a' && text[i] <= 'z')) &&
                           text[i + 1] == ':' && (text[i + 2] == '\\' || text[i + 2] == '/');
        const bool unc = i + 1 < text.size() && text[i] == '\\' && text[i + 1] == '\\';
        const bool posix = text[i] == '/' && i + 1 < text.size() &&
                           ((text[i + 1] >= 'A' && text[i + 1] <= 'Z') || (text[i + 1] >= 'a' && text[i + 1] <= 'z') ||
                            (text[i + 1] >= '0' && text[i + 1] <= '9') || text[i + 1] == '.' || text[i + 1] == '_');
        if (drive || unc || posix) {
            std::size_t end = i + (unc ? 2 : drive ? 3 : 1);
            while (end < text.size() && path_char(static_cast<unsigned char>(text[end]))) ++end;
            out += "<path>";
            i = end;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

std::string replace_username(std::string_view text, std::string_view user) {
    if (user.size() < 2) return std::string(text);
    std::string out;
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const bool word = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!word) {
            out.push_back(text[i]);
            ++i;
            continue;
        }
        std::size_t end = i + 1;
        while (end < text.size()) {
            const unsigned char n = static_cast<unsigned char>(text[end]);
            if (!((n >= 'A' && n <= 'Z') || (n >= 'a' && n <= 'z') || (n >= '0' && n <= '9') || n == '_')) break;
            ++end;
        }
        const std::string_view token = text.substr(i, end - i);
        if (token.size() == user.size() && contains_ci(token, user))
            out += "<user>";
        else
            out.append(token);
        i = end;
    }
    return out;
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

std::string report_to_json(const Report& report, const Summary* summary, const ReportOptions& options) {
    std::string text;
    text.reserve(1024);
    Json json(text);
    json.begin('{');
    json.key("schemaVersion");
    json.integer(kSchemaVersion);
    json.key("costIsEstimate");
    json.boolean(true);
    json.key("mode");
    json.str(cost_mode_name(report.mode));
    json.key("timezone");
    json.str(report.timezone);
    json.key("startOfWeek");
    json.str(report.start_of_week);
    const bool daily = options.section == "all" || options.section == "daily";
    const bool weekly = options.section == "all" || options.section == "weekly";
    const bool monthly = options.section == "all" || options.section == "monthly";
    const bool session = options.section == "all" || options.section == "session";
    if (daily) write_rows(json, "daily", report.daily, options);
    if (weekly) write_rows(json, "weekly", report.weekly, options);
    if (monthly) write_rows(json, "monthly", report.monthly, options);
    if (session) write_rows(json, "sessions", report.sessions, options);
    if (options.section == "all" && summary) {
        json.key("summary");
        json.begin('{');
        write_summary_bucket(json, "today", summary->today, options.include_cost);
        write_summary_bucket(json, "week", summary->week, options.include_cost);
        write_summary_bucket(json, "month", summary->month, options.include_cost);
        write_summary_bucket(json, "days7", summary->days7, options.include_cost);
        write_summary_bucket(json, "days30", summary->days30, options.include_cost);
        json.key("recentDays");
        json.begin('[');
        for (const auto& day : summary->recent_days) {
            json.begin('{');
            json.key("date");
            json.str(day.date);
            json.key("totalTokens");
            json.integer(day.tokens);
            if (options.include_cost) {
                json.key("totalCost");
                json.number(day.cost);
            }
            json.end('}');
        }
        json.end(']');
        json.end('}');
    }
    json.key("notes");
    json.begin('[');
    for (const auto& note : report.notes) json.str(note);
    json.end(']');
    json.key("totals");
    json.begin('{');
    json.key("cacheCreationTokens");
    json.integer(report.totals.cache_creation_tokens);
    json.key("cacheReadTokens");
    json.integer(report.totals.cache_read_tokens);
    if (!report.estimated_models.empty()) {
        json.key("estimatedModels");
        json.begin('[');
        for (const auto& model : report.estimated_models) json.str(model);
        json.end(']');
    }
    json.key("inputTokens");
    json.integer(report.totals.input_tokens);
    json.key("outputTokens");
    json.integer(report.totals.output_tokens);
    if (options.include_cost) {
        json.key("totalCost");
        json.number(report.totals.cost);
    }
    json.key("totalTokens");
    json.integer(report.totals.total_tokens);
    if (!report.unpriced_models.empty()) {
        json.key("unpricedModels");
        json.begin('[');
        for (const auto& model : report.unpriced_models) json.str(model);
        json.end(']');
    }
    json.end('}');
    json.end('}');
    text.push_back('\n');
    return text;
}

std::string report_to_text(const Summary& summary, const Report& report, std::string_view language) {
    std::string out;
    out += tr(language, "title");
    out += "\n";
    out += tr(language, "footer");
    out += "\n";
    out += tr(language, "timezone");
    out += ": ";
    out += report.timezone;
    out += "    ";
    out += tr(language, "mode");
    out += ": ";
    out += cost_mode_name(report.mode);
    out += "\n\n";
    write_bucket_text(out, language, "today", summary.today);
    out += "\n";
    write_bucket_text(out, language, "week", summary.week);
    out += "\n";
    write_bucket_text(out, language, "month", summary.month);
    out += "\n";
    out += tr(language, "allTime");
    out += "  ";
    out += group_number(report.totals.total_tokens);
    out += " ";
    out += tr(language, "tokens");
    out += "   ";
    out += tr(language, "est");
    out += " ";
    out += money(report.totals.cost);
    out += "\n";
    if (!summary.unpriced_models.empty()) {
        out += "\n";
        out += tr(language, "unpriced");
        out += ": ";
        for (std::size_t i = 0; i < summary.unpriced_models.size(); ++i) {
            if (i) out += ", ";
            out += summary.unpriced_models[i];
        }
        out += "\n";
    }
    for (const auto& note : summary.notes) {
        out += note;
        out += "\n";
    }
    return out;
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

std::string format_diagnose(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language) {
    std::string out;
    out += tr(language, "diagnoseTitle");
    out += "\n";
    out += tr(language, "homeLabel");
    out += ": ";
    if (scan.home_missing || scan.home.empty())
        out += tr(language, "homeMissing");
    else
        out += scan.home;
    out += "\n";
    out += tr(language, "cutoffLabel");
    out += ": ";
    if (scan.recent_cutoff_ms <= 0)
        out += tr(language, "cutoffNone");
    else
        out += format_rfc3339_utc(scan.recent_cutoff_ms);
    out += "\n";
    out += tr(language, "writesLabel");
    out += ": ";
    out += scan.wrote_cache ? tr(language, "writesCache") : tr(language, "writesNone");
    out += "\n";
    for (const auto& source : scan.sources) {
        out += "\n";
        out += tr(language, source_name(source.source));
        out += "\n  ";
        out += tr(language, "filesLabel");
        out += " ";
        out += std::to_string(source.files);
        out += "  ";
        out += tr(language, "notOpened");
        out += " ";
        out += std::to_string(source.not_opened);
        out += "  ";
        out += tr(language, "recentLabel");
        out += " ";
        out += std::to_string(source.recent_files);
        out += "  ";
        out += tr(language, "olderLabel");
        out += " ";
        out += std::to_string(source.deferred_files);
        out += "  ";
        out += tr(language, "bytesLabel");
        out += " ";
        out += std::to_string(source.bytes);
        out += "\n  ";
        out += tr(language, "discoverLabel");
        out += " ";
        char timing[64];
        std::snprintf(timing, sizeof(timing), "%.1f ms", source.discover_ms);
        out += timing;
        out += "  ";
        out += tr(language, "parseLabel");
        out += " ";
        std::snprintf(timing, sizeof(timing), "%.1f ms", source.parse_ms);
        out += timing;
        out += "\n  ";
        out += tr(language, "rowsLabel");
        out += " ";
        out += std::to_string(source.rows);
        out += "  ";
        out += tr(language, "tokens");
        out += " ";
        out += std::to_string(source.tokens);
        out += "\n  ";
        out += tr(language, "latestLabel");
        out += " ";
        if (source.latest_ms > 0)
            out += format_rfc3339_utc(source.latest_ms);
        else
            out += tr(language, "latestNone");
        out += "\n";
        bool any = false;
        for (const auto& dir : scan.searched) {
            if (dir.source != source.source) continue;
            any = true;
            out += "  ";
            out += tr(language, "searched");
            out += " ";
            out += dir.path.empty() ? std::string(tr(language, "homeMissing")) : dir.path;
            out += dir.exists ? "  " : "  ";
            out += dir.exists ? tr(language, "existsYes") : tr(language, "missingDir");
            out += "  ";
            out += tr(language, "filesLabel");
            out += " ";
            out += std::to_string(dir.files);
            out += "\n";
        }
        if (!any) {
            out += "  ";
            out += tr(language, "noHome");
            out += "\n";
        }
        if (!source.note.empty()) {
            out += "  ";
            out += source.note;
            out += "\n";
        }
        out += "  ";
        out += tr(language, "statusLabel");
        out += " ";
        const char* status_id = "statusOk";
        if (source.status == SourceStatus::NoHome)
            status_id = "statusNoHome";
        else if (source.status == SourceStatus::FolderMissing)
            status_id = "statusMissing";
        else if (source.status == SourceStatus::NoLogs)
            status_id = "statusNoLogs";
        out += tr(language, status_id);
        out += "\n";
    }
    if (!scan.unpriced_models.empty()) {
        out += "\n";
        out += tr(language, "unpriced");
        out += "\n";
        for (const auto& model : scan.unpriced_models) {
            out += "  ";
            out += model;
            out += "\n";
        }
    }
    out += "\n";
    out += tr(language, "warningsLabel");
    out += " ";
    out += std::to_string(warnings.size());
    out += "\n";
    for (const auto& warning : warnings) {
        out += "  ";
        if (!warning.path.empty()) {
            out += warning.path;
            out += ": ";
        }
        out += warning.message;
        out += "\n";
    }
    char total[64];
    std::snprintf(total, sizeof(total), "%.1f ms", scan.total_ms);
    out += tr(language, "totalLabel");
    out += " ";
    out += total;
    out += "\n";
    std::string crlf;
    crlf.reserve(out.size() + 8);
    for (char c : out) {
        if (c == '\n')
            crlf += "\r\n";
        else
            crlf.push_back(c);
    }
    return crlf;
}

std::string scrub_problem_report(std::string_view text, std::string_view home) {
    std::string user;
    for (char c : home) {
        if (c == '/' || c == '\\')
            user.clear();
        else
            user.push_back(c);
    }
    std::string body(text);
    if (home.size() >= 2) {
        replace_all(body, home, "<home>");
        std::string flipped(home);
        for (char& c : flipped) {
            if (c == '/')
                c = '\\';
            else if (c == '\\')
                c = '/';
        }
        if (flipped != home) replace_all(body, flipped, "<home>");
    }
    body = replace_absolute_paths(body);
    body = replace_username(body, user);
    std::string kept;
    std::size_t line_start = 0;
    while (line_start <= body.size()) {
        std::size_t line_end = body.find('\n', line_start);
        if (line_end == std::string::npos) line_end = body.size();
        std::string_view line = std::string_view(body).substr(line_start, line_end - line_start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const bool transcript = contains_ci(line, "transcript") || contains_ci(line, " said:") || line.size() > 240;
        if (transcript)
            kept += "<omitted>";
        else
            kept.append(line);
        if (line_end >= body.size()) break;
        kept.push_back('\n');
        if (line_end > 0 && body[line_end - 1] != '\r' && line_end + 1 < body.size() && false) {
        }
        if (line_end + 1 < body.size() && body[line_end] == '\n') {
            // Preserve a preceding CR by writing CRLF when the source line ended that way.
        }
        const bool crlf = line_end > line_start && body[line_end - 1] == '\r';
        if (!crlf) {
            // The newline was a bare LF. Keep it as LF; the caller already used CRLF when present.
        } else {
            // CR was consumed with the line and not copied. Put it back before the LF we are about to...
            // We already closed the line without CR. Insert CR before the LF just pushed.
            kept.insert(kept.end() - 1, '\r');
        }
        line_start = line_end + 1;
        if (line_start == body.size()) break;
    }
    return kept;
}

std::string build_problem_report(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language,
                                 std::string_view os_name) {
    std::string header = "BurnDot ";
    header += kVersion;
    header += "\r\nOS: ";
    header += os_name;
    header += "\r\nLanguage: ";
    header += language;
    header += "\r\n";
    header += format_diagnose(scan, warnings, language);
    return scrub_problem_report(header, scan.home);
}

std::string percent_encode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                           c == '_' || c == '.' || c == '~';
        if (plain)
            out.push_back(static_cast<char>(c));
        else {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

IssueLink github_issue_link(std::string_view issue_page, std::string_view title, std::string_view body, int limit) {
    IssueLink link;
    const std::string prefilled =
        std::string(issue_page) + "?title=" + percent_encode(title) + "&body=" + percent_encode(body);
    if (limit < 0) limit = 0;
    if (static_cast<int>(prefilled.size()) > limit) {
        link.prefilled = false;
        link.url = std::string(issue_page);
        return link;
    }
    link.prefilled = true;
    link.url = prefilled;
    return link;
}

}  // namespace burndot
