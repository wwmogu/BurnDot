#include "burndot/account_limits.hpp"
#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include "json_util.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

namespace burndot {
namespace {

// Thrown on the scan thread when LoadOptions::cancel is set; caught in load_usage.
struct ScanCancelled {};

constexpr int kCacheSchema = 1;
// 7: earlier caches could store a log whose read failed as a read file with no rows.
// 8: cached warnings carry their kind ({"message", "kind"}) instead of a bare message.
// 9: Codex files carry their latest weekly-limit snapshot ("weekly").
// 10: a Qwen Code record with only a total keeps it as unexplained tokens, not input.
// 11: an Amp or Copilot CLI usage object with a fractional credit or cost beside its counts is counted.
// 12: Goose cache reads and writes are taken out of input and counted as cache.
constexpr int kParserVersion = 12;

constexpr std::pair<WarningKind, const char*> kWarningKindNames[] = {
    {WarningKind::Skipped, "skipped"}, {WarningKind::Partial, "partial"}, {WarningKind::Failed, "failed"},
    {WarningKind::Cache, "cache"},     {WarningKind::Info, "info"},
};

const char* warning_kind_name(WarningKind kind) {
    for (const auto& [value, name] : kWarningKindNames)
        if (value == kind) return name;
    return "info";
}

WarningKind warning_kind_from_name(std::string_view name) {
    for (const auto& [value, text] : kWarningKindNames)
        if (name == text) return value;
    return WarningKind::Info;
}

yyjson_mut_val* record_json(yyjson_mut_doc* doc, const UsageRecord& record) {
    yyjson_mut_val* object = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_strcpy(doc, object, "src", source_name(record.source));
    if (!record.session_id.empty()) yyjson_mut_obj_add_strcpy(doc, object, "sid", record.session_id.c_str());
    if (!record.project.empty()) yyjson_mut_obj_add_strcpy(doc, object, "proj", record.project.c_str());
    if (!record.model.empty()) yyjson_mut_obj_add_strcpy(doc, object, "model", record.model.c_str());
    if (record.timestamp_ms) yyjson_mut_obj_add_sint(doc, object, "ts", record.timestamp_ms);
    if (record.input_tokens) yyjson_mut_obj_add_sint(doc, object, "in", record.input_tokens);
    if (record.output_tokens) yyjson_mut_obj_add_sint(doc, object, "out", record.output_tokens);
    if (record.cache_creation_tokens) yyjson_mut_obj_add_sint(doc, object, "cw", record.cache_creation_tokens);
    if (record.cache_creation_1h_tokens) yyjson_mut_obj_add_sint(doc, object, "cw1h", record.cache_creation_1h_tokens);
    if (record.cache_read_tokens) yyjson_mut_obj_add_sint(doc, object, "cr", record.cache_read_tokens);
    if (record.reasoning_tokens) yyjson_mut_obj_add_sint(doc, object, "reason", record.reasoning_tokens);
    if (record.unexplained_tokens) yyjson_mut_obj_add_sint(doc, object, "extra", record.unexplained_tokens);
    if (record.stored_cost_usd) yyjson_mut_obj_add_real(doc, object, "cost", *record.stored_cost_usd);
    if (record.model_fallback) yyjson_mut_obj_add_bool(doc, object, "fallback", true);
    if (!record.dedup_key.empty()) yyjson_mut_obj_add_strcpy(doc, object, "dedup", record.dedup_key.c_str());
    if (!record.parent_session_id.empty())
        yyjson_mut_obj_add_strcpy(doc, object, "parent", record.parent_session_id.c_str());
    if (!record.fingerprint.empty()) yyjson_mut_obj_add_strcpy(doc, object, "fp", record.fingerprint.c_str());
    if (!record.verbatim_key.empty()) yyjson_mut_obj_add_strcpy(doc, object, "verb", record.verbatim_key.c_str());
    if (record.sequence) yyjson_mut_obj_add_sint(doc, object, "seq", record.sequence);
    if (!record.speed_tier.empty()) yyjson_mut_obj_add_strcpy(doc, object, "tier", record.speed_tier.c_str());
    if (!record.turn_id.empty()) yyjson_mut_obj_add_strcpy(doc, object, "turn", record.turn_id.c_str());
    if (!record.route_provider.empty()) yyjson_mut_obj_add_strcpy(doc, object, "prov", record.route_provider.c_str());
    return object;
}

UsageRecord record_from_json(yyjson_val* object) {
    UsageRecord record;
    if (const char* source = jstr(object, "src")) source_from_name(source, record.source);
    if (const char* value = jstr(object, "sid")) record.session_id = value;
    if (const char* value = jstr(object, "proj")) record.project = value;
    if (const char* value = jstr(object, "model")) record.model = value;
    if (auto value = jint_key(object, "ts")) record.timestamp_ms = *value;
    if (auto value = jint_key(object, "in")) record.input_tokens = nonneg(value);
    if (auto value = jint_key(object, "out")) record.output_tokens = nonneg(value);
    if (auto value = jint_key(object, "cw")) record.cache_creation_tokens = nonneg(value);
    if (auto value = jint_key(object, "cw1h")) record.cache_creation_1h_tokens = nonneg(value);
    if (auto value = jint_key(object, "cr")) record.cache_read_tokens = nonneg(value);
    if (auto value = jint_key(object, "reason")) record.reasoning_tokens = nonneg(value);
    if (auto value = jint_key(object, "extra")) record.unexplained_tokens = nonneg(value);
    if (auto value = jreal_key(object, "cost")) record.stored_cost_usd = *value;
    record.model_fallback = jbool(object, "fallback");
    if (const char* value = jstr(object, "dedup")) record.dedup_key = value;
    if (const char* value = jstr(object, "parent")) record.parent_session_id = value;
    if (const char* value = jstr(object, "fp")) record.fingerprint = value;
    if (const char* value = jstr(object, "verb")) record.verbatim_key = value;
    if (auto value = jint_key(object, "seq")) record.sequence = *value;
    if (const char* value = jstr(object, "tier")) record.speed_tier = value;
    if (const char* value = jstr(object, "turn")) record.turn_id = value;
    if (const char* value = jstr(object, "prov")) record.route_provider = value;
    return record;
}

yyjson_mut_val* limit_json(yyjson_mut_doc* doc, const LimitSnapshot& limit) {
    yyjson_mut_val* object = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_sint(doc, object, "seen", limit.observed_ms);
    yyjson_mut_obj_add_real(doc, object, "used", limit.used_percent);
    yyjson_mut_obj_add_sint(doc, object, "minutes", limit.window_minutes);
    yyjson_mut_obj_add_sint(doc, object, "resets", limit.resets_at_ms);
    return object;
}

std::optional<LimitSnapshot> limit_from_json(yyjson_val* object) {
    if (!object || !yyjson_is_obj(object)) return std::nullopt;
    const auto seen = jint_key(object, "seen");
    const auto used = jreal_key(object, "used");
    if (!seen || !used) return std::nullopt;
    LimitSnapshot limit;
    limit.observed_ms = *seen;
    limit.used_percent = *used;
    limit.window_minutes = nonneg(jint_key(object, "minutes"));
    limit.resets_at_ms = nonneg(jint_key(object, "resets"));
    return limit;
}

struct CachedFile {
    std::uintmax_t size = 0;
    std::int64_t mtime_ns = 0;
    std::vector<UsageRecord> records;
    std::vector<Warning> warnings;
    std::optional<LimitSnapshot> weekly_limit;
};

struct Cache {
    std::filesystem::path file;
    bool enabled = false;
    bool write = true;
    bool dirty = false;
    std::unordered_map<std::string, CachedFile> files;
    // Rows of dated sources from a cache of another parser version, by path (keep_history).
    std::unordered_map<std::string, std::vector<UsageRecord>> history;

    explicit Cache(const std::filesystem::path& data_dir, bool use_cache, bool write_cache) : write(write_cache) {
        if (!use_cache || data_dir.empty()) return;
        enabled = true;
        file = data_dir / "usage-cache.json";
        std::error_code error;
        if (!std::filesystem::is_regular_file(file, error)) return;
        std::ifstream input(this->file, std::ios::binary);
        if (!input) return;
        std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        YyDoc doc = parse_json(text);
        yyjson_val* root = doc.root();
        const auto schema = jint_key(root, "schemaVersion");
        const auto parser = jint_key(root, "parserVersion");
        if (!root || !schema || *schema != kCacheSchema || !parser) return;
        // A cache from another parser version is read again from the logs, but the rows of sources dated by
        // what earlier scans saw (ScanDating) are kept as their history.
        const bool current = *parser == kParserVersion;
        yyjson_val* list = jobj(root, "files");
        if (!list || !yyjson_is_arr(list)) return;
        yyjson_arr_iter iter;
        yyjson_arr_iter_init(list, &iter);
        yyjson_val* item = nullptr;
        while ((item = yyjson_arr_iter_next(&iter))) {
            const char* path = jstr(item, "path");
            if (!path) continue;
            if (!current) {
                keep_history(path, jobj(item, "records"));
                continue;
            }
            CachedFile cached;
            if (auto size = jint_key(item, "size")) cached.size = static_cast<std::uintmax_t>(*size);
            if (auto mtime = jint_key(item, "mtimeNs")) cached.mtime_ns = *mtime;
            if (yyjson_val* warnings = jobj(item, "warnings"); warnings && yyjson_is_arr(warnings)) {
                yyjson_arr_iter warnings_iter;
                yyjson_arr_iter_init(warnings, &warnings_iter);
                yyjson_val* warning = nullptr;
                while ((warning = yyjson_arr_iter_next(&warnings_iter))) {
                    const char* message = jstr(warning, "message");
                    const char* kind = jstr(warning, "kind");
                    if (message && kind) cached.warnings.push_back({path, message, warning_kind_from_name(kind)});
                }
            }
            if (yyjson_val* records = jobj(item, "records"); records && yyjson_is_arr(records)) {
                yyjson_arr_iter records_iter;
                yyjson_arr_iter_init(records, &records_iter);
                yyjson_val* record = nullptr;
                while ((record = yyjson_arr_iter_next(&records_iter))) {
                    UsageRecord parsed = record_from_json(record);
                    parsed.source_path = path;
                    cached.records.push_back(std::move(parsed));
                }
            }
            cached.weekly_limit = limit_from_json(jobj(item, "weekly"));
            files.emplace(path, std::move(cached));
        }
    }

    // The rows a dated source's file had in a cache from another parser version.
    void keep_history(const char* path, yyjson_val* records) {
        if (!records || !yyjson_is_arr(records)) return;
        std::vector<UsageRecord> kept;
        yyjson_arr_iter iter;
        yyjson_arr_iter_init(records, &iter);
        yyjson_val* record = nullptr;
        while ((record = yyjson_arr_iter_next(&iter))) {
            UsageRecord parsed = record_from_json(record);
            if (source_spec(parsed.source).dating == ScanDating::None) return;
            parsed.source_path = path;
            kept.push_back(std::move(parsed));
        }
        if (!kept.empty()) history.emplace(path, std::move(kept));
    }

    // What the last read of a log produced, for date_by_scans; empty when there was none.
    const std::vector<UsageRecord>& earlier(const LogFile& log) const {
        static const std::vector<UsageRecord> kNone;
        if (!enabled) return kNone;
        const std::string key = path_to_utf8(log.path);
        if (const auto it = files.find(key); it != files.end()) return it->second.records;
        if (const auto it = history.find(key); it != history.end()) return it->second;
        return kNone;
    }

    void retain(const std::vector<LogFile>& logs) {
        if (!enabled || !write) return;
        std::unordered_map<std::string, CachedFile> next;
        for (const auto& log : logs) {
            const std::string key = path_to_utf8(log.path);
            if (auto it = files.find(key); it != files.end()) next.emplace(key, std::move(it->second));
        }
        if (next.size() != files.size()) dirty = true;
        files.swap(next);
    }

    struct Prepared {
        enum class Kind { Full, Hit, Tail } kind = Kind::Full;
        std::vector<UsageRecord> records;
        std::vector<Warning> warnings;
        std::optional<LimitSnapshot> weekly_limit;
        std::uintmax_t offset = 0;
    };

    Prepared prepare(const LogFile& log) {
        Prepared prepared;
        if (!enabled) return prepared;
        auto it = files.find(path_to_utf8(log.path));
        const bool cached = it != files.end();
        const CacheUse use =
            plan_cache_use(log, cached, cached ? it->second.size : 0, cached ? it->second.mtime_ns : 0);
        if (use == CacheUse::Parse) return prepared;
        prepared.kind = use == CacheUse::Reuse ? Prepared::Kind::Hit : Prepared::Kind::Tail;
        if (use == CacheUse::Tail) prepared.offset = it->second.size;
        prepared.records = it->second.records;
        prepared.warnings = it->second.warnings;
        prepared.weekly_limit = it->second.weekly_limit;
        return prepared;
    }

    void put(const LogFile& log, const std::vector<UsageRecord>& records, const std::vector<Warning>& warnings,
             const std::optional<LimitSnapshot>& weekly_limit) {
        if (!enabled || !write) return;
        CachedFile cached;
        cached.size = log.size;
        cached.mtime_ns = log.mtime_ns;
        cached.records = records;
        cached.warnings = warnings;
        cached.weekly_limit = weekly_limit;
        files[path_to_utf8(log.path)] = std::move(cached);
        dirty = true;
    }

    void save(std::vector<Warning>& warnings) {
        if (!enabled || !write || !dirty) return;
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        if (error) {
            warnings.push_back({path_to_utf8(file), "Could not create the cache folder", WarningKind::Cache});
            return;
        }
        yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
        yyjson_mut_val* root = yyjson_mut_obj(doc);
        yyjson_mut_doc_set_root(doc, root);
        yyjson_mut_obj_add_int(doc, root, "schemaVersion", kCacheSchema);
        yyjson_mut_obj_add_int(doc, root, "parserVersion", kParserVersion);
        yyjson_mut_val* list = yyjson_mut_arr(doc);
        yyjson_mut_obj_add_val(doc, root, "files", list);
        for (const auto& [path, cached] : files) {
            yyjson_mut_val* item = yyjson_mut_obj(doc);
            yyjson_mut_obj_add_strcpy(doc, item, "path", path.c_str());
            yyjson_mut_obj_add_uint(doc, item, "size", static_cast<uint64_t>(cached.size));
            yyjson_mut_obj_add_sint(doc, item, "mtimeNs", cached.mtime_ns);
            yyjson_mut_val* warning_list = yyjson_mut_arr(doc);
            for (const auto& warning : cached.warnings) {
                yyjson_mut_val* entry = yyjson_mut_obj(doc);
                yyjson_mut_obj_add_strcpy(doc, entry, "message", warning.message.c_str());
                yyjson_mut_obj_add_str(doc, entry, "kind", warning_kind_name(warning.kind));
                yyjson_mut_arr_add_val(warning_list, entry);
            }
            yyjson_mut_obj_add_val(doc, item, "warnings", warning_list);
            yyjson_mut_val* records = yyjson_mut_arr(doc);
            for (const auto& record : cached.records) yyjson_mut_arr_add_val(records, record_json(doc, record));
            yyjson_mut_obj_add_val(doc, item, "records", records);
            if (cached.weekly_limit) yyjson_mut_obj_add_val(doc, item, "weekly", limit_json(doc, *cached.weekly_limit));
            yyjson_mut_arr_add_val(list, item);
        }
        size_t length = 0;
        char* written = yyjson_mut_write(doc, 0, &length);
        yyjson_mut_doc_free(doc);
        if (!written) {
            warnings.push_back({path_to_utf8(file), "Could not encode the usage cache", WarningKind::Cache});
            return;
        }
        std::string write_error;
        const bool saved = write_file_atomic(file, std::string_view(written, length), write_error);
        std::free(written);
        if (!saved) warnings.push_back({path_to_utf8(file), "Could not write the usage cache", WarningKind::Cache});
    }
};

}  // namespace

Warning exception_warning(const std::exception& ex, WarningKind kind) {
    Warning warning;
    warning.kind = kind;
    warning.message = ex.what();
    if (const auto* fs = dynamic_cast<const std::filesystem::filesystem_error*>(&ex)) {
        if (!fs->path1().empty()) warning.path = path_to_utf8(fs->path1());
        // libstdc++ appends " [path]", MSVC ": \"path\"". Keep what comes before; with neither, the
        // system's text for the error code, which holds no path.
        std::string& text = warning.message;
        const std::size_t cut = std::min(text.find(" ["), text.find(": \""));
        if (cut != std::string::npos)
            text.erase(cut);
        else if (!fs->path1().empty() || !fs->path2().empty())
            text = fs->code().message();
    }
    return warning;
}

LoadOutput load_usage(const LoadOptions& options) {
    const auto started = std::chrono::steady_clock::now();
    LoadOutput output;
    std::string price_error;
    bool loaded_prices = false;
    if (!options.data_dir.empty()) {
        const auto prices = options.data_dir / "prices.json";
        std::error_code fs_error;
        if (std::filesystem::is_regular_file(prices, fs_error)) {
            loaded_prices = output.prices.load_file(prices, price_error);
            if (loaded_prices)
                output.used_price_file = true;
            else
                output.warnings.push_back(
                    {path_to_utf8(prices), "Ignoring price snapshot: " + price_error, WarningKind::Info});
        }
    }
    if (!loaded_prices && !output.prices.load_embedded()) {
        output.warnings.push_back({"", "Embedded price snapshot could not be read", WarningKind::Info});
    }

    const auto stop_requested = [&] { return options.cancel && options.cancel->load(std::memory_order_relaxed); };
    const auto check_cancel = [&] {
        if (stop_requested()) throw ScanCancelled{};
    };
    try {
        check_cancel();
        DiscoverResult discovered = discover_logs(options.discover);
        check_cancel();
        output.warnings.insert(output.warnings.end(), discovered.warnings.begin(), discovered.warnings.end());
        ScanPlan plan = plan_scan(discovered, options.recent_cutoff_ms);
        output.scan = std::move(plan.scan);
        // Weekly limits an agent reported outside its logs (#232), for the sources this scan loads.
        const AccountLimits account = read_account_limits(options.data_dir);
        for (const auto& spec : source_registry()) {
            const int index = source_index(spec.id);
            if (options.discover.loads(spec.id)) output.scan.weekly_limits[index] = account.weekly[index];
        }
        const auto& recent = plan.recent;
        const auto& deferred = plan.deferred;

        Cache cache(options.data_dir, options.use_cache, options.write_cache);
        struct Piece {
            std::vector<UsageRecord> records;
            std::vector<Warning> warnings;
            std::optional<LimitSnapshot> weekly_limit;
            bool tail_ok = false;
            // The read failed; keep the warning for this scan but never cache the file as read.
            bool unread = false;
        };
        std::vector<Piece> pieces(discovered.files.size());
        FileProgress progress;
        progress.total = static_cast<int>(discovered.files.size());
        for (int i = 0; i < kSourceCount; ++i) progress.total_by_source[i] = output.scan.sources[i].files;
        std::mutex progress_mu;
        auto bump = [&](Source source) {
            FileProgress snap;
            {
                std::lock_guard<std::mutex> lock(progress_mu);
                ++progress.done;
                ++progress.done_by_source[static_cast<int>(source)];
                snap = progress;
            }
            if (options.on_progress && (snap.done == snap.total || snap.done % 16 == 0)) options.on_progress(snap);
        };

        struct Task {
            int index = 0;
            bool tail = false;
            std::uintmax_t offset = 0;
        };
        auto parse_list = [&](const std::vector<int>& indexes) {
            std::vector<Task> tasks;
            tasks.reserve(indexes.size());
            for (int index : indexes) {
                const LogFile& file = discovered.files[static_cast<std::size_t>(index)];
                Cache::Prepared prepared = cache.prepare(file);
                if (prepared.kind == Cache::Prepared::Kind::Hit) {
                    pieces[static_cast<std::size_t>(index)].records = std::move(prepared.records);
                    pieces[static_cast<std::size_t>(index)].warnings = std::move(prepared.warnings);
                    pieces[static_cast<std::size_t>(index)].weekly_limit = prepared.weekly_limit;
                    bump(file.source);
                    continue;
                }
                Task task;
                task.index = index;
                if (prepared.kind == Cache::Prepared::Kind::Tail) {
                    task.tail = true;
                    task.offset = prepared.offset;
                }
                tasks.push_back(task);
            }
            if (tasks.empty()) return;
            int threads = options.parse_threads;
            if (threads <= 0) {
                threads = static_cast<int>(std::thread::hardware_concurrency());
                if (threads < 1) threads = 1;
                if (threads > 4) threads = 4;
            }
            if (threads > static_cast<int>(tasks.size())) threads = static_cast<int>(tasks.size());
            std::atomic<int> cursor{0};
            std::vector<std::thread> pool;
            pool.reserve(static_cast<std::size_t>(threads));
            for (int t = 0; t < threads; ++t) {
                pool.emplace_back([&] {
                    while (!stop_requested()) {
                        const int job = cursor.fetch_add(1);
                        if (job >= static_cast<int>(tasks.size())) return;
                        const Task& task = tasks[static_cast<std::size_t>(job)];
                        const LogFile& file = discovered.files[static_cast<std::size_t>(task.index)];
                        Piece& piece = pieces[static_cast<std::size_t>(task.index)];
                        try {
                            ParseResult parsed = parse_log_file(file, task.tail ? task.offset : 0);
                            if (task.tail && parsed.rejected_tail)
                                parsed = parse_log_file(file, 0);
                            else if (task.tail && !parsed.unread)
                                piece.tail_ok = true;
                            piece.unread = parsed.unread;
                            piece.records = std::move(parsed.records);
                            piece.warnings = std::move(parsed.warnings);
                            piece.weekly_limit = parsed.weekly_limit;
                        } catch (const std::exception& ex) {
                            Warning warning = exception_warning(ex, WarningKind::Failed);
                            warning.path = path_to_utf8(file.path);
                            warning.source = file.source;
                            warning.source_set = true;
                            piece.unread = true;
                            piece.warnings.push_back(std::move(warning));
                        }
                        bump(file.source);
                    }
                });
            }
            for (auto& thread : pool) thread.join();
            // Files the pool skipped have empty pieces; none of them may reach the cache.
            check_cancel();
            for (const Task& task : tasks) {
                const LogFile& file = discovered.files[static_cast<std::size_t>(task.index)];
                Piece& piece = pieces[static_cast<std::size_t>(task.index)];
                if (task.tail && piece.tail_ok) {
                    Cache::Prepared prepared = cache.prepare(file);
                    if (prepared.kind == Cache::Prepared::Kind::Tail) {
                        std::vector<UsageRecord> combined = std::move(prepared.records);
                        combined.insert(combined.end(), piece.records.begin(), piece.records.end());
                        std::vector<Warning> warnings = std::move(prepared.warnings);
                        warnings.insert(warnings.end(), piece.warnings.begin(), piece.warnings.end());
                        piece.records = combined;
                        piece.warnings = warnings;
                        // A snapshot in the new tail is newer than the cached one.
                        if (!piece.weekly_limit) piece.weekly_limit = prepared.weekly_limit;
                    }
                }
                // An unread file is not stored. A cached entry from an earlier good read stays, so the
                // next scan retries this file instead of trusting an empty result or tail-reading from it.
                if (piece.unread) continue;
                // Running totals with no time per request: growth since the last read is dated apart (#319).
                if (const ScanDating dating = source_spec(file.source).dating; dating != ScanDating::None && !task.tail)
                    piece.records =
                        date_by_scans(cache.earlier(file), std::move(piece.records), dating, file.mtime_unix_ms);
                cache.put(file, piece.records, piece.warnings, piece.weekly_limit);
            }
        };

        std::vector<std::vector<UsageRecord>> raw(kSourceCount);
        auto absorb = [&](const std::vector<int>& indexes, int slot) {
            for (int index : indexes) {
                Piece& piece = pieces[static_cast<std::size_t>(index)];
                raw[slot].insert(raw[slot].end(), std::make_move_iterator(piece.records.begin()),
                                 std::make_move_iterator(piece.records.end()));
                auto& weekly = output.scan.weekly_limits[source_index(Source::Codex)];
                if (piece.weekly_limit && newer_limit(weekly, *piece.weekly_limit)) weekly = piece.weekly_limit;
                for (auto& warning : piece.warnings) {
                    if (!warning.source_set) {
                        warning.source = discovered.files[static_cast<std::size_t>(index)].source;
                        warning.source_set = true;
                    }
                    output.warnings.push_back(std::move(warning));
                }
            }
        };
        auto notify = [&](const std::vector<UsageRecord>& rows, bool recent_done, bool done) {
            ScanUpdate update;
            update.recent_complete = recent_done;
            update.done = done;
            try {
                options.on_snapshot(rows, output.prices, output.scan, update);
            } catch (const std::exception& ex) {
                output.warnings.push_back(exception_warning(ex, WarningKind::Info));
            }
        };
        // A partial view while files are still being read. The finished rows are published once,
        // after the final dedup, from output.records (raw is moved out by then).
        auto publish = [&](bool recent_done) {
            if (!options.on_snapshot) return;
            std::vector<Warning> ignored;
            notify(dedup_sources(raw, ignored), recent_done, false);
        };

        bool any_deferred = false;
        for (int slot = 0; slot < kSourceCount; ++slot) {
            check_cancel();
            if (!deferred[slot].empty()) any_deferred = true;
            const auto parse_started = std::chrono::steady_clock::now();
            parse_list(recent[slot]);
            absorb(recent[slot], slot);
            output.scan.sources[slot].parse_ms +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - parse_started).count();
            publish(false);
        }
        publish(true);
        if (any_deferred) {
            for (int slot = 0; slot < kSourceCount; ++slot) {
                check_cancel();
                const auto parse_started = std::chrono::steady_clock::now();
                parse_list(deferred[slot]);
                absorb(deferred[slot], slot);
                output.scan.sources[slot].parse_ms +=
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - parse_started).count();
                publish(true);
            }
        }

        output.records = dedup_sources(std::move(raw), output.warnings);
        output.scan.unpriced_models = collect_unpriced_models(output.records, output.prices);
        add_row_stats(output.scan, output.records);
        check_cancel();
        cache.retain(discovered.files);
        output.scan.wrote_cache = cache.enabled && cache.dirty;
        cache.save(output.warnings);
        if (options.on_snapshot) notify(output.records, true, true);
    } catch (const ScanCancelled&) {
        output.cancelled = true;
        output.records.clear();
    } catch (const std::exception& ex) {
        note_scan_exception(output.scan, output.warnings, ex);
    }
    output.scan.total_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return output;
}

}  // namespace burndot
