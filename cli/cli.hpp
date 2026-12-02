#pragma once

#include <cstdint>
#include <optional>

int burndot_main(int argc, char** argv, std::optional<std::int64_t> now_ms = std::nullopt, int parse_threads = 0);
