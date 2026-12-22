#include "burndot/discover.hpp"
#include "burndot/parse.hpp"
#include "burndot/paths.hpp"
#include "burndot/record.hpp"
#include "burndot/source.hpp"
#include "burndot/sqlite_read.hpp"

#include "json_util.hpp"

#include "zstd.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <system_error>
#include <thread>

#include <stdio.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <share.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace burndot {
namespace {

// Largest log BurnDot holds in memory: a plain log on disk, or a .jsonl.zst log after decompression.
constexpr std::uintmax_t kMaxLogBytes = 512ull * 1024ull * 1024ull;
constexpr std::uintmax_t kMaxCompanionBytes = 16ull * 1024ull * 1024ull;

std::string lower_copy(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

bool blocked_name(const std::string& name) {
    const std::string lowered = lower_copy(name);
    static const char* exact[] = {
        "auth.json", "credentials.json", ".credentials.json", "cookies.txt", "cookies.json", ".claude.json",
        ".netrc",    "id_rsa",           "id_ed25519",        "token.json",  "secrets.json", "config.toml",
    };
    for (const char* item : exact) {
        if (lowered == item) return true;
    }
    if (lowered.find("credential") != std::string::npos) return true;
    if (lowered.find("cookie") != std::string::npos) return true;
    if (lowered.find("password") != std::string::npos) return true;
    if (lowered.size() >= 4 && lowered.compare(lowered.size() - 4, 4, ".pem") == 0) return true;
    return false;
}

// The name filter applies to the file name only. Folder names such as a Claude project folder
// ("-home-alice-cookie-clicker") are user text, so only exact credential folder names block a path.
bool blocked_path(const std::filesystem::path& path) {
    const auto parent = path.parent_path();
    for (const auto& part : parent) {
        const std::string name = lower_copy(path_to_utf8(part));
        if (name == ".ssh" || name == "cookies" || name == "credentials") return true;
    }
    return blocked_name(path_to_utf8(path.filename()));
}

bool ends_with(const std::string& text, const char* suffix) {
    const std::size_t n = std::strlen(suffix);
    return text.size() >= n && text.compare(text.size() - n, n, suffix) == 0;
}

std::string trim_ends(std::string text) {
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r')) ++begin;
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) --end;
    return text.substr(begin, end - begin);
}

std::vector<std::string> split_list(const std::string& text) {
    std::vector<std::string> parts;
    std::string current;
    for (char c : text) {
        if (c == ',') {
            current = trim_ends(std::move(current));
            if (!current.empty()) parts.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    current = trim_ends(std::move(current));
    if (!current.empty()) parts.push_back(current);
    return parts;
}

std::filesystem::path expand_user(std::string text, const std::filesystem::path& home) {
    if (text == "~") return home;
    if (text.size() >= 2 && text[0] == '~' && (text[1] == '/' || text[1] == '\\')) {
        return home / path_from_utf8(std::string_view(text).substr(2));
    }
    return path_from_utf8(text);
}

#if defined(_WIN32)
std::string wide_utf8(const wchar_t* text) {
    if (!text || !*text) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string out(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
    return out;
}

std::int64_t filetime_unix_ns(const FILETIME& stamp) {
    ULARGE_INTEGER value;
    value.LowPart = stamp.dwLowDateTime;
    value.HighPart = stamp.dwHighDateTime;
    constexpr std::uint64_t kEpoch = 116444736000000000ULL;
    if (value.QuadPart < kEpoch) return 0;
    return static_cast<std::int64_t>((value.QuadPart - kEpoch) * 100ULL);
}
#endif

// Qwen Code names a chat <session id>.jsonl, the id 32 to 36 hex digits and dashes. Its other files in
// chats/ (a session's .ledger.jsonl, .runtime.json) are not chats.
bool qwen_chat_name(const std::string& lower) {
    if (!ends_with(lower, ".jsonl")) return false;
    const std::size_t stem = lower.size() - 6;
    if (stem < 32 || stem > 36) return false;
    return std::all_of(lower.begin(), lower.begin() + static_cast<std::ptrdiff_t>(stem),
                       [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-'; });
}

// <session>.jsonl, and the copies OpenClaw keeps when a session is deleted or reset:
// <session>.jsonl.deleted.<time> and <session>.jsonl.reset.<time>.
bool openclaw_transcript_name(const std::string& lower) {
    const auto at = lower.find(".jsonl");
    if (at == std::string::npos || at == 0) return false;
    const std::string_view rest = std::string_view(lower).substr(at);
    return rest == ".jsonl" || rest.starts_with(".jsonl.deleted.") || rest.starts_with(".jsonl.reset.");
}

bool wanted_log(Source source, const std::string& filename) {
    const std::string lower = lower_copy(filename);
    const bool zst = ends_with(lower, ".jsonl.zst");
    const bool jsonl = ends_with(lower, ".jsonl") || zst;
    if (source == Source::Grok) return lower == "updates.jsonl";
    if (source == Source::Gemini) return ends_with(lower, ".jsonl") || ends_with(lower, ".json");
    if (source == Source::Copilot) return lower == "events.jsonl";
    if (source == Source::Qwen) return qwen_chat_name(lower);
    if (source == Source::Kimi) return lower == "wire.jsonl";
    if (source == Source::Amp) return lower.size() > 7 && lower.starts_with("t-") && ends_with(lower, ".json");
    if (source == Source::Droid) return lower.size() > 14 && ends_with(lower, ".settings.json");
    if (source == Source::Codebuff) return lower == "chat-messages.json";
    if (source == Source::Cline) return lower == "ui_messages.json" || ends_with(lower, ".messages.json");
    if (source == Source::OpenClaw) return openclaw_transcript_name(lower);
    if (source == Source::Mux)
        return lower == "chat.jsonl" || lower == "chat-archive.jsonl" || lower == "headless-usage.jsonl";
    if (source == Source::Codex) return jsonl;
    return ends_with(lower, ".jsonl") && !zst;
}

bool skip_directory_name(const std::string& name) {
    const std::string lower = lower_copy(name);
    return lower == ".git" || lower == "node_modules" || lower == ".ssh" || lower == "credentials";
}

void tick_walk(WalkTick* tick) {
    if (!tick) return;
    ++tick->seen;
    if (!tick->status || !*tick->status || tick->seen % 128 != 0) return;
    (*tick->status)(std::string(tick->label) + " " + std::to_string(tick->seen));
}

// A log-like file that the credential filter refuses is reported, not dropped silently.
// Returns 1 when the file is counted as listed and not opened.
int note_blocked(const std::filesystem::path& path, Source source, std::vector<Warning>& warnings) {
    Warning warning;
    warning.path = path_to_utf8(path);
    warning.message = "Skipped a log with a credential-like name";
    warning.kind = WarningKind::Skipped;
    warning.source = source;
    warning.source_set = true;
    warnings.push_back(std::move(warning));
    return 1;
}

int consider_file(const std::filesystem::path& path, Source source, std::uintmax_t size, std::int64_t mtime_ns,
                  std::int64_t mtime_unix_ms, const std::string& project, std::vector<LogFile>& out,
                  std::vector<Warning>& warnings) {
    const std::string filename = path_to_utf8(path.filename());
    if (!wanted_log(source, filename)) return 0;
    if (blocked_path(path)) return note_blocked(path, source, warnings);
    LogFile file;
    file.path = path;
    file.source = source;
    file.size = size;
    file.mtime_ns = mtime_ns;
    file.mtime_unix_ms = mtime_unix_ms;
    if (source == Source::Claude) file.project = project;
    if (source == Source::Grok || source == Source::Copilot)
        file.session_id = path_to_utf8(path.parent_path().filename());
    if (source == Source::Qwen || source == Source::Amp) file.session_id = path_to_utf8(path.stem());
    out.push_back(std::move(file));
    return 0;
}

#if defined(_WIN32)
// Win32 file calls fail on paths of MAX_PATH (260) characters or more unless they carry the
// \\?\ prefix, which needs an absolute path with backslashes and no "." or ".." parts.
std::wstring win_api_path(const std::filesystem::path& path) {
    std::wstring text = path.wstring();
    if (text.size() < MAX_PATH - 12 || text.rfind(L"\\\\?\\", 0) == 0) return text;
    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    if (error) return text;
    text = absolute.lexically_normal().make_preferred().wstring();
    if (text.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + text.substr(2);
    return L"\\\\?\\" + text;
}

void walk_files(const std::filesystem::path& root, const Source source, std::vector<LogFile>& out,
                std::vector<Warning>& warnings, const std::wstring& project, int depth, int& blocked, WalkTick* tick) {
    WIN32_FIND_DATAW data;
    const std::wstring pattern = win_api_path(root) + L"\\*";
    HANDLE handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                     FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) {
        warnings.push_back({path_to_utf8(root), "Could not read directory", WarningKind::Info});
        return;
    }
    do {
        if (data.cFileName[0] == L'.' &&
            (data.cFileName[1] == L'\0' || (data.cFileName[1] == L'.' && data.cFileName[2] == L'\0'))) {
            continue;
        }
        const bool directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const bool reparse = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        if (reparse) continue;
        const auto child = root / data.cFileName;
        const std::string name = wide_utf8(data.cFileName);
        tick_walk(tick);
        if (directory) {
            if (skip_directory_name(name)) continue;
            std::wstring next = project;
            if (source == Source::Claude && depth == 0) next = data.cFileName;
            walk_files(child, source, out, warnings, next, depth + 1, blocked, tick);
            continue;
        }
        ULARGE_INTEGER bytes;
        bytes.LowPart = data.nFileSizeLow;
        bytes.HighPart = data.nFileSizeHigh;
        const auto mtime_ns = filetime_unix_ns(data.ftLastWriteTime);
        std::string project_utf8;
        if (source == Source::Claude && !project.empty()) project_utf8 = wide_utf8(project.c_str());
        blocked +=
            consider_file(child, source, bytes.QuadPart, mtime_ns, mtime_ns / 1000000LL, project_utf8, out, warnings);
    } while (FindNextFileW(handle, &data));
    FindClose(handle);
}
#else
void walk_files(const std::filesystem::path& root, const Source source, std::vector<LogFile>& out,
                std::vector<Warning>& warnings, const std::string& project, int depth, int& blocked, WalkTick* tick) {
    DIR* directory = opendir(root.c_str());
    if (!directory) {
        warnings.push_back({path_to_utf8(root), "Could not read directory", WarningKind::Info});
        return;
    }
    while (dirent* entry = readdir(directory)) {
        const char* name = entry->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) continue;
        const auto child = root / name;
        struct stat info;
        if (fstatat(dirfd(directory), name, &info, AT_SYMLINK_NOFOLLOW) != 0) continue;
        if (S_ISLNK(info.st_mode)) continue;
        tick_walk(tick);
        if (S_ISDIR(info.st_mode)) {
            if (skip_directory_name(name)) continue;
            std::string next = project;
            if (source == Source::Claude && depth == 0) next = name;
            walk_files(child, source, out, warnings, next, depth + 1, blocked, tick);
            continue;
        }
        if (!S_ISREG(info.st_mode)) continue;
        const auto mtime_ns = static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000000000LL +
                              static_cast<std::int64_t>(info.st_mtim.tv_nsec);
        blocked += consider_file(child, source, static_cast<std::uintmax_t>(info.st_size), mtime_ns,
                                 mtime_ns / 1000000LL, project, out, warnings);
    }
    closedir(directory);
}
#endif

// Returns the number of log-like files that were listed and refused by the credential filter.
int walk_files(const std::filesystem::path& root, const Source source, std::vector<LogFile>& out,
               std::vector<Warning>& warnings, WalkTick* tick) {
    int blocked = 0;
#if defined(_WIN32)
    walk_files(root, source, out, warnings, std::wstring(), 0, blocked, tick);
#else
    walk_files(root, source, out, warnings, std::string(), 0, blocked, tick);
#endif
    return blocked;
}

std::filesystem::path claude_projects_dir(const std::filesystem::path& root) {
    std::error_code error;
    if (std::filesystem::is_directory(root / "projects", error)) return root / "projects";
    return root;
}

struct CodexCandidate {
    LogFile file;
    std::string key;
    bool archived = false;
    bool compressed = false;
};

// UTF-8 with '/' separators on every platform. generic_string() uses the ANSI code page on Windows.
std::string generic_utf8(const std::filesystem::path& path) {
    std::string text = path_to_utf8(path);
#if defined(_WIN32)
    std::replace(text.begin(), text.end(), '\\', '/');
#endif
    return text;
}

std::string rollout_key(const std::filesystem::path& path) {
    std::string name = generic_utf8(path);
    if (ends_with(lower_copy(name), ".zst")) name.resize(name.size() - 4);
    return name;
}

int collect_codex_home(const std::filesystem::path& home, std::vector<LogFile>& out, std::vector<Warning>& warnings,
                       WalkTick* tick) {
    std::error_code error;
    const auto sessions = home / "sessions";
    const auto archived = home / "archived_sessions";
    const bool has_sessions = std::filesystem::is_directory(sessions, error);
    const bool has_archived = std::filesystem::is_directory(archived, error);
    std::vector<CodexCandidate> candidates;
    int blocked = 0;
    auto take = [&](const std::filesystem::path& root, bool is_archived) {
        std::vector<LogFile> found;
        blocked += walk_files(root, Source::Codex, found, warnings, tick);
        for (auto& file : found) {
            std::error_code rel_error;
            auto relative = std::filesystem::relative(file.path, root, rel_error);
            CodexCandidate candidate;
            candidate.file = std::move(file);
            candidate.archived = is_archived;
            const auto name = lower_copy(path_to_utf8(candidate.file.path.filename()));
            candidate.compressed = ends_with(name, ".jsonl.zst");
            candidate.key = rel_error ? rollout_key(candidate.file.path) : rollout_key(relative);
            candidates.push_back(std::move(candidate));
        }
    };
    if (!has_sessions && !has_archived) {
        take(home, false);
    } else {
        if (has_sessions) take(sessions, false);
        if (has_archived) take(archived, true);
    }
    std::sort(candidates.begin(), candidates.end(), [](const CodexCandidate& a, const CodexCandidate& b) {
        if (a.key != b.key) return a.key < b.key;
        if (a.archived != b.archived) return !a.archived;
        if (a.compressed != b.compressed) return !a.compressed;
        return a.file.path < b.file.path;
    });
    int skipped = blocked;
    for (std::size_t i = 0; i < candidates.size();) {
        std::size_t j = i + 1;
        while (j < candidates.size() && candidates[j].key == candidates[i].key) ++j;
        const CodexCandidate* best = &candidates[i];
        for (std::size_t k = i + 1; k < j; ++k) {
            const auto& item = candidates[k];
            if (best->archived && !item.archived)
                best = &item;
            else if (best->archived == item.archived && best->compressed && !item.compressed)
                best = &item;
        }
        out.push_back(best->file);
        skipped += static_cast<int>(j - i - 1);
        i = j;
    }
    return skipped;
}

// Opens a regular log file read-only (no symlinks, no reparse points, no credential-like names) and
// returns it with its length. Returns nullptr and sets error otherwise.
FILE* open_log(const std::filesystem::path& path, std::int64_t& length, std::string& error) {
    if (blocked_path(path)) {
        error = "Refusing to read a credential-like path";
        return nullptr;
    }
#if defined(_WIN32)
    const std::wstring api_path = win_api_path(path);
    const DWORD attributes = GetFileAttributesW(api_path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        error = "Refusing to read a non-regular file or a symlink";
        return nullptr;
    }
    // _wfopen_s denies write sharing, which fails on a log that an agent still holds open for appending.
    FILE* file = _wfsopen(api_path.c_str(), L"rb", _SH_DENYNO);
#else
    struct stat info;
    if (lstat(path.c_str(), &info) != 0 || S_ISLNK(info.st_mode) || !S_ISREG(info.st_mode)) {
        error = "Refusing to read a non-regular file or a symlink";
        return nullptr;
    }
    FILE* file = std::fopen(path.c_str(), "rb");
#endif
    if (!file) {
        error = "Could not open file";
        return nullptr;
    }
#if defined(_WIN32)
    if (_fseeki64(file, 0, SEEK_END) != 0) {
        std::fclose(file);
        error = "Could not read file";
        return nullptr;
    }
    length = _ftelli64(file);
#else
    if (fseeko(file, 0, SEEK_END) != 0) {
        std::fclose(file);
        error = "Could not read file";
        return nullptr;
    }
    length = ftello(file);
#endif
    if (length < 0) {
        std::fclose(file);
        error = "Could not read file";
        return nullptr;
    }
    return file;
}

std::string read_file_bytes(const std::filesystem::path& path, std::uintmax_t offset, bool& rejected_tail,
                            std::string& error) {
    rejected_tail = false;
    std::int64_t length = 0;
    FILE* file = open_log(path, length, error);
    if (!file) return {};
    if (offset > static_cast<std::uintmax_t>(length)) {
        std::fclose(file);
        rejected_tail = true;
        error = "Tail is not on a line boundary";
        return {};
    }
    if (offset > 0) {
#if defined(_WIN32)
        const int seek = _fseeki64(file, static_cast<__int64>(offset) - 1, SEEK_SET);
#else
        const int seek = fseeko(file, static_cast<off_t>(offset) - 1, SEEK_SET);
#endif
        const int marker = seek == 0 ? std::fgetc(file) : EOF;
        if (marker != '\n' && marker != '\r') {
            std::fclose(file);
            rejected_tail = true;
            error = "Tail is not on a line boundary";
            return {};
        }
    } else {
#if defined(_WIN32)
        _fseeki64(file, 0, SEEK_SET);
#else
        fseeko(file, 0, SEEK_SET);
#endif
    }
    const auto remaining = static_cast<std::uintmax_t>(length) - offset;
    if (remaining > kMaxLogBytes) {
        std::fclose(file);
        error = "Skipped: log is larger than 512MB";
        return {};
    }
    std::string bytes(static_cast<std::size_t>(remaining), '\0');
    std::size_t got = 0;
    while (got < bytes.size()) {
        const std::size_t n = std::fread(bytes.data() + got, 1, bytes.size() - got, file);
        if (n == 0) break;
        got += n;
    }
    std::fclose(file);
    if (got != bytes.size()) {
        error = "Could not read file";
        return {};
    }
    return bytes;
}

bool blank_text(const std::string& text) {
    for (char c : text) {
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return false;
    }
    return true;
}

std::string trim_copy(std::string text) {
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t')) ++begin;
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) --end;
    return text.substr(begin, end - begin);
}

void add_file_stat(LogFile& file, const std::filesystem::path& path) {
#if defined(_WIN32)
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(win_api_path(path).c_str(), GetFileExInfoStandard, &data)) return;
    ULARGE_INTEGER size;
    size.LowPart = data.nFileSizeLow;
    size.HighPart = data.nFileSizeHigh;
    file.size = static_cast<std::uintmax_t>(size.QuadPart);
    file.mtime_ns = filetime_unix_ns(data.ftLastWriteTime);
    file.mtime_unix_ms = file.mtime_ns / 1000000LL;
#else
    struct stat info;
    if (stat(path.c_str(), &info) != 0) return;
    file.size = static_cast<std::uintmax_t>(info.st_size);
    file.mtime_ns =
        static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000000000LL + static_cast<std::int64_t>(info.st_mtim.tv_nsec);
    file.mtime_unix_ms = file.mtime_ns / 1000000LL;
#endif
}

int collect_pi(const std::filesystem::path& root, std::vector<LogFile>& out, std::vector<Warning>& warnings,
               WalkTick* tick) {
    std::error_code error;
    if (!std::filesystem::is_directory(root, error)) return 0;
    int blocked = 0;
    const auto options = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::recursive_directory_iterator it(root, options, error), end; it != end; it.increment(error)) {
        tick_walk(tick);
        if (error) {
            warnings.push_back({path_to_utf8(root), "Could not list a Pi session directory", WarningKind::Info});
            error.clear();
            continue;
        }
        if (it->is_symlink(error) || !it->is_regular_file(error)) continue;
        const std::string name = lower_copy(path_to_utf8(it->path().filename()));
        if (!ends_with(name, ".jsonl") || ends_with(name, ".jsonl.zst") || ends_with(name, ".jsonl.zstd")) continue;
        if (blocked_path(it->path())) {
            blocked += note_blocked(it->path(), Source::Pi, warnings);
            continue;
        }
        LogFile file;
        file.path = it->path();
        file.source = Source::Pi;
        file.project = path_to_utf8(it->path().parent_path().filename());
        add_file_stat(file, it->path());
        out.push_back(std::move(file));
    }
    return blocked;
}

struct DshCandidate {
    std::int64_t version = 0;
    bool zstd = false;
    std::filesystem::path path;
};

bool dsh_generation(const std::string& filename, DshCandidate& out) {
    std::string lower = lower_copy(filename);
    bool zstd = false;
    if (ends_with(lower, ".jsonl.zstd")) {
        zstd = true;
        lower.resize(lower.size() - 5);
    } else if (ends_with(lower, ".jsonl.zst")) {
        zstd = true;
        lower.resize(lower.size() - 4);
    }
    if (!ends_with(lower, ".jsonl")) return false;
    const std::string stem = lower.substr(0, lower.size() - 6);
    std::int64_t version = 0;
    if (stem == "session") {
        version = 0;
    } else if (stem.rfind("session.v", 0) == 0) {
        const std::string digits = stem.substr(9);
        if (digits.empty()) return false;
        for (char c : digits) {
            if (c < '0' || c > '9') return false;
            const int digit = c - '0';
            if (version > (INT64_MAX - digit) / 10) return false;
            version = version * 10 + digit;
        }
    } else {
        return false;
    }
    out.version = version;
    out.zstd = zstd;
    return true;
}

int consider_dsh_dir(const std::filesystem::path& dir, std::vector<LogFile>& out, std::vector<Warning>& warnings) {
    std::error_code error;
    int blocked = 0;
    std::vector<DshCandidate> found;
    for (std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, error),
         end;
         it != end; it.increment(error)) {
        if (error) {
            error.clear();
            break;
        }
        if (it->is_symlink(error) || !it->is_regular_file(error)) continue;
        DshCandidate candidate;
        if (!dsh_generation(path_to_utf8(it->path().filename()), candidate)) continue;
        if (blocked_path(it->path())) {
            blocked += note_blocked(it->path(), Source::Dsh, warnings);
            continue;
        }
        candidate.path = it->path();
        found.push_back(std::move(candidate));
    }
    const std::string folder = path_to_utf8(dir.filename());
    const bool session_dir = folder == "session" || folder.rfind("session-", 0) == 0;
    if (found.empty()) {
        if (blocked > 0) return blocked;
        if (session_dir) {
            warnings.push_back({path_to_utf8(dir), "No jsonl session log", WarningKind::Info});
            return 1;
        }
        return 0;
    }
    const DshCandidate* best = &found[0];
    for (const auto& candidate : found) {
        if (candidate.version > best->version ||
            (candidate.version == best->version && best->zstd && !candidate.zstd)) {
            best = &candidate;
        }
    }
    LogFile file;
    file.path = best->path;
    file.source = Source::Dsh;
    file.project = path_to_utf8(dir.parent_path().filename());
    file.session_id = folder;
    add_file_stat(file, best->path);
    out.push_back(std::move(file));
    return blocked + static_cast<int>(found.size() - 1);
}

int collect_dsh(const std::filesystem::path& sessions, std::vector<LogFile>& out, std::vector<Warning>& warnings,
                WalkTick* tick) {
    std::error_code error;
    if (!std::filesystem::is_directory(sessions, error)) return 0;
    int skipped = consider_dsh_dir(sessions, out, warnings);
    const auto options = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::recursive_directory_iterator it(sessions, options, error), end; it != end;
         it.increment(error)) {
        tick_walk(tick);
        if (error) {
            error.clear();
            continue;
        }
        if (it->is_symlink(error) || !it->is_directory(error)) continue;
        skipped += consider_dsh_dir(it->path(), out, warnings);
    }
    return skipped;
}

bool plain_directory(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::symlink_status(path, error).type() == std::filesystem::file_type::directory;
}

// Antigravity keeps one transcript per conversation at brain/<id>/.system_generated/logs/
// transcript_full.jsonl. Only that file is opened; the rest of brain/ (artifacts, screenshots) and the
// store's other files (conversation databases, oauth_creds.json one level up) are never listed.
int collect_antigravity(const std::filesystem::path& brain, std::vector<LogFile>& out, std::vector<Warning>& warnings,
                        WalkTick* tick) {
    if (!plain_directory(brain)) return 0;
    int blocked = 0;
    std::error_code error;
    const auto options = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::directory_iterator it(brain, options, error), end; it != end; it.increment(error)) {
        tick_walk(tick);
        if (error) {
            warnings.push_back(
                {path_to_utf8(brain), "Could not list an Antigravity brain directory", WarningKind::Info});
            error.clear();
            continue;
        }
        const auto conversation = it->path();
        if (!plain_directory(conversation)) continue;
        const auto generated = conversation / ".system_generated";
        const auto logs = generated / "logs";
        if (!plain_directory(generated) || !plain_directory(logs)) continue;
        const auto transcript = logs / "transcript_full.jsonl";
        if (std::filesystem::symlink_status(transcript, error).type() != std::filesystem::file_type::regular) {
            error.clear();
            continue;
        }
        if (blocked_path(transcript)) {
            blocked += note_blocked(transcript, Source::Antigravity, warnings);
            continue;
        }
        LogFile file;
        file.path = transcript;
        file.source = Source::Antigravity;
        file.session_id = path_to_utf8(conversation.filename());
        add_file_stat(file, transcript);
        out.push_back(std::move(file));
    }
    return blocked;
}

}  // namespace

ZstdResult decompress_zstd(std::string_view compressed) {
    ZstdResult decoded;
    if (compressed.empty()) {
        decoded.error = "Empty zstd buffer";
        return decoded;
    }
    ZSTD_DCtx* context = ZSTD_createDCtx();
    if (!context) {
        decoded.error = "Could not create a zstd decoder";
        return decoded;
    }
    std::string output(ZSTD_DStreamOutSize(), '\0');
    ZSTD_inBuffer input{compressed.data(), compressed.size(), 0};
    std::size_t produced = 0;
    std::size_t last_complete = 0;
    while (input.pos < input.size) {
        if (output.size() - produced < ZSTD_DStreamOutSize()) output.resize(produced + ZSTD_DStreamOutSize());
        ZSTD_outBuffer out{output.data() + produced, output.size() - produced, 0};
        const std::size_t before = input.pos;
        const std::size_t result = ZSTD_decompressStream(context, &out, &input);
        produced += out.pos;
        if (ZSTD_isError(result)) {
            ZSTD_freeDCtx(context);
            if (produced > 0) {
                decoded.ok = true;
                decoded.dropped_bytes = compressed.size() - (last_complete > 0 ? last_complete : before);
                if (decoded.dropped_bytes == 0) decoded.dropped_bytes = compressed.size() - input.pos;
                decoded.error = ZSTD_getErrorName(result);
                decoded.text.assign(output.data(), produced);
                return decoded;
            }
            decoded.error = ZSTD_getErrorName(result);
            return decoded;
        }
        if (produced > kMaxLogBytes) {
            ZSTD_freeDCtx(context);
            decoded.error = "Decompressed log is larger than 512MB";
            return decoded;
        }
        if (result == 0) last_complete = input.pos;
        if (input.pos >= input.size) {
            if (result != 0) {
                ZSTD_freeDCtx(context);
                if (produced > 0) {
                    decoded.ok = true;
                    decoded.dropped_bytes = compressed.size() - last_complete;
                    if (decoded.dropped_bytes == 0) decoded.dropped_bytes = compressed.size();
                    decoded.error = "truncated zstd frame";
                    decoded.text.assign(output.data(), produced);
                    return decoded;
                }
                decoded.error = "truncated zstd frame";
                return decoded;
            }
            break;
        }
    }
    ZSTD_freeDCtx(context);
    decoded.ok = true;
    decoded.text.assign(output.data(), produced);
    return decoded;
}

void read_source_env(DiscoverOptions& options, const std::function<std::string(const char*)>& get) {
    for (const auto& spec : source_registry()) {
        const char* names[3] = {spec.env0, spec.env1, spec.env2};
        for (int slot = 0; slot < 3; ++slot) {
            options.env[source_index(spec.id)][slot] = names[slot] && *names[slot] ? get(names[slot]) : std::string();
        }
    }
    options.roaming = roaming_folder(get);
    options.local_app_data = local_app_data_folder(get);
}

void discover_claude_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Claude);
    if (roots.empty() && !d.options.env_of(Source::Claude, 0).empty()) {
        for (const auto& part : split_list(d.options.env_of(Source::Claude, 0))) {
            roots.push_back(expand_user(part, d.options.home));
        }
    }
    const bool defaults = roots.empty() && !d.options.home.empty();
    if (defaults) {
        roots.push_back(d.options.home / ".config" / "claude");
        roots.push_back(d.options.home / ".claude");
    }
    for (const auto& root : roots) {
        const auto projects = claude_projects_dir(root);
        std::error_code error;
        const bool projects_exist = std::filesystem::is_directory(projects, error);
        const int before = static_cast<int>(d.result.files.size());
        if (projects_exist) {
            d.result.not_opened[static_cast<int>(Source::Claude)] +=
                walk_files(projects, Source::Claude, d.result.files, d.result.warnings, d.tick);
        }
        std::filesystem::path shown = projects;
        if (defaults && !projects_exist) shown = root / "projects";
        d.searched(shown, before);
    }
}

void discover_codex_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Codex);
    if (roots.empty() && !d.options.env_of(Source::Codex, 0).empty()) {
        for (const auto& part : split_list(d.options.env_of(Source::Codex, 0))) {
            roots.push_back(expand_user(part, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty()) roots.push_back(d.options.home / ".codex");
    for (const auto& root : roots) {
        std::error_code error;
        const int before = static_cast<int>(d.result.files.size());
        if (std::filesystem::is_directory(root, error)) {
            d.result.not_opened[static_cast<int>(Source::Codex)] +=
                collect_codex_home(root, d.result.files, d.result.warnings, d.tick);
        }
        d.searched(root, before);
    }
}

void discover_grok_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Grok);
    if (roots.empty() && !d.options.env_of(Source::Grok, 0).empty()) {
        roots.push_back(expand_user(d.options.env_of(Source::Grok, 0), d.options.home));
    }
    if (roots.empty() && !d.options.home.empty()) roots.push_back(d.options.home / ".grok");
    for (const auto& root : roots) {
        std::error_code error;
        const int before = static_cast<int>(d.result.files.size());
        if (std::filesystem::is_directory(root, error)) {
            const auto sessions = root / "sessions";
            const auto walked = std::filesystem::is_directory(sessions, error) ? sessions : root;
            d.result.not_opened[static_cast<int>(Source::Grok)] +=
                walk_files(walked, Source::Grok, d.result.files, d.result.warnings, d.tick);
            d.searched(walked, before);
        } else {
            d.searched(root, before);
        }
    }
}

void discover_pi_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Pi);
    if (roots.empty() && !blank_text(d.options.env_of(Source::Pi, 0))) {
        roots.push_back(expand_user(trim_copy(d.options.env_of(Source::Pi, 0)), d.options.home));
    } else if (roots.empty() && !blank_text(d.options.env_of(Source::Pi, 1))) {
        roots.push_back(expand_user(trim_copy(d.options.env_of(Source::Pi, 1)), d.options.home) / "sessions");
    } else if (roots.empty() && !blank_text(d.options.env_of(Source::Pi, 2))) {
        roots.push_back(expand_user(trim_copy(d.options.env_of(Source::Pi, 2)), d.options.home) / "sessions");
    } else if (roots.empty() && !d.options.home.empty()) {
        roots.push_back(d.options.home / ".pi" / "agent" / "sessions");
    }
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        d.result.not_opened[static_cast<int>(Source::Pi)] +=
            collect_pi(root, d.result.files, d.result.warnings, d.tick);
        d.searched(root, before);
    }
}

void discover_dsh_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Dsh);
    if (roots.empty() && !blank_text(d.options.env_of(Source::Dsh, 0))) {
        for (const auto& part : split_list(d.options.env_of(Source::Dsh, 0))) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(d.options.env_of(Source::Dsh, 0))) {
        roots.push_back(d.options.home / ".dsh");
    }
    for (const auto& root : roots) {
        const auto sessions = root / "sessions";
        const int before = static_cast<int>(d.result.files.size());
        d.result.not_opened[static_cast<int>(Source::Dsh)] +=
            collect_dsh(sessions, d.result.files, d.result.warnings, d.tick);
        d.searched(sessions, before);
    }
}

namespace {

// Orca runs agy with a store of its own for each chat: <Orca data>/agy-sessions/<chat>/, or
// ~/.gemini/sessions/<chat>/ when its data folder is on another drive. Its older built-in chat used
// <Orca data>/antigravity-chat/antigravity-acp/. Each is an ordinary store with brain/ inside. Orca's
// data folder is orca under the roaming application data folder on Windows, ~/Library/Application
// Support/orca on macOS and ~/.config/orca elsewhere. Only stores that exist are added, so an absent Orca
// adds nothing to the searched list.
void add_orca_antigravity_stores(const SourceDiscovery& d, std::vector<std::filesystem::path>& roots) {
    std::vector<std::filesystem::path> data;
    if (!d.options.roaming.empty()) data.push_back(d.options.roaming / "orca");
    data.push_back(d.options.home / "Library" / "Application Support" / "orca");
    data.push_back(d.options.home / ".config" / "orca");
    std::vector<std::filesystem::path> slot_parents{d.options.home / ".gemini" / "sessions"};
    for (const auto& folder : data) {
        if (!plain_directory(folder)) continue;
        const auto chat = folder / "antigravity-chat" / "antigravity-acp";
        if (plain_directory(chat / "brain")) roots.push_back(chat);
        slot_parents.push_back(folder / "agy-sessions");
    }
    for (const auto& parent : slot_parents) {
        if (!plain_directory(parent)) continue;
        std::vector<std::filesystem::path> slots;
        std::error_code error;
        const auto options = std::filesystem::directory_options::skip_permission_denied;
        for (std::filesystem::directory_iterator it(parent, options, error), end; it != end; it.increment(error)) {
            tick_walk(d.tick);
            if (error) break;
            if (plain_directory(it->path() / "brain")) slots.push_back(it->path());
        }
        std::sort(slots.begin(), slots.end());
        roots.insert(roots.end(), slots.begin(), slots.end());
    }
}

}  // namespace

void discover_antigravity_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Antigravity);
    const std::string& env = d.options.env_of(Source::Antigravity, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        // The app, the agy CLI, the IDE, the Insiders build, and the copies a migration leaves behind.
        for (const char* store :
             {"antigravity", "antigravity-cli", "antigravity-ide", "antigravity-insiders", "antigravity-backup"}) {
            roots.push_back(d.options.home / ".gemini" / store);
        }
        add_orca_antigravity_stores(d, roots);
    }
    for (const auto& root : roots) {
        // A root is a store (with brain/ inside) or a brain folder itself.
        const auto brain = plain_directory(root / "brain") ? root / "brain" : root;
        const int before = static_cast<int>(d.result.files.size());
        d.result.not_opened[static_cast<int>(Source::Antigravity)] +=
            collect_antigravity(brain, d.result.files, d.result.warnings, d.tick);
        d.searched(plain_directory(brain) ? brain : root / "brain", before);
    }
}

// Gemini CLI keeps each project's chats in <root>/<project>/chats/, sub-agent chats one folder deeper. Only
// chats/ is walked: the project folder's other files (logs.json holds the typed prompts) are never listed.
void discover_gemini_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Gemini);
    const std::string& env = d.options.env_of(Source::Gemini, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        roots.push_back(d.options.home / ".gemini" / "tmp");
    }
    const int slot = static_cast<int>(Source::Gemini);
    const auto walk_chats = [&](const std::filesystem::path& chats, const std::string& project) {
        const std::size_t first = d.result.files.size();
        d.result.not_opened[slot] += walk_files(chats, Source::Gemini, d.result.files, d.result.warnings, d.tick);
        for (std::size_t i = first; i < d.result.files.size(); ++i) d.result.files[i].project = project;
    };
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is the tmp folder (one folder per project) or a single project folder.
        if (plain_directory(root / "chats")) {
            walk_chats(root / "chats", path_to_utf8(root.filename()));
        } else if (plain_directory(root)) {
            std::error_code error;
            const auto options = std::filesystem::directory_options::skip_permission_denied;
            for (std::filesystem::directory_iterator it(root, options, error), end; it != end; it.increment(error)) {
                tick_walk(d.tick);
                if (error) {
                    d.result.warnings.push_back(
                        {path_to_utf8(root), "Could not list a Gemini CLI folder", WarningKind::Info});
                    error.clear();
                    continue;
                }
                const auto chats = it->path() / "chats";
                if (!plain_directory(it->path()) || !plain_directory(chats)) continue;
                walk_chats(chats, path_to_utf8(it->path().filename()));
            }
        }
        d.searched(root, before);
    }
}

// Copilot CLI keeps one folder per session in <home>/session-state/, each with an events.jsonl. Only that
// file is listed: not the session's other files, nor config.json or anything else in the Copilot home.
void discover_copilot_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Copilot);
    const std::string& env = d.options.env_of(Source::Copilot, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) roots.push_back(d.options.home / ".copilot");
    const int slot = static_cast<int>(Source::Copilot);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is the Copilot home or its session-state folder.
        const std::filesystem::path sessions = plain_directory(root / "session-state") ? root / "session-state" : root;
        if (plain_directory(sessions)) {
            const std::size_t first = d.result.files.size();
            d.result.not_opened[slot] +=
                walk_files(sessions, Source::Copilot, d.result.files, d.result.warnings, d.tick);
            // Only <session>/events.jsonl, one level down: the folder name is the session id.
            const auto stray =
                std::remove_if(d.result.files.begin() + static_cast<std::ptrdiff_t>(first), d.result.files.end(),
                               [&](const LogFile& file) { return file.path.parent_path().parent_path() != sessions; });
            d.result.files.erase(stray, d.result.files.end());
        }
        d.searched(root, before);
    }
}

// Lists one SQLite database file if it is a regular file. The size and time include the -wal beside it,
// which holds the newest rows while the program that owns it runs, so a change there rescans it.
void list_database(SourceDiscovery& d, const std::filesystem::path& db, Source source) {
    std::error_code error;
    if (std::filesystem::symlink_status(db, error).type() != std::filesystem::file_type::regular) return;
    LogFile file;
    file.path = db;
    file.source = source;
    add_file_stat(file, db);
    std::filesystem::path wal = db;
    wal += "-wal";
    if (std::filesystem::symlink_status(wal, error).type() == std::filesystem::file_type::regular) {
        LogFile side;
        add_file_stat(side, wal);
        file.size += side.size;
        file.mtime_ns = std::max(file.mtime_ns, side.mtime_ns);
        file.mtime_unix_ms = std::max(file.mtime_unix_ms, side.mtime_unix_ms);
    }
    d.result.files.push_back(std::move(file));
}

// Hermes Agent keeps every session's totals in <HERMES_HOME>/state.db. Only that file is listed, never the
// rest of the Hermes home (sessions, memories, skills, sign-in).
void discover_hermes_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Hermes);
    const std::string& env = d.options.env_of(Source::Hermes, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) roots.push_back(d.options.home / ".hermes");
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        if (plain_directory(root)) list_database(d, root / "state.db", Source::Hermes);
        d.searched(root, before);
    }
}

// Qwen Code keeps each project's chats in <root>/projects/<project>/chats/, archived ones in chats/archive/.
// Only chat files there are listed: not the project's other files, nor settings or sign-in files in the
// Qwen home.
void discover_qwen_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Qwen);
    // The runtime dir holds the chats when set; otherwise the Qwen home does.
    std::string env;
    for (int i = 0; i < 2 && blank_text(env); ++i) env = d.options.env_of(Source::Qwen, i);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) roots.push_back(d.options.home / ".qwen");
    const int slot = static_cast<int>(Source::Qwen);
    const auto walk_chats = [&](const std::filesystem::path& chats, const std::string& project) {
        const std::size_t first = d.result.files.size();
        d.result.not_opened[slot] += walk_files(chats, Source::Qwen, d.result.files, d.result.warnings, d.tick);
        // Only chats/<id>.jsonl and chats/archive/<id>.jsonl.
        const auto stray = std::remove_if(d.result.files.begin() + static_cast<std::ptrdiff_t>(first),
                                          d.result.files.end(), [&](const LogFile& file) {
                                              const auto folder = file.path.parent_path();
                                              return folder != chats &&
                                                     !(folder.parent_path() == chats && folder.filename() == "archive");
                                          });
        d.result.files.erase(stray, d.result.files.end());
        for (std::size_t i = first; i < d.result.files.size(); ++i) d.result.files[i].project = project;
    };
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is the Qwen home, its projects folder, or a single project folder.
        if (plain_directory(root / "chats")) {
            walk_chats(root / "chats", path_to_utf8(root.filename()));
        } else {
            const auto projects = plain_directory(root / "projects") ? root / "projects" : root;
            if (plain_directory(projects)) {
                std::error_code error;
                const auto options = std::filesystem::directory_options::skip_permission_denied;
                for (std::filesystem::directory_iterator it(projects, options, error), end; it != end;
                     it.increment(error)) {
                    tick_walk(d.tick);
                    if (error) {
                        d.result.warnings.push_back(
                            {path_to_utf8(projects), "Could not list a Qwen Code folder", WarningKind::Info});
                        error.clear();
                        continue;
                    }
                    const auto chats = it->path() / "chats";
                    if (!plain_directory(it->path()) || !plain_directory(chats)) continue;
                    walk_chats(chats, path_to_utf8(it->path().filename()));
                }
            }
        }
        d.searched(root, before);
    }
}

// Kimi CLI (~/.kimi) and Kimi Code (~/.kimi-code) keep sessions/<group>/<session>/wire.jsonl, and Kimi Code
// a sub-agent's in <session>/agents/<agent>/wire.jsonl. Only those files are listed: not the session's
// context.jsonl (the conversation), nor the config file, which can hold API keys.
void discover_kimi_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Kimi);
    const std::string& env = d.options.env_of(Source::Kimi, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        roots.push_back(d.options.home / ".kimi");
        roots.push_back(d.options.home / ".kimi-code");
    }
    const int slot = static_cast<int>(Source::Kimi);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is a Kimi home or its sessions folder.
        const std::filesystem::path sessions = plain_directory(root / "sessions") ? root / "sessions" : root;
        if (plain_directory(sessions)) {
            const std::size_t first = d.result.files.size();
            d.result.not_opened[slot] += walk_files(sessions, Source::Kimi, d.result.files, d.result.warnings, d.tick);
            // <group>/<session>/wire.jsonl or <group>/<session>/agents/<agent>/wire.jsonl.
            std::size_t kept = first;
            for (std::size_t i = first; i < d.result.files.size(); ++i) {
                LogFile& file = d.result.files[i];
                std::filesystem::path session = file.path.parent_path();
                if (session.parent_path().filename() == "agents") session = session.parent_path().parent_path();
                if (session.parent_path().parent_path() != sessions) continue;
                file.session_id = path_to_utf8(session.filename());
                file.project = path_to_utf8(session.parent_path().filename());
                if (kept != i) d.result.files[kept] = std::move(file);
                ++kept;
            }
            d.result.files.resize(kept);
        }
        d.searched(root, before);
    }
}

// Amp keeps one file per thread, <root>/threads/T-<id>.json. Only those are listed, one level down: not
// Amp's settings, secrets or other files in its data folder.
void discover_amp_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Amp);
    const std::string& env = d.options.env_of(Source::Amp, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        roots.push_back(d.options.home / ".local" / "share" / "amp");
    }
    const int slot = static_cast<int>(Source::Amp);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is the Amp data folder or its threads folder.
        const std::filesystem::path threads = plain_directory(root / "threads") ? root / "threads" : root;
        if (plain_directory(threads)) {
            const std::size_t first = d.result.files.size();
            d.result.not_opened[slot] += walk_files(threads, Source::Amp, d.result.files, d.result.warnings, d.tick);
            const auto stray =
                std::remove_if(d.result.files.begin() + static_cast<std::ptrdiff_t>(first), d.result.files.end(),
                               [&](const LogFile& file) { return file.path.parent_path() != threads; });
            d.result.files.erase(stray, d.result.files.end());
        }
        d.searched(root, before);
    }
}

// Factory Droid keeps <root>/<folder>/<id>.jsonl (the conversation) and <id>.settings.json with the session's
// token totals. Only the settings files are listed. The folder is the project.
void discover_droid_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Droid);
    const std::string& env = d.options.env_of(Source::Droid, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        roots.push_back(d.options.home / ".factory" / "sessions");
    }
    const int slot = static_cast<int>(Source::Droid);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is the sessions folder or the .factory folder above it.
        const std::filesystem::path sessions = plain_directory(root / "sessions") ? root / "sessions" : root;
        if (plain_directory(sessions)) {
            const std::size_t first = d.result.files.size();
            d.result.not_opened[slot] += walk_files(sessions, Source::Droid, d.result.files, d.result.warnings, d.tick);
            for (std::size_t i = first; i < d.result.files.size(); ++i) {
                LogFile& file = d.result.files[i];
                const std::string name = path_to_utf8(file.path.filename());
                file.session_id = name.substr(0, name.size() - std::strlen(".settings.json"));
                if (file.path.parent_path() != sessions)
                    file.project = path_to_utf8(file.path.parent_path().filename());
            }
        }
        d.searched(root, before);
    }
}

// Codebuff keeps <channel root>/projects/<project>/chats/<chat id>/chat-messages.json, under the channel roots
// ~/.config/manicode, manicode-dev and manicode-staging. Only those files are listed, not run-state.json or
// anything else in the channel folder.
void discover_codebuff_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Codebuff);
    const std::string& env = d.options.env_of(Source::Codebuff, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        for (const char* channel : {"manicode", "manicode-dev", "manicode-staging"}) {
            roots.push_back(d.options.home / ".config" / channel);
        }
    }
    const int slot = static_cast<int>(Source::Codebuff);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is a channel folder or its projects folder.
        const std::filesystem::path projects = plain_directory(root / "projects") ? root / "projects" : root;
        const std::string channel = path_to_utf8((projects == root ? root.parent_path() : root).filename());
        if (plain_directory(projects)) {
            const std::size_t first = d.result.files.size();
            d.result.not_opened[slot] +=
                walk_files(projects, Source::Codebuff, d.result.files, d.result.warnings, d.tick);
            // <project>/chats/<chat id>/chat-messages.json only.
            std::size_t kept = first;
            for (std::size_t i = first; i < d.result.files.size(); ++i) {
                LogFile& file = d.result.files[i];
                const std::filesystem::path chat = file.path.parent_path();
                const std::filesystem::path chats = chat.parent_path();
                if (chats.filename() != "chats" || chats.parent_path().parent_path() != projects) continue;
                file.project = path_to_utf8(chats.parent_path().filename());
                file.session_id = channel + "/" + file.project + "/" + path_to_utf8(chat.filename());
                if (kept != i) d.result.files[kept] = std::move(file);
                ++kept;
            }
            d.result.files.resize(kept);
        }
        d.searched(root, before);
    }
}

// Cline and Roo Code keep one folder per task: the editor extension in <editor storage>/tasks/<id>/ and older
// Cline CLI versions in ~/.cline/data/tasks/<id>/ (ui_messages.json); the current Cline CLI in
// ~/.cline/data/sessions/<id>/ or sessions/<id>/ (<id>.messages.json). Only those files are listed, not the
// task's conversation history, metadata or settings.
void discover_cline_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Cline);
    const std::string& env = d.options.env_of(Source::Cline, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        roots.push_back(d.options.home / ".cline");
        // Each editor's extension storage, for Cline and for Roo Code.
        const std::filesystem::path config = d.options.home / ".config";
        for (const char* editor : {"Code", "Code - Insiders", "Cursor", "Windsurf", "VSCodium"}) {
            for (const char* extension : {"saoudrizwan.claude-dev", "rooveterinaryinc.roo-cline"}) {
                roots.push_back(config / editor / "User" / "globalStorage" / extension);
                // The same storage on Windows, under the roaming application data folder.
                if (!d.options.roaming.empty())
                    roots.push_back(d.options.roaming / editor / "User" / "globalStorage" / extension);
            }
        }
    }
    const int slot = static_cast<int>(Source::Cline);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        for (const char* layout : {"tasks", "data/tasks", "data/sessions", "sessions"}) {
            const std::filesystem::path folder = root / std::filesystem::path(layout);
            if (!plain_directory(folder)) continue;
            const bool tasks = std::string_view(layout).ends_with("tasks");
            const std::size_t first = d.result.files.size();
            d.result.not_opened[slot] += walk_files(folder, Source::Cline, d.result.files, d.result.warnings, d.tick);
            // <folder>/<id>/ui_messages.json for tasks, <folder>/<id>/<id>.messages.json for sessions.
            std::size_t kept = first;
            for (std::size_t i = first; i < d.result.files.size(); ++i) {
                LogFile& file = d.result.files[i];
                const std::filesystem::path id = file.path.parent_path();
                const std::string name = path_to_utf8(file.path.filename());
                const std::string session = path_to_utf8(id.filename());
                if (id.parent_path() != folder) continue;
                if (tasks ? name != "ui_messages.json" : name != session + ".messages.json") continue;
                file.session_id = session;
                if (kept != i) d.result.files[kept] = std::move(file);
                ++kept;
            }
            d.result.files.resize(kept);
        }
        d.searched(root, before);
    }
}

// Goose keeps every session's totals in <data>/sessions/sessions.db. Only that file is listed, never the rest
// of Goose's data and config folders. GOOSE_PATH_ROOT moves all of Goose's folders under one root, with the
// data in <root>/data.
void discover_goose_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Goose);
    const std::string& env = d.options.env_of(Source::Goose, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home) / "data");
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        roots.push_back(d.options.home / ".local" / "share" / "goose");
        roots.push_back(d.options.home / ".local" / "share" / "Block" / "goose");
        // Windows keeps Goose's data folder under the roaming application data folder.
        if (!d.options.roaming.empty()) roots.push_back(d.options.roaming / "Block" / "goose" / "data");
    }
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        // A root is Goose's data folder or its sessions folder.
        const std::filesystem::path sessions = plain_directory(root / "sessions") ? root / "sessions" : root;
        if (plain_directory(sessions)) list_database(d, sessions / "sessions.db", Source::Goose);
        d.searched(root, before);
    }
}

// OpenCode keeps everything in <data>/opencode.db, or opencode-<channel>.db for other release channels; Kilo
// CLI, its fork, in <data>/kilo.db or kilo-<channel>.db (opencode-<channel>.db from before its rename). Only
// those files are listed, never the rest of the data folder (sign-in, snapshots, logs). The data folder is
// the XDG data home plus the app's name (~/.local/share/opencode or ~/.local/share/kilo, also on Windows).
void discover_opencode_family(SourceDiscovery& d, Source source, const char* app,
                              std::initializer_list<const char*> prefixes) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(source);
    const std::string& env = d.options.env_of(source, 0);
    const std::string& data_home = d.options.env_of(source, 1);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && blank_text(env) && !blank_text(data_home)) {
        roots.push_back(expand_user(trim_copy(data_home), d.options.home) / app);
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env) && blank_text(data_home)) {
        roots.push_back(d.options.home / ".local" / "share" / app);
    }
    const std::string main_name = std::string(app) + ".db";
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        if (!plain_directory(root)) {
            d.searched(root, before);
            continue;
        }
        std::vector<std::filesystem::path> databases;
        std::error_code error;
        const auto options = std::filesystem::directory_options::skip_permission_denied;
        for (std::filesystem::directory_iterator it(root, options, error), end; it != end; it.increment(error)) {
            if (error) {
                d.result.warnings.push_back({path_to_utf8(root), "Could not list the data folder", WarningKind::Info});
                break;
            }
            const std::string name = lower_copy(path_to_utf8(it->path().filename()));
            bool wanted = name == main_name;
            for (const char* prefix : prefixes)
                wanted = wanted || (name.starts_with(std::string(prefix) + "-") && name.ends_with(".db"));
            if (wanted) databases.push_back(it->path());
        }
        std::sort(databases.begin(), databases.end());
        for (const auto& db : databases) list_database(d, db, source);
        d.searched(root, before);
    }
}

void discover_opencode_logs(SourceDiscovery& d) {
    discover_opencode_family(d, Source::OpenCode, "opencode", {"opencode"});
}

void discover_kilo_logs(SourceDiscovery& d) { discover_opencode_family(d, Source::Kilo, "kilo", {"kilo", "opencode"}); }

// ZCode keeps its usage ledger in <ZCODE_HOME or ~/.zcode>/cli/db/db.sqlite. Only that file is listed, never
// the rest of ZCode's folder (settings, sign-in, sessions' content).
void discover_zcode_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::ZCode);
    const std::string& env = d.options.env_of(Source::ZCode, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) roots.push_back(d.options.home / ".zcode");
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        const std::filesystem::path folder = root / "cli" / "db";
        if (plain_directory(root) && plain_directory(root / "cli") && plain_directory(folder))
            list_database(d, folder / "db.sqlite", Source::ZCode);
        d.searched(root, before);
    }
}

// OpenClaw (and its earlier names Clawdbot, Moltbot) keeps session transcripts in
// <root>/agents/<agent>/sessions/ (older versions: <root>/sessions/), and since 2026.9 each agent's events in
// <root>/agents/<agent>/agent/openclaw-agent.sqlite. Only those are listed: never the root's config,
// credentials or the agents' workspaces.
void discover_openclaw_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::OpenClaw);
    const std::string& env = d.options.env_of(Source::OpenClaw, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        for (const char* name : {".openclaw", ".clawdbot", ".moltbot", ".moldbot"})
            roots.push_back(d.options.home / name);
    }
    const int slot = static_cast<int>(Source::OpenClaw);
    const auto walk_sessions = [&](const std::filesystem::path& sessions) {
        if (!plain_directory(sessions)) return;
        const std::size_t first = d.result.files.size();
        d.result.not_opened[slot] += walk_files(sessions, Source::OpenClaw, d.result.files, d.result.warnings, d.tick);
        for (std::size_t i = first; i < d.result.files.size(); ++i) {
            LogFile& file = d.result.files[i];
            const std::string name = path_to_utf8(file.path.filename());
            file.session_id = name.substr(0, name.find(".jsonl"));
        }
    };
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        if (!plain_directory(root)) {
            d.searched(root, before);
            continue;
        }
        walk_sessions(root / "sessions");
        std::vector<std::filesystem::path> agents;
        std::error_code error;
        const auto options = std::filesystem::directory_options::skip_permission_denied;
        if (plain_directory(root / "agents")) {
            for (std::filesystem::directory_iterator it(root / "agents", options, error), end; it != end;
                 it.increment(error)) {
                if (error) {
                    d.result.warnings.push_back(
                        {path_to_utf8(root / "agents"), "Could not list the OpenClaw agents", WarningKind::Info});
                    break;
                }
                if (plain_directory(it->path())) agents.push_back(it->path());
            }
        }
        std::sort(agents.begin(), agents.end());
        for (const auto& agent : agents) {
            tick_walk(d.tick);
            walk_sessions(agent / "sessions");
            if (plain_directory(agent / "agent"))
                list_database(d, agent / "agent" / "openclaw-agent.sqlite", Source::OpenClaw);
        }
        d.searched(root, before);
    }
}

// oh-my-pi (omp) keeps session transcripts in <config>/agent/sessions/<project>/, named profiles in
// <config>/profiles/<name>/agent/sessions/, and after `omp config init-xdg` in $XDG_DATA_HOME/omp/sessions/
// (and profiles/<name>/sessions/). <config> is ~/.omp, or the home folder plus PI_CONFIG_DIR. Subagent
// transcripts sit one level deeper. Only .jsonl files under those folders are listed, never omp's settings,
// auth or blobs, and not the copies in `omp gc --compress` scratch folders.
void discover_omp_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Omp);
    if (roots.empty() && !d.options.home.empty()) {
        std::string name = trim_copy(d.options.env_of(Source::Omp, 0));
        // omp joins the name to the home folder even when it starts with a separator.
        while (!name.empty() && (name.front() == '/' || name.front() == '\\')) name.erase(0, 1);
        if (blank_text(name)) name = ".omp";
        const std::filesystem::path config = d.options.home / path_from_utf8(name);
        std::vector<std::pair<std::filesystem::path, std::filesystem::path>> bases = {{config, "agent/sessions"}};
        const std::string xdg = trim_copy(d.options.env_of(Source::Omp, 1));
        if (!blank_text(xdg)) bases.push_back({expand_user(xdg, d.options.home) / "omp", "sessions"});
        for (const auto& [base, sessions] : bases) {
            roots.push_back(base / sessions);
            std::vector<std::filesystem::path> profiles;
            std::error_code error;
            const auto options = std::filesystem::directory_options::skip_permission_denied;
            if (plain_directory(base / "profiles")) {
                for (std::filesystem::directory_iterator it(base / "profiles", options, error), end; it != end;
                     it.increment(error)) {
                    if (error) break;
                    if (plain_directory(it->path())) profiles.push_back(it->path() / sessions);
                }
            }
            std::sort(profiles.begin(), profiles.end());
            roots.insert(roots.end(), profiles.begin(), profiles.end());
        }
    }
    const int slot = static_cast<int>(Source::Omp);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        if (!plain_directory(root)) {
            d.searched(root, before);
            continue;
        }
        const std::size_t first = d.result.files.size();
        d.result.not_opened[slot] += walk_files(root, Source::Omp, d.result.files, d.result.warnings, d.tick);
        std::size_t kept = first;
        for (std::size_t i = first; i < d.result.files.size(); ++i) {
            LogFile& file = d.result.files[i];
            const std::filesystem::path relative = file.path.lexically_relative(root);
            bool scratch = false;
            for (const auto& part : relative) {
                if (path_to_utf8(part).starts_with(".omp-gc-compress-")) scratch = true;
            }
            if (scratch) continue;
            // The project folder; the parser prefers the last folder of the session header's cwd.
            if (std::distance(relative.begin(), relative.end()) > 1) file.project = path_to_utf8(*relative.begin());
            if (kept != i) d.result.files[kept] = std::move(file);
            ++kept;
        }
        d.result.files.resize(kept);
        d.searched(root, before);
    }
}

// Devin CLI keeps every session in <data>/cli/sessions.db, where <data> is DEVIN_DATA_DIR, otherwise
// XDG_DATA_HOME/devin or ~/.local/share/devin, and on Windows devin under the roaming application data folder.
// Only that file is listed, never the rest of Devin's folder (settings, sign-in, transcripts, logs).
void discover_devin_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Devin);
    const std::string& env = d.options.env_of(Source::Devin, 0);
    const std::string& data_home = d.options.env_of(Source::Devin, 1);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && blank_text(env)) {
        if (!blank_text(data_home))
            roots.push_back(expand_user(trim_copy(data_home), d.options.home) / "devin");
        else if (!d.options.home.empty())
            roots.push_back(d.options.home / ".local" / "share" / "devin");
        if (!d.options.roaming.empty()) roots.push_back(d.options.roaming / "devin");
    }
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        if (plain_directory(root) && plain_directory(root / "cli"))
            list_database(d, root / "cli" / "sessions.db", Source::Devin);
        d.searched(root, before);
    }
}

// Mux (renamed Xum) keeps each workspace in <root>/sessions/<workspace>/, and a finished sub-agent's copy in
// <workspace>/subagent-transcripts/<task>/. Only chat.jsonl, chat-archive.jsonl and headless-usage.jsonl are
// listed there: never the root's config, secrets or plugins. The folder holding a file is its session.
void discover_mux_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Mux);
    // XUM_ROOT wins, then MUX_ROOT, as in Mux itself.
    std::string env = d.options.env_of(Source::Mux, 0);
    if (blank_text(env)) env = d.options.env_of(Source::Mux, 1);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && !d.options.home.empty() && blank_text(env)) {
        for (const char* name : {".xum", ".mux", ".cmux"}) roots.push_back(d.options.home / name);
    }
    const int slot = static_cast<int>(Source::Mux);
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        // A root is a Mux home or its sessions folder.
        const std::filesystem::path sessions = plain_directory(root / "sessions") ? root / "sessions" : root;
        if (plain_directory(sessions)) {
            const std::size_t first = d.result.files.size();
            d.result.not_opened[slot] += walk_files(sessions, Source::Mux, d.result.files, d.result.warnings, d.tick);
            std::size_t kept = first;
            for (std::size_t i = first; i < d.result.files.size(); ++i) {
                LogFile& file = d.result.files[i];
                const std::filesystem::path folder = file.path.parent_path();
                // <workspace>/<file> or <workspace>/subagent-transcripts/<task>/<file>, at any depth of sub-agents.
                const bool workspace = folder.parent_path() == sessions;
                const bool subagent = folder.parent_path().filename() == "subagent-transcripts";
                if (!workspace && !subagent) continue;
                file.session_id = path_to_utf8(folder.filename());
                file.project.clear();
                if (kept != i) d.result.files[kept] = std::move(file);
                ++kept;
            }
            d.result.files.resize(kept);
        }
        d.searched(root, before);
    }
}

// Zed's agent keeps its threads in <data folder>/threads/threads.db. The data folder is XDG_DATA_HOME/zed (or
// ~/.local/share/zed) on Linux and Zed in the local app data folder on Windows. Only that database is listed,
// never Zed's settings, extensions or other databases.
void discover_zed_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Zed);
    const std::string& env = d.options.env_of(Source::Zed, 0);
    const std::string& data_home = d.options.env_of(Source::Zed, 1);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && blank_text(env)) {
        if (!blank_text(data_home))
            roots.push_back(expand_user(trim_copy(data_home), d.options.home) / "zed");
        else if (!d.options.home.empty())
            roots.push_back(d.options.home / ".local" / "share" / "zed");
        if (!d.options.local_app_data.empty()) roots.push_back(d.options.local_app_data / "Zed");
    }
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        if (plain_directory(root) && plain_directory(root / "threads"))
            list_database(d, root / "threads" / "threads.db", Source::Zed);
        d.searched(root, before);
    }
}

// Forge keeps its conversations in <base>/.forge.db. The base is FORGE_CONFIG, otherwise ~/.forge, or ~/forge where
// an older Forge left it; both defaults are listed, and the same conversation found twice counts once. Only that
// database is listed, never Forge's settings, credentials or logs.
void discover_forge_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::Forge);
    const std::string& env = d.options.env_of(Source::Forge, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && blank_text(env) && !d.options.home.empty()) {
        roots.push_back(d.options.home / "forge");
        roots.push_back(d.options.home / ".forge");
    }
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        if (plain_directory(root)) list_database(d, root / ".forge.db", Source::Forge);
        d.searched(root, before);
    }
}

// Mistral Vibe keeps its sessions in <VIBE_HOME>/logs/session (VIBE_HOME is ~/.vibe unless set). A Vibe 2 session
// is a folder with meta.json; a Vibe 3 session is unified/<id>/, and only the checkpoint.json of its latest
// generation is listed (the parser reads the model from that session's meta.json). Messages, chunks, journals and
// Vibe's config are never listed. A root is a Vibe home or a session folder (a save_dir set in Vibe's config).
namespace {

void list_vibe_file(SourceDiscovery& d, const std::filesystem::path& path, const std::string& session_id,
                    const std::filesystem::path& companion = {}) {
    std::error_code error;
    if (std::filesystem::symlink_status(path, error).type() != std::filesystem::file_type::regular) return;
    LogFile file;
    file.path = path;
    file.source = Source::MistralVibe;
    file.session_id = session_id;
    add_file_stat(file, path);
    // The session's meta.json names the model: a change to it must miss the cache, but the usage stays dated
    // by the checkpoint.
    if (!companion.empty() &&
        std::filesystem::symlink_status(companion, error).type() == std::filesystem::file_type::regular) {
        LogFile side;
        add_file_stat(side, companion);
        file.companion = companion;
        file.size += side.size;
        file.mtime_ns = std::max(file.mtime_ns, side.mtime_ns);
    }
    d.result.files.push_back(std::move(file));
}

bool generation_name(const std::string& name) {
    return name.size() == 16 && std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; });
}

void list_vibe_unified(SourceDiscovery& d, const std::filesystem::path& unified) {
    std::error_code error;
    const auto options = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::directory_iterator it(unified, options, error), end; !error && it != end; it.increment(error)) {
        tick_walk(d.tick);
        const std::filesystem::path session = it->path();
        if (!plain_directory(session) || !plain_directory(session / "generations")) continue;
        std::string latest;
        std::error_code inner;
        for (std::filesystem::directory_iterator gen(session / "generations", options, inner), stop;
             !inner && gen != stop; gen.increment(inner)) {
            const std::string name = path_to_utf8(gen->path().filename());
            if (generation_name(name) && name > latest && plain_directory(gen->path())) latest = name;
        }
        if (!latest.empty())
            list_vibe_file(d, session / "generations" / latest / "checkpoint.json",
                           path_to_utf8(session.filename()), session / "meta.json");
    }
}

}  // namespace

void discover_vibe_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::MistralVibe);
    const std::string& env = d.options.env_of(Source::MistralVibe, 0);
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && blank_text(env) && !d.options.home.empty()) roots.push_back(d.options.home / ".vibe");
    const auto options = std::filesystem::directory_options::skip_permission_denied;
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        const std::filesystem::path sessions =
            plain_directory(root / "logs" / "session") ? root / "logs" / "session" : root;
        if (plain_directory(sessions)) {
            std::error_code error;
            for (std::filesystem::directory_iterator it(sessions, options, error), end; !error && it != end;
                 it.increment(error)) {
                tick_walk(d.tick);
                const std::filesystem::path folder = it->path();
                if (!plain_directory(folder)) continue;
                if (folder.filename() == "unified")
                    list_vibe_unified(d, folder);
                else
                    list_vibe_file(d, folder / "meta.json", path_to_utf8(folder.filename()));
            }
        }
        d.searched(root, before);
    }
}

// MiniMax Code keeps its runtime state in <MINIMAX_DATA_DIR or ~/.minimax>/v2/sqlite/runtime-state.sqlite. Only
// that file is listed, never the rest of the folder (sign-in, config.yaml, session transcripts).
void discover_minimax_logs(SourceDiscovery& d) {
    std::vector<std::filesystem::path> roots = d.options.roots_of(Source::MiniMax);
    // MiniMax Code itself takes MAVIS_DATA_DIR, its older name, only when MINIMAX_DATA_DIR is unset.
    const std::string& current = d.options.env_of(Source::MiniMax, 0);
    const std::string& env = blank_text(current) ? d.options.env_of(Source::MiniMax, 1) : current;
    if (roots.empty() && !blank_text(env)) {
        for (const auto& part : split_list(env)) {
            const std::string trimmed = trim_copy(part);
            if (!blank_text(trimmed)) roots.push_back(expand_user(trimmed, d.options.home));
        }
    }
    if (roots.empty() && blank_text(env) && !d.options.home.empty()) roots.push_back(d.options.home / ".minimax");
    for (const auto& root : roots) {
        const int before = static_cast<int>(d.result.files.size());
        tick_walk(d.tick);
        const std::filesystem::path folder = root / "v2" / "sqlite";
        if (plain_directory(root) && plain_directory(root / "v2") && plain_directory(folder))
            list_database(d, folder / "runtime-state.sqlite", Source::MiniMax);
        d.searched(root, before);
    }
}

SourceDiscoverFn discover_function(Source source) {
    switch (source) {
        case Source::Claude:
            return discover_claude_logs;
        case Source::Codex:
            return discover_codex_logs;
        case Source::Grok:
            return discover_grok_logs;
        case Source::Pi:
            return discover_pi_logs;
        case Source::Dsh:
            return discover_dsh_logs;
        case Source::Antigravity:
            return discover_antigravity_logs;
        case Source::Gemini:
            return discover_gemini_logs;
        case Source::Copilot:
            return discover_copilot_logs;
        case Source::Hermes:
            return discover_hermes_logs;
        case Source::Qwen:
            return discover_qwen_logs;
        case Source::Kimi:
            return discover_kimi_logs;
        case Source::Amp:
            return discover_amp_logs;
        case Source::Droid:
            return discover_droid_logs;
        case Source::Codebuff:
            return discover_codebuff_logs;
        case Source::Cline:
            return discover_cline_logs;
        case Source::Goose:
            return discover_goose_logs;
        case Source::OpenCode:
            return discover_opencode_logs;
        case Source::Kilo:
            return discover_kilo_logs;
        case Source::ZCode:
            return discover_zcode_logs;
        case Source::OpenClaw:
            return discover_openclaw_logs;
        case Source::Omp:
            return discover_omp_logs;
        case Source::Devin:
            return discover_devin_logs;
        case Source::Mux:
            return discover_mux_logs;
        case Source::Zed:
            return discover_zed_logs;
        case Source::Forge:
            return discover_forge_logs;
        case Source::MistralVibe:
            return discover_vibe_logs;
        case Source::MiniMax:
            return discover_minimax_logs;
    }
    return nullptr;
}

DiscoverResult discover_logs(const DiscoverOptions& options) {
    DiscoverResult result;
    result.home = path_to_utf8(options.home);
    result.home_missing = options.home.empty();
    auto millis = [](std::chrono::steady_clock::time_point start) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    auto note = [&](const std::string& text) {
        if (options.on_status) options.on_status(text);
    };
    for (const auto& spec : source_registry()) {
        if (!options.loads(spec.id)) continue;
        const int slot = source_index(spec.id);
        const std::string label = std::string("discover ") + spec.key;
        note(label);
        WalkTick tick;
        tick.status = options.on_status ? &options.on_status : nullptr;
        tick.label = label.c_str();
        const auto start = std::chrono::steady_clock::now();
        const int files_before = static_cast<int>(result.files.size());
        SourceDiscovery discovery{options, result, &tick, [&](const std::filesystem::path& shown, int before) {
                                      SearchedDir dir;
                                      dir.source = spec.id;
                                      dir.path = path_to_utf8(shown);
                                      std::error_code error;
                                      dir.exists = std::filesystem::is_directory(shown, error);
                                      dir.files = static_cast<int>(result.files.size()) - before;
                                      result.searched.push_back(std::move(dir));
                                  }};
        discover_function(spec.id)(discovery);
        result.discover_ms[slot] = millis(start);
        note(label + " files " + std::to_string(static_cast<int>(result.files.size()) - files_before) + " not_opened " +
             std::to_string(result.not_opened[slot]));
    }
    std::sort(result.files.begin(), result.files.end(),
              [](const LogFile& a, const LogFile& b) { return generic_utf8(a.path) < generic_utf8(b.path); });
    return result;
}

namespace {

// A line longer than this is skipped. It bounds the memory a streamed log can take.
constexpr std::size_t kMaxLineBytes = 64ull * 1024ull * 1024ull;
constexpr std::size_t kReadChunk = 1024ull * 1024ull;

// Cuts a byte stream into lines the way for_each_line cuts a string: a leading UTF-8 BOM is dropped,
// a trailing '\r' is removed, empty lines are not passed on but still counted, and an unterminated
// last line is passed on by finish().
template <typename Fn>
class LineSplitter {
public:
    explicit LineSplitter(Fn fn) : fn_(std::move(fn)) {}

    void push(const char* data, std::size_t size) {
        std::size_t index = 0;
        while (index < size) {
            const void* found = std::memchr(data + index, '\n', size - index);
            const std::size_t end = found ? static_cast<std::size_t>(static_cast<const char*>(found) - data) : size;
            if (!skipping_) {
                pending_.append(data + index, end - index);
                if (pending_.size() > kMaxLineBytes) {
                    too_long.push_back(line_);
                    pending_.clear();
                    pending_.shrink_to_fit();
                    skipping_ = true;
                }
            }
            if (!found) break;
            if (!skipping_) emit();
            skipping_ = false;
            pending_.clear();
            ++line_;
            index = end + 1;
        }
    }

    void finish() {
        if (!skipping_ && !pending_.empty()) emit();
        pending_.clear();
    }

    std::vector<int> too_long;

private:
    void emit() {
        std::string_view row = pending_;
        if (line_ == 1 && row.size() >= 3 && static_cast<unsigned char>(row[0]) == 0xEF &&
            static_cast<unsigned char>(row[1]) == 0xBB && static_cast<unsigned char>(row[2]) == 0xBF) {
            row.remove_prefix(3);
        }
        if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
        if (!row.empty()) fn_(line_, row);
    }

    Fn fn_;
    std::string pending_;
    bool skipping_ = false;
    int line_ = 1;
};

// Reads a Codex log (plain or zstd) as a stream, so neither the file nor its decompressed text is ever
// held whole: Codex rollouts can be several hundred megabytes. Memory is bounded by the longest line.
ParseResult stream_codex_file(const LogFile& file, const std::string& shown, bool compressed) {
    ParseResult result;
    std::string error;
    std::int64_t length = 0;
    FILE* handle = open_log(file.path, length, error);
    if (!handle) {
        result.unread = true;
        result.warnings.push_back({shown, error, WarningKind::Skipped});
        return result;
    }
#if defined(_WIN32)
    const int rewound = _fseeki64(handle, 0, SEEK_SET);
#else
    const int rewound = fseeko(handle, 0, SEEK_SET);
#endif
    if (rewound != 0) {
        std::fclose(handle);
        result.unread = true;
        result.warnings.push_back({shown, "Could not read file", WarningKind::Skipped});
        return result;
    }
    CodexParser parser(shown, file.mtime_unix_ms);
    auto feed = [&parser](int line_no, std::string_view line) { parser.line(line_no, line); };
    LineSplitter<decltype(feed)> lines(feed);
    std::vector<char> chunk(kReadChunk);
    bool read_failed = false;
    std::uint64_t produced = 0;
    std::string zstd_error;
    std::uint64_t dropped = 0;

    if (!compressed) {
        while (true) {
            const std::size_t n = std::fread(chunk.data(), 1, chunk.size(), handle);
            if (n > 0) {
                lines.push(chunk.data(), n);
                produced += n;
            }
            if (n < chunk.size()) {
                read_failed = std::ferror(handle) != 0;
                break;
            }
        }
    } else {
        ZSTD_DCtx* context = ZSTD_createDCtx();
        if (!context) {
            std::fclose(handle);
            result.unread = true;
            result.warnings.push_back(
                {shown, "Could not decompress zstd log: could not create a zstd decoder", WarningKind::Skipped});
            return result;
        }
        std::vector<char> out(ZSTD_DStreamOutSize());
        std::uint64_t consumed = 0;       // compressed bytes handed to the decoder so far
        std::uint64_t last_complete = 0;  // compressed offset just after the last complete frame
        std::size_t last_result = 0;
        bool failed = false;
        while (!failed) {
            const std::size_t n = std::fread(chunk.data(), 1, chunk.size(), handle);
            if (n == 0) {
                read_failed = std::ferror(handle) != 0;
                break;
            }
            ZSTD_inBuffer input{chunk.data(), n, 0};
            // A full output buffer can leave decoded bytes inside the decoder, so call again until it
            // returns less than a full buffer, even after the input is used up.
            bool output_full = false;
            while (input.pos < input.size || output_full) {
                ZSTD_outBuffer output{out.data(), out.size(), 0};
                const std::size_t before = input.pos;
                last_result = ZSTD_decompressStream(context, &output, &input);
                if (ZSTD_isError(last_result)) {
                    zstd_error = ZSTD_getErrorName(last_result);
                    const std::uint64_t at = last_complete > 0 ? last_complete : consumed + before;
                    dropped = static_cast<std::uint64_t>(length) - at;
                    if (dropped == 0) dropped = static_cast<std::uint64_t>(length) - (consumed + input.pos);
                    failed = true;
                    break;
                }
                if (output.pos > 0) {
                    lines.push(out.data(), output.pos);
                    produced += output.pos;
                }
                output_full = output.pos == output.size;
                if (last_result == 0) last_complete = consumed + input.pos;
            }
            consumed += n;
        }
        // Every byte was read but the last frame did not end.
        if (!failed && !read_failed && last_result != 0) {
            zstd_error = "truncated zstd frame";
            dropped = static_cast<std::uint64_t>(length) - last_complete;
            if (dropped == 0) dropped = static_cast<std::uint64_t>(length);
        }
        ZSTD_freeDCtx(context);
    }
    std::fclose(handle);

    if (read_failed && produced == 0) {
        result.unread = true;
        result.warnings.push_back({shown, "Could not read file", WarningKind::Skipped});
        return result;
    }
    if (!zstd_error.empty() && produced == 0) {
        result.unread = true;
        result.warnings.push_back({shown, "Could not decompress zstd log: " + zstd_error, WarningKind::Skipped});
        return result;
    }
    lines.finish();
    if (read_failed) result.warnings.push_back({shown, "Could not read the end of the file", WarningKind::Partial});
    if (!zstd_error.empty()) {
        result.warnings.push_back({shown,
                                   "zstd frame ended early; dropped " + std::to_string(dropped) + " compressed bytes",
                                   WarningKind::Partial});
    }
    for (const int line : lines.too_long) {
        result.warnings.push_back(
            {shown, "Line " + std::to_string(line) + ": longer than 64MB, skipped", WarningKind::Skipped});
    }
    ParseResult parsed = parser.finish();
    parsed.warnings.insert(parsed.warnings.begin(), result.warnings.begin(), result.warnings.end());
    return parsed;
}

// A SQLite source: one read-only SELECT of the columns the source names, from the one table it names.
ParseResult read_sqlite_source(const LogFile& file, const SqliteTable& spec, const std::string& shown) {
    ParseResult result;
    std::string error;
    auto reader = SqliteReader::open(file.path, error);
    if (!reader) {
        result.unread = true;
        result.warnings.push_back({shown, "Could not open the database: " + error, WarningKind::Skipped});
        return result;
    }
    if (spec.read) {
        // The source's own read-only queries, through the same reader.
        struct Served final : SqliteSource {
            SqliteReader& reader;
            explicit Served(SqliteReader& r) : reader(r) {}
            std::vector<std::string> columns(std::string_view table, std::string& error) override {
                return reader.columns(table, error);
            }
            bool query(std::string_view sql, const RowFn& row, std::string& error) override {
                return reader.query(sql, {}, row, error);
            }
        } served(*reader);
        return spec.read(served, file, shown);
    }
    const std::vector<std::string> present = reader->columns(spec.table, error);
    if (present.empty()) {
        result.unread = true;
        result.warnings.push_back(
            {shown, std::string("The database has no ") + spec.table + " table", WarningKind::Skipped});
        return result;
    }
    // Identifiers are BurnDot's own names, quoted; a column an older schema lacks reads as NULL.
    std::string sql = "SELECT ";
    for (std::size_t i = 0; i < spec.columns.size(); ++i) {
        if (i > 0) sql += ", ";
        const std::string name = spec.columns[i];
        sql += std::find(present.begin(), present.end(), name) != present.end() ? "\"" + name + "\"" : "NULL";
    }
    sql += std::string(" FROM \"") + spec.table + "\"";
    if (spec.where && *spec.where) sql += std::string(" WHERE ") + spec.where;
    std::vector<std::vector<SqliteValue>> rows;
    const bool ok = reader->query(
        sql, {},
        [&rows](const std::vector<SqliteValue>& row) {
            rows.push_back(row);
            return true;
        },
        error);
    if (!ok) {
        result.unread = true;
        result.warnings.push_back({shown, "Could not read the database: " + error, WarningKind::Skipped});
        return result;
    }
    return spec.parse(rows, file, shown);
}

}  // namespace

ParseResult parse_log_file(const LogFile& file, std::uintmax_t offset) {
    ParseResult result;
    const std::string shown = path_to_utf8(file.path);
    // A source with both a text parser and SQLite (OpenClaw) reads its .sqlite files as databases.
    const SourceSpec& spec = source_spec(file.source);
    if (const SqliteTable& sqlite = spec.sqlite;
        (sqlite.parse || sqlite.read) &&
        (!spec.parse || ends_with(lower_copy(path_to_utf8(file.path.filename())), ".sqlite"))) {
        ParseResult parsed = read_sqlite_source(file, sqlite, shown);
        for (auto& warning : parsed.warnings) {
            if (!warning.source_set) {
                warning.source = file.source;
                warning.source_set = true;
            }
        }
        return parsed;
    }
    const auto name = lower_copy(path_to_utf8(file.path.filename()));
    const bool compressed = ends_with(name, ".jsonl.zst") || ends_with(name, ".jsonl.zstd");
    if (file.source == Source::Codex && offset == 0) {
        ParseResult streamed = stream_codex_file(file, shown, compressed);
        for (auto& warning : streamed.warnings) {
            if (!warning.source_set) {
                warning.source = file.source;
                warning.source_set = true;
            }
        }
        return streamed;
    }
    if (offset > 0 && compressed) {
        result.rejected_tail = true;
        result.warnings.push_back({shown, "Tail is not on a line boundary", WarningKind::Info});
        return result;
    }
    std::string error;
    bool rejected = false;
    std::string bytes = read_file_bytes(file.path, offset, rejected, error);
    if (rejected) {
        result.rejected_tail = true;
        result.warnings.push_back({shown, error, WarningKind::Info});
        return result;
    }
    if (!error.empty()) {
        result.unread = true;
        result.warnings.push_back({shown, error, WarningKind::Skipped});
        return result;
    }
    if (compressed) {
        const ZstdResult decoded = decompress_zstd(bytes);
        if (!decoded.ok) {
            result.unread = true;
            result.warnings.push_back({shown, "Could not decompress zstd log: " + decoded.error, WarningKind::Skipped});
            return result;
        }
        if (decoded.dropped_bytes > 0) {
            result.warnings.push_back(
                {shown,
                 "zstd frame ended early; dropped " + std::to_string(decoded.dropped_bytes) + " compressed bytes",
                 WarningKind::Partial});
        }
        bytes = decoded.text;
    }
    // A side file that cannot be read leaves companion_text empty; the parser then does without it.
    LogFile with_side;
    const LogFile* parsed_file = &file;
    if (!file.companion.empty()) {
        with_side = file;
        std::string side_error;
        bool side_rejected = false;
        with_side.companion_text = read_file_bytes(file.companion, 0, side_rejected, side_error);
        if (!side_error.empty() || with_side.companion_text.size() > kMaxCompanionBytes)
            with_side.companion_text.clear();
        parsed_file = &with_side;
    }
    ParseResult parsed = source_spec(file.source).parse(bytes, *parsed_file, shown);
    if (!result.warnings.empty()) {
        parsed.warnings.insert(parsed.warnings.begin(), result.warnings.begin(), result.warnings.end());
    }
    for (auto& warning : parsed.warnings) {
        if (!warning.source_set) {
            warning.source = file.source;
            warning.source_set = true;
        }
    }
    return parsed;
}

bool write_file_atomic(const std::filesystem::path& file, std::string_view data, std::string& error) {
    // Write a sibling temp file, flush it to disk, then rename it over the target. A crash or power
    // loss leaves either the old file or the new one, never a truncated mix. Several writers can
    // replace the same file at once (each Claude Code session's status line and the window all write
    // account-limits.json), so each write gets its own temp name: process id plus a per-process
    // counter. Writers then never share a temp file, and the last rename wins with a whole file.
    static std::atomic<std::uint64_t> temp_counter{0};
#if defined(_WIN32)
    const unsigned long process_id = GetCurrentProcessId();
#else
    const unsigned long process_id = static_cast<unsigned long>(::getpid());
#endif
    std::filesystem::path temp = file;
    temp += "." + std::to_string(process_id) + "." + std::to_string(temp_counter.fetch_add(1)) + ".tmp";
    // Versions before #237 always used file + ".tmp"; a crash could leave one behind. Remove it after a
    // successful write so the data folder does not keep it forever.
    std::filesystem::path legacy_temp = file;
    legacy_temp += ".tmp";
#if defined(_WIN32)
    const std::wstring temp_api = win_api_path(temp);
    HANDLE handle =
        CreateFileW(temp_api.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = "Could not create the temporary file";
        return false;
    }
    bool ok = true;
    std::size_t done = 0;
    while (ok && done < data.size()) {
        const std::size_t chunk = std::min<std::size_t>(data.size() - done, 1u << 30);
        DWORD wrote = 0;
        ok = WriteFile(handle, data.data() + done, static_cast<DWORD>(chunk), &wrote, nullptr) && wrote > 0;
        done += wrote;
    }
    if (ok) ok = FlushFileBuffers(handle) != 0;
    if (!CloseHandle(handle)) ok = false;
    if (!ok) {
        DeleteFileW(temp_api.c_str());
        error = "Could not write the temporary file";
        return false;
    }
    if (!MoveFileExW(temp_api.c_str(), win_api_path(file).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp_api.c_str());
        error = "Could not replace the file";
        return false;
    }
    DeleteFileW(win_api_path(legacy_temp).c_str());
#else
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) {
        error = "Could not create the temporary file";
        return false;
    }
    bool ok = true;
    std::size_t done = 0;
    while (ok && done < data.size()) {
        const ssize_t wrote = ::write(fd, data.data() + done, data.size() - done);
        if (wrote < 0 && errno == EINTR) continue;
        ok = wrote > 0;
        if (ok) done += static_cast<std::size_t>(wrote);
    }
    if (ok) ok = ::fsync(fd) == 0;
    if (::close(fd) != 0) ok = false;
    if (!ok) {
        ::unlink(temp.c_str());
        error = "Could not write the temporary file";
        return false;
    }
    if (::rename(temp.c_str(), file.c_str()) != 0) {
        ::unlink(temp.c_str());
        error = "Could not replace the file";
        return false;
    }
    ::unlink(legacy_temp.c_str());
#endif
    return true;
}

bool with_file_lock(const std::filesystem::path& lock_file, const std::function<bool()>& body) {
    // Try without blocking and retry, so a holder that hangs delays a writer by at most kWait instead
    // of forever. The lock is an OS file lock, not the file's existence: it ends with its handle.
    constexpr auto kWait = std::chrono::seconds(2);
    constexpr auto kRetry = std::chrono::milliseconds(5);
    const auto deadline = std::chrono::steady_clock::now() + kWait;
#if defined(_WIN32)
    HANDLE handle = CreateFileW(win_api_path(lock_file).c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return body();
    OVERLAPPED range{};
    bool locked = false;
    while (!(locked = LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &range) != 0) &&
           std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(kRetry);
    const bool result = body();
    if (locked) UnlockFileEx(handle, 0, 1, 0, &range);
    CloseHandle(handle);
    return result;
#else
    const int fd = ::open(lock_file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
    if (fd < 0) return body();
    // flock, not fcntl locks: an flock belongs to this open file, so two threads of one process that
    // each open the lock file also take turns.
    while (::flock(fd, LOCK_EX | LOCK_NB) != 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(kRetry);
    const bool result = body();
    ::close(fd);  // closing the last descriptor releases the lock
    return result;
#endif
}

}  // namespace burndot
