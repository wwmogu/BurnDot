#include "test_runner.hpp"

#include "burndot/diagnose.hpp"
#include "burndot/source_health.hpp"

#include <string>
#include <vector>

namespace {
using burndot::Source;
using burndot::SourceHealth;

burndot::Warning warning_for(Source source, burndot::WarningKind kind) {
    burndot::Warning w("/home/alice/log.jsonl", "x", kind);
    w.source = source;
    w.source_set = true;
    return w;
}

TEST(source_health_follows_status_and_warnings) {
    burndot::ScanStats scan;
    scan.sources[burndot::source_index(Source::Claude)].status = burndot::SourceStatus::Ok;
    scan.sources[burndot::source_index(Source::Codex)].status = burndot::SourceStatus::FolderMissing;
    scan.sources[burndot::source_index(Source::Grok)].status = burndot::SourceStatus::NoHome;
    scan.sources[burndot::source_index(Source::Pi)].status = burndot::SourceStatus::Ok;
    std::vector<burndot::Warning> warnings;
    CHECK(burndot::source_health(scan, warnings, Source::Claude) == SourceHealth::Ok);
    CHECK(burndot::source_health(scan, warnings, Source::Codex) == SourceHealth::FolderMissing);
    CHECK(burndot::source_health(scan, warnings, Source::Grok) == SourceHealth::NoLogs);
    CHECK(burndot::source_health(scan, warnings, Source::Dsh) == SourceHealth::NoLogs);
    warnings.push_back(warning_for(Source::Pi, burndot::WarningKind::Skipped));
    warnings.push_back(burndot::Warning("/home/alice/x", "not tied to a source", burndot::WarningKind::Failed));
    CHECK(burndot::source_health(scan, warnings, Source::Pi) == SourceHealth::Partial);
    CHECK(burndot::source_health(scan, warnings, Source::Claude) == SourceHealth::Ok);
    warnings.push_back(warning_for(Source::Pi, burndot::WarningKind::Failed));
    CHECK(burndot::source_health(scan, warnings, Source::Pi) == SourceHealth::Failed);
    warnings.push_back(warning_for(Source::Claude, burndot::WarningKind::Info));
    CHECK(burndot::source_health(scan, warnings, Source::Claude) == SourceHealth::Ok);
}

TEST(source_health_keys_are_distinct) {
    const SourceHealth all[] = {SourceHealth::Ok, SourceHealth::NoLogs, SourceHealth::FolderMissing,
                                SourceHealth::Partial, SourceHealth::Failed};
    for (std::size_t i = 0; i < 5; ++i)
        for (std::size_t j = i + 1; j < 5; ++j)
            CHECK(std::string(burndot::source_health_key(all[i])) != burndot::source_health_key(all[j]));
}

// The Sources page shows each searched folder through the problem-report scrubber.
TEST(sources_page_folders_hide_the_home_folder) {
    for (const auto& [path, home] : {std::pair<std::string, std::string>{"/home/alice/.claude/projects", "/home/alice"},
                                     {"C:\\Users\\alice\\.codex\\sessions", "C:\\Users\\alice"}}) {
        const std::string shown = burndot::scrub_problem_report(path, home);
        CHECK(shown.find("alice") == std::string::npos);
        CHECK(shown.find("<home>") != std::string::npos);
    }
}
}  // namespace
