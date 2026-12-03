// Codex logs are read as a stream (#157): large rollouts must not be skipped, and the streamed reader
// must give the same rows as parsing the whole text at once.
#include "burndot/discover.hpp"
#include "burndot/parse.hpp"

#include "fixture_files.hpp"
#include "test_runner.hpp"
#include "zstd.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

std::filesystem::path stream_scratch(const char* name) {
    auto path = std::filesystem::temp_directory_path() / (std::string("burndot-stream-") + name);
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

std::string session_line(const std::string& id) {
    return "{\"timestamp\":\"2026-04-01T00:00:00Z\",\"type\":\"session_meta\",\"payload\":{\"id\":\"" + id +
           "\",\"model\":\"gpt-5\"}}";
}

std::string token_line(int second, int input, int cached, int output) {
    const std::string sec = (second < 10 ? "0" : "") + std::to_string(second);
    return "{\"timestamp\":\"2026-04-01T00:00:" + sec +
           "Z\",\"type\":\"event_msg\",\"payload\":{\"type\":\"token_count\",\"info\":{\"model\":\"gpt-5\","
           "\"last_token_usage\":{\"input_tokens\":" +
           std::to_string(input) + ",\"cached_input_tokens\":" + std::to_string(cached) +
           ",\"output_tokens\":" + std::to_string(output) + ",\"total_tokens\":" + std::to_string(input + output) +
           "}}}}";
}

// A large line that the parser does not need, like the encrypted reasoning that makes real rollouts big.
std::string filler_line(std::size_t size) {
    const std::string head = "{\"type\":\"response_item\",\"payload\":{\"type\":\"reasoning\",\"encrypted_content\":\"";
    const std::string tail = "\"}}";
    return head + std::string(size - head.size() - tail.size(), 'A') + tail;
}

burndot::LogFile codex_file(const std::filesystem::path& path) {
    burndot::LogFile file;
    file.path = path;
    file.source = burndot::Source::Codex;
    file.size = std::filesystem::file_size(path);
    return file;
}

void check_same_rows(const burndot::ParseResult& left, const burndot::ParseResult& right) {
    CHECK_EQ(left.records.size(), right.records.size());
    if (left.records.size() != right.records.size()) return;
    for (std::size_t i = 0; i < left.records.size(); ++i) {
        const auto& a = left.records[i];
        const auto& b = right.records[i];
        CHECK_EQ(a.session_id, b.session_id);
        CHECK_EQ(a.model, b.model);
        CHECK_EQ(a.timestamp_ms, b.timestamp_ms);
        CHECK_EQ(a.input_tokens, b.input_tokens);
        CHECK_EQ(a.cache_read_tokens, b.cache_read_tokens);
        CHECK_EQ(a.output_tokens, b.output_tokens);
        CHECK_EQ(a.sequence, b.sequence);
        CHECK_EQ(a.fingerprint, b.fingerprint);
    }
}

bool has_warning(const burndot::ParseResult& parsed, const std::string& text, burndot::WarningKind kind) {
    for (const auto& warning : parsed.warnings) {
        if (warning.message.find(text) != std::string::npos && warning.kind == kind) return true;
    }
    return false;
}

}  // namespace

TEST(streamed_codex_log_matches_a_whole_text_parse) {
    auto root = stream_scratch("same");
    // A BOM, CRLF endings, an empty line, lines that cross the 1 MB read chunks and an unterminated last line.
    std::string text = "\xEF\xBB\xBF" + session_line("thread-stream") + "\r\n";
    text += token_line(1, 100, 40, 10) + "\r\n\r\n";
    for (int i = 0; i < 5; ++i) text += filler_line(300 * 1024 + 7 * i) + "\n";
    text += token_line(2, 50, 0, 5) + "\n";
    text += filler_line(1024 * 1024 + 3) + "\r\n";
    text += token_line(3, 70, 20, 7);

    const auto plain = root / "rollout-plain.jsonl";
    const auto packed = root / "rollout-packed.jsonl.zst";
    test::write_file(plain, text);
    test::write_zstd(packed, text);

    const auto whole_plain = burndot::parse_codex_jsonl(text, plain.string(), 0);
    const auto whole_packed = burndot::parse_codex_jsonl(text, packed.string(), 0);
    CHECK_EQ(whole_plain.records.size(), 3u);
    const auto streamed_plain = burndot::parse_log_file(codex_file(plain), 0);
    const auto streamed_packed = burndot::parse_log_file(codex_file(packed), 0);
    CHECK(!streamed_plain.unread);
    CHECK(!streamed_packed.unread);
    check_same_rows(streamed_plain, whole_plain);
    check_same_rows(streamed_packed, whole_packed);
    CHECK_EQ(streamed_plain.warnings.size(), whole_plain.warnings.size());
    CHECK_EQ(streamed_packed.warnings.size(), whole_packed.warnings.size());
    std::filesystem::remove_all(root);
}

TEST(codex_zstd_log_over_512mb_decompressed_is_read_not_skipped) {
    auto root = stream_scratch("huge-zst");
    const auto path = root / "rollout-huge.jsonl.zst";
    {
        // Compressed as a stream so the test never holds the 520 MB of text.
        ZSTD_CCtx* context = ZSTD_createCCtx();
        CHECK(context != nullptr);
        ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, 1);
        std::ofstream output(path, std::ios::binary);
        std::string out(ZSTD_CStreamOutSize(), '\0');
        auto put = [&](const std::string& body, ZSTD_EndDirective mode) {
            ZSTD_inBuffer input{body.data(), body.size(), 0};
            bool done = false;
            while (!done) {
                ZSTD_outBuffer buffer{out.data(), out.size(), 0};
                const std::size_t left = ZSTD_compressStream2(context, &buffer, &input, mode);
                CHECK(!ZSTD_isError(left));
                output.write(out.data(), static_cast<std::streamsize>(buffer.pos));
                done = ZSTD_isError(left) || (mode == ZSTD_e_end ? left == 0 : input.pos == input.size);
            }
        };
        put(session_line("thread-huge") + "\n" + token_line(1, 100, 40, 10) + "\n", ZSTD_e_continue);
        std::string block;
        for (int i = 0; i < 16; ++i) block += filler_line(64 * 1024) + "\n";  // 1 MB
        for (int i = 0; i < 520; ++i) put(block, ZSTD_e_continue);
        put(token_line(2, 50, 0, 5) + "\n", ZSTD_e_end);
        ZSTD_freeCCtx(context);
    }
    const auto parsed = burndot::parse_log_file(codex_file(path), 0);
    CHECK(!parsed.unread);
    CHECK_EQ(parsed.records.size(), 2u);
    CHECK(parsed.warnings.empty());
    std::int64_t tokens = 0;
    for (const auto& record : parsed.records)
        tokens += record.input_tokens + record.cache_read_tokens + record.output_tokens;
    CHECK_EQ(tokens, 165);
    std::filesystem::remove_all(root);
}

TEST(codex_line_over_64mb_is_skipped_and_the_rest_still_counts) {
    auto root = stream_scratch("long-line");
    const auto path = root / "rollout-long.jsonl";
    std::string text = session_line("thread-long") + "\n" + token_line(1, 100, 40, 10) + "\n";
    text += filler_line(64ull * 1024ull * 1024ull + 10) + "\n";
    text += token_line(2, 50, 0, 5) + "\n";
    test::write_file(path, text);
    text.clear();
    text.shrink_to_fit();
    const auto parsed = burndot::parse_log_file(codex_file(path), 0);
    CHECK(!parsed.unread);
    CHECK_EQ(parsed.records.size(), 2u);
    CHECK(has_warning(parsed, "Line 3: longer than 64MB, skipped", burndot::WarningKind::Skipped));
    for (const auto& warning : parsed.warnings) {
        CHECK(warning.source_set);
        CHECK(warning.source == burndot::Source::Codex);
    }
    std::filesystem::remove_all(root);
}

TEST(torn_codex_zstd_keeps_the_complete_frames) {
    auto root = stream_scratch("torn-zst");
    const auto path = root / "rollout-torn.jsonl.zst";
    auto frame = [](const std::string& body) {
        std::string compressed(ZSTD_compressBound(body.size()), '\0');
        const std::size_t size = ZSTD_compress(compressed.data(), compressed.size(), body.data(), body.size(), 1);
        CHECK(!ZSTD_isError(size));
        compressed.resize(size);
        return compressed;
    };
    std::string bytes = frame(session_line("thread-torn") + "\n" + token_line(1, 100, 40, 10) + "\n");
    const std::string second = frame(token_line(2, 50, 0, 5) + "\n");
    bytes.append(second.data(), second.size() / 2);
    test::write_file(path, bytes);
    const auto parsed = burndot::parse_log_file(codex_file(path), 0);
    CHECK(!parsed.unread);
    CHECK_EQ(parsed.records.size(), 1u);
    CHECK(has_warning(parsed, "dropped", burndot::WarningKind::Partial));
    std::filesystem::remove_all(root);
}

TEST(unreadable_codex_zstd_is_reported_unread) {
    auto root = stream_scratch("bad-zst");
    const auto path = root / "rollout-bad.jsonl.zst";
    test::write_file(path, "this is not zstd at all\n");
    const auto parsed = burndot::parse_log_file(codex_file(path), 0);
    CHECK(parsed.unread);
    CHECK(parsed.records.empty());
    CHECK(has_warning(parsed, "Could not decompress zstd log", burndot::WarningKind::Skipped));
    std::filesystem::remove_all(root);
}
