// Mistral Vibe keeps its sessions under <VIBE_HOME>/logs/session (VIBE_HOME is ~/.vibe unless set). Two layouts:
//
// - Vibe 2 wrote a folder per session, <prefix>_<date>_<time>_<id>/, with meta.json beside messages.jsonl. meta.json
//   holds the session's running totals in stats,
//     {"session_prompt_tokens":5000,"session_completion_tokens":300,"session_cached_tokens":4000,...}
//   with the cached tokens part of the prompt tokens (older files have no cached count), the model in
//   config.active_model, and start_time and end_time.
// - Vibe 3 (the unified harness) keeps each session in unified/<id>/. Every save publishes a new generation,
//   generations/<16 digits>/, whose checkpoint.json holds the core's committed totals,
//     {"checkpoint_version":1,...,"committed_token_usage":{"input_tokens":5000,"output_tokens":300,
//      "cached_input_tokens":4000},...}
//   again with the cached tokens part of input. The messages are stored apart, in chunks/. The session's meta.json
//   names the model in config.model_name (and the alias in config.active_model).
//
// Either way BurnDot gets one total per session, dated when the session was last saved, and reads only those
// counts, the model and the times. meta.json also holds the title, the folder and in Vibe 2 the system prompt;
// they are parsed with the rest of the file but never kept. Neither layout records cache writes.
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace burndot {
namespace {

constexpr std::uintmax_t kMaxMetaBytes = 16u * 1024u * 1024u;

enum class Count { Absent, Ok, Bad };

std::string text_of(yyjson_val* object, const char* key) {
    const char* value = jstr(object, key);
    return value ? value : "";
}

Count read_count(yyjson_val* object, const char* key, std::int64_t& out) {
    out = 0;
    yyjson_val* value = jobj(object, key);
    if (!value || yyjson_is_null(value)) return Count::Absent;
    const auto count = jint(value);
    if (!count || *count < 0) return Count::Bad;
    out = *count;
    return Count::Ok;
}

std::string model_of(yyjson_val* meta) {
    yyjson_val* config = jobj(meta, "config");
    for (const char* key : {"model_name", "active_model"}) {
        std::string name = text_of(config, key);
        if (!name.empty()) return name;
    }
    return "unknown";
}

// Vibe 3: the session's meta.json, three folders above checkpoint.json, read only for the model.
std::string unified_model(const std::filesystem::path& checkpoint) {
    const std::filesystem::path meta = checkpoint.parent_path().parent_path().parent_path() / "meta.json";
    std::error_code error;
    if (std::filesystem::symlink_status(meta, error).type() != std::filesystem::file_type::regular) return "unknown";
    const auto size = std::filesystem::file_size(meta, error);
    if (error || size > kMaxMetaBytes) return "unknown";
    std::ifstream input(meta, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    YyDoc doc = parse_json(text);
    return doc.root() && yyjson_is_obj(doc.root()) ? model_of(doc.root()) : "unknown";
}

// prompt includes cached; a total that overflows or is negative is refused.
bool fill(UsageRecord& record, std::int64_t prompt, std::int64_t completion, std::int64_t cached) {
    std::int64_t sum = 0;
    if (!checked_add(sum, prompt) || !checked_add(sum, completion)) return false;
    record.cache_read_tokens = std::min(cached, prompt);
    record.input_tokens = prompt - record.cache_read_tokens;
    record.output_tokens = completion;
    return true;
}

ParseResult parse_unified(yyjson_val* root, const LogFile& file, std::string path) {
    ParseResult result;
    const auto version = jint_key(root, "checkpoint_version");
    if (!version || *version != 1) {
        result.warnings.push_back(
            {std::move(path), "Unsupported Vibe checkpoint version, skipped", WarningKind::Skipped});
        return result;
    }
    yyjson_val* usage = jobj(root, "committed_token_usage");
    if (!usage || yyjson_is_null(usage)) return result;
    std::int64_t input = 0;
    std::int64_t output = 0;
    std::int64_t cached = 0;
    UsageRecord record;
    if (!yyjson_is_obj(usage) || read_count(usage, "input_tokens", input) == Count::Bad ||
        read_count(usage, "output_tokens", output) == Count::Bad ||
        read_count(usage, "cached_input_tokens", cached) == Count::Bad || !fill(record, input, output, cached)) {
        result.warnings.push_back(
            {std::move(path), "The session's token totals are unreadable, skipped", WarningKind::Skipped});
        return result;
    }
    if (input == 0 && output == 0) return result;
    record.source = Source::MistralVibe;
    record.session_id = file.session_id;
    record.model = unified_model(file.path);
    record.timestamp_ms = file.mtime_unix_ms;
    record.dedup_key = "vibe:" + file.session_id;
    result.records.push_back(std::move(record));
    return result;
}

ParseResult parse_legacy(yyjson_val* root, const LogFile& file, std::string path) {
    ParseResult result;
    yyjson_val* stats = jobj(root, "stats");
    if (!stats || !yyjson_is_obj(stats)) return result;
    std::int64_t prompt = 0;
    std::int64_t completion = 0;
    std::int64_t cached = 0;
    UsageRecord record;
    if (read_count(stats, "session_prompt_tokens", prompt) == Count::Bad ||
        read_count(stats, "session_completion_tokens", completion) == Count::Bad ||
        read_count(stats, "session_cached_tokens", cached) == Count::Bad || !fill(record, prompt, completion, cached)) {
        result.warnings.push_back(
            {std::move(path), "The session's token totals are unreadable, skipped", WarningKind::Skipped});
        return result;
    }
    if (prompt == 0 && completion == 0) return result;
    record.source = Source::MistralVibe;
    record.session_id = text_of(root, "session_id");
    if (record.session_id.empty()) record.session_id = file.session_id;
    record.model = model_of(root);
    record.timestamp_ms = file.mtime_unix_ms;
    std::int64_t parsed = 0;
    if (parse_timestamp_ms(text_of(root, "end_time"), parsed) ||
        parse_timestamp_ms(text_of(root, "start_time"), parsed))
        record.timestamp_ms = parsed;
    record.dedup_key = "vibe-legacy:" + record.session_id;
    result.records.push_back(std::move(record));
    return result;
}

std::int64_t billable(const UsageRecord& record) {
    std::int64_t sum = 0;
    if (!checked_add(sum, record.input_tokens) || !checked_add(sum, record.output_tokens) ||
        !checked_add(sum, record.cache_read_tokens))
        return 0;
    return sum;
}

}  // namespace

ParseResult parse_vibe_session(std::string_view text, const LogFile& file, std::string path) {
    YyDoc doc = parse_json(text);
    yyjson_val* root = doc.root();
    if (!root || !yyjson_is_obj(root)) {
        ParseResult result;
        result.warnings.push_back({std::move(path), "Not a JSON object, skipped", WarningKind::Skipped});
        return result;
    }
    if (file.path.filename() == "checkpoint.json") return parse_unified(root, file, std::move(path));
    return parse_legacy(root, file, std::move(path));
}

// The same session reached from two roots counts once: the copy saved last, then the larger.
std::vector<UsageRecord> dedup_vibe(std::vector<UsageRecord> records) {
    std::unordered_map<std::string, std::size_t> index;
    std::vector<UsageRecord> kept;
    kept.reserve(records.size());
    for (auto& record : records) {
        if (record.source != Source::MistralVibe || record.dedup_key.empty()) {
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
        if (record.timestamp_ms > prior.timestamp_ms ||
            (record.timestamp_ms == prior.timestamp_ms && billable(record) > billable(prior)))
            prior = std::move(record);
    }
    return kept;
}

}  // namespace burndot
