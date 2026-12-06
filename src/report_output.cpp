#include "burndot/i18n.hpp"
#include "burndot/record.hpp"
#include "burndot/report.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"
#include "burndot/version.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace burndot {
namespace {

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

std::string duration_text(std::int64_t ms, std::string_view language) {
    const bool zh = language == "zh";
    const std::int64_t minutes = ms > 0 ? ms / 60000 : 0;
    if (minutes < 1) return zh ? "不到1分钟" : "<1m";
    const std::int64_t days = minutes / (24 * 60);
    const std::int64_t hours = minutes / 60 % 24;
    const std::int64_t mins = minutes % 60;
    auto n = [](std::int64_t value) { return std::to_string(value); };
    if (days > 0) return zh ? n(days) + "天" + n(hours) + "小时" : n(days) + "d " + n(hours) + "h";
    if (hours > 0) return zh ? n(hours) + "小时" + n(mins) + "分钟" : n(hours) + "h " + n(mins) + "m";
    return zh ? n(mins) + "分钟" : n(mins) + "m";
}

std::string weekly_limit_text(const LimitSnapshot& limit, std::int64_t now_ms, std::string_view language) {
    auto fill = [](std::string text, std::string_view key, const std::string& value) {
        if (const auto at = text.find(key); at != std::string::npos) text.replace(at, key.size(), value);
        return text;
    };
    if (limit.resets_at_ms > 0 && limit.resets_at_ms <= now_ms) return tr(language, "weeklyLimitReset");
    const std::string percent = std::to_string(static_cast<int>(std::lround(limit.used_percent)));
    std::string text = tr(language, limit.resets_at_ms > 0 ? "weeklyLimit" : "weeklyLimitNoReset");
    text = fill(std::move(text), "{pct}", percent);
    if (limit.resets_at_ms > 0)
        text = fill(std::move(text), "{in}", duration_text(limit.resets_at_ms - now_ms, language));
    return fill(std::move(text), "{age}", duration_text(now_ms - limit.observed_ms, language));
}

std::string statusline_weekly_text(const LimitSnapshot& limit, std::int64_t now_ms, std::string_view language) {
    const bool ahead = limit.resets_at_ms > now_ms;
    std::string text = tr(language, ahead ? "statuslineWeekly" : "statuslineWeeklyNoReset");
    auto fill = [&text](std::string_view key, const std::string& value) {
        if (const auto at = text.find(key); at != std::string::npos) text.replace(at, key.size(), value);
    };
    fill("{pct}", std::to_string(static_cast<int>(std::lround(limit.used_percent))));
    if (ahead) fill("{in}", duration_text(limit.resets_at_ms - now_ms, language));
    return text;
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
        for (const auto& spec : source_registry()) {
            const auto& limit = summary->weekly_limits[source_index(spec.id)];
            if (!limit) continue;
            const std::string name = std::string(spec.key) + "WeeklyLimit";
            json.key(name.c_str());
            json.begin('{');
            json.key("usedPercent");
            json.number(limit->used_percent);
            json.key("windowMinutes");
            json.integer(limit->window_minutes);
            if (limit->resets_at_ms > 0) {
                json.key("resetsAt");
                json.str(format_rfc3339_utc(limit->resets_at_ms));
                json.key("resetSinceObserved");
                json.boolean(limit->resets_at_ms <= summary->now_ms);
            }
            json.key("observedAt");
            json.str(format_rfc3339_utc(limit->observed_ms));
            json.end('}');
        }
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
    bool first_limit = true;
    for (const auto& spec : source_registry()) {
        const auto& limit = summary.weekly_limits[source_index(spec.id)];
        if (!limit) continue;
        if (first_limit) out += "\n";
        first_limit = false;
        out += tr(language, spec.label_key);
        out += " ";
        out += weekly_limit_text(*limit, summary.now_ms, language);
        out += "\n";
    }
    for (const auto& note : summary.notes) {
        out += note;
        out += "\n";
    }
    return out;
}

}  // namespace burndot
