#pragma once

// Downloading a public price snapshot: the only network code (library burndot_net).

#include <filesystem>
#include <string>
#include <string_view>

namespace burndot {

struct PriceUpdateResult {
    bool ok = false;
    std::string message;
    std::filesystem::path written;
};

// Downloads a public price snapshot. Refuses an empty data directory and any
// URL that is not https. This is the only network entry point in the program.
PriceUpdateResult update_prices(const std::filesystem::path& data_dir, std::string url);
const char* default_price_url();
// True only when body loads as a price table. A JSON object with no model rates is rejected.
bool price_snapshot_usable(std::string_view body, std::string& error);
// Replaces prices.json only after the body loads. A bad body leaves the previous file in place.
bool store_price_snapshot(const std::filesystem::path& data_dir, std::string_view body, std::string& error);

}  // namespace burndot
