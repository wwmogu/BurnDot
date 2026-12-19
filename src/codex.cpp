#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>
#include <initializer_list>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace burndot {
namespace {

std::string lower_copy(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

std::string session_from_path(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    if (lower_copy(name).size() > 4 && lower_copy(name).rfind(".zst") == lower_copy(name).size() - 4) {
        name.resize(name.size() - 4);
    }
    const auto dot = name.rfind('.');
    if (dot != std::string::npos) name.resize(dot);
    return name;
}

std::string map_tier(std::string tier) {
    tier = lower_copy(std::move(tier));
    if (tier == "priority" || tier == "fast") return "fast";
    if (tier == "ultrafast") return "ultrafast";
    if (tier == "flex") return "flex";
    if (tier == "default" || tier == "standard") return "standard";
    return {};
}

const char* first_string(yyjson_val* object, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        if (const char* value = jstr(object, key)) return value;
    }
    return nullptr;
}

struct RawUsage {
    std::int64_t input = 0;
    std::int64_t cached = 0;
    std::int64_t output = 0;
    std::int64_t reasoning = 0;
    std::int64_t total = 0;
    bool any = false;
    bool bad = false;
};

RawUsage read_usage(yyjson_val* object) {
    RawUsage raw;
    if (!object) return raw;
    if (!object_counts_ok(object)) {
        raw.bad = true;
        return raw;
    }
    auto take = [&](const char* snake, const char* camel) {
        auto value = jint_key(object, snake);
        if (!value) value = jint_key(object, camel);
        return value;
    };
    if (auto value = take("input_tokens", "inputTokens")) {
        raw.input = nonneg(value);
        raw.any = true;
    }
    if (auto value = take("cached_input_tokens", "cachedInputTokens")) {
        raw.cached = nonneg(value);
        raw.any = true;
    }
    if (!raw.cached) {
        if (yyjson_val* details = jobj(object, "input_tokens_details")) {
            raw.cached = nonneg(jint_key(details, "cached_tokens"));
        }
    }
    if (auto value = take("output_tokens", "outputTokens")) {
        raw.output = nonneg(value);
        raw.any = true;
    }
    if (auto value = take("reasoning_output_tokens", "reasoningOutputTokens")) raw.reasoning = nonneg(value);
    if (!raw.reasoning) {
        if (yyjson_val* details = jobj(object, "output_tokens_details")) {
            raw.reasoning = nonneg(jint_key(details, "reasoning_tokens"));
        }
    }
    if (auto value = take("total_tokens", "totalTokens")) raw.total = nonneg(value);
    return raw;
}

UsageRecord record_from_raw(const RawUsage& raw, std::string model, bool fallback, std::int64_t timestamp_ms,
                            std::string path) {
    UsageRecord record;
    record.source = Source::Codex;
    record.source_path = std::move(path);
    record.timestamp_ms = timestamp_ms;
    record.model_fallback = fallback;
    if (model.empty()) {
        model = "gpt-5";
        record.model_fallback = true;
    }
    record.model = std::move(model);
    if (record.model == "codex-auto-review") record.model_fallback = true;

    const bool cached_separate =
        raw.total > 0 && raw.input + raw.cached + raw.output == raw.total && raw.input + raw.output != raw.total;
    std::int64_t cached = raw.cached;
    if (!cached_separate) {
        if (cached > raw.input) cached = raw.input;
        record.input_tokens = raw.input - cached;
        record.cache_read_tokens = cached;
    } else {
        record.input_tokens = raw.input;
        record.cache_read_tokens = cached;
    }
    record.output_tokens = raw.output;
    record.reasoning_tokens = raw.reasoning > raw.output ? raw.output : raw.reasoning;
    const std::int64_t explained = record.input_tokens + record.cache_read_tokens + record.output_tokens;
    if (raw.total > explained) record.unexplained_tokens = raw.total - explained;

    record.fingerprint = record.model + "\n" + std::to_string(raw.input) + "\n" + std::to_string(raw.cached) + "\n" +
                         std::to_string(raw.output) + "\n" + std::to_string(raw.reasoning) + "\n" +
                         std::to_string(raw.total);
    record.verbatim_key = std::to_string(timestamp_ms) + "\n" + record.fingerprint;
    return record;
}

yyjson_val* usage_payload(yyjson_val* payload) {
    if (!payload) return nullptr;
    if (yyjson_val* info = jobj(payload, "info")) {
        if (yyjson_val* last = jobj(info, "last_token_usage")) return last;
        if (yyjson_val* last = jobj(info, "lastTokenUsage")) return last;
    }
    if (yyjson_val* last = jobj(payload, "last_token_usage")) return last;
    if (yyjson_val* usage = jobj(payload, "usage")) return usage;
    return nullptr;
}

// Codex token_count events carry `rate_limits` with a `primary` and a `secondary` window, each with
// used_percent, window_minutes and resets_at (Unix seconds); older versions wrote resets_in_seconds.
// The weekly window is the one whose window_minutes is a week; a window that does not say its length
// counts as weekly only when it is the secondary one, which Codex uses for the weekly limit.
constexpr std::int64_t kWeekMinutes = 7 * 24 * 60;

std::optional<std::int64_t> int_either(yyjson_val* object, const char* snake, const char* camel) {
    auto value = jint_key(object, snake);
    if (!value) value = jint_key(object, camel);
    return value;
}

std::optional<LimitSnapshot> read_weekly_limit(yyjson_val* payload, std::int64_t observed_ms) {
    yyjson_val* limits = nullptr;
    for (yyjson_val* holder : {payload, jobj(payload, "info")}) {
        if (!holder || !yyjson_is_obj(holder)) continue;
        limits = jobj(holder, "rate_limits");
        if (!limits) limits = jobj(holder, "rateLimits");
        if (limits && yyjson_is_obj(limits)) break;
        limits = nullptr;
    }
    if (!limits) return std::nullopt;
    std::optional<LimitSnapshot> found;
    for (const char* name : {"primary", "secondary"}) {
        yyjson_val* window = jobj(limits, name);
        if (!window || !yyjson_is_obj(window)) continue;
        const auto minutes = int_either(window, "window_minutes", "windowMinutes");
        const bool secondary = std::string_view(name) == "secondary";
        if (minutes ? *minutes != kWeekMinutes : !secondary) continue;
        auto used = jreal_key(window, "used_percent");
        if (!used) used = jreal_key(window, "usedPercent");
        if (!used || !std::isfinite(*used)) continue;
        LimitSnapshot limit;
        limit.observed_ms = observed_ms;
        limit.used_percent = std::clamp(*used, 0.0, 100.0);
        limit.window_minutes = kWeekMinutes;
        // Seconds, as Codex writes it; a value too large for seconds is taken as milliseconds.
        constexpr std::int64_t kLargestSeconds = 100000000000;  // year 5138
        if (const auto at = int_either(window, "resets_at", "resetsAt"); at && *at > 0) {
            limit.resets_at_ms = *at < kLargestSeconds ? *at * 1000 : *at;
        } else if (const char* text = first_string(window, {"resets_at", "resetsAt"})) {
            std::int64_t ms = 0;
            if (parse_timestamp_ms(text, ms) && ms > 0) limit.resets_at_ms = ms;
        } else if (const auto in = int_either(window, "resets_in_seconds", "resetsInSeconds");
                   in && *in >= 0 && *in < kLargestSeconds) {
            limit.resets_at_ms = observed_ms + *in * 1000;
        }
        found = limit;
    }
    return found;
}

}  // namespace

std::vector<UsageRecord> dedup_codex(std::vector<UsageRecord> records, std::vector<Warning>& warnings) {
    std::unordered_map<std::string, std::vector<UsageRecord>> sessions;
    std::vector<std::string> order;
    for (auto& record : records) {
        if (record.source != Source::Codex) continue;
        if (record.session_id.empty()) record.session_id = record.source_path;
        if (!sessions.count(record.session_id)) order.push_back(record.session_id);
        sessions[record.session_id].push_back(std::move(record));
    }
    for (auto& [id, events] : sessions) {
        std::stable_sort(events.begin(), events.end(),
                         [](const UsageRecord& a, const UsageRecord& b) { return a.sequence < b.sequence; });
        (void)id;
    }

    std::unordered_map<std::string, std::string> parent_of;
    for (const auto& id : order) {
        const auto& events = sessions[id];
        if (!events.empty() && !events.front().parent_session_id.empty()) {
            parent_of[id] = events.front().parent_session_id;
        }
    }

    std::vector<std::string> topo;
    std::unordered_set<std::string> visiting;
    std::unordered_set<std::string> visited;
    auto walk = [&](auto&& self, const std::string& id) -> void {
        if (visited.count(id) || !sessions.count(id)) return;
        if (!visiting.insert(id).second) return;
        if (auto it = parent_of.find(id); it != parent_of.end()) self(self, it->second);
        visiting.erase(id);
        visited.insert(id);
        topo.push_back(id);
    };
    for (const auto& id : order) walk(walk, id);

    // Prefix checks use the parent's full history. Stripping a parent must not change what its children match.
    const auto full_history = sessions;
    for (const auto& id : topo) {
        auto parent = parent_of.find(id);
        if (parent == parent_of.end()) continue;
        auto& child = sessions[id];
        auto parent_events = full_history.find(parent->second);
        if (parent_events == full_history.end()) {
            warnings.push_back({"",
                                "Codex session " + id + " is a fork of " + parent->second +
                                    ", which was not found. Replayed parent usage may be counted twice.",
                                WarningKind::Info});
            continue;
        }
        // The copied history is the child's first rows, re-stamped with the fork time. It matches a run of the
        // parent's rows that need not start at the parent's first row (the parent may have compacted before the
        // fork), so take the longest run of the parent that the child starts with.
        // The parent can write the same counts twice in a row at different times. In the copy both get the fork
        // time, so the parser keeps one of them; a parent row that repeats the one before it may be missing.
        const auto& parent_rows = parent_events->second;
        std::size_t prefix = 0;
        for (std::size_t start = 0; start < parent_rows.size() && prefix < child.size(); ++start) {
            std::size_t run = 0;
            std::size_t at = start;
            while (run < child.size() && at < parent_rows.size()) {
                if (child[run].fingerprint == parent_rows[at].fingerprint) {
                    ++run;
                    ++at;
                } else if (at > start && parent_rows[at].fingerprint == parent_rows[at - 1].fingerprint) {
                    ++at;
                } else {
                    break;
                }
            }
            prefix = std::max(prefix, run);
        }
        std::unordered_set<std::string> verbatim;
        std::unordered_set<std::string> parent_fingerprints;
        for (const auto& event : parent_rows) {
            if (!event.verbatim_key.empty()) verbatim.insert(event.verbatim_key);
            parent_fingerprints.insert(event.fingerprint);
        }
        std::vector<UsageRecord> kept;
        bool unaligned_copy = false;
        for (std::size_t i = prefix; i < child.size(); ++i) {
            if (!child[i].verbatim_key.empty() && verbatim.count(child[i].verbatim_key)) continue;
            // A kept row with the same token counts as a parent row may be a copy that could not be aligned.
            // A child that shares no row with its parent (most sub-agents) copied no usage, so it is not flagged.
            if (parent_fingerprints.count(child[i].fingerprint)) unaligned_copy = true;
            kept.push_back(std::move(child[i]));
        }
        if (unaligned_copy) {
            warnings.push_back(
                {"",
                 "Codex session " + id +
                     " records a parent fork, but its copied history could not be aligned. Counted all of its usage; "
                     "replayed parent usage may be counted twice.",
                 WarningKind::Info});
        }
        child.swap(kept);
    }

    std::vector<UsageRecord> result;
    std::unordered_set<std::string> seen;
    for (const auto& id : topo) {
        for (auto& event : sessions[id]) {
            if (!event.verbatim_key.empty()) {
                if (!seen.insert(event.verbatim_key).second) continue;
            }
            result.push_back(std::move(event));
        }
    }
    return result;
}

struct CodexParser::State {
    ParseResult result;
    std::string path;
    std::int64_t fallback_ms = 0;
    std::string session_id;
    std::string parent_id;
    std::string model;
    std::string carried_tier;
    std::string spawn_child;
    std::string spawn_parent;
    bool saw_spawn = false;
    bool saw_task = false;
    std::size_t seed_rows = 0;
    int sequence = 0;
    int bad_lines = 0;
    std::vector<std::string> seen_fingerprints;
    std::vector<UsageRecord> pending;
    // Weekly-limit snapshots before and after the first task_started. A rollout that starts from another
    // thread can begin with a copy of that thread's last token_count, so a later snapshot is preferred.
    std::optional<LimitSnapshot> limit_before_task;
    std::optional<LimitSnapshot> limit_after_task;

    void remember(UsageRecord record, bool collapse_same_tokens) {
        if (classified_tokens(record) == 0 && record.unexplained_tokens == 0) return;
        if (collapse_same_tokens) {
            for (const auto& fingerprint : seen_fingerprints) {
                if (fingerprint == record.fingerprint) return;
            }
        }
        for (const auto& existing : pending) {
            if (!existing.verbatim_key.empty() && existing.verbatim_key == record.verbatim_key) return;
        }
        seen_fingerprints.push_back(record.fingerprint);
        record.sequence = sequence++;
        record.speed_tier = carried_tier;
        pending.push_back(std::move(record));
    }

    void feed(int line_no, std::string_view line) {
        const bool keep =
            line.find("session_meta") != std::string_view::npos ||
            line.find("turn_context") != std::string_view::npos ||
            line.find("thread_settings") != std::string_view::npos ||
            line.find("thread_spawn") != std::string_view::npos || line.find("token_count") != std::string_view::npos ||
            line.find("compact") != std::string_view::npos || line.find("turn_completed") != std::string_view::npos ||
            line.find("turn.completed") != std::string_view::npos ||
            line.find("task_started") != std::string_view::npos;
        if (line.size() >= 256 && !keep) return;
        YyDoc doc = parse_json(line);
        yyjson_val* root = doc.root();
        if (!root || !yyjson_is_obj(root)) {
            ++bad_lines;
            return;
        }
        const char* type = jstr(root, "type");
        std::string type_text = type ? type : "";
        yyjson_val* payload = jobj(root, "payload");
        if (!payload) payload = root;
        std::int64_t timestamp_ms = 0;
        bool have_time = false;
        if (const char* timestamp = jstr(root, "timestamp")) have_time = parse_timestamp_ms(timestamp, timestamp_ms);
        if (!have_time && fallback_ms > 0) {
            timestamp_ms = fallback_ms;
            have_time = true;
        }

        if (type_text == "session_meta") {
            if (session_id.empty()) {
                if (const char* id = first_string(payload, {"id", "session_id", "thread_id"})) session_id = id;
                if (const char* parent = first_string(
                        payload, {"forked_from_id", "forked_from", "parent_thread_id", "parent_session_id"})) {
                    parent_id = parent;
                }
            }
            if (model.empty()) {
                if (const char* found = jstr(payload, "model")) model = found;
            }
            return;
        }
        if (type_text == "turn_context") {
            if (const char* found = jstr(payload, "model")) model = found;
            if (const char* tier = jstr(payload, "service_tier")) {
                if (auto mapped = map_tier(tier); !mapped.empty()) carried_tier = mapped;
            }
            return;
        }

        std::string payload_type;
        if (const char* found = jstr(payload, "type")) payload_type = found;
        if (payload_type == "thread_settings_applied" || type_text == "thread_settings_applied") {
            const char* tier = jstr(payload, "service_tier");
            if (!tier && jobj(payload, "info")) tier = jstr(jobj(payload, "info"), "service_tier");
            if (tier) {
                if (auto mapped = map_tier(tier); !mapped.empty()) carried_tier = std::move(mapped);
            }
            return;
        }
        if (payload_type == "thread_spawn" || type_text == "thread_spawn") {
            saw_spawn = true;
            if (const char* child = first_string(payload, {"thread_id", "id", "new_thread_id"})) spawn_child = child;
            if (const char* parent =
                    first_string(payload, {"parent_thread_id", "parent_id", "from_thread_id", "source_thread_id"})) {
                spawn_parent = parent;
            }
            return;
        }

        if (payload_type == "task_started" || type_text == "task_started") {
            if (!saw_task) seed_rows = pending.size();
            saw_task = true;
            return;
        }

        const bool compaction = payload_type.find("compact") != std::string::npos;
        const bool token_count = payload_type == "token_count" || type_text == "token_count";
        const bool turn_completed = type_text == "turn.completed" || type_text == "turn_completed";
        if (!token_count && !turn_completed && !compaction) return;

        if (token_count && have_time) {
            if (auto limit = read_weekly_limit(payload, timestamp_ms)) {
                auto& slot = saw_task ? limit_after_task : limit_before_task;
                if (newer_limit(slot, *limit)) slot = *limit;
            }
        }

        yyjson_val* usage = token_count || compaction ? usage_payload(payload) : jobj(root, "usage");
        if (!usage && compaction) usage = usage_payload(root);
        RawUsage raw = read_usage(usage);
        if (raw.bad) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line_no) + ": unsupported token count", WarningKind::Skipped});
            return;
        }
        std::int64_t summed = 0;
        if (!checked_add(summed, raw.input) || !checked_add(summed, raw.cached) || !checked_add(summed, raw.output)) {
            result.warnings.push_back(
                {path, "Line " + std::to_string(line_no) + ": token total overflowed", WarningKind::Skipped});
            return;
        }
        if (!raw.any) return;

        std::string event_model = model;
        bool fallback = false;
        if (yyjson_val* info = jobj(payload, "info")) {
            if (const char* found = jstr(info, "model")) event_model = found;
            if (const char* tier = jstr(info, "service_tier")) {
                if (auto mapped = map_tier(tier); !mapped.empty()) carried_tier = mapped;
            }
        }
        if (const char* found = jstr(payload, "model")) event_model = found;
        if (event_model.empty()) fallback = true;

        if (!have_time) return;
        UsageRecord record = record_from_raw(raw, event_model, fallback, timestamp_ms, path);
        remember(std::move(record), compaction);
    }

    ParseResult finish() {
        if (session_id.empty() && !spawn_child.empty()) session_id = spawn_child;
        if (session_id.empty()) session_id = session_from_path(path);
        if (parent_id.empty() && saw_spawn && !spawn_parent.empty() &&
            (spawn_child.empty() || spawn_child == session_id)) {
            parent_id = spawn_parent;
        }
        // A new rollout (a sub-agent, or a thread resumed from a compacted history) can start with a token_count that
        // repeats the last usage of the thread it came from. No model call happens before the first task starts, so
        // rows written before it are dropped. Logs from versions without task_started events are kept as they are.
        if (saw_task && seed_rows > 0)
            pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(seed_rows));
        result.weekly_limit = limit_after_task ? limit_after_task : limit_before_task;
        for (auto& record : pending) {
            record.session_id = session_id;
            record.parent_session_id = parent_id;
            result.records.push_back(std::move(record));
        }
        if (bad_lines > 0) {
            result.warnings.push_back(
                {path, "Skipped " + std::to_string(bad_lines) + " unreadable JSON lines", WarningKind::Skipped});
        }
        return std::move(result);
    }
};

CodexParser::CodexParser(std::string path, std::int64_t fallback_ms) : state_(std::make_unique<State>()) {
    state_->path = std::move(path);
    state_->fallback_ms = fallback_ms;
}

CodexParser::~CodexParser() = default;

void CodexParser::line(int line_no, std::string_view text) { state_->feed(line_no, text); }

ParseResult CodexParser::finish() { return state_->finish(); }

ParseResult parse_codex_jsonl(std::string_view text, std::string path, std::int64_t fallback_ms) {
    CodexParser parser(std::move(path), fallback_ms);
    for_each_line(text, [&](int line_no, std::string_view line) { parser.line(line_no, line); });
    return parser.finish();
}

}  // namespace burndot
