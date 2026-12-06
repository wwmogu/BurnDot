// Reading and writing <data folder>/account-limits.json (burndot_platform).

#include "burndot/account_limits.hpp"
#include "burndot/paths.hpp"

#include <fstream>
#include <iterator>
#include <system_error>

namespace burndot {

namespace {

// The file is a few hundred bytes; anything far larger is not ours.
constexpr std::uintmax_t kMaxBytes = 64 * 1024;

// Several writers share the file (#328): every Claude Code status line runs burndot-cli, and the window
// saves Codex and Antigravity limits. Each one reads the whole file, changes its own source and writes the
// whole file back, so they take turns through this lock; otherwise the later write drops the other
// source's new value. Readers take it too: on Windows an open reader makes the writer's replace fail.
std::filesystem::path lock_file(const std::filesystem::path& data_dir) {
    std::filesystem::path lock = data_dir / kAccountLimitsFile;
    lock += ".lock";
    return lock;
}

AccountLimits read_unlocked(const std::filesystem::path& data_dir) {
    const auto file = data_dir / kAccountLimitsFile;
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error) || std::filesystem::is_symlink(file, error)) return {};
    const auto size = std::filesystem::file_size(file, error);
    if (error || size > kMaxBytes) return {};
    std::ifstream input(file, std::ios::binary);
    if (!input) return {};
    const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    return parse_account_limits(text);
}

}  // namespace

AccountLimits read_account_limits(const std::filesystem::path& data_dir) {
    if (data_dir.empty()) return {};
    // No file yet: nothing to read, and no lock file is created just to look.
    std::error_code error;
    if (!std::filesystem::exists(data_dir / kAccountLimitsFile, error)) return {};
    AccountLimits limits;
    with_file_lock(lock_file(data_dir), [&] {
        limits = read_unlocked(data_dir);
        return true;
    });
    return limits;
}

bool save_weekly_limit(const std::filesystem::path& data_dir, Source source, const LimitSnapshot& limit,
                       std::string& error) {
    if (data_dir.empty()) {
        error = "no data folder";
        return false;
    }
    return with_file_lock(lock_file(data_dir), [&] {
        AccountLimits limits = read_unlocked(data_dir);
        auto& slot = limits.weekly[source_index(source)];
        if (same_limit(slot, limit) && limit.observed_ms - slot->observed_ms < kLimitRefreshMs)
            return true;
        slot = limit;
        return write_file_atomic(data_dir / kAccountLimitsFile, account_limits_to_json(limits), error);
    });
}

}  // namespace burndot
