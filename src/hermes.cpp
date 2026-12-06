// Hermes Agent keeps one row per session in the sessions table of <HERMES_HOME>/state.db, with the
// session's running token totals and cost:
//   id, model, billing_provider, started_at (Unix seconds, REAL), input_tokens, output_tokens,
//   cache_read_tokens, cache_write_tokens, reasoning_tokens, estimated_cost_usd, actual_cost_usd
// input_tokens excludes the cache parts; reasoning_tokens is part of output_tokens. Hermes logs a cost:
// the provider's actual charge when it reported one, otherwise its own estimate. A whole session is one
// row, dated when it started. Messages, titles and anything else in the database are never read.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_value.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace burndot {
namespace {

enum Column { Id, Model, Provider, StartedAt, Input, Output, CacheRead, CacheWrite, Reasoning, Estimated, Actual };

// A token count: a non-negative integer. A REAL holding a whole number is accepted too.
std::optional<std::int64_t> count_of(const SqliteValue& value) {
    switch (value.type) {
        case SqliteValue::Type::Null:
            return 0;
        case SqliteValue::Type::Integer:
            return value.integer < 0 ? 0 : value.integer;
        case SqliteValue::Type::Real:
            if (!std::isfinite(value.real) || value.real != std::floor(value.real) || value.real > 9.0e15)
                return std::nullopt;
            return value.real < 0 ? 0 : static_cast<std::int64_t>(value.real);
        case SqliteValue::Type::Text:
            return std::nullopt;
    }
    return std::nullopt;
}

std::optional<double> number_of(const SqliteValue& value) {
    if (value.type == SqliteValue::Type::Integer) return static_cast<double>(value.integer);
    if (value.type == SqliteValue::Type::Real && std::isfinite(value.real)) return value.real;
    return std::nullopt;
}

std::string text_of(const SqliteValue& value) {
    if (value.type != SqliteValue::Type::Text) return {};
    std::string text = value.text;
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t')) ++begin;
    return text.substr(begin);
}

std::optional<std::int64_t> billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens) || !checked_add(sum, record.output_tokens) ||
        !checked_add(sum, record.cache_creation_tokens) || !checked_add(sum, record.cache_read_tokens))
        return std::nullopt;
    return sum;
}

}  // namespace

const char* const kHermesColumns[] = {"id",
                                      "model",
                                      "billing_provider",
                                      "started_at",
                                      "input_tokens",
                                      "output_tokens",
                                      "cache_read_tokens",
                                      "cache_write_tokens",
                                      "reasoning_tokens",
                                      "estimated_cost_usd",
                                      "actual_cost_usd"};
static_assert(std::size(kHermesColumns) == Actual + 1);

std::span<const char* const> hermes_columns() { return kHermesColumns; }

ParseResult parse_hermes_sessions(const std::vector<std::vector<SqliteValue>>& rows, std::string path,
                                  std::int64_t fallback_ms) {
    ParseResult result;
    int index = 0;
    for (const auto& row : rows) {
        ++index;
        if (row.size() != std::size(kHermesColumns)) continue;
        const std::string id = text_of(row[Id]);
        const std::string where = "Session " + std::to_string(index) + ": ";
        const auto input = count_of(row[Input]);
        const auto output = count_of(row[Output]);
        const auto cache_read = count_of(row[CacheRead]);
        const auto cache_write = count_of(row[CacheWrite]);
        const auto reasoning = count_of(row[Reasoning]);
        if (!input || !output || !cache_read || !cache_write || !reasoning) {
            result.warnings.push_back({path, where + "unsupported token count", WarningKind::Skipped});
            continue;
        }
        UsageRecord record;
        record.source = Source::Hermes;
        record.session_id = id;
        record.input_tokens = *input;
        record.output_tokens = *output;
        record.cache_read_tokens = *cache_read;
        record.cache_creation_tokens = *cache_write;
        record.reasoning_tokens = std::min(*reasoning, *output);
        const auto counted = billable(record);
        if (!counted) {
            result.warnings.push_back({path, where + "token total overflowed", WarningKind::Skipped});
            continue;
        }
        // The provider's charge when Hermes has one, otherwise its estimate. A recorded 0 is kept.
        std::optional<double> cost = number_of(row[Actual]);
        if (!cost) cost = number_of(row[Estimated]);
        if (cost && *cost < 0) cost.reset();
        if (*counted == 0 && cost.value_or(0) == 0) continue;
        if (id.empty()) {
            result.warnings.push_back({path, where + "session has no id", WarningKind::Skipped});
            continue;
        }
        record.stored_cost_usd = cost;
        record.model = text_of(row[Model]);
        if (record.model.empty()) record.model = "unknown";
        record.route_provider = text_of(row[Provider]);
        record.timestamp_ms = fallback_ms;
        if (const auto started = number_of(row[StartedAt]); started && *started > 0 && *started < 1.0e11) {
            record.timestamp_ms = static_cast<std::int64_t>(std::llround(*started * 1000.0));
        }
        record.dedup_key = "hermes:" + id;
        record.sequence = static_cast<std::int64_t>(result.records.size());
        result.records.push_back(std::move(record));
    }
    return result;
}

// The same state.db can be reached through two configured homes. Each session counts once; the copy with
// more tokens wins, since its totals were read later.
std::vector<UsageRecord> dedup_hermes(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::Hermes || record.dedup_key.empty()) {
            kept.push_back(std::move(record));
            continue;
        }
        auto found = index.find(record.dedup_key);
        if (found == index.end()) {
            index.emplace(record.dedup_key, kept.size());
            kept.push_back(std::move(record));
            continue;
        }
        UsageRecord& prior = kept[found->second];
        if (billable(record).value_or(0) > billable(prior).value_or(0)) prior = std::move(record);
    }
    return kept;
}

}  // namespace burndot
