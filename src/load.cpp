#include "burndot/burndot.hpp"

#include "json_util.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace burndot {
namespace {

// Thrown on the scan thread when LoadOptions::cancel is set; caught in load_usage.
struct ScanCancelled {};

constexpr int kCacheSchema = 1;
// 7: earlier caches could store a log whose read failed as a read file with no rows.
// 8: cached warnings carry their kind ({"message", "kind"}) instead of a bare message.
constexpr int kParserVersion = 8;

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

struct CachedFile {
    std::uintmax_t size = 0;
    std::int64_t mtime_ns = 0;
    std::vector<UsageRecord> records;
    std::vector<Warning> warnings;
};

struct Cache {
    std::filesystem::path file;
    bool enabled = false;
    bool write = true;
    bool dirty = false;
    std::unordered_map<std::string, CachedFile> files;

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
        if (!root || !schema || *schema != kCacheSchema || !parser || *parser != kParserVersion) return;
        yyjson_val* list = jobj(root, "files");
        if (!list || !yyjson_is_arr(list)) return;
        yyjson_arr_iter iter;
        yyjson_arr_iter_init(list, &iter);
        yyjson_val* item = nullptr;
        while ((item = yyjson_arr_iter_next(&iter))) {
            const char* path = jstr(item, "path");
            if (!path) continue;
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
            files.emplace(path, std::move(cached));
        }
    }

    void take(const LogFile& log, std::vector<UsageRecord>& into, std::vector<Warning>& warnings) {
        const std::string key = path_to_utf8(log.path);
        if (enabled) {
            if (auto it = files.find(key);
                it != files.end() && it->second.size == log.size && it->second.mtime_ns == log.mtime_ns) {
                for (const auto& warning : it->second.warnings) warnings.push_back(warning);
                into.insert(into.end(), it->second.records.begin(), it->second.records.end());
                return;
            }
        }
        ParseResult parsed = parse_log_file(log);
        warnings.insert(warnings.end(), parsed.warnings.begin(), parsed.warnings.end());
        if (enabled) {
            CachedFile cached;
            cached.size = log.size;
            cached.mtime_ns = log.mtime_ns;
            cached.records = parsed.records;
            cached.warnings = parsed.warnings;
            files[key] = cached;
            dirty = true;
        }
        into.insert(into.end(), std::make_move_iterator(parsed.records.begin()),
                    std::make_move_iterator(parsed.records.end()));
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
        std::uintmax_t offset = 0;
    };

    Prepared prepare(const LogFile& log) {
        Prepared prepared;
        if (!enabled) return prepared;
        const std::string key = path_to_utf8(log.path);
        auto it = files.find(key);
        if (it == files.end()) return prepared;
        if (it->second.size == log.size && it->second.mtime_ns == log.mtime_ns) {
            prepared.kind = Prepared::Kind::Hit;
            prepared.records = it->second.records;
            prepared.warnings = it->second.warnings;
            return prepared;
        }
        const std::string name = path_to_utf8(log.path.filename());
        const bool compressed = name.size() >= 4 && (name.compare(name.size() - 4, 4, ".zst") == 0 ||
                                                     name.compare(name.size() - 4, 4, ".ZST") == 0);
        // Only Claude and Grok rows are self-contained. Pi and DeepSeek Harness carry session state on earlier lines.
        const bool tail_source = log.source == Source::Claude || log.source == Source::Grok;
        if (tail_source && !compressed && log.size > it->second.size && it->second.size > 0) {
            prepared.kind = Prepared::Kind::Tail;
            prepared.offset = it->second.size;
            prepared.records = it->second.records;
            prepared.warnings = it->second.warnings;
            return prepared;
        }
        return prepared;
    }

    void put(const LogFile& log, const std::vector<UsageRecord>& records, const std::vector<Warning>& warnings) {
        if (!enabled || !write) return;
        CachedFile cached;
        cached.size = log.size;
        cached.mtime_ns = log.mtime_ns;
        cached.records = records;
        cached.warnings = warnings;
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
        output.scan.home = discovered.home;
        output.scan.home_missing = discovered.home_missing;
        output.scan.searched = discovered.searched;
        output.scan.recent_cutoff_ms = options.recent_cutoff_ms;
        for (int i = 0; i < kSourceCount; ++i) {
            output.scan.sources[i].source = static_cast<Source>(i);
            output.scan.sources[i].discover_ms = discovered.discover_ms[i];
            output.scan.sources[i].not_opened = discovered.not_opened[i];
        }
        auto note_for = [&](Source source) {
            int files = 0;
            std::string where;
            bool any = false;
            for (const auto& dir : discovered.searched) {
                if (dir.source != source) continue;
                any = true;
                files += dir.files;
                if (!where.empty()) where += ", ";
                where += dir.path;
                if (!dir.exists) {
                    where += " ";
                    where += tr(options.language, "missingDir");
                }
            }
            if (files > 0) return std::string();
            const std::string name = tr(options.language, source_name(source));
            if (!any) return std::string(tr(options.language, "noHome"));
            return std::string(tr(options.language, "noWord")) + " " + name + " " +
                   tr(options.language, "logsFoundAt") + " " + where;
        };
        for (int i = 0; i < kSourceCount; ++i) {
            const Source source = static_cast<Source>(i);
            output.scan.sources[i].note = note_for(source);
            bool any = false;
            bool any_exists = false;
            int files = 0;
            for (const auto& dir : discovered.searched) {
                if (dir.source != source) continue;
                any = true;
                if (dir.exists) any_exists = true;
                files += dir.files;
            }
            if (!any)
                output.scan.sources[i].status = SourceStatus::NoHome;
            else if (!any_exists)
                output.scan.sources[i].status = SourceStatus::FolderMissing;
            else if (files == 0)
                output.scan.sources[i].status = SourceStatus::NoLogs;
            else
                output.scan.sources[i].status = SourceStatus::Ok;
        }

        std::vector<int> recent[kSourceCount];
        std::vector<int> deferred[kSourceCount];
        for (int index = 0; index < static_cast<int>(discovered.files.size()); ++index) {
            const LogFile& file = discovered.files[static_cast<std::size_t>(index)];
            const int slot = static_cast<int>(file.source);
            auto& scan = output.scan.sources[slot];
            ++scan.files;
            scan.bytes += file.size;
            const bool is_recent = options.recent_cutoff_ms <= 0 || file.mtime_unix_ms <= 0 ||
                                   file.mtime_unix_ms >= options.recent_cutoff_ms;
            if (is_recent) {
                ++scan.recent_files;
                recent[slot].push_back(index);
            } else {
                ++scan.deferred_files;
                deferred[slot].push_back(index);
            }
        }

        Cache cache(options.data_dir, options.use_cache, options.write_cache);
        struct Piece {
            std::vector<UsageRecord> records;
            std::vector<Warning> warnings;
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
                        } catch (const std::exception& ex) {
                            Warning warning;
                            warning.path = path_to_utf8(file.path);
                            warning.message = ex.what();
                            warning.kind = WarningKind::Failed;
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
                    }
                }
                // An unread file is not stored. A cached entry from an earlier good read stays, so the
                // next scan retries this file instead of trusting an empty result or tail-reading from it.
                if (piece.unread) continue;
                cache.put(file, piece.records, piece.warnings);
            }
        };

        std::vector<UsageRecord> raw[kSourceCount];
        auto absorb = [&](const std::vector<int>& indexes, int slot) {
            for (int index : indexes) {
                Piece& piece = pieces[static_cast<std::size_t>(index)];
                raw[slot].insert(raw[slot].end(), std::make_move_iterator(piece.records.begin()),
                                 std::make_move_iterator(piece.records.end()));
                for (auto& warning : piece.warnings) {
                    if (!warning.source_set) {
                        warning.source = discovered.files[static_cast<std::size_t>(index)].source;
                        warning.source_set = true;
                    }
                    output.warnings.push_back(std::move(warning));
                }
            }
        };
        auto publish = [&](bool recent_done, bool done) {
            if (!options.on_snapshot) return;
            std::vector<Warning> ignored;
            std::vector<UsageRecord> view = dedup_claude(raw[0]);
            auto codex = dedup_codex(raw[1], ignored);
            auto grok = dedup_grok(raw[2]);
            auto pi = dedup_pi(raw[static_cast<int>(Source::Pi)]);
            auto dsh = dedup_dsh(raw[static_cast<int>(Source::Dsh)]);
            view.insert(view.end(), std::make_move_iterator(codex.begin()), std::make_move_iterator(codex.end()));
            view.insert(view.end(), std::make_move_iterator(grok.begin()), std::make_move_iterator(grok.end()));
            view.insert(view.end(), std::make_move_iterator(pi.begin()), std::make_move_iterator(pi.end()));
            view.insert(view.end(), std::make_move_iterator(dsh.begin()), std::make_move_iterator(dsh.end()));
            ScanUpdate update;
            update.recent_complete = recent_done;
            update.done = done;
            try {
                options.on_snapshot(view, output.prices, output.scan, update);
            } catch (const std::exception& ex) {
                output.warnings.push_back({"", ex.what(), WarningKind::Info});
            }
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
            publish(false, false);
        }
        publish(true, !any_deferred);
        if (any_deferred) {
            for (int slot = 0; slot < kSourceCount; ++slot) {
                check_cancel();
                const auto parse_started = std::chrono::steady_clock::now();
                parse_list(deferred[slot]);
                absorb(deferred[slot], slot);
                output.scan.sources[slot].parse_ms +=
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - parse_started).count();
                publish(true, false);
            }
        }

        output.records = dedup_claude(std::move(raw[0]));
        auto codex = dedup_codex(std::move(raw[1]), output.warnings);
        auto grok = dedup_grok(std::move(raw[2]));
        auto pi = dedup_pi(std::move(raw[static_cast<int>(Source::Pi)]));
        auto dsh = dedup_dsh(std::move(raw[static_cast<int>(Source::Dsh)]));
        output.records.insert(output.records.end(), std::make_move_iterator(codex.begin()),
                              std::make_move_iterator(codex.end()));
        output.records.insert(output.records.end(), std::make_move_iterator(grok.begin()),
                              std::make_move_iterator(grok.end()));
        output.records.insert(output.records.end(), std::make_move_iterator(pi.begin()),
                              std::make_move_iterator(pi.end()));
        output.records.insert(output.records.end(), std::make_move_iterator(dsh.begin()),
                              std::make_move_iterator(dsh.end()));
        output.scan.unpriced_models = collect_unpriced_models(output.records, output.prices);
        for (const auto& record : output.records) {
            auto& scan = output.scan.sources[static_cast<int>(record.source)];
            ++scan.rows;
            std::int64_t row_tokens = 0;
            const bool row_ok =
                checked_add(row_tokens, record.input_tokens) && checked_add(row_tokens, record.output_tokens) &&
                checked_add(row_tokens, record.cache_creation_tokens) &&
                checked_add(row_tokens, record.cache_read_tokens) && checked_add(row_tokens, record.unexplained_tokens);
            if (!row_ok || !checked_add(scan.tokens, row_tokens)) {
                if (scan.note.empty()) scan.note = "A token total overflowed";
            }
            if (record.timestamp_ms > scan.latest_ms) scan.latest_ms = record.timestamp_ms;
        }
        check_cancel();
        cache.retain(discovered.files);
        output.scan.wrote_cache = cache.enabled && cache.dirty;
        cache.save(output.warnings);
        publish(true, true);
    } catch (const ScanCancelled&) {
        output.cancelled = true;
        output.records.clear();
    } catch (const std::exception& ex) {
        note_scan_exception(output.scan, output.warnings, ex.what());
    }
    output.scan.total_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return output;
}

}  // namespace burndot
