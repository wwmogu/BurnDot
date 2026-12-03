#pragma once

// The price table used to estimate costs.

#include "burndot/record.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace burndot {

class PriceTable {
public:
    PriceTable();
    ~PriceTable();
    PriceTable(PriceTable&&) noexcept;
    PriceTable& operator=(PriceTable&&) noexcept;
    PriceTable(const PriceTable&) = delete;
    PriceTable& operator=(const PriceTable&) = delete;

    bool load_json(std::string_view json, std::string& error);
    bool load_embedded();
    bool load_file(const std::filesystem::path& path, std::string& error);
    std::size_t size() const;

    struct Quote {
        bool found = false;
        double usd = 0;
        bool estimated = false;
    };

    // tier is "standard", "flex", "fast", or "ultrafast".
    // exclude_cn_holidays applies only to a DeepSeek model priced by the peak table.
    Quote cost_for(const UsageRecord& record, std::string_view tier, bool exclude_cn_holidays = false) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace burndot
