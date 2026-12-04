// One synthetic scan with every hard case of the problem-report scrubber at once (#212). Each shareable
// output, in each language, must drop the synthetic user name, folder names and home path, and keep the
// counts, error text and file kinds. Earlier leaks: #5, #64, #163, #201.

#include "test_runner.hpp"

#include "burndot/diagnose.hpp"
#include "burndot/paths.hpp"
#include "burndot/record.hpp"
#include "burndot/scan.hpp"
#include "burndot/source.hpp"
#include "burndot/version.hpp"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

// The user name has a space, a non-ASCII letter (U+00EB) and mixed case. Built from parts so that the
// personal-data scan does not read these lines as a real home folder.
const std::string kUser = "Zo\xC3\xAB Marlowe";
const std::string kProject = "Orchid Quayside";                     // a folder name with a space
const std::string kCnProject = "\xE6\xA9\xA1\xE6\xA0\x91\xE5\xB2\x9B";  // a folder name in Chinese
const std::string kOutside = "Tidewater Rookery";                   // a drive folder outside the home

// Words that must not appear in any shareable output, compared without ASCII case.
const std::vector<std::string> kSecrets = {
    "zo\xC3\xAB", "marlowe", "orchid", "quayside", "tidewater", "rookery", "ledger", "archive", "heronwood", "ironbark", "mossgate", "kestrel", "wharfside", kCnProject, "users", "/home", "launchpad",
};

struct Layout {
    std::string home;
    char sep;
    std::string outside_root;  // a folder on another drive or mount, not under the home
};

std::string lower_ascii(std::string text) {
    for (char& c : text) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    return text;
}

std::string swap_slashes(std::string text) {
    for (char& c : text) c = c == '\\' ? '/' : c == '/' ? '\\' : c;
    return text;
}

std::string percent_decode(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            out.push_back(static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

struct Fixture {
    burndot::ScanStats scan;
    std::vector<burndot::Warning> warnings;
};

Fixture build(const Layout& at) {
    const char s = at.sep;
    const std::string claude = at.home + s + ".claude" + s + "projects";
    const std::string project = claude + s + kProject;
    const std::string cn = at.home + s + kCnProject + s + "sessions";
    const std::string outside = at.outside_root + kOutside + s + "ledger.archive";  // a dot in a folder name

    Fixture f;
    f.scan.home = at.home;
    for (int i = 0; i < burndot::kSourceCount; ++i) f.scan.sources[i].source = static_cast<burndot::Source>(i);
    f.scan.sources[0].files = 17;
    f.scan.sources[0].bytes = 987654;
    f.scan.sources[0].status = burndot::SourceStatus::Ok;
    f.scan.searched.push_back({burndot::Source::Claude, claude, true, 17});
    f.scan.searched.push_back({burndot::Source::Codex, cn, true, 3});
    f.scan.searched.push_back({burndot::Source::Pi, outside, false, 0});

    // Known paths: a file under a spaced folder, a compressed log in a Chinese folder, a folder off the home.
    burndot::Warning cut{project + s + "chat.jsonl", "line 3 is cut short", burndot::WarningKind::Partial};
    burndot::Warning zst{cn + s + "rollout.jsonl.zst", "frame 2 is damaged", burndot::WarningKind::Partial};
    burndot::Warning dir{outside, "Could not read directory", burndot::WarningKind::Skipped};
    // The same paths quoted in free text: upper case, the other slash, in quotes, and the bare user name.
    std::string upper_home = at.home;
    for (char& c : upper_home) c = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
    burndot::Warning quoted{"", "cannot open " + upper_home + project.substr(at.home.size()) + s + "chat.jsonl" +
                                    " (access denied)",
                            burndot::WarningKind::Failed};
    burndot::Warning slashes{"", "retrying \"" + swap_slashes(cn + s + "rollout.jsonl.zst") + "\" after a timeout",
                             burndot::WarningKind::Failed};
    // A known path directly followed by ':' or by closing punctuation (#218), as libstdc++ filesystem errors write.
    burndot::Warning outside_text{"", "skipped " + outside + ": not a log folder", burndot::WarningKind::Skipped};
    burndot::Warning bracketed{"", "directory iterator cannot open directory: Permission denied [" + outside + "]",
                               burndot::WarningKind::Failed};
    // On POSIX ':' may be part of a folder name, so a known path followed by ":name" is not cut there.
    burndot::Warning colon_name{"", "open " + claude + ":mossgate" + s + "x failed", burndot::WarningKind::Failed};
    // Paths no scan field knows: one under the home whose folder starts with punctuation, one elsewhere.
    burndot::Warning under_home{"", "cannot create " + at.home + s + "(Ironbark)" + s + "cache: disk full",
                                burndot::WarningKind::Failed};
    burndot::Warning stray{"", "stale lock at " + at.outside_root + "heronwood" + s + "lock.tmp ignored",
                           burndot::WarningKind::Info};
    burndot::Warning account{"", "account " + kUser + " has no read access", burndot::WarningKind::Failed};
    // A line that reads like a conversation is dropped whole, words and all.
    burndot::Warning chat{"", "assistant said: ship the launchpad build tonight", burndot::WarningKind::Info};
    f.warnings = {cut, zst, dir, quoted, slashes, outside_text, bracketed, under_home, stray, account, chat};
    if (s == '/') f.warnings.push_back(colon_name);
    // A file system error about a path no scan field knows, with a space in a folder name (#225).
    const std::string unknown = at.home + s + "Kestrel Wharfside" + s + "drafts";
    f.warnings.push_back(burndot::exception_warning(
        std::filesystem::filesystem_error("directory iterator cannot open directory", burndot::path_from_utf8(unknown),
                                          std::make_error_code(std::errc::permission_denied)),
        burndot::WarningKind::Failed));
    return f;
}

void check_shareable(const std::string& name, const std::string& text) {
    const std::string lower = lower_ascii(text);
    for (const auto& secret : kSecrets) {
        if (lower.find(lower_ascii(secret)) != std::string::npos)
            throw test::Fail(name + " still holds \"" + secret + "\":\n" + text);
    }
    // The useful parts stay.
    for (const char* kept : {"987654", "17", "line 3 is cut short", "frame 2 is damaged", "access denied",
                             "Could not read directory", "has no read access", "Permission denied", "cannot open directory", "not a log folder", "disk full", "stale lock", ".jsonl", ".zst", "<home>"}) {
        if (text.find(kept) == std::string::npos) throw test::Fail(name + " lost \"" + kept + "\":\n" + text);
    }
}

}  // namespace

TEST(every_shareable_output_drops_a_hard_synthetic_user_and_keeps_the_useful_parts) {
    const std::vector<Layout> layouts = {
        {"C:\\Users\\" + kUser, '\\', "E:\\"},
        {"/" + std::string("home/") + kUser, '/', "/mnt/"},
    };
    for (const auto& at : layouts) {
        const Fixture f = build(at);
        // The fixture really holds what must go: the unscrubbed --diagnose text shows it.
        const std::string raw = lower_ascii(burndot::format_diagnose(f.scan, f.warnings, "en"));
        CHECK(raw.find("marlowe") != std::string::npos);
        CHECK(raw.find("tidewater") != std::string::npos);
        for (const char* language : {"en", "zh"}) {
            const std::string where = at.home.substr(0, 1) + " " + language + ": ";
            // Report a problem shows, copies and saves exactly build_problem_report's text. The app no longer
            // pre-fills an issue link (#199); the link is checked in case that comes back.
            const std::string report = burndot::build_problem_report(f.scan, f.warnings, language, "Windows");
            const std::string diagnose = burndot::format_diagnose_scrubbed(f.scan, f.warnings, language);
            const auto link = burndot::github_issue_link(burndot::kReportIssueUrl, "Scan failed", report, 1 << 20);
            CHECK(link.prefilled);
            struct Output {
                const char* name;
                std::string text;
            };
            for (const Output& out : {Output{"problem report", report}, Output{"scrubbed diagnose", diagnose},
                                      Output{"issue link", percent_decode(link.url)}}) {
                check_shareable(where + out.name, out.text);
            }
        }
    }
}

TEST(an_exception_warning_moves_file_system_paths_out_of_the_message) {
    const std::string folder = "/" + std::string("home/") + kUser + "/Kestrel Wharfside";
    const std::filesystem::filesystem_error error("cannot open directory", burndot::path_from_utf8(folder),
                                                  std::make_error_code(std::errc::permission_denied));
    const burndot::Warning warning = burndot::exception_warning(error, burndot::WarningKind::Failed);
    CHECK_EQ(warning.path, folder);
    CHECK(warning.message.find("Kestrel") == std::string::npos);
    CHECK(warning.message.find("cannot open directory") != std::string::npos);
    CHECK(warning.kind == burndot::WarningKind::Failed);
    // Any other exception keeps its text.
    const burndot::Warning plain = burndot::exception_warning(std::runtime_error("bad cache"), burndot::WarningKind::Info);
    CHECK_EQ(plain.message, std::string("bad cache"));
    CHECK(plain.path.empty());
}
