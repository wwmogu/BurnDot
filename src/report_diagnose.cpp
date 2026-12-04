#include "burndot/diagnose.hpp"
#include "burndot/i18n.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"
#include "burndot/time.hpp"
#include "burndot/version.hpp"

#include <algorithm>
#include <cstdio>

namespace burndot {
namespace {

bool contains_ci(std::string_view text, std::string_view needle) {
    if (needle.empty() || needle.size() > text.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= text.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            const char a = text[i + j];
            const char b = needle[j];
            const char al = a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a;
            const char bl = b >= 'A' && b <= 'Z' ? static_cast<char>(b - 'A' + 'a') : b;
            if (al != bl) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

// Folds ASCII case and treats '/' and '\\' as the same character, as Windows paths do.
char path_fold(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
    return c == '\\' ? '/' : c;
}

bool path_char(unsigned char c);

// Replaces every occurrence of path, ignoring ASCII case and slash direction. With `whole`, only where the
// path ends there: at the end of the text, a separator, or a character that cannot be in a path.
void replace_path(std::string& text, std::string_view path, std::string_view to, bool whole = false) {
    if (path.empty()) return;
    std::string out;
    out.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        bool match = i + path.size() <= text.size();
        for (std::size_t j = 0; match && j < path.size(); ++j) match = path_fold(text[i + j]) == path_fold(path[j]);
        if (match && whole && i + path.size() < text.size()) {
            const std::size_t at = i + path.size();
            const char next = text[at];
            // A ':' or closing punctuation ends the path when the text goes on with a space, a quote or the
            // end: "<path>: error", "[<path>]" (#218). Elsewhere it can be part of a name, as ':' is on POSIX.
            const bool ends_after = at + 1 == text.size() || !path_char(static_cast<unsigned char>(text[at + 1]));
            const bool closing = next == ']' || next == ')' || next == '}' || next == ',' || next == ';';
            const bool closes = (next == ':' && ends_after) || (closing && (ends_after || text[at + 1] == ':'));
            match = next == '/' || next == '\\' || closes || !path_char(static_cast<unsigned char>(next));
        }
        if (match) {
            out.append(to);
            i += path.size();
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    text.swap(out);
}

bool path_char(unsigned char c) { return c > 32 && c != '"' && c != '\'' && c != '<' && c != '>'; }

std::string replace_absolute_paths(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const bool drive = i + 2 < text.size() &&
                           ((text[i] >= 'A' && text[i] <= 'Z') || (text[i] >= 'a' && text[i] <= 'z')) &&
                           text[i + 1] == ':' && (text[i + 2] == '\\' || text[i + 2] == '/');
        const bool unc = i + 1 < text.size() && text[i] == '\\' && text[i + 1] == '\\';
        // Right after <home>, a separator starts a path whatever the next character is.
        const bool after_home = (text[i] == '/' || text[i] == '\\') && i + 1 < text.size() &&
                                path_char(static_cast<unsigned char>(text[i + 1])) && out.size() >= 6 &&
                                out.compare(out.size() - 6, 6, "<home>") == 0;
        // A path that starts with a slash: POSIX, or what is left of a Windows path after <home>.
        const bool posix = (text[i] == '/' || text[i] == '\\') && i + 1 < text.size() &&
                           ((text[i + 1] >= 'A' && text[i + 1] <= 'Z') || (text[i + 1] >= 'a' && text[i + 1] <= 'z') ||
                            (text[i + 1] >= '0' && text[i + 1] <= '9') || text[i + 1] == '.' || text[i + 1] == '_');
        if (drive || unc || posix || after_home) {
            std::size_t end = i + (unc ? 2 : drive ? 3 : 1);
            while (end < text.size() && path_char(static_cast<unsigned char>(text[end]))) ++end;
            out += "<path>";
            i = end;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

bool ascii_word_byte(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

// Replaces user (ASCII letters in any case) where it stands as a whole name: the bytes on both
// sides are not ASCII letters, digits or '_'. Non-ASCII bytes count as a boundary, so a name in
// Chinese is replaced inside Chinese text too, where words are not split by spaces.
std::string replace_username(std::string_view text, std::string_view user) {
    if (user.size() < 2) return std::string(text);
    std::string out;
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t end = i + user.size();
        const bool starts = i == 0 || !ascii_word_byte(static_cast<unsigned char>(text[i - 1]));
        bool whole = starts && end <= text.size() && contains_ci(text.substr(i, user.size()), user);
        if (whole && end < text.size()) {
            const unsigned char next = static_cast<unsigned char>(text[end]);
            // A UTF-8 continuation byte after the match means the match ended inside a character.
            whole = !ascii_word_byte(next) && (next & 0xC0) != 0x80;
        }
        if (whole) {
            out += "<user>";
            i = end;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

}  // namespace

namespace {

// How a folder or file path is written: as it is (--diagnose), or scrubbed (a problem report).
using PathOut = std::string (*)(std::string_view path, std::string_view home);
std::string path_as_is(std::string_view path, std::string_view) { return std::string(path); }

std::string source_note_text(const ScanStats& scan, const SourceScan& source, std::string_view language,
                             PathOut path_out) {
    switch (source.note) {
        case SourceNote::None:
            return {};
        case SourceNote::NoHome:
            return tr(language, "noHome");
        case SourceNote::TokenOverflow:
            return "A token total overflowed";
        case SourceNote::NoLogsFound:
            break;
    }
    std::string where;
    for (const auto& dir : scan.searched) {
        if (dir.source != source.source) continue;
        if (!where.empty()) where += ", ";
        where += path_out(dir.path, scan.home);
        if (!dir.exists) {
            where += " ";
            where += tr(language, "missingDir");
        }
    }
    return std::string(tr(language, "noWord")) + " " + tr(language, source_name(source.source)) + " " +
           tr(language, "logsFoundAt") + " " + where;
}

}  // namespace

namespace {
std::string diagnose_text(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language,
                          PathOut path_out) {
    std::string out;
    out += tr(language, "diagnoseTitle");
    out += "\n";
    out += tr(language, "homeLabel");
    out += ": ";
    if (scan.home_missing || scan.home.empty())
        out += tr(language, "homeMissing");
    else
        out += path_out == path_as_is ? scan.home : std::string("<home>");
    out += "\n";
    out += tr(language, "cutoffLabel");
    out += ": ";
    if (scan.recent_cutoff_ms <= 0)
        out += tr(language, "cutoffNone");
    else
        out += format_rfc3339_utc(scan.recent_cutoff_ms);
    out += "\n";
    out += tr(language, "writesLabel");
    out += ": ";
    out += scan.wrote_cache ? tr(language, "writesCache") : tr(language, "writesNone");
    out += "\n";
    for (const auto& source : scan.sources) {
        out += "\n";
        out += tr(language, source_name(source.source));
        out += "\n  ";
        out += tr(language, "filesLabel");
        out += " ";
        out += std::to_string(source.files);
        out += "  ";
        out += tr(language, "notOpened");
        out += " ";
        out += std::to_string(source.not_opened);
        out += "  ";
        out += tr(language, "recentLabel");
        out += " ";
        out += std::to_string(source.recent_files);
        out += "  ";
        out += tr(language, "olderLabel");
        out += " ";
        out += std::to_string(source.deferred_files);
        out += "  ";
        out += tr(language, "bytesLabel");
        out += " ";
        out += std::to_string(source.bytes);
        out += "\n  ";
        out += tr(language, "discoverLabel");
        out += " ";
        char timing[64];
        std::snprintf(timing, sizeof(timing), "%.1f ms", source.discover_ms);
        out += timing;
        out += "  ";
        out += tr(language, "parseLabel");
        out += " ";
        std::snprintf(timing, sizeof(timing), "%.1f ms", source.parse_ms);
        out += timing;
        out += "\n  ";
        out += tr(language, "rowsLabel");
        out += " ";
        out += std::to_string(source.rows);
        out += "  ";
        out += tr(language, "tokens");
        out += " ";
        out += std::to_string(source.tokens);
        out += "\n  ";
        out += tr(language, "latestLabel");
        out += " ";
        if (source.latest_ms > 0)
            out += format_rfc3339_utc(source.latest_ms);
        else
            out += tr(language, "latestNone");
        out += "\n";
        bool any = false;
        for (const auto& dir : scan.searched) {
            if (dir.source != source.source) continue;
            any = true;
            out += "  ";
            out += tr(language, "searched");
            out += " ";
            out += dir.path.empty() ? std::string(tr(language, "homeMissing")) : path_out(dir.path, scan.home);
            out += dir.exists ? "  " : "  ";
            out += dir.exists ? tr(language, "existsYes") : tr(language, "missingDir");
            out += "  ";
            out += tr(language, "filesLabel");
            out += " ";
            out += std::to_string(dir.files);
            out += "\n";
        }
        if (!any) {
            out += "  ";
            out += tr(language, "noHome");
            out += "\n";
        }
        if (const std::string note = source_note_text(scan, source, language, path_out); !note.empty()) {
            out += "  ";
            out += note;
            out += "\n";
        }
        out += "  ";
        out += tr(language, "statusLabel");
        out += " ";
        const char* status_id = "statusOk";
        if (source.status == SourceStatus::NoHome)
            status_id = "statusNoHome";
        else if (source.status == SourceStatus::FolderMissing)
            status_id = "statusMissing";
        else if (source.status == SourceStatus::NoLogs)
            status_id = "statusNoLogs";
        out += tr(language, status_id);
        out += "\n";
    }
    if (!scan.unpriced_models.empty()) {
        out += "\n";
        out += tr(language, "unpriced");
        out += "\n";
        for (const auto& model : scan.unpriced_models) {
            out += "  ";
            out += model;
            out += "\n";
        }
    }
    out += "\n";
    out += tr(language, "warningsLabel");
    out += " ";
    out += std::to_string(warnings.size());
    out += "\n";
    for (const auto& warning : warnings) {
        out += "  ";
        if (!warning.path.empty()) {
            out += path_out(warning.path, scan.home);
            out += ": ";
        }
        out += warning.message;
        out += "\n";
    }
    char total[64];
    std::snprintf(total, sizeof(total), "%.1f ms", scan.total_ms);
    out += tr(language, "totalLabel");
    out += " ";
    out += total;
    out += "\n";
    std::string crlf;
    crlf.reserve(out.size() + 8);
    for (char c : out) {
        if (c == '\n')
            crlf += "\r\n";
        else
            crlf.push_back(c);
    }
    return crlf;
}
}  // namespace

std::string format_diagnose(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language) {
    return diagnose_text(scan, warnings, language, path_as_is);
}

std::string scrub_known_path(std::string_view path, std::string_view home) {
    if (path.empty()) return {};
    // Under the home folder: "<home>" and the separator after it; elsewhere nothing of the path at all.
    std::string out = "<path>";
    if (home.size() >= 2 && path.size() > home.size()) {
        bool under = true;
        for (std::size_t i = 0; under && i < home.size(); ++i) under = path_fold(path[i]) == path_fold(home[i]);
        const char sep = path[home.size()];
        if (under && (sep == '/' || sep == '\\')) out = std::string("<home>") + sep + "<path>";
    }
    // A file keeps its extension when it is one of the kinds BurnDot reads; any other suffix (a folder's
    // "acme.client") could be part of a name.
    static constexpr std::string_view kKnown[] = {"jsonl", "json", "zst", "log", "txt", "db", "sqlite"};
    const std::size_t dot = path.find_last_of('.');
    const std::size_t slash = path.find_last_of("/\\");
    if (dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash + 1)) {
        const std::string_view ext = path.substr(dot + 1);
        for (const auto known : kKnown) {
            if (ext.size() != known.size()) continue;
            bool same = true;
            for (std::size_t i = 0; same && i < ext.size(); ++i) same = path_fold(ext[i]) == known[i];
            if (same) out += "." + std::string(known);
        }
    }
    return out;
}

std::string scrub_problem_report(std::string_view text, std::string_view home) {
    std::string user;
    for (char c : home) {
        if (c == '/' || c == '\\')
            user.clear();
        else
            user.push_back(c);
    }
    std::string body(text);
    // Windows paths ignore case and accept either slash, so C:\Users\Alice and c:/users/alice are the same home.
    if (home.size() >= 2) replace_path(body, home, "<home>");
    body = replace_absolute_paths(body);
    body = replace_username(body, user);
    std::string kept;
    std::size_t line_start = 0;
    while (line_start <= body.size()) {
        std::size_t line_end = body.find('\n', line_start);
        if (line_end == std::string::npos) line_end = body.size();
        std::string_view line = std::string_view(body).substr(line_start, line_end - line_start);
        const bool crlf = !line.empty() && line.back() == '\r';
        if (crlf) line.remove_suffix(1);
        const bool transcript = contains_ci(line, "transcript") || contains_ci(line, " said:") || line.size() > 240;
        if (transcript)
            kept += "<omitted>";
        else
            kept.append(line);
        if (line_end >= body.size()) break;
        // Keep each line ending as it was: CRLF stays CRLF, a bare LF stays LF.
        kept += crlf ? "\r\n" : "\n";
        line_start = line_end + 1;
        if (line_start == body.size()) break;
    }
    return kept;
}

namespace {
// Known paths (searched folders, warning paths) are written scrubbed where they are printed. A warning
// message may quote one of them too: those are replaced by the same scrubbed text before the pattern pass,
// which stays as the backstop for any other path in free text.
std::string scrubbed_diagnose(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language,
                              std::string text) {
    std::vector<std::string> known;
    for (const auto& dir : scan.searched)
        if (!dir.path.empty()) known.push_back(dir.path);
    for (const auto& warning : warnings)
        if (!warning.path.empty()) known.push_back(warning.path);
    std::sort(known.begin(), known.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
    for (const auto& path : known) replace_path(text, path, scrub_known_path(path, scan.home), true);
    (void)language;
    return scrub_problem_report(text, scan.home);
}
}  // namespace

std::string format_diagnose_scrubbed(const ScanStats& scan, const std::vector<Warning>& warnings,
                                     std::string_view language) {
    return scrubbed_diagnose(scan, warnings, language, diagnose_text(scan, warnings, language, scrub_known_path));
}

std::string build_problem_report(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language,
                                 std::string_view os_name) {
    std::string header = "BurnDot ";
    header += kVersion;
    header += "\r\nOS: ";
    header += os_name;
    header += "\r\nLanguage: ";
    header += language;
    header += "\r\n";
    header += diagnose_text(scan, warnings, language, scrub_known_path);
    return scrubbed_diagnose(scan, warnings, language, header);
}

std::string percent_encode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                           c == '_' || c == '.' || c == '~';
        if (plain)
            out.push_back(static_cast<char>(c));
        else {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

IssueLink github_issue_link(std::string_view issue_page, std::string_view title, std::string_view body, int limit) {
    IssueLink link;
    const std::string prefilled =
        std::string(issue_page) + "?title=" + percent_encode(title) + "&body=" + percent_encode(body);
    if (limit < 0) limit = 0;
    if (static_cast<int>(prefilled.size()) > limit) {
        link.prefilled = false;
        link.url = std::string(issue_page);
        return link;
    }
    link.prefilled = true;
    link.url = prefilled;
    return link;
}

}  // namespace burndot
