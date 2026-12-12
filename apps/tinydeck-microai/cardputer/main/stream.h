// MicroAI: building requests and reading answers as they stream in. Portable (cJSON only), so the PC
// tests run the same code (tools/host/nettest.cpp).
//
//   Claude      POST https://api.anthropic.com/v1/messages, "stream": true -> server-sent events:
//               content_block_start / content_block_delta (text_delta) / message_delta (stop_reason) /
//               message_stop, error, ping. Thinking blocks stream with no text: the device shows
//               "Thinking" until the answer's text starts.
//   Local       POST <server>/api/chat (Ollama), "stream": true -> one JSON object a line:
//               {"message":{"content":"..."},"done":false} ... {"done":true,"done_reason":"stop"}
//   OpenAI-style  POST <base>/chat/completions (OpenRouter, NVIDIA build, Groq ...), "stream": true ->
//               server-sent events: data: {"choices":[{"delta":{"content":"..."},"finish_reason":null}]}
//               ... data: [DONE]. Reasoning models send delta.reasoning first: shown as "Thinking".
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include <string.h>
#include <stdio.h>
#include "cJSON.h"

namespace aistream {

enum Provider : uint8_t { CLAUDE, LOCAL, OPENAI };
enum Effort : uint8_t { LOW, MEDIUM, HIGH };

struct Turn { uint8_t user; const char *t; int n; };   // user: 1 the person, 0 the model

// what the stream says, as it says it
struct Sink {
    virtual ~Sink() {}
    virtual void thinking() = 0;                       // the model is thinking (no text yet)
    virtual void text(const char *s, int n) = 0;       // more of the answer
    virtual void model(const char *id) { (void)id; }   // the model that answers (after a fallback: that one)
    virtual void stop(const char *reason, const char *detail) = 0;   // end_turn, max_tokens, refusal (+ category) ...
    virtual void error(const char *msg) = 0;
};

inline void json_str(std::string &o, const char *s, int n)
{
    o += '"';
    for (int i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    o += '"';
}
inline void json_str(std::string &o, const char *s) { json_str(o, s, (int)strlen(s)); }

// Models that can fall back to another when their safety classifiers decline a request (the API re-runs
// it on the fallback model inside the same call): the current Opus and Sonnet. Haiku 5.5 has no fallback.
inline bool has_fallbacks(const char *model)
{
    return !strcmp(model, "claude-opus-5-5") || !strcmp(model, "claude-sonnet-5-5") || !strcmp(model, "claude-opus-5");
}

// the request body for the Messages API. Thinking is left to the model (adaptive: on by default on the
// current models); the effort sets how hard it thinks.
inline std::string claude_body(const char *model, Effort effort, const char *system, const std::vector<Turn> &turns, int max_tokens)
{
    static const char *const E[3] = {"low", "medium", "high"};
    std::string o;
    o.reserve(1024);
    o += "{\"model\":";
    json_str(o, model);
    o += ",\"max_tokens\":" + std::to_string(max_tokens);
    o += ",\"stream\":true";
    o += ",\"output_config\":{\"effort\":\"";
    o += E[effort > 2 ? 1 : effort];
    o += "\"}";
    if (has_fallbacks(model)) o += ",\"fallbacks\":\"default\"";
    if (system && system[0]) { o += ",\"system\":"; json_str(o, system); }
    o += ",\"messages\":[";
    bool first = true;
    for (const Turn &t : turns) {
        if (!first) o += ',';
        first = false;
        o += t.user ? "{\"role\":\"user\",\"content\":" : "{\"role\":\"assistant\",\"content\":";
        json_str(o, t.t, t.n);
        o += '}';
    }
    o += "]}";
    return o;
}

// the request body for a local Ollama server
inline std::string local_body(const char *model, const char *system, const std::vector<Turn> &turns)
{
    std::string o;
    o.reserve(1024);
    o += "{\"model\":";
    json_str(o, model);
    o += ",\"stream\":true,\"messages\":[";
    bool first = true;
    if (system && system[0]) { o += "{\"role\":\"system\",\"content\":"; json_str(o, system); o += '}'; first = false; }
    for (const Turn &t : turns) {
        if (!first) o += ',';
        first = false;
        o += t.user ? "{\"role\":\"user\",\"content\":" : "{\"role\":\"assistant\",\"content\":";
        json_str(o, t.t, t.n);
        o += '}';
    }
    o += "]}";
    return o;
}

// the request body for an OpenAI-style chat API. On OpenRouter, `fallback` names a model to use when the
// first is busy or rate limited (its "models" list): the free models router.
inline std::string openai_body(const char *model, const char *system, const std::vector<Turn> &turns, int max_tokens, const char *fallback)
{
    std::string o;
    o.reserve(1024);
    o += "{\"model\":";
    json_str(o, model);
    if (fallback && fallback[0] && strcmp(fallback, model)) {
        o += ",\"models\":[";
        json_str(o, model);
        o += ',';
        json_str(o, fallback);
        o += ']';
    }
    o += ",\"stream\":true,\"max_tokens\":" + std::to_string(max_tokens);
    o += ",\"messages\":[";
    bool first = true;
    if (system && system[0]) { o += "{\"role\":\"system\",\"content\":"; json_str(o, system); o += '}'; first = false; }
    for (const Turn &t : turns) {
        if (!first) o += ',';
        first = false;
        o += t.user ? "{\"role\":\"user\",\"content\":" : "{\"role\":\"assistant\",\"content\":";
        json_str(o, t.t, t.n);
        o += '}';
    }
    o += "]}";
    return o;
}

inline const char *jstr(cJSON *o, const char *k)
{
    cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr;
    return cJSON_IsString(v) ? v->valuestring : nullptr;
}

// ---------------------------------------------------------------- Claude: server-sent events
struct ClaudeReader {
    Sink *sink;
    std::string line, data;
    bool done = false, got_text = false;

    explicit ClaudeReader(Sink *s) : sink(s) {}

    void event(const std::string &d)
    {
        cJSON *j = cJSON_ParseWithLength(d.data(), d.size());
        if (!j) return;
        const char *type = jstr(j, "type");
        if (!type) { cJSON_Delete(j); return; }
        if (!strcmp(type, "message_start")) {
            const char *m = jstr(cJSON_GetObjectItemCaseSensitive(j, "message"), "model");
            if (m) sink->model(m);
        } else if (!strcmp(type, "content_block_start")) {
            const char *bt = jstr(cJSON_GetObjectItemCaseSensitive(j, "content_block"), "type");
            if (bt && (!strcmp(bt, "thinking") || !strcmp(bt, "redacted_thinking"))) sink->thinking();
        } else if (!strcmp(type, "content_block_delta")) {
            cJSON *dl = cJSON_GetObjectItemCaseSensitive(j, "delta");
            const char *dt = jstr(dl, "type");
            if (dt && !strcmp(dt, "text_delta")) {
                const char *t = jstr(dl, "text");
                if (t && t[0]) { got_text = true; sink->text(t, (int)strlen(t)); }
            } else if (dt && !strcmp(dt, "thinking_delta") && !got_text) sink->thinking();
        } else if (!strcmp(type, "message_delta")) {
            cJSON *dl = cJSON_GetObjectItemCaseSensitive(j, "delta");
            const char *sr = jstr(dl, "stop_reason");
            if (sr) {
                const char *cat = jstr(cJSON_GetObjectItemCaseSensitive(dl, "stop_details"), "category");
                if (!cat) cat = jstr(cJSON_GetObjectItemCaseSensitive(j, "stop_details"), "category");
                sink->stop(sr, cat ? cat : "");
            }
        } else if (!strcmp(type, "message_stop")) {
            done = true;
        } else if (!strcmp(type, "error")) {
            const char *m = jstr(cJSON_GetObjectItemCaseSensitive(j, "error"), "message");
            sink->error(m ? m : "The API stopped with an error");
            done = true;
        }
        cJSON_Delete(j);
    }

    // bytes as they arrive
    void feed(const char *p, int n)
    {
        for (int i = 0; i < n; i++) {
            char c = p[i];
            if (c == '\r') continue;
            if (c != '\n') { line += c; continue; }
            if (line.empty()) {   // a blank line ends an event
                if (!data.empty()) event(data);
                data.clear();
            } else if (!line.compare(0, 5, "data:")) {
                size_t k = 5;
                if (k < line.size() && line[k] == ' ') k++;
                if (!data.empty()) data += '\n';
                data.append(line, k, std::string::npos);
            }
            line.clear();
        }
    }
};

// ---------------------------------------------------------------- a local server: a JSON object a line
struct LocalReader {
    Sink *sink;
    std::string line;
    bool done = false, got_text = false;

    explicit LocalReader(Sink *s) : sink(s) {}

    void obj(const std::string &l)
    {
        cJSON *j = cJSON_ParseWithLength(l.data(), l.size());
        if (!j) return;
        const char *err = jstr(j, "error");
        if (err) { sink->error(err); done = true; cJSON_Delete(j); return; }
        cJSON *m = cJSON_GetObjectItemCaseSensitive(j, "message");
        const char *t = jstr(m, "content");
        if (t && t[0]) { got_text = true; sink->text(t, (int)strlen(t)); }
        else if (jstr(m, "thinking") && !got_text) sink->thinking();
        cJSON *d = cJSON_GetObjectItemCaseSensitive(j, "done");
        if (cJSON_IsTrue(d)) {
            const char *r = jstr(j, "done_reason");
            sink->stop(r ? (!strcmp(r, "length") ? "max_tokens" : "end_turn") : "end_turn", "");
            done = true;
        }
        cJSON_Delete(j);
    }

    void feed(const char *p, int n)
    {
        for (int i = 0; i < n; i++) {
            if (p[i] == '\n') { if (!line.empty()) obj(line); line.clear(); }
            else if (p[i] != '\r') line += p[i];
        }
    }
};

// ---------------------------------------------------------------- an OpenAI-style API: server-sent events
struct OpenAIReader {
    Sink *sink;
    std::string line;
    bool done = false, got_text = false, stopped = false;

    explicit OpenAIReader(Sink *s) : sink(s) {}

    void data(const std::string &d)
    {
        if (d == "[DONE]") { done = true; if (!stopped) sink->stop("end_turn", ""); return; }
        cJSON *j = cJSON_ParseWithLength(d.data(), d.size());
        if (!j) return;
        cJSON *e = cJSON_GetObjectItemCaseSensitive(j, "error");
        if (e) {
            const char *m = jstr(e, "message");
            sink->error(m ? m : "The server stopped with an error");
            done = true;
            cJSON_Delete(j);
            return;
        }
        const char *m = jstr(j, "model");
        if (m) sink->model(m);
        cJSON *ch = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(j, "choices"), 0);
        if (ch) {
            cJSON *dl = cJSON_GetObjectItemCaseSensitive(ch, "delta");
            const char *t = jstr(dl, "content");
            if (t && t[0]) { got_text = true; sink->text(t, (int)strlen(t)); }
            else if (!got_text && (jstr(dl, "reasoning") || jstr(dl, "reasoning_content"))) sink->thinking();
            const char *fr = jstr(ch, "finish_reason");
            if (fr && !stopped) {
                stopped = true;
                sink->stop(!strcmp(fr, "length") ? "max_tokens" : !strcmp(fr, "content_filter") ? "refusal" : "end_turn", "");
            }
        }
        cJSON_Delete(j);
    }

    void feed(const char *p, int n)
    {
        for (int i = 0; i < n; i++) {
            char c = p[i];
            if (c == '\r') continue;
            if (c != '\n') { line += c; continue; }
            if (!line.compare(0, 5, "data:")) {
                size_t k = 5;
                if (k < line.size() && line[k] == ' ') k++;
                data(line.substr(k));
            }
            line.clear();   // comments (": OPENROUTER PROCESSING") and blank lines
        }
    }
};

// an error response's body ({"type":"error","error":{"type":...,"message":...}}, or Ollama's {"error":...}): its message
inline std::string error_message(const std::string &body)
{
    std::string out;
    cJSON *j = cJSON_ParseWithLength(body.data(), body.size());
    if (j) {
        const char *m = jstr(cJSON_GetObjectItemCaseSensitive(j, "error"), "message");
        if (!m) m = jstr(j, "error");
        if (m) out = m;
        cJSON_Delete(j);
    }
    return out;
}

}  // namespace aistream
