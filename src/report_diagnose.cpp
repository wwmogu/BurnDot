#include "burndot/burndot.hpp"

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

void replace_all(std::string& text, std::string_view from, std::string_view to) {
    if (from.empty()) return;
    std::string out;
    out.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        if (i + from.size() <= text.size() && text.compare(i, from.size(), from) == 0) {
            out.append(to);
            i += from.size();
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
        const bool posix = text[i] == '/' && i + 1 < text.size() &&
                           ((text[i + 1] >= 'A' && text[i + 1] <= 'Z') || (text[i + 1] >= 'a' && text[i + 1] <= 'z') ||
                            (text[i + 1] >= '0' && text[i + 1] <= '9') || text[i + 1] == '.' || text[i + 1] == '_');
        if (drive || unc || posix) {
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

std::string replace_username(std::string_view text, std::string_view user) {
    if (user.size() < 2) return std::string(text);
    std::string out;
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        const bool word = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!word) {
            out.push_back(text[i]);
            ++i;
            continue;
        }
        std::size_t end = i + 1;
        while (end < text.size()) {
            const unsigned char n = static_cast<unsigned char>(text[end]);
            if (!((n >= 'A' && n <= 'Z') || (n >= 'a' && n <= 'z') || (n >= '0' && n <= '9') || n == '_')) break;
            ++end;
        }
        const std::string_view token = text.substr(i, end - i);
        if (token.size() == user.size() && contains_ci(token, user))
            out += "<user>";
        else
            out.append(token);
        i = end;
    }
    return out;
}

}  // namespace

std::string format_diagnose(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language) {
    std::string out;
    out += tr(language, "diagnoseTitle");
    out += "\n";
    out += tr(language, "homeLabel");
    out += ": ";
    if (scan.home_missing || scan.home.empty())
        out += tr(language, "homeMissing");
    else
        out += scan.home;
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
            out += dir.path.empty() ? std::string(tr(language, "homeMissing")) : dir.path;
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
        if (!source.note.empty()) {
            out += "  ";
            out += source.note;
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
            out += warning.path;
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

std::string scrub_problem_report(std::string_view text, std::string_view home) {
    std::string user;
    for (char c : home) {
        if (c == '/' || c == '\\')
            user.clear();
        else
            user.push_back(c);
    }
    std::string body(text);
    if (home.size() >= 2) {
        replace_all(body, home, "<home>");
        std::string flipped(home);
        for (char& c : flipped) {
            if (c == '/')
                c = '\\';
            else if (c == '\\')
                c = '/';
        }
        if (flipped != home) replace_all(body, flipped, "<home>");
    }
    body = replace_absolute_paths(body);
    body = replace_username(body, user);
    std::string kept;
    std::size_t line_start = 0;
    while (line_start <= body.size()) {
        std::size_t line_end = body.find('\n', line_start);
        if (line_end == std::string::npos) line_end = body.size();
        std::string_view line = std::string_view(body).substr(line_start, line_end - line_start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const bool transcript = contains_ci(line, "transcript") || contains_ci(line, " said:") || line.size() > 240;
        if (transcript)
            kept += "<omitted>";
        else
            kept.append(line);
        if (line_end >= body.size()) break;
        kept.push_back('\n');
        if (line_end > 0 && body[line_end - 1] != '\r' && line_end + 1 < body.size() && false) {
        }
        if (line_end + 1 < body.size() && body[line_end] == '\n') {
            // Preserve a preceding CR by writing CRLF when the source line ended that way.
        }
        const bool crlf = line_end > line_start && body[line_end - 1] == '\r';
        if (!crlf) {
            // The newline was a bare LF. Keep it as LF; the caller already used CRLF when present.
        } else {
            // CR was consumed with the line and not copied. Put it back before the LF we are about to...
            // We already closed the line without CR. Insert CR before the LF just pushed.
            kept.insert(kept.end() - 1, '\r');
        }
        line_start = line_end + 1;
        if (line_start == body.size()) break;
    }
    return kept;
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
    header += format_diagnose(scan, warnings, language);
    return scrub_problem_report(header, scan.home);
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
