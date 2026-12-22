#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"

namespace burndot {
namespace {

std::string lower_ascii(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

}  // namespace

const SourceSpec kSources[] = {
    {Source::Claude, "claude", "claude", 1, SourceCost::Logged, "CLAUDE_CONFIG_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_claude_jsonl(text, file.project, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_claude(std::move(records)); }, true,
     true},
    {Source::Codex, "codex", "codex", 2, SourceCost::Table, "CODEX_HOME", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_codex_jsonl(text, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>& warnings) {
         return dedup_codex(std::move(records), warnings);
     },
     false, true},
    {Source::Grok, "grok", "grok", 4, SourceCost::Logged, "GROK_HOME", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_grok_jsonl(text, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_grok(std::move(records)); }, true,
     true},
    {Source::Pi, "pi", "pi", 8, SourceCost::Logged, "PI_CODING_AGENT_SESSION_DIR", "PI_CODING_AGENT_DIR",
     "PI_AGENT_DIR",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_pi_jsonl(text, file.project, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_pi(std::move(records)); }, false, true},
    {Source::Dsh, "dsh", "dsh", 16, SourceCost::DeepSeek, "DSH_HOME", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_dsh_jsonl(text, file.project, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_dsh(std::move(records)); }, false,
     true},
    {Source::Antigravity, "antigravity", "antigravity", 32, SourceCost::Table, "ANTIGRAVITY_DATA_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_antigravity_jsonl(text, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_antigravity(std::move(records)); },
     false, true},
    {Source::Gemini, "gemini", "gemini", 64, SourceCost::Table, "GEMINI_DATA_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_gemini_chat(text, file.project, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_gemini(std::move(records)); }, false,
     false},
    {Source::Copilot, "copilot", "copilot", 128, SourceCost::Table, "COPILOT_HOME", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_copilot_events(text, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_copilot(std::move(records)); }, false,
     false},
    {Source::Hermes, "hermes", "hermes", 256, SourceCost::Logged, "HERMES_HOME", "", "", nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_hermes(std::move(records)); }, false,
     false,
     SqliteTable{"sessions", hermes_columns(), "",
                 [](const std::vector<std::vector<SqliteValue>>& rows, const LogFile& file, std::string path) {
                     return parse_hermes_sessions(rows, std::move(path), file.mtime_unix_ms);
                 }}},
    {Source::Qwen, "qwen", "qwen", 512, SourceCost::Table, "QWEN_RUNTIME_DIR", "QWEN_HOME", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_qwen_chat(text, file.project, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_qwen(std::move(records)); }, false,
     false},
    {Source::Kimi, "kimi", "kimi", 1024, SourceCost::Table, "KIMI_SHARE_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_kimi_wire(text, file.project, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_kimi(std::move(records)); }, false,
     false},
    {Source::Amp, "amp", "amp", 2048, SourceCost::Table, "AMP_DATA_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_amp_thread(text, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_amp(std::move(records)); }, false,
     false},
    {Source::Droid, "droid", "droid", 4096, SourceCost::Table, "DROID_SESSIONS_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_droid_settings(text, file.session_id, file.project, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_droid(std::move(records)); }, false,
     false},
    {Source::Codebuff, "codebuff", "codebuff", 8192, SourceCost::Table, "CODEBUFF_DATA_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_codebuff_chat(text, file.session_id, file.project, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_codebuff(std::move(records)); }, false,
     false},
    {Source::Cline, "cline", "cline", 16384, SourceCost::Logged, "CLINE_DATA_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_cline_file(text, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_cline(std::move(records)); }, false,
     false},
    {Source::Goose, "goose", "goose", 32768, SourceCost::Table, "GOOSE_PATH_ROOT", "", "", nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_goose(std::move(records)); }, false,
     false,
     SqliteTable{"sessions", goose_columns(), "",
                 [](const std::vector<std::vector<SqliteValue>>& rows, const LogFile& file, std::string path) {
                     return parse_goose_sessions(rows, std::move(path), file.mtime_unix_ms);
                 }},
     ScanDating::AtFileTime},
    {Source::OpenCode, "opencode", "opencode", 65536, SourceCost::Logged, "OPENCODE_DATA_DIR", "XDG_DATA_HOME", "",
     nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_opencode(std::move(records)); }, false,
     false, SqliteTable{nullptr, {}, "", nullptr, read_opencode_database}},
    {Source::Kilo, "kilo", "kilo", 131072, SourceCost::Logged, "KILO_DATA_DIR", "XDG_DATA_HOME", "", nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_kilo(std::move(records)); }, false,
     false, SqliteTable{nullptr, {}, "", nullptr, read_kilo_database}},
    {Source::ZCode, "zcode", "zcode", 262144, SourceCost::Table, "ZCODE_HOME", "", "", nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_zcode(std::move(records)); }, false,
     false, SqliteTable{nullptr, {}, "", nullptr, read_zcode_database}},
    {Source::OpenClaw, "openclaw", "openclaw", 524288, SourceCost::Logged, "OPENCLAW_DIR", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_openclaw_jsonl(text, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_openclaw(std::move(records)); }, false,
     false, SqliteTable{nullptr, {}, "", nullptr, read_openclaw_database}},
    {Source::Omp, "omp", "omp", 1048576, SourceCost::Logged, "PI_CONFIG_DIR", "XDG_DATA_HOME", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_omp_jsonl(text, file.project, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_omp(std::move(records)); }, false,
     false},
    {Source::Devin, "devin", "devin", 2097152, SourceCost::Table, "DEVIN_DATA_DIR", "XDG_DATA_HOME", "", nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_devin(std::move(records)); }, false,
     false, SqliteTable{nullptr, {}, "", nullptr, read_devin_database}},
    {Source::Mux, "mux", "mux", 4194304, SourceCost::Table, "XUM_ROOT", "MUX_ROOT", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_mux_jsonl(text, file.session_id, std::move(path), file.mtime_unix_ms);
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_mux(std::move(records)); }, false,
     false},
    {Source::Zed, "zed", "zed", 8388608, SourceCost::Table, "ZED_DATA_DIR", "XDG_DATA_HOME", "",
     nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_zed(std::move(records)); }, false,
     false, SqliteTable{nullptr, {}, "", nullptr, read_zed_database}, ScanDating::AtRowTime},
    {Source::Forge, "forge", "forge", 16777216, SourceCost::Logged, "FORGE_CONFIG", "", "",
     nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_forge(std::move(records)); },
     false, false, SqliteTable{nullptr, {}, "", nullptr, read_forge_database}, ScanDating::AtRowTime},
    {Source::MistralVibe, "vibe", "vibe", 33554432, SourceCost::Table, "VIBE_HOME", "", "",
     [](std::string_view text, const LogFile& file, std::string path) {
         return parse_vibe_session(text, file, std::move(path));
     },
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_vibe(std::move(records)); }, false,
     false},
    {Source::MiniMax, "minimax", "minimax", 67108864, SourceCost::Table, "MINIMAX_DATA_DIR", "MAVIS_DATA_DIR", "",
     nullptr,
     [](std::vector<UsageRecord> records, std::vector<Warning>&) { return dedup_minimax(std::move(records)); },
     false, false, SqliteTable{nullptr, {}, "", nullptr, read_minimax_database}},
};

std::span<const SourceSpec> source_registry() { return kSources; }

int default_source_mask() {
    int mask = 0;
    for (const auto& spec : kSources) {
        if (spec.on_by_default) mask |= spec.mask_bit;
    }
    return mask;
}

const SourceSpec& source_spec(Source source) {
    const int index = static_cast<int>(source);
    if (index >= 0 && index < kSourceCount) return kSources[index];
    return kSources[0];
}

int source_index(Source source) { return static_cast<int>(source); }

const char* source_name(Source source) { return source_spec(source).key; }

bool source_from_name(std::string_view name, Source& out) {
    const auto lowered = lower_ascii(name);
    for (const auto& spec : kSources) {
        if (lowered == spec.key) {
            out = spec.id;
            return true;
        }
    }
    return false;
}

const char* cost_mode_name(CostMode mode) {
    switch (mode) {
        case CostMode::Auto:
            return "auto";
        case CostMode::Calculate:
            return "calculate";
        case CostMode::Display:
            return "display";
    }
    return "auto";
}

bool cost_mode_from_name(std::string_view name, CostMode& out) {
    const auto lowered = lower_ascii(name);
    if (lowered == "auto")
        out = CostMode::Auto;
    else if (lowered == "calculate")
        out = CostMode::Calculate;
    else if (lowered == "display")
        out = CostMode::Display;
    else
        return false;
    return true;
}

bool speed_from_name(std::string_view name, SpeedTier& out) {
    const auto lowered = lower_ascii(name);
    if (lowered == "auto")
        out = SpeedTier::Auto;
    else if (lowered == "standard")
        out = SpeedTier::Standard;
    else if (lowered == "flex")
        out = SpeedTier::Flex;
    else if (lowered == "fast" || lowered == "priority")
        out = SpeedTier::Fast;
    else if (lowered == "ultrafast")
        out = SpeedTier::Ultrafast;
    else
        return false;
    return true;
}

std::int64_t classified_tokens(const UsageRecord& record) {
    return record.input_tokens + record.output_tokens + record.cache_creation_tokens + record.cache_read_tokens;
}

std::int64_t total_tokens(const UsageRecord& record) { return classified_tokens(record) + record.unexplained_tokens; }

std::int64_t prompt_tokens(const UsageRecord& record) {
    return record.input_tokens + record.cache_creation_tokens + record.cache_read_tokens;
}

}  // namespace burndot
