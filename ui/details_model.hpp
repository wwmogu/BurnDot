#pragma once
#include "ui_strings.hpp"
#include <array>
#include <ctime>
#include "view_text.hpp"
#include "burndot/i18n.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"

namespace ui {
enum class Health { Unknown, Ok, NoLogs, Partial, Failed };
struct DetailSection {
    std::string title, status, files, rows, tokens, latest;
    Health health = Health::Unknown;
};
using DetailSections = std::array<DetailSection, burndot::kSourceCount>;

inline DetailSections detail_sections(const burndot::ScanStats& stats,
                                      const std::vector<burndot::Warning>& warnings, std::string_view lang,
                                      bool available) {
    using namespace burndot;
    DetailSections result{};

    for (const auto& spec : source_registry()) {
        const int i = source_index(spec.id);
        const auto& s = stats.sources[i];
        auto& row = result[i];
        row = {tr(lang, spec.label_key), "—", "—", "—", "—", "—"};
        if (!available) continue;

        row.health = s.status == SourceStatus::Ok ? Health::Ok : Health::NoLogs;
        for (const auto& w : warnings) {
            if (!w.source_set || w.source != spec.id) continue;
            if (w.kind == WarningKind::Failed) {
                row.health = Health::Failed;
                break;
            }
            if (w.kind == WarningKind::Partial || w.kind == WarningKind::Skipped) row.health = Health::Partial;
        }
        switch (row.health) {
            case Health::Ok:
                row.status = tr(lang, "statusOk");
                break;
            case Health::NoLogs:
                row.status = tr(lang, "statusNoLogs");
                break;
            case Health::Partial:
                row.status = tr(lang, "partialTag");
                break;
            case Health::Failed:
                row.status = ui_string(lang, "healthFailed");
                break;
            case Health::Unknown:
                break;
        }
        row.files = grouped(s.files);
        row.rows = grouped(s.rows);
        row.tokens = grouped(s.tokens);
        if (s.latest_ms) {
            const std::time_t t = static_cast<std::time_t>(s.latest_ms / 1000);
            std::tm local{};
            char stamp[40]{};
#if defined(_WIN32)
            const bool ok = localtime_s(&local, &t) == 0;
#else
            const bool ok = localtime_r(&t, &local) != nullptr;
#endif
            if (ok && std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M", &local)) row.latest = stamp;
        }
    }
    return result;
}
}  // namespace ui
