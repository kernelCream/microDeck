// MicroAI, the Cardputer: you write here, the answer streams in and shows, formatted, on the CYD above.
// Claude (the Anthropic API, over HTTPS), free models through OpenRouter (or any OpenAI-style API), or a
// model on your own network (an Ollama server).
//
// Chat      type, Enter sends (Shift or Ctrl Enter: a new line)      `  stops an answer
//           Fn ; .  scroll (both screens)     Fn [ ]  a page       Fn , /  move in what you write
//           Del back, Fn Del forward, Ctrl Del a word     Tab settings     Ctrl N new chat
//           Ctrl R  ask the last question again           G0 to the end of the chat
// G0 held 2 s: TinyDeck Home.
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "board.h"
#include "sdcard.h"
#include "tdk_return.h"
#include "cfg.h"
#include "net.h"
#include "stream.h"
#include "ai_view.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <string>
#include <vector>
#include <string.h>
#include <time.h>

using namespace kbd;
using namespace aview;
static const char *TAG = "microai";
static const uart_port_t PORT = UART_NUM_1;
static const uint8_t CYD_BRIGHT = 170;
static const int BRIGHT = 70, DIMMED = 6;
static const int MAX_TOKENS = 8000;   // about 30 KB of text: as much as the two screens keep of a chat

// ---------------------------------------------------------------- time
// TinyDeck Home's time zone: its "tdhome"/"prefs" blob (minutes east of UTC at byte 12, DST at 14)
static int s_tz;
static int tz_minutes()
{
    nvs_handle_t h;
    int tz = 0;
    if (nvs_open("tdhome", NVS_READONLY, &h) != ESP_OK) return 0;
    uint8_t b[20];
    size_t n = sizeof b;
    if (nvs_get_blob(h, "prefs", b, &n) == ESP_OK && n == 20) tz = (int16_t)(b[12] | b[13] << 8) + (b[14] ? 60 : 0);
    nvs_close(h);
    return tz;
}
static uint32_t local_now()
{
    time_t t = time(nullptr);
    return t > 1700000000 ? (uint32_t)(t + s_tz * 60) : 0;
}
static uint32_t ms() { return hw::millis(); }

// ---------------------------------------------------------------- the link
static SemaphoreHandle_t s_tx;
static volatile bool s_req = true, s_touched;
static volatile int s_do = -1;   // a button on the CYD (AD_), for the main loop
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[AL_MAX + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = al_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}

static void rx_task(void *)
{
    al_parser_t ps = {};
    uint8_t rx[128];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!al_feed(&ps, rx[i], &type, &p, &len)) continue;
            if (type == AL_REQ) s_req = true;
            else if (type == AL_TOUCHED) s_touched = true;
            else if (type == AL_DO && len >= 1) s_do = p[0];
        }
    }
}

// the CYD TinyDeck Home saw up there: a CYD-S3 (2) takes the link at 5 Mbaud
static int link_baud()
{
    nvs_handle_t h;
    uint8_t k = 0;
    if (nvs_open("tdk", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cydkind", &k); nvs_close(h); }
    return k == 2 ? AL_BAUD_S3 : AL_BAUD;
}

static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    uart_config_t c = {};
    c.baud_rate = link_baud();
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 8192, 0, nullptr, 0);
    uart_param_config(PORT, &c);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "alrx", 4096, nullptr, 11, nullptr, 0);
}

// ---------------------------------------------------------------- the conversation
struct Message { uint8_t role; std::string text; };
static std::vector<Message> s_msgs;
static uint16_t s_rev = 1;                 // changes when the conversation changes other than by growing
static SemaphoreHandle_t s_mux;            // the conversation: the main loop and the request's task
static uint8_t s_req_phase;                // AP_SENDING / THINKING / WRITING while a request runs, else 0
static int s_req_id;
static bool s_req_live;
static std::string s_stop_reason, s_stop_detail, s_err;
static char s_status[48] = "Ready";
static bool s_status_err;
static std::string s_chat_file;            // where this chat is kept ("": not yet)

static int total_bytes()
{
    int n = 0;
    for (auto &m : s_msgs) n += (int)m.text.size();
    return n;
}

// the answer streams in here (from the request's task)
struct ChatSink : aistream::Sink {
    int id = 0;
    bool live() { return id == s_req_id && s_req_live; }
    void thinking() override
    {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        if (live() && s_req_phase == AP_SENDING) s_req_phase = AP_THINKING;
        xSemaphoreGive(s_mux);
    }
    void text(const char *s, int n) override
    {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        if (live() && !s_msgs.empty() && s_msgs.back().role == AR_AI) {
            if (total_bytes() + n < AI_TEXT_MAX) {
                s_msgs.back().text.append(s, n);
                s_req_phase = AP_WRITING;
            } else {   // the two screens keep no more: stop here
                s_stop_reason = "max_tokens";
                ai::cancel();
            }
        }
        xSemaphoreGive(s_mux);
    }
    void stop(const char *reason, const char *detail) override
    {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        if (live()) s_stop_reason = reason, s_stop_detail = detail;
        xSemaphoreGive(s_mux);
    }
    void error(const char *msg) override
    {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        if (live()) s_err = msg;
        xSemaphoreGive(s_mux);
    }
};
static ChatSink s_sink;

static void set_status(const char *s, bool err)
{
    snprintf(s_status, sizeof s_status, "%s", s);
    s_status_err = err;
}

static void note(const std::string &t) { s_msgs.push_back({AR_NOTE, t}); }

// keeps the chat under what the screens hold: the oldest messages go first
static void trim_chat(int room)
{
    bool cut = false;
    while (!s_msgs.empty() && (total_bytes() + room > AI_TEXT_MAX || (int)s_msgs.size() > AI_MSGS_MAX - 3)) {
        s_msgs.erase(s_msgs.begin());
        cut = true;
    }
    while (!s_msgs.empty() && s_msgs.front().role != AR_USER) { s_msgs.erase(s_msgs.begin()); cut = true; }
    if (cut) s_rev++;
}

static void save_chat()
{
    if (!cfg::C.save_chats || !sdcard::mounted() || s_msgs.empty()) return;
    if (s_chat_file.empty()) {
        char b[64];
        uint32_t t = local_now();
        if (t) {
            time_t tt = t;
            struct tm tm;
            gmtime_r(&tt, &tm);
            snprintf(b, sizeof b, "/sd/microai/chats/%04d-%02d-%02d_%02d%02d%02d.md", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        } else snprintf(b, sizeof b, "/sd/microai/chats/chat-%lu.md", (unsigned long)(esp_random() % 1000000));
        s_chat_file = b;
    }
    FILE *f = fopen(s_chat_file.c_str(), "w");
    if (!f) return;
    fprintf(f, "# MicroAI chat\n\n");
    for (auto &m : s_msgs) {
        if (m.role == AR_USER) fprintf(f, "### You\n\n%s\n\n", m.text.c_str());
        else if (m.role == AR_AI) fprintf(f, "### %s\n\n%s\n\n", cfg::model_label(), m.text.c_str());
        else fprintf(f, "*%s*\n\n", m.text.c_str());
    }
    fclose(f);
}

// asks the model: the conversation so far, the new question last
static void ask()
{
    trim_chat(MAX_TOKENS * 4 / 3);
    std::vector<aistream::Turn> turns;
    for (auto &m : s_msgs)
        if ((m.role == AR_USER || m.role == AR_AI) && !m.text.empty()) turns.push_back({(uint8_t)(m.role == AR_USER), m.text.data(), (int)m.text.size()});
    bool claude = cfg::C.provider == aistream::CLAUDE;
    std::string url, body;
    if (claude) {
        url = "https://api.anthropic.com/v1/messages";
        body = aistream::claude_body(cfg::C.model, (aistream::Effort)cfg::C.effort, cfg::C.system, turns, MAX_TOKENS);
    } else if (cfg::C.provider == aistream::OPENAI) {
        url = cfg::C.oa_url;
        while (!url.empty() && url.back() == '/') url.pop_back();
        url += "/chat/completions";
        body = aistream::openai_body(cfg::C.oa_model, cfg::C.system, turns, MAX_TOKENS, cfg::openrouter() ? "openrouter/free" : nullptr);
    } else {
        url = cfg::C.local_url;
        while (!url.empty() && url.back() == '/') url.pop_back();
        if (url.find("://") == std::string::npos) url = "http://" + url;
        url += "/api/chat";
        body = aistream::local_body(cfg::C.local_model, cfg::C.system, turns);
    }
    s_msgs.push_back({AR_AI, ""});
    s_req_id++;
    s_sink.id = s_req_id;
    s_req_live = true;
    s_req_phase = AP_SENDING;
    s_stop_reason.clear(), s_stop_detail.clear(), s_err.clear();
    set_status("Sending", false);
    if (!ai::start((aistream::Provider)cfg::C.provider, url, std::move(body), cfg::key(), &s_sink)) {
        s_req_live = false;
        s_req_phase = 0;
        s_msgs.pop_back();
        set_status("Still stopping the last answer: try again", true);
    }
}

// the request has ended: say how
static void finish()
{
    s_req_live = false;
    s_req_phase = 0;
    Message *ans = !s_msgs.empty() && s_msgs.back().role == AR_AI ? &s_msgs.back() : nullptr;
    bool empty = !ans || ans->text.empty();
    if (s_stop_reason == "refusal") {
        // declined: the partial answer is dropped (the API's advice: discard it, don't keep it as an answer)
        if (ans) { s_msgs.pop_back(); s_rev++; }
        std::string t = "The model declined to answer this";
        if (!s_stop_detail.empty()) t += " (" + s_stop_detail + ")";
        note(t + ". Try asking another way.");
        set_status("Declined", true);
    } else if (!s_err.empty()) {
        if (empty && ans) { s_msgs.pop_back(); s_rev++; }
        note(s_err);
        set_status(s_err.c_str(), true);
    } else if (s_stop_reason == "max_tokens") {
        note("The answer was cut off here: it reached MicroAI's length limit.");
        set_status("Ready", false);
    } else if (s_stop_reason.empty() && empty) {
        if (ans) { s_msgs.pop_back(); s_rev++; }
        note("Stopped.");
        set_status("Ready", false);
    } else {
        if (s_stop_reason.empty()) note("Stopped.");
        set_status("Ready", false);
    }
    save_chat();
}

static void new_chat()
{
    if (s_req_live) { ai::cancel(); s_req_live = false; s_req_phase = 0; }
    s_msgs.clear();
    s_chat_file.clear();
    s_rev++;
    set_status("Ready", false);
}

// ---------------------------------------------------------------- what is written
static std::string s_input;
static int s_cur;
static int prev_char(const std::string &s, int i) { if (i <= 0) return 0; i--; while (i > 0 && ((uint8_t)s[i] & 0xC0) == 0x80) i--; return i; }
static int next_char(const std::string &s, int i) { int n = (int)s.size(); if (i >= n) return n; i++; while (i < n && ((uint8_t)s[i] & 0xC0) == 0x80) i++; return i; }
static bool blank(const std::string &t)
{
    for (char c : t) if (c != ' ' && c != '\n' && c != '\t') return false;
    return true;
}

// ---------------------------------------------------------------- screens
enum Mode { CHAT, SETTINGS, ENTRY };
static Mode s_mode = CHAT;
static int s_sel, s_top;
// a value being typed in
static std::string s_entry;
static char *s_entry_dst;
static int s_entry_cap;
static bool s_entry_secret;
static const char *s_entry_title = "", *s_entry_hint = "";
static Mode s_entry_back = SETTINGS;

static void open_entry(const char *title, const char *hint, char *dst, int cap, bool secret, Mode back = SETTINGS)
{
    s_entry = dst;
    s_entry_dst = dst, s_entry_cap = cap, s_entry_secret = secret;
    s_entry_title = title, s_entry_hint = hint;
    s_entry_back = back;
    s_mode = ENTRY;
}

static const char *KEY_HINT =
    "Your Anthropic API key (console.anthropic.com). Easier: put api_key = ... in /microai/config.txt on the SD card from a computer.";
static const char *OR_KEY_HINT =
    "A free OpenRouter key (openrouter.ai, Keys: no card needed). Easier: put openrouter_key = ... in /microai/config.txt from a computer.";
static void open_key_entry(Mode back)
{
    bool oa = cfg::C.provider == aistream::OPENAI;
    open_entry(oa ? "OpenRouter key" : "API key", oa ? OR_KEY_HINT : KEY_HINT, cfg::key(), cfg::key_size(), true, back);
}

enum Row { R_PROVIDER, R_MODEL, R_EFFORT, R_KEY, R_SERVER, R_WIFI, R_SAVE, R_NEW, R_COUNT };
static void rows(cp::Row *r)
{
    static const char *const E[3] = {"low", "medium", "high"};
    bool claude = cfg::C.provider == aistream::CLAUDE;
    bool oa = cfg::C.provider == aistream::OPENAI;
    r[R_PROVIDER] = {"Provider", "", false};
    snprintf(r[R_PROVIDER].value, sizeof r[0].value, "%s", claude ? "Claude (Anthropic)" : oa ? (cfg::openrouter() ? "Free (OpenRouter)" : "OpenAI-style API") : "Local (Ollama)");
    r[R_MODEL] = {"Model", "", false};
    snprintf(r[R_MODEL].value, sizeof r[0].value, "%s", claude ? cfg::C.model : oa ? cfg::model_label() : cfg::C.local_model);
    r[R_EFFORT] = {"Effort", "", false};
    snprintf(r[R_EFFORT].value, sizeof r[0].value, "%s", claude ? E[cfg::C.effort > 2 ? 1 : cfg::C.effort] : "-");
    r[R_KEY] = {oa ? "OpenRouter key" : "API key", "", false};
    const char *k = cfg::key();
    int kn = (int)strlen(k);
    if (cfg::C.provider == aistream::LOCAL) snprintf(r[R_KEY].value, sizeof r[0].value, "-");
    else if (kn > 8) snprintf(r[R_KEY].value, sizeof r[0].value, "set (...%s)", k + kn - 4);
    else snprintf(r[R_KEY].value, sizeof r[0].value, "not set");
    r[R_SERVER] = {"Local server", "", false};
    snprintf(r[R_SERVER].value, sizeof r[0].value, "%s", cfg::C.local_url);
    r[R_WIFI] = {"Wi-Fi", "", false};
    snprintf(r[R_WIFI].value, sizeof r[0].value, "%s", net::online() ? net::ssid() : "look again");
    r[R_SAVE] = {"Keep chats on SD", "", false};
    snprintf(r[R_SAVE].value, sizeof r[0].value, "%s", cfg::C.save_chats ? "yes" : "no");
    r[R_NEW] = {"New chat", "", true};
}

static void settings_change(int row, int dir)
{
    bool claude = cfg::C.provider == aistream::CLAUDE;
    switch (row) {
        case R_PROVIDER: {   // Claude -> Free (OpenRouter) -> Local
            static const uint8_t ORDER[3] = {aistream::CLAUDE, aistream::OPENAI, aistream::LOCAL};
            int k = 0;
            for (int i = 0; i < 3; i++) if (ORDER[i] == cfg::C.provider) k = i;
            cfg::C.provider = ORDER[(k + 3 + dir) % 3];
            break;
        }
        case R_MODEL:
            if (cfg::C.provider == aistream::OPENAI) snprintf(cfg::C.oa_model, sizeof cfg::C.oa_model, "%s", cfg::next_free_model(cfg::C.oa_model, dir));
            else if (claude) snprintf(cfg::C.model, sizeof cfg::C.model, "%s", cfg::next_model(cfg::C.model, dir));
            else { open_entry("Local model", "The model's name on the server, as Ollama lists it (ollama list): llama3.2, qwen2.5, gemma3 ...", cfg::C.local_model, sizeof cfg::C.local_model, false); return; }
            break;
        case R_EFFORT: if (claude) cfg::C.effort = (uint8_t)((cfg::C.effort + 3 + dir) % 3); break;
        case R_KEY: if (cfg::C.provider != aistream::LOCAL) open_key_entry(SETTINGS); return;
        case R_SERVER: open_entry("Local server", "The Ollama server on your network: http://<computer's address>:11434", cfg::C.local_url, sizeof cfg::C.local_url, false); return;
        case R_WIFI: net::retry(); return;
        case R_SAVE: cfg::C.save_chats ^= 1; break;
        case R_NEW: new_chat(); s_mode = CHAT; return;
        default: return;
    }
    cfg::save();
}

// ---------------------------------------------------------------- keys
static int s_scroll;            // the Cardputer's conversation view, pixels
static bool s_follow = true;    // stays at the end as the answer grows
static int16_t s_cyd_scroll_cmd;

static void scroll_by(int cp_px, int cyd_px)
{
    s_scroll += cp_px;
    if (s_scroll < 0) s_scroll = 0;
    s_follow = false;
    s_cyd_scroll_cmd = (int16_t)(s_cyd_scroll_cmd + cyd_px);
}

// the last question, again (Ctrl R, or Again on the CYD)
static void ask_last_again()
{
    if (s_req_live) return;
    int k = (int)s_msgs.size() - 1;
    while (k >= 0 && s_msgs[k].role != AR_USER) k--;
    if (k < 0) return;
    s_msgs.resize(k + 1);
    s_rev++;
    if (!net::online()) { set_status(net::status(), true); return; }
    s_follow = true;
    s_cyd_scroll_cmd = AL_SCROLL_END;
    ask();
}

// a button on the CYD
static void touch_do(int what)
{
    if (what == AD_NEW) { if (s_req_live) ai::cancel(); new_chat(); s_mode = CHAT; }
    else if (what == AD_STOP) { if (s_req_live) ai::cancel(); }
    else if (what == AD_AGAIN) ask_last_again();
}

static void chat_key(const Event &e)
{
    bool plain_grave = e.key == K_GRAVE && !e.shift && !e.fn && !e.ctrl;
    if (plain_grave && s_req_live) { ai::cancel(); return; }
    if (e.key == K_G0) { s_follow = true; s_cyd_scroll_cmd = AL_SCROLL_END; return; }
    if (e.fn && e.nav != N_NONE) {
        switch (e.nav) {
            case N_UP: scroll_by(-30, -60); break;
            case N_DOWN: scroll_by(30, 60); break;
            case N_PGUP: scroll_by(-90, -180); break;
            case N_PGDN: scroll_by(90, 180); break;
            case N_LEFT: s_cur = e.ctrl ? 0 : prev_char(s_input, s_cur); break;
            case N_RIGHT: s_cur = e.ctrl ? (int)s_input.size() : next_char(s_input, s_cur); break;
            default: break;
        }
        if (e.nav != N_OK && e.nav != N_BACK) return;
    }
    if (e.ctrl && e.key == K_N) { new_chat(); return; }
    if (e.ctrl && e.key == K_R) { ask_last_again(); return; }
    switch (e.key) {
        case K_TAB: s_mode = SETTINGS; s_sel = 0; s_top = 0; return;
        case K_ENTER:
            if (e.shift || e.ctrl) { s_input.insert(s_cur, "\n"); s_cur++; return; }
            if (s_req_live || blank(s_input)) return;
            if (cfg::C.provider != aistream::LOCAL && !cfg::has_key()) { open_key_entry(CHAT); return; }
            if (!net::online()) { set_status(net::status(), true); return; }
            s_msgs.push_back({AR_USER, s_input});
            s_input.clear();
            s_cur = 0;
            s_follow = true;
            s_cyd_scroll_cmd = AL_SCROLL_END;
            ask();
            return;
        case K_BS:
            if (e.fn) { int n = next_char(s_input, s_cur); s_input.erase(s_cur, n - s_cur); }
            else if (e.ctrl) {
                int p = s_cur;
                while (p > 0 && (s_input[p - 1] == ' ' || s_input[p - 1] == '\n')) p--;
                while (p > 0 && s_input[p - 1] != ' ' && s_input[p - 1] != '\n') p--;
                s_input.erase(p, s_cur - p);
                s_cur = p;
            } else if (s_cur > 0) {
                int p = prev_char(s_input, s_cur);
                s_input.erase(p, s_cur - p);
                s_cur = p;
            }
            return;
        default: break;
    }
    if (e.ch && !e.ctrl && s_input.size() < 4000) { s_input.insert(s_cur, 1, e.ch); s_cur++; }
}

static void settings_key(const Event &e)
{
    switch (e.nav) {
        case N_UP: s_sel = (s_sel + R_COUNT - 1) % R_COUNT; break;
        case N_DOWN: s_sel = (s_sel + 1) % R_COUNT; break;
        case N_LEFT: settings_change(s_sel, -1); break;
        case N_RIGHT: case N_OK: settings_change(s_sel, 1); break;
        case N_BACK: s_mode = CHAT; break;
        default: if (e.key == K_TAB) s_mode = CHAT; break;
    }
    if (s_sel < s_top) s_top = s_sel;
    if (s_sel >= s_top + 5) s_top = s_sel - 4;
}

static void entry_key(const Event &e)
{
    bool plain_grave = e.key == K_GRAVE && !e.shift && !e.fn && !e.ctrl;
    if (plain_grave || e.key == K_G0) { s_mode = s_entry_back; return; }
    if (e.key == K_ENTER) {
        std::string v = s_entry;
        while (!v.empty() && (v.back() == ' ' || v.back() == '\n')) v.pop_back();
        snprintf(s_entry_dst, s_entry_cap, "%s", v.c_str());
        cfg::save();
        s_mode = s_entry_back;
        return;
    }
    if (e.key == K_BS) {
        if (e.ctrl) s_entry.clear();
        else if (!s_entry.empty()) s_entry.erase(prev_char(s_entry, (int)s_entry.size()));
        return;
    }
    if (e.ch && !e.ctrl && (int)s_entry.size() < s_entry_cap - 1) s_entry += e.ch;
}

// ---------------------------------------------------------------- the CYD: what it hasn't got yet
static uint16_t s_sent_rev;
static int s_sent_n;
static int s_sent_len[AI_MSGS_MAX];

static void send_msg_bytes(int i, int from)
{
    uint8_t b[AL_MAX];
    const std::string &t = s_msgs[i].text;
    const int CH = AL_MAX - 5;
    for (int off = from; off < (int)t.size(); off += CH) {
        int k = (int)t.size() - off < CH ? (int)t.size() - off : CH;
        b[0] = (uint8_t)s_rev, b[1] = (uint8_t)(s_rev >> 8), b[2] = (uint8_t)i, b[3] = (uint8_t)off, b[4] = (uint8_t)(off >> 8);
        memcpy(b + 5, t.data() + off, k);
        send(AL_APPEND, b, k + 5);
    }
    s_sent_len[i] = (int)t.size();
}

static void sync_cyd(bool all)
{
    int n = (int)s_msgs.size();
    if (n > AI_MSGS_MAX) n = AI_MSGS_MAX;
    if (all || s_rev != s_sent_rev) {
        uint8_t r[2] = {(uint8_t)s_rev, (uint8_t)(s_rev >> 8)};
        send(AL_RESET, r, 2);
        s_sent_rev = s_rev;
        s_sent_n = 0;
    }
    // the rest of the messages it has (an answer that grew) first, then the new ones, whole
    for (int i = 0; i < s_sent_n && i < n; i++)
        if ((int)s_msgs[i].text.size() > s_sent_len[i]) send_msg_bytes(i, s_sent_len[i]);
    for (int i = s_sent_n; i < n; i++) {
        uint8_t m[4] = {(uint8_t)s_rev, (uint8_t)(s_rev >> 8), (uint8_t)i, s_msgs[i].role};
        send(AL_MSG, m, 4);
        s_sent_len[i] = 0;
        send_msg_bytes(i, 0);
    }
    s_sent_n = n;
}

// ---------------------------------------------------------------- the loop
static Screen s_screen(LCD_W, LCD_H, 27);   // 27-row bands: the whole frame's memory goes to TLS and Wi-Fi
static amd::Line s_lines[1200];
static amd::Layout s_lay;
static bool s_dim;
static uint32_t s_last_key;
static int s_battery = -1;
static bool s_charging;

static void input_task(void *)
{
    for (;;) { kbd::poll(); vTaskDelay(pdMS_TO_TICKS(5)); }
}

static uint8_t phase_now()
{
    if (s_req_phase) return s_req_phase;
    if (s_status_err) return AP_ERROR;
    return net::phase();
}

static void main_task(void *)
{
    uint32_t last_state = 0, last_batt = 0, frame = 0, last_sync = 0;
    uint16_t lay_rev = 0;
    int lay_n = -1, lay_last_len = -1;
    AState sent = {};
    for (;;) {
        uint32_t now = ms();
        xSemaphoreTake(s_mux, portMAX_DELAY);
        Event e;
        while (kbd::next_event(&e, 0)) {
            s_last_key = now;
            if (s_dim) { s_dim = false; lcd::brightness(BRIGHT); }
            if (s_status_err && s_mode == CHAT) s_status_err = false;
            switch (s_mode) {
                case CHAT: chat_key(e); break;
                case SETTINGS: settings_key(e); break;
                case ENTRY: entry_key(e); break;
            }
        }
        if (s_touched) { s_touched = false; s_last_key = now; if (s_dim) { s_dim = false; lcd::brightness(BRIGHT); } }
        if (s_do >= 0) {
            int d = s_do;
            s_do = -1;
            s_last_key = now;
            touch_do(d);
        }
        // the request ended
        if (s_req_live && !ai::busy()) finish();
        if (!s_req_live && !s_status_err && net::phase() != AP_READY) set_status(net::status(), false);
        if (now - last_batt > 5000 || !last_batt) {
            last_batt = now | 1;
            s_battery = hw::battery_pct();
            s_charging = hw::battery_volts() > 4.22f;
        }
        if (!s_dim && now - s_last_key > 60000 && !s_req_live) { s_dim = true; lcd::brightness(DIMMED); }
        // the CYD: the conversation, then the state, then any scrolling
        bool req = s_req;
        if (req) s_req = false;
        if (req || now - last_sync >= 40) { sync_cyd(req); last_sync = now; }
        AState st = {};
        st.phase = phase_now();
        st.flags = (net::online() ? AF_WIFI : 0) | (s_charging ? AF_CHARGING : 0) | (cfg::C.provider == aistream::LOCAL ? AF_LOCAL : 0);
        st.rev = s_rev;
        st.nmsg = (uint8_t)(s_msgs.size() > AI_MSGS_MAX ? AI_MSGS_MAX : s_msgs.size());
        st.battery = (int8_t)s_battery;
        st.bright = CYD_BRIGHT;
        st.now = local_now();
        snprintf(st.model, sizeof st.model, "%s", cfg::model_label());
        snprintf(st.status, sizeof st.status, "%s", s_status_err || s_req_live ? s_status : net::status());
        if (req || memcmp(&st, &sent, sizeof st) || now - last_state > 1000) { send(AL_STATE, &st, sizeof st); sent = st; last_state = now; }
        if (s_cyd_scroll_cmd) {
            int16_t v = s_cyd_scroll_cmd;
            send(AL_SCROLL, &v, 2);
            s_cyd_scroll_cmd = 0;
        }
        // this screen's layout: again from what changed
        std::vector<amd::Msg> m;
        m.reserve(s_msgs.size());
        for (auto &x : s_msgs) m.push_back({x.text.data(), (int)x.text.size(), x.role});
        int nm = (int)m.size() > AI_MSGS_MAX ? AI_MSGS_MAX : (int)m.size();
        int last_len = nm ? m[nm - 1].n : -1;
        if (lay_rev != s_rev) s_lay.build(m.data(), nm, cp::style(), 0);
        else if (nm != lay_n || last_len != lay_last_len) s_lay.build(m.data(), nm, cp::style(), lay_n > 0 && nm >= lay_n ? lay_n - 1 : 0);
        lay_rev = s_rev, lay_n = nm, lay_last_len = last_len;
        // draw
        bool blink = ((now - s_last_key) % 1060) < 640;
        if (s_mode == CHAT) {
            cp::Chat c;
            c.m = m.data(), c.nm = nm, c.lay = &s_lay;
            c.input = s_input.data(), c.input_n = (int)s_input.size(), c.cursor = s_cur, c.cursor_on = blink;
            c.phase = phase_now(), c.status = s_status_err ? s_status : net::status();
            c.model = cfg::model_label(), c.now = st.now, c.battery = s_battery, c.charging = s_charging, c.wifi = net::online();
            c.t = now / 1000.0f;
            int vh = cp::chat_view_h(c) - 3, ms_ = s_lay.height - vh > 0 ? s_lay.height - vh : 0;
            if (s_follow || s_scroll > ms_) s_scroll = ms_;
            if (s_scroll >= ms_) s_follow = true;
            c.scroll = s_scroll;
            s_screen.render([&](Gfx &g) { cp::draw_chat(g, c); }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        } else if (s_mode == SETTINGS) {
            cp::Row r[R_COUNT];
            rows(r);
            s_screen.render([&](Gfx &g) { cp::draw_list(g, "Settings", r, R_COUNT, s_sel, s_top, "Enter change   ` back   (saved to /microai/config.txt)"); }, 0, LCD_H,
                            false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        } else {
            s_screen.render([&](Gfx &g) { cp::draw_entry(g, s_entry_title, s_entry_hint, s_entry.data(), (int)s_entry.size(), s_entry_secret, blink); }, 0,
                            LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        }
        xSemaphoreGive(s_mux);
        if (++frame == 10) esp_ota_mark_app_valid_cancel_rollback();
        vTaskDelay(pdMS_TO_TICKS(s_req_live ? 30 : 20));
    }
}

extern "C" void app_main()
{
    tdk_return_start();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    s_tz = tz_minutes();
    s_mux = xSemaphoreCreateMutex();
    s_lay.lines = s_lines;
    s_lay.max = sizeof s_lines / sizeof s_lines[0];
    hw::init();
    lcd::init();
    lcd::brightness(BRIGHT);
    kbd::init();
    link_start();
    s_screen.begin(&lcd::dev());
    sdcard::mount();
    cfg::load();
    net::start();
    s_last_key = hw::millis();
    ESP_LOGI(TAG, "MicroAI: %s, key %s, free RAM %u", cfg::model_label(), cfg::has_key() ? "set" : "not set", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 12, nullptr, 0);
    xTaskCreatePinnedToCore(main_task, "microai", 16384, nullptr, 8, nullptr, 1);
}
