#pragma once

// Log sources: the registry of supported agents, and cost-mode and speed-tier names.

#include "burndot/sqlite_value.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

// Stable order. Mask bit 1 << index is what settings.json has stored since 0.2.2
// for Claude, Codex, and Grok. Pi, DeepSeek Harness, Antigravity, Gemini CLI, Copilot CLI, Hermes Agent, Qwen Code,
// Kimi, Amp, Droid, Codebuff, Cline, Goose, OpenCode, Kilo, ZCode, OpenClaw, oh-my-pi, Devin, Mux, Zed, Forge,
// Mistral Vibe and MiniMax Code use the next bits.
enum class Source {
    Claude = 0,
    Codex = 1,
    Grok = 2,
    Pi = 3,
    Dsh = 4,
    Antigravity = 5,
    Gemini = 6,
    Copilot = 7,
    Hermes = 8,
    Qwen = 9,
    Kimi = 10,
    Amp = 11,
    Droid = 12,
    Codebuff = 13,
    Cline = 14,
    Goose = 15,
    OpenCode = 16,
    Kilo = 17,
    ZCode = 18,
    OpenClaw = 19,
    Omp = 20,
    Devin = 21,
    Mux = 22,
    Zed = 23,
    Forge = 24,
    MistralVibe = 25,
    MiniMax = 26
};
inline constexpr int kSourceCount = 27;
inline constexpr int kAllSourceMask = (1 << kSourceCount) - 1;
// settings.json keeps the sources on the ball as bits of one int, and the window's control ids leave room
// for this many sources.
inline constexpr int kMaxSourceCount = 31;
static_assert(kSourceCount <= kMaxSourceCount, "the ballSources mask and the control ids hold 31 sources");

// Logged: auto and display use a cost recorded in the log. Table: the price snapshot.
// DeepSeek: the dated peak/off-peak table, never a cost from the log.
enum class SourceCost { Logged, Table, DeepSeek };

// How a source that stores only running totals per conversation, with no time per request, dates the growth
// a later read finds (#319; date_by_scans in scan.hpp). None: every row keeps the time its parser gives it.
// AtRowTime: the growth is dated at the row's own time, the conversation's last update (Zed, Forge).
// AtFileTime: the row's time is the session's start, so the growth is dated when the database last changed
// (Goose).
enum class ScanDating { None, AtRowTime, AtFileTime };

struct LogFile;
struct ParseResult;
struct UsageRecord;
struct Warning;

// Parses one log's text. file carries the project and session id found by discovery; path is the
// path shown in warnings and stored on each row.
using SourceParseFn = ParseResult (*)(std::string_view text, const LogFile& file, std::string path);
// Parses the rows a SQLite source's query returned, one value per name in SqliteTable::columns.
using SourceRowsFn = ParseResult (*)(const std::vector<std::vector<SqliteValue>>& rows, const LogFile& file,
                                     std::string path);
// Removes rows that one source writes more than once. May add warnings.
using SourceDedupFn = std::vector<UsageRecord> (*)(std::vector<UsageRecord> records, std::vector<Warning>& warnings);

// Reads a SQLite source with its own read-only queries, for a schema that one SELECT of one table cannot
// cover (joins, two generations of tables, JSON fields).
using SourceDbFn = ParseResult (*)(SqliteSource& db, const LogFile& file, std::string path);

// A source whose usage is in a SQLite database rather than a log. The database is opened read-only
// (SqliteReader) and one SELECT reads the named columns of one table; a column the table lacks (an older
// schema) reads as NULL. Nothing else in the database is read. A source with read set runs its own queries
// instead, written by BurnDot and never taken from the database; table, columns and parse are then unused.
struct SqliteTable {
    const char* table = nullptr;
    std::span<const char* const> columns;
    const char* where = "";  // optional condition, written by BurnDot, never from the database
    SourceRowsFn parse = nullptr;
    SourceDbFn read = nullptr;
};

struct SourceSpec {
    Source id = Source::Claude;
    const char* key = "";
    const char* label_key = "";
    int mask_bit = 0;
    SourceCost cost = SourceCost::Table;
    // Environment variables consulted for the default directory, highest priority first.
    const char* env0 = "";
    const char* env1 = "";
    const char* env2 = "";
    SourceParseFn parse = nullptr;
    SourceDedupFn dedup = nullptr;
    // True when every row is self-contained, so a grown log can be read from where the cache stopped.
    // Pi and DeepSeek Harness carry session state on earlier lines and are always read whole.
    bool tail_reads = false;
    // Counted on the ball and card when settings.json has no "ballSources" yet. Only the six sources
    // BurnDot read before #246 start on; every source added since starts off until the user turns it on.
    bool on_by_default = false;
    // Set for a source read from SQLite; parse is then unused, unless the source has both kinds of file
    // (OpenClaw): then only its .sqlite files are read as databases.
    SqliteTable sqlite{};
    ScanDating dating = ScanDating::None;
};

std::span<const SourceSpec> source_registry();
// The mask bits of the sources that start on (SourceSpec::on_by_default).
int default_source_mask();
const SourceSpec& source_spec(Source source);
int source_index(Source source);

const char* source_name(Source source);
bool source_from_name(std::string_view name, Source& out);

enum class CostMode { Auto, Calculate, Display };

bool cost_mode_from_name(std::string_view name, CostMode& out);
const char* cost_mode_name(CostMode mode);

// Codex service-tier override. Auto uses the tier recorded on each event.
enum class SpeedTier { Auto, Standard, Flex, Fast, Ultrafast };

bool speed_from_name(std::string_view name, SpeedTier& out);

}  // namespace burndot
