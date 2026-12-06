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

}  // namespace

AccountLimits read_account_limits(const std::filesystem::path& data_dir) {
    if (data_dir.empty()) return {};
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

bool save_weekly_limit(const std::filesystem::path& data_dir, Source source, const LimitSnapshot& limit,
                       std::string& error) {
    if (data_dir.empty()) {
        error = "no data folder";
        return false;
    }
    AccountLimits limits = read_account_limits(data_dir);
    auto& slot = limits.weekly[source_index(source)];
    if (same_limit(slot, limit) && limit.observed_ms >= slot->observed_ms &&
        limit.observed_ms - slot->observed_ms < kLimitRefreshMs)
        return true;
    slot = limit;
    return write_file_atomic(data_dir / kAccountLimitsFile, account_limits_to_json(limits), error);
}

}  // namespace burndot
