#pragma once

// One word for how a source's last scan went, for the Sources page in Settings and the card's notices.
// Pure: reads the scan counts and warnings only.

#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

#include <vector>

namespace burndot {

enum class SourceHealth : unsigned char {
    Ok,             // logs found and read
    NoLogs,         // no agent folder on this computer, or a folder without logs
    FolderMissing,  // the folder BurnDot was pointed at does not exist
    Partial,        // some logs were skipped or read only in part
    Failed,         // reading the source failed
};

// A Failed warning wins over a Partial or Skipped one, which wins over the folder status.
inline SourceHealth source_health(const ScanStats& scan, const std::vector<Warning>& warnings, Source source) {
    bool partial = false;
    for (const auto& warning : warnings) {
        if (!warning.source_set || warning.source != source) continue;
        if (warning.kind == WarningKind::Failed) return SourceHealth::Failed;
        if (warning.kind == WarningKind::Partial || warning.kind == WarningKind::Skipped) partial = true;
    }
    if (partial) return SourceHealth::Partial;
    switch (scan.sources[source_index(source)].status) {
        case SourceStatus::Ok:
            return SourceHealth::Ok;
        case SourceStatus::FolderMissing:
            return SourceHealth::FolderMissing;
        case SourceStatus::NoHome:
        case SourceStatus::NoLogs:
            break;
    }
    return SourceHealth::NoLogs;
}

// The string table id of the word for `health`.
inline const char* source_health_key(SourceHealth health) {
    switch (health) {
        case SourceHealth::Ok:
            return "healthOk";
        case SourceHealth::FolderMissing:
            return "healthFolderMissing";
        case SourceHealth::Partial:
            return "healthPartial";
        case SourceHealth::Failed:
            return "healthFailed";
        case SourceHealth::NoLogs:
            break;
    }
    return "healthNoLogs";
}

}  // namespace burndot
