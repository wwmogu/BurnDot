#include "burndot/burndot.hpp"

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
    {Source::Claude, "claude", "claude", 1, SourceCost::Logged, "CLAUDE_CONFIG_DIR", "", ""},
    {Source::Codex, "codex", "codex", 2, SourceCost::Table, "CODEX_HOME", "", ""},
    {Source::Grok, "grok", "grok", 4, SourceCost::Logged, "GROK_HOME", "", ""},
    {Source::Pi, "pi", "pi", 8, SourceCost::Logged, "PI_CODING_AGENT_SESSION_DIR", "PI_CODING_AGENT_DIR",
     "PI_AGENT_DIR"},
    {Source::Dsh, "dsh", "dsh", 16, SourceCost::DeepSeek, "DSH_HOME", "", ""},
};

std::span<const SourceSpec> source_registry() { return kSources; }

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
