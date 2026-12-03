#pragma once

// The diagnose text, problem reports, and GitHub issue links.

#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/version.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace burndot {

struct IssueLink {
    bool prefilled = false;
    std::string url;
};

std::string format_diagnose(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language);
// Replaces the home directory, other absolute paths, the home's last segment, and transcript-like lines.
std::string scrub_problem_report(std::string_view text, std::string_view home);
// One known path (a searched folder, a warning's file) as a problem report writes it: "<home>\<path>" under
// the home folder, "<path>" elsewhere, plus a file's plain extension such as ".jsonl". No folder name stays.
std::string scrub_known_path(std::string_view path, std::string_view home);
// The diagnose text with the same scrubbing as a problem report. The GUI shows and copies only this.
std::string format_diagnose_scrubbed(const ScanStats& scan, const std::vector<Warning>& warnings,
                                     std::string_view language);
std::string build_problem_report(const ScanStats& scan, const std::vector<Warning>& warnings, std::string_view language,
                                 std::string_view os_name);
// If the pre-filled URL would be longer than limit, url is the blank issue page and prefilled is false.
IssueLink github_issue_link(std::string_view issue_page, std::string_view title, std::string_view body,
                            int limit = kGithubUrlLimit);

}  // namespace burndot
