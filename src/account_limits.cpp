#include "burndot/account_limits.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace burndot {

namespace {

constexpr std::int64_t kWeekMinutes = 7 * 24 * 60;
// Seconds, as Claude Code writes resets_at; a value too large for seconds is taken as milliseconds.
constexpr std::int64_t kLargestSeconds = 100000000000;  // year 5138

}  // namespace

std::optional<LimitSnapshot> statusline_weekly_limit(std::string_view json, std::int64_t now_ms) {
    // Windows PowerShell 5.1 puts a UTF-8 byte order mark in front of text it pipes to a program.
    if (json.substr(0, 3) == "\xEF\xBB\xBF") json.remove_prefix(3);
    YyDoc doc = parse_json(json);
    yyjson_val* window = jobj(jobj(doc.root(), "rate_limits"), "seven_day");
    if (!window || !yyjson_is_obj(window)) return std::nullopt;
    const auto used = jreal_key(window, "used_percentage");
    if (!used || !std::isfinite(*used)) return std::nullopt;
    LimitSnapshot limit;
    limit.observed_ms = now_ms;
    limit.used_percent = std::clamp(*used, 0.0, 100.0);
    limit.window_minutes = kWeekMinutes;
    if (const auto at = jint_key(window, "resets_at"); at && *at > 0)
        limit.resets_at_ms = *at < kLargestSeconds ? *at * 1000 : *at;
    return limit;
}

AccountLimits parse_account_limits(std::string_view text) {
    AccountLimits limits;
    YyDoc doc = parse_json(text);
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_obj(root)) return limits;
    for (const auto& spec : source_registry()) {
        yyjson_val* weekly = jobj(jobj(root, spec.key), "weekly");
        if (!weekly || !yyjson_is_obj(weekly)) continue;
        const auto seen = jint_key(weekly, "seen");
        const auto used = jreal_key(weekly, "used");
        if (!seen || !used || !std::isfinite(*used)) continue;
        LimitSnapshot limit;
        limit.observed_ms = *seen;
        limit.used_percent = std::clamp(*used, 0.0, 100.0);
        limit.window_minutes = nonneg(jint_key(weekly, "minutes"));
        limit.resets_at_ms = nonneg(jint_key(weekly, "resets"));
        limits.weekly[source_index(spec.id)] = limit;
    }
    return limits;
}

std::string account_limits_to_json(const AccountLimits& limits) {
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    if (!doc) return "{}\n";
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    for (const auto& spec : source_registry()) {
        const auto& limit = limits.weekly[source_index(spec.id)];
        if (!limit) continue;
        yyjson_mut_val* weekly = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_sint(doc, weekly, "seen", limit->observed_ms);
        yyjson_mut_obj_add_real(doc, weekly, "used", limit->used_percent);
        yyjson_mut_obj_add_sint(doc, weekly, "minutes", limit->window_minutes);
        yyjson_mut_obj_add_sint(doc, weekly, "resets", limit->resets_at_ms);
        yyjson_mut_val* entry = yyjson_mut_obj(doc);
        yyjson_mut_obj_add_val(doc, entry, "weekly", weekly);
        yyjson_mut_obj_add_val(doc, root, spec.key, entry);
    }
    size_t length = 0;
    char* written = yyjson_mut_write(doc, YYJSON_WRITE_PRETTY_TWO_SPACES, &length);
    yyjson_mut_doc_free(doc);
    if (!written) return "{}\n";
    std::string out(written, length);
    std::free(written);
    out += "\n";
    return out;
}

bool same_limit(const std::optional<LimitSnapshot>& current, const LimitSnapshot& candidate) {
    return current && std::fabs(current->used_percent - candidate.used_percent) < 1e-9 &&
           current->resets_at_ms == candidate.resets_at_ms && current->window_minutes == candidate.window_minutes;
}

}  // namespace burndot
