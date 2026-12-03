#include "test_runner.hpp"

#include "burndot/price_update.hpp"
#include "burndot/pricing.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

std::filesystem::path scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-031-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

}  // namespace

TEST(price_update_refuses_to_write_or_use_plain_http) {
    auto refused = burndot::update_prices({}, burndot::default_price_url());
    CHECK(!refused.ok);
    CHECK(refused.message.find("data folder") != std::string::npos);
    auto http = burndot::update_prices(std::filesystem::temp_directory_path() / "burndot-should-not-write",
                                          "http://example.com/prices.json");
    CHECK(!http.ok);
    CHECK(http.message.find("https") != std::string::npos);
    CHECK(!std::filesystem::exists(std::filesystem::temp_directory_path() / "burndot-should-not-write"));
}

TEST(a_bad_price_payload_does_not_replace_a_working_snapshot) {
    auto root = scratch("prices");
    const char* good = "{\"gpt-test\":{\"input_cost_per_token\":1,\"output_cost_per_token\":1}}";
    std::string error;
    CHECK(burndot::store_price_snapshot(root, good, error));
    const auto path = root / "prices.json";
    std::ifstream before(path);
    std::string original((std::istreambuf_iterator<char>(before)), std::istreambuf_iterator<char>());
    before.close();
    CHECK(!burndot::price_snapshot_usable("{\"error\":\"temporarily unavailable\"}", error));
    CHECK(!burndot::store_price_snapshot(root, "{\"error\":\"temporarily unavailable\"}", error));
    std::ifstream after(path);
    std::string kept((std::istreambuf_iterator<char>(after)), std::istreambuf_iterator<char>());
    after.close();
    CHECK_EQ(kept, original);
    burndot::PriceTable prices;
    CHECK(prices.load_file(path, error));
    CHECK(prices.size() >= 1);
    std::filesystem::remove_all(root);
}
