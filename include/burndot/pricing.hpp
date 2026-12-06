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

    // How a found quote splits by token kind; the four parts add up to Quote::usd (up to rounding). cache_read_as_input is
    // what the cache reads would have cost at the same request's fresh input rate (not part of usd).
    struct QuoteParts {
        double input = 0;
        double output = 0;
        double cache_write = 0;
        double cache_read = 0;
        double cache_read_as_input = 0;
    };

    // tier is "standard", "flex", "fast", or "ultrafast".
    // exclude_cn_holidays applies only to a DeepSeek model priced by the peak table.
    // parts, when given, receives the split of a found quote (left untouched otherwise).
    Quote cost_for(const UsageRecord& record, std::string_view tier, bool exclude_cn_holidays = false,
                   QuoteParts* parts = nullptr) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The date the built-in price snapshot was taken ("2026-12-01"), from its "_burndot.retrieved" note;
// empty when it has none.
std::string builtin_price_date();

// Who sells a model, by its name: "Anthropic", "OpenAI", "Google", "xAI" or "DeepSeek"; empty when the
// name says nothing about it. Used to group the models without a price in Settings.
std::string_view model_vendor(std::string_view model);

}  // namespace burndot
