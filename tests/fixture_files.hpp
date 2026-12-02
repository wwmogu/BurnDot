#pragma once

#include "test_runner.hpp"
#include "zstd.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace test {

inline void write_file(const std::filesystem::path& path, const std::string& body) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << body;
    output.close();
    CHECK(output);
}

inline void write_zstd(const std::filesystem::path& path, const std::string& body) {
    std::string compressed(ZSTD_compressBound(body.size()), '\0');
    const std::size_t size = ZSTD_compress(compressed.data(), compressed.size(), body.data(), body.size(), 3);
    CHECK(!ZSTD_isError(size));
    compressed.resize(size);
    write_file(path, compressed);
}

}  // namespace test
