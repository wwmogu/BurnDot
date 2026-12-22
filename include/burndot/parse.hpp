#pragma once

// Parsing logs: the per-source parsers and dedup functions, zstd, and reading one log file.

#include "burndot/discover.hpp"
#include "burndot/record.hpp"
#include "burndot/sqlite_value.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace burndot {

ParseResult parse_claude_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms);
ParseResult parse_codex_jsonl(std::string_view text, std::string path, std::int64_t fallback_ms);
// The Codex parser fed one line at a time, so a log can be read as a stream without holding the whole
// file in memory. parse_codex_jsonl is this parser fed from a string.
class CodexParser {
public:
    CodexParser(std::string path, std::int64_t fallback_ms);
    ~CodexParser();
    CodexParser(const CodexParser&) = delete;
    CodexParser& operator=(const CodexParser&) = delete;
    // line_no counts from 1, as for_each_line numbers lines; line has no line break.
    void line(int line_no, std::string_view line);
    ParseResult finish();

private:
    struct State;
    std::unique_ptr<State> state_;
};
ParseResult parse_grok_jsonl(std::string_view text, std::string session_id, std::string path, std::int64_t fallback_ms);
ParseResult parse_pi_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms);
ParseResult parse_dsh_jsonl(std::string_view text, std::string project, std::string session_id, std::string path,
                            std::int64_t fallback_ms);
ParseResult parse_antigravity_jsonl(std::string_view text, std::string session_id, std::string path,
                                    std::int64_t fallback_ms);
// One Gemini CLI chat: a JSONL file or an older single JSON document. project is the chat's project folder.
ParseResult parse_gemini_chat(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms);
// One Copilot CLI session's events.jsonl. session_id is the session folder's name.
ParseResult parse_copilot_events(std::string_view text, std::string session_id, std::string path,
                                 std::int64_t fallback_ms);
// One Qwen Code chat. project is the chat's project folder; session_id (the file name) is used when a record
// has none.
ParseResult parse_qwen_chat(std::string_view text, std::string project, std::string session_id, std::string path,
                            std::int64_t fallback_ms);
// One Kimi CLI or Kimi Code wire.jsonl. project is the session's group folder, session_id its folder name.
ParseResult parse_kimi_wire(std::string_view text, std::string project, std::string session_id, std::string path,
                            std::int64_t fallback_ms);
// One Amp thread (threads/T-<id>.json). fallback_thread (the file name) is used when the thread has no id.
ParseResult parse_amp_thread(std::string_view text, std::string fallback_thread, std::string path,
                             std::int64_t fallback_ms);
// One Factory Droid session's <id>.settings.json, which holds the session's running token totals.
ParseResult parse_droid_settings(std::string_view text, std::string session_id, std::string project, std::string path,
                                 std::int64_t fallback_ms);
// One Codebuff chat-messages.json. session_id is <channel>/<project>/<chat id>; the chat id is the chat's
// start time, used when a message has no time of its own.
ParseResult parse_codebuff_chat(std::string_view text, std::string session_id, std::string project, std::string path,
                                std::int64_t fallback_ms);
// One Cline or Roo Code task (tasks/<id>/ui_messages.json) or Cline CLI session (<id>.messages.json).
ParseResult parse_cline_file(std::string_view text, std::string session_id, std::string path, std::int64_t fallback_ms);
// Goose's sessions table, read from sessions.db: the columns goose_columns() names, in that order.
std::span<const char* const> goose_columns();
ParseResult parse_goose_sessions(const std::vector<std::vector<SqliteValue>>& rows, std::string path,
                                 std::int64_t fallback_ms);
// OpenCode's opencode.db: reads the usage fields of its assistant messages, both the current session_message
// table and the older message table, never their content.
ParseResult read_opencode_database(SqliteSource& db, const LogFile& file, std::string path);
// Kilo CLI's kilo.db, an OpenCode fork with OpenCode's older tables: read like read_opencode_database.
ParseResult read_kilo_database(SqliteSource& db, const LogFile& file, std::string path);
// ZCode's cli/db/db.sqlite: its completed model_usage rows, with the session's folder.
ParseResult read_zcode_database(SqliteSource& db, const LogFile& file, std::string path);
// OpenClaw (formerly Clawdbot and Moltbot): a session's JSONL transcript, and since 2026.9 each agent's
// openclaw-agent.sqlite, whose transcript_events rows hold the same events. Only usage and model fields are read.
ParseResult parse_openclaw_jsonl(std::string_view text, std::string session_id, std::string path,
                                 std::int64_t fallback_ms);
ParseResult read_openclaw_database(SqliteSource& db, const LogFile& file, std::string path);
// oh-my-pi (omp), a Pi fork: assistant messages and model_usage entries of a session transcript. project is
// the folder name, replaced by the last folder of the header's cwd when it has one.
ParseResult parse_omp_jsonl(std::string_view text, std::string project, std::string path, std::int64_t fallback_ms);
// Devin CLI's cli/sessions.db: the usage of each assistant node in message_nodes, with the session's folder.
ParseResult read_devin_database(SqliteSource& db, const LogFile& file, std::string path);
// One Mux (Xum) chat.jsonl, chat-archive.jsonl or headless-usage.jsonl. session_id is the folder holding it.
ParseResult parse_mux_jsonl(std::string_view text, std::string session_id, std::string path,
                            std::int64_t fallback_ms);
// Zed's threads/threads.db: each thread's running token totals and model, out of its (zstd) JSON data.
ParseResult read_zed_database(SqliteSource& db, const LogFile& file, std::string path);
// Forge's .forge.db: each message's token counts, cost and model, picked out of the conversation JSON by SQLite.
ParseResult read_forge_database(SqliteSource& db, const LogFile& file, std::string path);
// Mistral Vibe: a Vibe 2 session's meta.json (stats) or a Vibe 3 session's latest checkpoint.json
// (committed_token_usage); one total per session.
ParseResult parse_vibe_session(std::string_view text, const LogFile& file, std::string path);
// MiniMax Code's v2/sqlite/runtime-state.sqlite: one local_runtime_token_usage row per model call, with the
// session's folder.
ParseResult read_minimax_database(SqliteSource& db, const LogFile& file, std::string path);
std::vector<UsageRecord> dedup_pi(std::vector<UsageRecord> records);
// Same dedup key: keep the copy with more billable tokens, then more output tokens.
std::vector<UsageRecord> dedup_dsh(std::vector<UsageRecord> records);
// Key: conversation id + step index, across stores. Keeps the copy with more billable tokens.
std::vector<UsageRecord> dedup_antigravity(std::vector<UsageRecord> records);
// Key: session id + message id, across files. Keeps the copy with more billable tokens.
std::vector<UsageRecord> dedup_gemini(std::vector<UsageRecord> records);
// Key: a receipt's accounting id (source session + sequence), or session + event (+ model), across files.
std::vector<UsageRecord> dedup_copilot(std::vector<UsageRecord> records);
// Hermes Agent's sessions table, read from state.db: the columns hermes_columns() names, in that order.
std::span<const char* const> hermes_columns();
ParseResult parse_hermes_sessions(const std::vector<std::vector<SqliteValue>>& rows, std::string path,
                                  std::int64_t fallback_ms);
// Key: the session id, across configured homes. Keeps the copy with more billable tokens.
std::vector<UsageRecord> dedup_hermes(std::vector<UsageRecord> records);
// Key: the record's uuid (a branched chat's copy keeps it), across files. Keeps the copy with more tokens.
std::vector<UsageRecord> dedup_qwen(std::vector<UsageRecord> records);
// Key: a Kimi CLI step's message id within its session. Keeps the copy with output, then more tokens.
std::vector<UsageRecord> dedup_kimi(std::vector<UsageRecord> records);
// Key: thread id + message or ledger event id, across roots. Keeps the copy with more tokens.
std::vector<UsageRecord> dedup_amp(std::vector<UsageRecord> records);
// Key: session id, across folders and roots. Keeps the latest snapshot.
std::vector<UsageRecord> dedup_droid(std::vector<UsageRecord> records);
// Key: channel, project, chat and message id, across roots.
std::vector<UsageRecord> dedup_codebuff(std::vector<UsageRecord> records);
// Key: layout, task or session id and request time, across roots.
std::vector<UsageRecord> dedup_cline(std::vector<UsageRecord> records);
// Key: the session id, across configured roots. Keeps the copy with more tokens.
std::vector<UsageRecord> dedup_goose(std::vector<UsageRecord> records);
// Key: the message id, across the old and new tables and across databases. Keeps the first copy.
std::vector<UsageRecord> dedup_opencode(std::vector<UsageRecord> records);
// Key: the message id, across databases. Keeps the first copy.
std::vector<UsageRecord> dedup_kilo(std::vector<UsageRecord> records);
// Key: the usage row id, across configured roots. Keeps the first copy.
std::vector<UsageRecord> dedup_zcode(std::vector<UsageRecord> records);
// A database event wins over the copy of it that a migration left in a JSONL transcript.
std::vector<UsageRecord> dedup_openclaw(std::vector<UsageRecord> records);
// A fork or branch copies its parent's entries with the same id and timestamp: one row each, the costed one.
std::vector<UsageRecord> dedup_omp(std::vector<UsageRecord> records);
// Key: the request id (a retry is a sibling node with the same id), across configured roots. Keeps the first copy.
std::vector<UsageRecord> dedup_devin(std::vector<UsageRecord> records);
// Key: the message id, and the call's time, model and counts for a copy with a new id, across folders and roots.
std::vector<UsageRecord> dedup_mux(std::vector<UsageRecord> records);
// Key: the thread id, across roots. Keeps the copy updated last.
std::vector<UsageRecord> dedup_zed(std::vector<UsageRecord> records);
// Key: conversation id and message position, across roots.
std::vector<UsageRecord> dedup_forge(std::vector<UsageRecord> records);
// Key: the session id, across roots. Keeps the copy saved last.
std::vector<UsageRecord> dedup_vibe(std::vector<UsageRecord> records);
// Key: session id and row id, across roots.
std::vector<UsageRecord> dedup_minimax(std::vector<UsageRecord> records);

struct ZstdResult {
    std::string text;
    bool ok = false;
    // Compressed bytes left unread after a complete prefix. Zero when ok and the frame was whole.
    std::uint64_t dropped_bytes = 0;
    std::string error;
};
// A torn frame after at least one decoded byte keeps that prefix and sets dropped_bytes.
// A buffer that never yields a byte fails with ok == false.
ZstdResult decompress_zstd(std::string_view compressed);

// offset 0 reads the whole file. A positive offset reads only the appended tail
// and sets rejected_tail when that offset is not a line boundary.
ParseResult parse_log_file(const LogFile& file, std::uintmax_t offset = 0);

std::vector<UsageRecord> dedup_claude(std::vector<UsageRecord> records);
std::vector<UsageRecord> dedup_codex(std::vector<UsageRecord> records, std::vector<Warning>& warnings);
std::vector<UsageRecord> dedup_grok(std::vector<UsageRecord> records);

}  // namespace burndot
