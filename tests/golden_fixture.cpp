#include "fixture_files.hpp"
#include "cli.hpp"

#include "burndot/paths.hpp"

#include "sqlite3.h"

#include <string>
#include <string_view>

// Each source has one distinct turn. Dates straddle the November/December boundary
// so the daily, weekly and monthly views count different subsets of the fixture.
static void write_golden_fixture(const std::filesystem::path& home) {
    const std::string claude =
        R"({"type":"assistant","timestamp":"2026-12-02T08:00:00Z","sessionId":"alice","requestId":"acme",)"
        R"("message":{"id":"alice","model":"claude-sonnet-4-5","usage":{"input_tokens":1200,"output_tokens":80,)"
        R"("cache_creation_input_tokens":40,"cache_read_input_tokens":60}}})"
        "\n";
    test::write_file(home / ".claude/projects/acme/alice.jsonl", claude + claude);

    test::write_zstd(home / ".codex/sessions/2026/12/01/acme.jsonl.zst",
                     R"({"type":"session_meta","payload":{"id":"alice"}})"
                     "\n"
                     R"({"type":"event_msg","timestamp":"2026-12-01T09:00:00Z","payload":{"type":"token_count",)"
                     R"("info":{"model":"gpt-5","last_token_usage":{"input_tokens":800,"cached_input_tokens":300,)"
                     R"("output_tokens":100,"reasoning_output_tokens":20,"total_tokens":900}}}})"
                     "\n");

    test::write_file(
        home / ".grok/sessions/alice/updates.jsonl",
        R"({"method":"session/update","params":{"update":{"sessionUpdate":"turn_completed","turnId":"acme",)"
        R"("timestamp":"2026-11-29T10:00:00Z","modelUsage":{"grok-4.5":{"inputTokens":500,)"
        R"("cachedReadTokens":100,"outputTokens":90,"reasoningTokens":30,"costUsdTicks":1500000000}}}}})"
        "\n");

    // Keep the torn final line unterminated. Its complete predecessor must still count.
    test::write_file(
        home / ".pi/agent/sessions/acme/alice.jsonl",
        R"({"type":"session","id":"alice"})"
        "\n"
        R"({"type":"message","id":"acme","timestamp":"2026-12-02T11:00:00Z","message":{"role":"assistant",)"
        R"("model":"acme-unpriced","usage":{"input":60,"output":15}}})"
        "\n"
        R"({"type":"message")");

    test::write_file(home / ".dsh/sessions/acme/alice/session.v1.jsonl",
                     R"({"type":"session","id":"alice"})"
                     "\n"
                     R"({"type":"request/header","seq":1,"data":{"header":{"config":{"model":"deepseek-v4-pro",)"
                     R"("provider":"deepseek"}}}})"
                     "\n"
                     // 2026-11-30 00:00:00 UTC
                     R"({"type":"assistant/message","seq":2,"time":1795996800000,"data":{"turn":1,"step":1,)"
                     R"("usage":{"inputTokens":700,"cacheReadTokens":200,"outputTokens":75,"reasoningTokens":25}}})"
                     "\n");

    // The user line and the running copy of step 1 are not counted; the finished copy is.
    test::write_file(
        home / ".gemini/antigravity/brain/alice/.system_generated/logs/transcript_full.jsonl",
        R"({"step_index":0,"source":"USER_EXPLICIT","type":"USER_INPUT","created_at":"2026-12-01T10:00:00Z"})"
        "\n"
        R"({"step_index":1,"source":"MODEL","created_at":"2026-12-01T10:00:02Z",)"
        R"("model":"gemini-3.8-flash-high","input_tokens":10,"output_tokens":0})"
        "\n"
        R"({"step_index":1,"source":"MODEL","created_at":"2026-12-01T10:00:02Z",)"
        R"("model":"gemini-3.8-flash-high","input_tokens":400,"cache_read_tokens":1600,"output_tokens":50})"
        "\n");

    // Gemini CLI starts off in the window, but the CLI reads every source. The reply is saved again once its
    // counts arrive; the second copy wins.
    test::write_file(home / ".gemini/tmp/acme/chats/session-alice.jsonl",
                     R"({"sessionId":"alice","projectHash":"acme","startTime":"2026-12-02T09:00:00Z"})"
                     "\n"
                     R"({"id":"m1","timestamp":"2026-12-02T09:00:05Z","type":"gemini","model":"gemini-2.5-flash"})"
                     "\n"
                     R"({"id":"m1","timestamp":"2026-12-02T09:00:05Z","type":"gemini","model":"gemini-2.5-flash",)"
                     R"("tokens":{"input":900,"output":60,"cached":600,"thoughts":20,"tool":0,"total":980}})"
                     "\n");

    // Copilot CLI also starts off in the window. One receipt; the shutdown totals beside it are not counted
    // again, and the prompt line is never read.
    test::write_file(home / ".copilot/session-state/alice/events.jsonl",
                     R"({"type":"user.message","id":"e1","timestamp":"2026-12-02T10:00:00Z","data":{"content":"x"}})"
                     "\n"
                     R"({"type":"session.usage_record","id":"e2","timestamp":"2026-12-02T10:00:04Z","data":{"usage":)"
                     R"({"model":"claude-sonnet-4.5","inputTokens":1500,"outputTokens":100,"cacheReadTokens":1000,)"
                     R"("cacheWriteTokens":0,"reasoningTokens":10,"accounting":{"sourceSessionId":"alice","sequence":1}}}})"
                     "\n"
                     R"({"type":"session.shutdown","id":"e3","timestamp":"2026-12-02T10:05:00Z","data":{"modelMetrics":)"
                     R"({"claude-sonnet-4.5":{"usage":{"inputTokens":1500,"outputTokens":100}}}}})"
                     "\n");

    // Hermes Agent keeps session totals and a logged cost in SQLite. The database is closed, so it is read
    // as a snapshot and nothing is created beside it.
    std::filesystem::create_directories(home / ".hermes");
    sqlite3* db = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".hermes" / "state.db").c_str(), &db);
    sqlite3_exec(db,
                 "PRAGMA journal_mode=WAL;"
                 "CREATE TABLE sessions (id TEXT PRIMARY KEY, model TEXT, billing_provider TEXT, started_at REAL,"
                 " input_tokens INTEGER, output_tokens INTEGER, cache_read_tokens INTEGER,"
                 " cache_write_tokens INTEGER, reasoning_tokens INTEGER, estimated_cost_usd REAL,"
                 " actual_cost_usd REAL);"
                 "INSERT INTO sessions VALUES ('alice','gpt-5','openai',1796212800,800,90,200,0,30,0.0021,NULL);",
                 nullptr, nullptr, nullptr);
    sqlite3_close(db);

    // Qwen Code also starts off in the window. A branch of the chat copies its reply, which counts once;
    // the user line is never counted.
    const auto qwen = home / ".qwen/projects/-home-alice-acme/chats";
    const std::string qwen_reply =
        R"({"uuid":"q1","sessionId":"alice","timestamp":"2026-12-02T11:00:05Z","type":"assistant",)"
        R"("model":"gemini-2.5-flash","usageMetadata":{"promptTokenCount":700,"candidatesTokenCount":50,)"
        R"("cachedContentTokenCount":300,"thoughtsTokenCount":10,"totalTokenCount":750})";
    test::write_file(qwen / "0a1b2c3d-4e5f-4a6b-8c7d-0e1f2a3b4c5d.jsonl",
                     R"({"uuid":"q0","sessionId":"alice","timestamp":"2026-12-02T11:00:00Z","type":"user"})"
                     "\n" +
                         qwen_reply + "}\n");
    test::write_file(qwen / "1a1b2c3d-4e5f-4a6b-8c7d-0e1f2a3b4c5d.jsonl",
                     qwen_reply + R"(,"forkedFrom":{"sessionId":"alice","messageUuid":"q1"}})" "\n");

    // Kimi Code also starts off in the window. A turn's request and a prompt prediction both count; the model
    // has no price, so it is flagged.
    test::write_file(home / ".kimi-code/sessions/acme/alice/wire.jsonl",
                     R"({"type":"usage.record","model":"kimi-code/kimi-for-coding","usageScope":"turn",)"
                     R"("usage":{"inputOther":600,"output":40,"inputCacheRead":900,"inputCacheCreation":0},)"
                     R"("time":1796212800000})"
                     "\n"
                     R"({"type":"usage.record","model":"kimi-code/kimi-for-coding","usageScope":"prediction",)"
                     R"("usage":{"inputOther":60,"output":8,"inputCacheRead":0,"inputCacheCreation":0},)"
                     R"("time":1796212801000})"
                     "\n");

    // Amp also starts off in the window. One reply with cache counts, and one with only a total, which counts
    // but has no price.
    test::write_file(home / ".local/share/amp/threads/T-alice.json",
                     R"({"id":"T-alice","messages":[{"role":"user","messageId":0,"content":"synthetic"},)"
                     R"({"role":"assistant","messageId":1,"timestamp":"2026-12-02T12:00:00Z",)"
                     R"("usage":{"model":"claude-sonnet-4-5","inputTokens":12,"outputTokens":300,)"
                     R"("cacheCreationInputTokens":2000,"cacheReadInputTokens":9000}},)"
                     R"({"role":"assistant","messageId":2,"timestamp":"2026-12-02T12:01:00Z",)"
                     R"("usage":{"model":"claude-sonnet-4-5","totalTokens":500}}]})");

    // Factory Droid also starts off in the window. One session's running totals, with thinking on top of the
    // output; the conversation beside it is never read.
    test::write_file(home / ".factory/sessions/-home-alice-acme/alice.settings.json",
                     R"({"model":"claude-sonnet-4-5","providerLock":"anthropic",)"
                     R"("providerLockTimestamp":"2026-12-02T13:00:00.000Z",)"
                     R"("tokenUsage":{"inputTokens":800,"outputTokens":120,"cacheCreationTokens":0,)"
                     R"("cacheReadTokens":3000,"thinkingTokens":30}})");
    test::write_file(home / ".factory/sessions/-home-alice-acme/alice.jsonl", "{\"type\":\"session_start\"}\n");

    // Codebuff also starts off in the window. One reply's usage; the user's message is never kept.
    test::write_file(home / ".config/manicode/projects/acme/chats/2026-12-02T14-00-00.000Z/chat-messages.json",
                     R"([{"id":"u1","variant":"user","content":"synthetic","timestamp":"2026-12-02T14:00:00.000Z"},)"
                     R"({"id":"a1","variant":"ai","credits":5,"timestamp":"2026-12-02T14:00:20.000Z",)"
                     R"("metadata":{"model":"claude-sonnet-4-5","usage":{"inputTokens":400,"outputTokens":90,)"
                     R"("cacheCreationInputTokens":0,"cacheReadInputTokens":1500}}}])");

    // Cline also starts off in the window. One finished request with the cost Cline logged.
    test::write_file(home / ".cline/data/tasks/1796220000000/ui_messages.json",
                     R"([{"ts":1796220000000,"type":"say","say":"text","text":"synthetic"},)"
                     R"({"ts":1796220005000,"type":"say","say":"api_req_started","modelInfo":)"
                     R"({"modelId":"claude-sonnet-4-5"},"text":"{\"tokensIn\":300,\"tokensOut\":60,)"
                     R"(\"cacheWrites\":0,\"cacheReads\":2000,\"cost\":0.0024}"}])");

    // Goose also starts off in the window. One session's accumulated totals in SQLite, read as a snapshot.
    std::filesystem::create_directories(home / ".local/share/goose/sessions");
    sqlite3* goose = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".local/share/goose/sessions/sessions.db").c_str(), &goose);
    sqlite3_exec(goose,
                 "CREATE TABLE sessions (id TEXT PRIMARY KEY, working_dir TEXT, created_at TIMESTAMP,"
                 " total_tokens INTEGER, input_tokens INTEGER, output_tokens INTEGER, accumulated_total_tokens INTEGER,"
                 " accumulated_input_tokens INTEGER, accumulated_output_tokens INTEGER, provider_name TEXT,"
                 " model_config_json TEXT);"
                 "INSERT INTO sessions VALUES ('20261202_1','/home/alice/acme','2026-12-02 16:00:00',300,250,50,"
                 "900,750,150,'openai','{\"model_name\":\"gpt-5\"}');",
                 nullptr, nullptr, nullptr);
    sqlite3_close(goose);

    // OpenCode also starts off in the window. One assistant step in opencode.db, its usage read with json_extract.
    std::filesystem::create_directories(home / ".local/share/opencode");
    sqlite3* opencode = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".local/share/opencode/opencode.db").c_str(), &opencode);
    sqlite3_exec(opencode,
                 "CREATE TABLE session_v2 (id TEXT PRIMARY KEY, fork_session_id TEXT, directory TEXT,"
                 " time_created INTEGER);"
                 "CREATE TABLE session_message (id TEXT PRIMARY KEY, session_id TEXT, type TEXT, seq INTEGER,"
                 " time_created INTEGER, data TEXT);"
                 "INSERT INTO session_v2 VALUES ('ses_alice', NULL, '/home/alice/acme', 1796230800000);"
                 "INSERT INTO session_message VALUES ('msg_1', 'ses_alice', 'assistant', 1, 1796230800000,"
                 " '{\"model\":{\"id\":\"gpt-5\",\"providerID\":\"openai\"},\"cost\":0.003,\"tokens\":"
                 "{\"input\":600,\"output\":70,\"reasoning\":30,\"cache\":{\"read\":400,\"write\":0}}}');",
                 nullptr, nullptr, nullptr);
    sqlite3_close(opencode);

    // Kilo CLI also starts off in the window: OpenCode's older message table in kilo.db.
    std::filesystem::create_directories(home / ".local/share/kilo");
    sqlite3* kilo = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".local/share/kilo/kilo.db").c_str(), &kilo);
    sqlite3_exec(kilo,
                 "CREATE TABLE session (id TEXT PRIMARY KEY, directory TEXT);"
                 "CREATE TABLE message (id TEXT PRIMARY KEY, session_id TEXT, time_created INTEGER, data TEXT);"
                 "INSERT INTO session VALUES ('ses_alice', '/home/alice/acme');"
                 "INSERT INTO message VALUES ('msg_1', 'ses_alice', 1796232600000,"
                 " '{\"role\":\"assistant\",\"modelID\":\"claude-sonnet-4-5\",\"providerID\":\"anthropic\","
                 "\"tokens\":{\"input\":200,\"output\":40,\"reasoning\":0,\"cache\":{\"read\":0,\"write\":0}}}');",
                 nullptr, nullptr, nullptr);
    sqlite3_close(kilo);

    // ZCode also starts off in the window: one completed request in its usage ledger, input holding its cache.
    std::filesystem::create_directories(home / ".zcode/cli/db");
    sqlite3* zcode = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".zcode/cli/db/db.sqlite").c_str(), &zcode);
    sqlite3_exec(zcode,
                 "CREATE TABLE session (id TEXT PRIMARY KEY, directory TEXT);"
                 "CREATE TABLE model_usage (id TEXT PRIMARY KEY, session_id TEXT, started_at INTEGER, model_id TEXT,"
                 " provider_id TEXT, status TEXT, input_tokens INTEGER, output_tokens INTEGER,"
                 " cache_creation_input_tokens INTEGER, cache_read_input_tokens INTEGER, computed_total_tokens INTEGER);"
                 "INSERT INTO session VALUES ('ses_alice', '/home/alice/acme');"
                 "INSERT INTO model_usage VALUES ('u1', 'ses_alice', 1796234400000, 'glm-4.6', 'zai', 'completed',"
                 " 900, 60, 0, 700, 960);",
                 nullptr, nullptr, nullptr);
    sqlite3_close(zcode);

    // OpenClaw also starts off in the window: one agent's session transcript with a model change and one step.
    test::write_file(home / ".openclaw/agents/main/sessions/ses_alice.jsonl",
                     R"({"type":"model_change","provider":"openai","modelId":"gpt-5"})"
                     "\n"
                     R"({"type":"message","id":"e1","message":{"role":"assistant","timestamp":1796238000000,)"
                     R"("usage":{"input":300,"output":50,"cacheRead":200,"cacheWrite":0,"totalTokens":550,)"
                     R"("cost":{"total":0.002}}}})"
                     "\n");

    // oh-my-pi also starts off in the window: a session with one assistant turn and one side-model call.
    test::write_file(home / ".omp/agent/sessions/--home-alice-acme--/2026-12-01_ses_alice.jsonl",
                     R"({"type":"session","id":"ses_alice","cwd":"/home/alice/acme"})"
                     "\n"
                     R"({"type":"message","id":"o1","timestamp":"2026-12-01T13:00:00.000Z","message":{"role":"assistant",)"
                     R"("model":"claude-sonnet-4-5","usage":{"input":120,"output":80,"cacheRead":600,"cacheWrite":40,)"
                     R"("totalTokens":840,"cost":{"total":0.0042}}}})"
                     "\n"
                     R"({"type":"model_usage","id":"o2","timestamp":"2026-12-01T13:00:02.000Z","model":"gpt-5-mini",)"
                     R"("usage":{"input":40,"output":10,"cacheRead":0,"cacheWrite":0,"totalTokens":50}})"
                     "\n");

    // Devin also starts off in the window: one request, stored twice as Devin stores a retry.
    std::filesystem::create_directories(home / ".local/share/devin/cli");
    sqlite3* devin = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".local/share/devin/cli/sessions.db").c_str(), &devin);
    const std::string devin_node =
        R"('{"role":"assistant","metadata":{"request_id":"req_alice","generation_model":"claude-sonnet-4-5",)"
        R"("created_at":"2026-12-02T20:00:00.000Z","metrics":{"input_tokens":300,"output_tokens":50,)"
        R"("cache_read_tokens":600,"cache_creation_tokens":100}}}')";
    const std::string devin_sql =
        "CREATE TABLE sessions (id TEXT PRIMARY KEY, working_directory TEXT, model TEXT, created_at INTEGER,"
        " last_activity_at INTEGER, hidden INTEGER NOT NULL DEFAULT 0);"
        "CREATE TABLE message_nodes (row_id INTEGER PRIMARY KEY, session_id TEXT, node_id INTEGER,"
        " parent_node_id INTEGER, chat_message TEXT, created_at INTEGER);"
        "INSERT INTO sessions VALUES ('ses_alice', '/home/alice/acme', 'claude-sonnet-4-5', 1796238000, 1796241600, 0);"
        "INSERT INTO message_nodes (session_id, node_id, parent_node_id, chat_message, created_at) VALUES"
        " ('ses_alice', 1, NULL, " +
        devin_node + ", 1796241600), ('ses_alice', 2, NULL, " + devin_node + ", 1796241600);";
    sqlite3_exec(devin, devin_sql.c_str(), nullptr, nullptr, nullptr);
    sqlite3_close(devin);

    // Mux also starts off in the window: one workspace's reply, cache counts inside input; the config beside the
    // sessions is never read.
    test::write_file(home / ".xum/sessions/ws-alice/chat.jsonl",
                     R"({"id":"u1","role":"user","parts":[],"metadata":{"historySequence":1}})"
                     "\n"
                     R"({"id":"a1","role":"assistant","parts":[],"metadata":{"timestamp":1796241600000,)"
                     R"("model":"anthropic:claude-sonnet-4-5","usage":{"inputTokens":1000,"outputTokens":80,)"
                     R"("cachedInputTokens":600}}})"
                     "\n");
    test::write_file(home / ".xum/config.json", "{}");

    // Zed also starts off in the window: one agent thread's running totals in threads.db; the messages beside them
    // are never kept.
    std::filesystem::create_directories(home / ".local/share/zed/threads");
    sqlite3* zed = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".local/share/zed/threads/threads.db").c_str(), &zed);
    sqlite3_exec(zed,
                 "CREATE TABLE threads (id TEXT PRIMARY KEY, summary TEXT NOT NULL, updated_at TEXT NOT NULL,"
                 " data_type TEXT NOT NULL, data BLOB NOT NULL, parent_id TEXT, folder_paths TEXT);"
                 "INSERT INTO threads VALUES ('t-alice', 'acme', '2026-12-02T09:00:00Z', 'json',"
                 " '{\"messages\":[],\"cumulative_token_usage\":{\"input_tokens\":700,\"output_tokens\":90,"
                 "\"cache_read_input_tokens\":2000},\"model\":{\"provider\":\"anthropic\","
                 "\"model\":\"claude-sonnet-4-5\"}}', NULL, '/home/alice/acme');",
                 nullptr, nullptr, nullptr);
    sqlite3_close(zed);

    // Forge also starts off in the window: one assistant message's usage inside a conversation in .forge.db; the
    // message text beside it never leaves SQLite.
    std::filesystem::create_directories(home / ".forge");
    sqlite3* forge = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".forge/.forge.db").c_str(), &forge);
    sqlite3_exec(forge,
                 "CREATE TABLE conversations (conversation_id TEXT PRIMARY KEY NOT NULL, title TEXT,"
                 " workspace_id BIGINT NOT NULL, context TEXT, created_at TIMESTAMP NOT NULL, updated_at TIMESTAMP,"
                 " metrics TEXT);"
                 "INSERT INTO conversations VALUES ('c-alice', 'acme', 1, '{\"messages\":[{\"message\":{\"text\":"
                 "{\"role\":\"Assistant\",\"content\":\"hello\",\"model\":\"claude-sonnet-4-5\"}},\"usage\":"
                 "{\"prompt_tokens\":{\"actual\":2600},\"completion_tokens\":{\"actual\":120},\"total_tokens\":"
                 "{\"actual\":2720},\"cached_tokens\":{\"actual\":2000},\"cost\":0.0123}}]}',"
                 " '2026-12-02 08:00:00', '2026-12-02 09:30:00.250000', NULL);",
                 nullptr, nullptr, nullptr);
    sqlite3_close(forge);

    // Mistral Vibe also starts off in the window: one Vibe 2 session's running totals in meta.json; the system
    // prompt beside them is never kept.
    test::write_file(home / ".vibe/logs/session/session_20261202_090000_alice123/meta.json",
          "{\"session_id\":\"alice123-session\",\"start_time\":\"2026-12-02T09:00:00Z\","
          "\"end_time\":\"2026-12-02T10:00:00Z\",\"stats\":{\"steps\":3,\"session_prompt_tokens\":1500,"
          "\"session_completion_tokens\":200,\"session_cached_tokens\":1000},\"system_prompt\":{\"content\":"
          "\"hello\",\"role\":\"system\"},\"config\":{\"active_model\":\"devstral-2\"}}\n");

    // MiniMax Code also starts off in the window: one call through a provider the user added.
    std::filesystem::create_directories(home / ".minimax/v2/sqlite");
    sqlite3* minimax = nullptr;
    sqlite3_open(burndot::path_to_utf8(home / ".minimax/v2/sqlite/runtime-state.sqlite").c_str(), &minimax);
    sqlite3_exec(minimax,
                 "CREATE TABLE local_runtime_sessions (session_id TEXT PRIMARY KEY, workspace_dir TEXT);"
                 "CREATE TABLE local_runtime_token_usage (id INTEGER PRIMARY KEY AUTOINCREMENT, session_id TEXT,"
                 " model TEXT, ts INTEGER, input_tokens INTEGER, output_tokens INTEGER, reasoning_tokens INTEGER,"
                 " cache_read_tokens INTEGER, cache_write_tokens INTEGER, cost_usd REAL, raw TEXT);"
                 "INSERT INTO local_runtime_sessions VALUES ('session_alice', '/home/alice/acme');"
                 "INSERT INTO local_runtime_token_usage VALUES (1, 'session_alice',"
                 " 'custom_provider:deepseek/deepseek-flash', 1796205600000, 400, 90, 0, 3000, 0, 0.0, '{}');",
                 nullptr, nullptr, nullptr);
    sqlite3_close(minimax);
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--write-fixture") {
        const auto home = std::filesystem::current_path();
        CHECK(std::filesystem::is_empty(home));
        write_golden_fixture(home);
        return 0;
    }
    // 2026-12-02 12:00:00 UTC, one parse worker.
    return burndot_main(argc, argv, 1796212800000LL, 1);
}
