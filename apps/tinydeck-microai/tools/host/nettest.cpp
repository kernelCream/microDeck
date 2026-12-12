// MicroAI's request building and stream reading on the PC (cardputer/main/stream.h, IDF's cJSON).
//   g++ -std=c++17 -I../../cardputer/main -I$IDF_PATH/components/json/cJSON nettest.cpp $IDF_PATH/components/json/cJSON/cJSON.c
#include "stream.h"
#include <assert.h>
#include <stdio.h>

using namespace aistream;

struct Rec : Sink {
    std::string got, stop_reason, stop_detail, err, model_id;
    int thinking_calls = 0;
    void thinking() override { thinking_calls++; }
    void text(const char *s, int n) override { got.append(s, n); }
    void model(const char *id) override { model_id = id; }
    void stop(const char *r, const char *d) override { stop_reason = r, stop_detail = d; }
    void error(const char *m) override { err = m; }
};

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *SSE =
    "event: message_start\r\n"
    "data: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\",\"type\":\"message\",\"model\":\"claude-opus-5-5\",\"content\":[]}}\r\n\r\n"
    "event: ping\ndata: {\"type\": \"ping\"}\n\n"
    "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
    "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"\"}}\n\n"
    "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
    "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
    "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hello \\\"world\\\"\\n\"}}\n\n"
    "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"caf\\u00e9 \\u2192 \\ud83d\\ude00\"}}\n\n"
    "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
    "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"fallback\",\"from\":{\"model\":\"claude-opus-5-5\"},\"to\":{\"model\":\"claude-opus-4-8\"}}}\n\n"
    "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":2}\n\n"
    "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":3,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
    "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":3,\"delta\":{\"type\":\"text_delta\",\"text\":\" and more.\"}}\n\n"
    "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\",\"stop_sequence\":null},\"usage\":{\"output_tokens\":12}}\n\n"
    "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";

int main()
{
    // ---- the request body is valid JSON, with what it should have
    const char *q = "Say \"hi\"\nand a tab\there \\ done \x01";
    std::vector<Turn> turns = {{1, q, (int)strlen(q)}, {0, "Hi!", 3}, {1, "caf\xC3\xA9?", 6}};
    std::string b = claude_body("claude-opus-5-5", MEDIUM, "Be brief.", turns, 8000);
    cJSON *j = cJSON_Parse(b.c_str());
    CHECK(j != nullptr);
    if (j) {
        CHECK(!strcmp(jstr(j, "model"), "claude-opus-5-5"));
        CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "stream")));
        CHECK(!strcmp(jstr(j, "fallbacks"), "default"));
        CHECK(!strcmp(jstr(cJSON_GetObjectItem(j, "output_config"), "effort"), "medium"));
        CHECK(cJSON_GetObjectItem(j, "thinking") == nullptr);
        cJSON *m = cJSON_GetObjectItem(j, "messages");
        CHECK(cJSON_GetArraySize(m) == 3);
        CHECK(!strcmp(jstr(cJSON_GetArrayItem(m, 0), "content"), q));
        CHECK(!strcmp(jstr(cJSON_GetArrayItem(m, 1), "role"), "assistant"));
        CHECK(!strcmp(jstr(cJSON_GetArrayItem(m, 2), "content"), "caf\xC3\xA9?"));
        cJSON_Delete(j);
    }
    std::string h = claude_body("claude-haiku-5-5", LOW, "", turns, 8000);
    j = cJSON_Parse(h.c_str());
    CHECK(j && !cJSON_GetObjectItem(j, "fallbacks") && !cJSON_GetObjectItem(j, "system"));
    cJSON_Delete(j);
    std::string lb = local_body("llama3.2", "Be brief.", turns);
    j = cJSON_Parse(lb.c_str());
    CHECK(j && cJSON_GetArraySize(cJSON_GetObjectItem(j, "messages")) == 4);
    cJSON_Delete(j);

    // ---- the stream, cut at every byte boundary and in odd pieces
    int n = (int)strlen(SSE);
    for (int cut = 1; cut <= n; cut += (cut < 40 ? 1 : 7)) {
        Rec r;
        ClaudeReader rd(&r);
        for (int i = 0; i < n; i += cut) rd.feed(SSE + i, i + cut <= n ? cut : n - i);
        bool ok = r.got == "Hello \"world\"\ncaf\xC3\xA9 \xE2\x86\x92 \xF0\x9F\x98\x80 and more." && r.stop_reason == "end_turn" && rd.done &&
                  r.thinking_calls >= 1 && r.model_id == "claude-opus-5-5" && r.err.empty();
        if (!ok) { printf("FAIL stream cut %d: text [%s] stop [%s] done %d\n", cut, r.got.c_str(), r.stop_reason.c_str(), rd.done); fails++; break; }
    }

    // ---- a refusal, and an error event
    {
        Rec r;
        ClaudeReader rd(&r);
        const char *s = "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"refusal\",\"stop_details\":{\"type\":\"refusal\",\"category\":\"cyber\"}}}\n\n";
        rd.feed(s, (int)strlen(s));
        CHECK(r.stop_reason == "refusal" && r.stop_detail == "cyber");
        const char *e = "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n";
        rd.feed(e, (int)strlen(e));
        CHECK(r.err == "Overloaded" && rd.done);
    }
    CHECK(error_message("{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}") == "invalid x-api-key");
    CHECK(error_message("{\"error\":\"model 'x' not found\"}") == "model 'x' not found");

    // ---- a local server's lines
    {
        Rec r;
        LocalReader rd(&r);
        const char *s = "{\"model\":\"llama3.2\",\"message\":{\"role\":\"assistant\",\"content\":\"Hel\"},\"done\":false}\n"
                        "{\"model\":\"llama3.2\",\"message\":{\"role\":\"assistant\",\"content\":\"lo\"},\"done\":false}\n"
                        "{\"model\":\"llama3.2\",\"message\":{\"role\":\"assistant\",\"content\":\"\"},\"done\":true,\"done_reason\":\"length\"}\n";
        for (int i = 0; s[i]; i += 5) rd.feed(s + i, (int)strnlen(s + i, 5));
        CHECK(r.got == "Hello" && r.stop_reason == "max_tokens" && rd.done);
    }
    // ---- an OpenAI-style API (OpenRouter): the body, then a reasoning model's stream cut every way
    {
        std::string ob = openai_body("nvidia/nemotron-3-ultra-550b-a55b:free", "Be brief.", turns, 8000, "openrouter/free");
        cJSON *o = cJSON_Parse(ob.c_str());
        CHECK(o && !strcmp(jstr(o, "model"), "nvidia/nemotron-3-ultra-550b-a55b:free"));
        CHECK(o && cJSON_GetArraySize(cJSON_GetObjectItem(o, "models")) == 2);
        CHECK(o && cJSON_GetArraySize(cJSON_GetObjectItem(o, "messages")) == 4);
        CHECK(o && cJSON_GetObjectItem(o, "max_tokens")->valueint == 8000);
        cJSON_Delete(o);
        std::string nb = openai_body("llama-3.3-70b", "", turns, 8000, nullptr);
        o = cJSON_Parse(nb.c_str());
        CHECK(o && !cJSON_GetObjectItem(o, "models") && cJSON_GetArraySize(cJSON_GetObjectItem(o, "messages")) == 3);
        cJSON_Delete(o);
        const char *S =
            ": OPENROUTER PROCESSING\n\n"
            "data: {\"id\":\"gen-1\",\"model\":\"nvidia/nemotron-3-ultra-550b-a55b:free\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":\"\",\"reasoning\":\"Let me think\"},\"finish_reason\":null}]}\n\n"
            "data: {\"id\":\"gen-1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"**Hi** caf\\u00e9\"},\"finish_reason\":null}]}\r\n\r\n"
            "data: {\"id\":\"gen-1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\" there.\"},\"finish_reason\":\"length\"}]}\n\n"
            "data: [DONE]\n\n";
        int sn = (int)strlen(S);
        for (int cut = 1; cut <= sn; cut++) {
            Rec r;
            OpenAIReader rd(&r);
            for (int i = 0; i < sn; i += cut) rd.feed(S + i, i + cut <= sn ? cut : sn - i);
            if (!(r.got == "**Hi** caf\xC3\xA9 there." && r.stop_reason == "max_tokens" && rd.done && r.thinking_calls >= 1 && r.err.empty())) {
                printf("FAIL openai cut %d: [%s] stop [%s]\n", cut, r.got.c_str(), r.stop_reason.c_str());
                fails++;
                break;
            }
        }
        Rec r;
        OpenAIReader rd(&r);
        const char *E = "data: {\"error\":{\"code\":429,\"message\":\"Rate limit exceeded: free-models-per-day\"}}\n\n";
        rd.feed(E, (int)strlen(E));
        CHECK(r.err == "Rate limit exceeded: free-models-per-day" && rd.done);
    }
    printf(fails ? "%d FAILED\n" : "all good\n", fails);
    return fails != 0;
}
