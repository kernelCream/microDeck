#include "cfg.h"
#include "sdcard.h"
#include "nvs.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

namespace cfg {

Config C;
static const char *TAG = "cfg";
static const char *FILE_PATH = "/sd/microai/config.txt";
static const uint8_t VERSION = 2;

static const char *const MODELS[] = {"claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5"};
static const char *const MODEL_LABELS[] = {"Opus 5.5", "Sonnet 5.5", "Haiku 5.5"};
// OpenRouter's free models (December 2026): the strongest first; "openrouter/free" picks any free one
static const char *const FREE[] = {"nvidia/nemotron-3-ultra-550b-a55b:free", "openrouter/free", "nvidia/nemotron-3.5-lightning:free",
                                   "google/gemma-4-31b-it:free", "nvidia/nemotron-3.5-super-vl:free"};
static const int NFREE = sizeof FREE / sizeof FREE[0];

static const char *DEFAULT_SYSTEM =
    "You are MicroAI, an assistant on a small handheld computer: the answer shows on a 320 x 240 screen. "
    "Keep answers short and well organised. Use Markdown: short paragraphs, lists, code blocks. Avoid wide tables.";

static void defaults()
{
    memset(&C, 0, sizeof C);
    C.version = VERSION;
    C.provider = 0;
    C.effort = 1;
    C.save_chats = 1;
    snprintf(C.model, sizeof C.model, "%s", MODELS[0]);
    snprintf(C.local_url, sizeof C.local_url, "http://192.168.1.20:11434");
    snprintf(C.local_model, sizeof C.local_model, "llama3.2");
    snprintf(C.system, sizeof C.system, "%s", DEFAULT_SYSTEM);
    snprintf(C.oa_url, sizeof C.oa_url, "https://openrouter.ai/api/v1");
    snprintf(C.oa_model, sizeof C.oa_model, "%s", FREE[0]);
}

static void trim(char *s)
{
    int n = (int)strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = 0;
    int a = 0;
    while (s[a] && isspace((unsigned char)s[a])) a++;
    if (a) memmove(s, s + a, n - a + 1);
}

static void set(const char *k, const char *v)
{
    if (!strcmp(k, "provider"))
        C.provider = !strcmp(v, "local") || !strcmp(v, "ollama") ? 1 : (!strcmp(v, "openrouter") || !strcmp(v, "openai") || !strcmp(v, "free")) ? 2 : 0;
    else if (!strcmp(k, "openrouter_key") || !strcmp(k, "openai_key")) snprintf(C.oa_key, sizeof C.oa_key, "%s", v);
    else if (!strcmp(k, "openai_url")) { if (v[0]) snprintf(C.oa_url, sizeof C.oa_url, "%s", v); }
    else if (!strcmp(k, "openai_model") || !strcmp(k, "openrouter_model")) { if (v[0]) snprintf(C.oa_model, sizeof C.oa_model, "%s", v); }
    else if (!strcmp(k, "api_key") || !strcmp(k, "anthropic_api_key")) snprintf(C.api_key, sizeof C.api_key, "%s", v);
    else if (!strcmp(k, "model")) { if (v[0]) snprintf(C.model, sizeof C.model, "%s", v); }
    else if (!strcmp(k, "effort")) C.effort = !strcmp(v, "low") ? 0 : !strcmp(v, "high") ? 2 : 1;
    else if (!strcmp(k, "local_url")) { if (v[0]) snprintf(C.local_url, sizeof C.local_url, "%s", v); }
    else if (!strcmp(k, "local_model")) { if (v[0]) snprintf(C.local_model, sizeof C.local_model, "%s", v); }
    else if (!strcmp(k, "save_chats")) C.save_chats = !(v[0] == 'n' || v[0] == '0' || !strcmp(v, "off"));
    else if (!strcmp(k, "wifi_ssid")) snprintf(C.wifi_ssid, sizeof C.wifi_ssid, "%s", v);
    else if (!strcmp(k, "wifi_pass")) snprintf(C.wifi_pass, sizeof C.wifi_pass, "%s", v);
    else if (!strcmp(k, "system")) { if (v[0]) snprintf(C.system, sizeof C.system, "%s", v); }
}

static void read_file()
{
    FILE *f = fopen(FILE_PATH, "r");
    if (!f) return;
    char line[700];
    while (fgets(line, sizeof line, f)) {
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = line, *v = eq + 1;
        trim(k);
        trim(v);
        for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
        set(k, v);
    }
    fclose(f);
    ESP_LOGI(TAG, "read %s", FILE_PATH);
}

static void write_file()
{
    if (!sdcard::mounted()) return;
    FILE *f = fopen(FILE_PATH, "w");
    if (!f) { ESP_LOGW(TAG, "can't write %s", FILE_PATH); return; }
    static const char *const E[3] = {"low", "medium", "high"};
    fprintf(f, "# MicroAI settings: key = value (lines starting with # are notes). Edit on a computer if you like.\n");
    fprintf(f, "#\n# provider: claude (Anthropic), openrouter (free models, or any OpenAI-style API), or local (Ollama)\n");
    fprintf(f, "provider = %s\n\n", C.provider == 1 ? "local" : C.provider == 2 ? "openrouter" : "claude");
    fprintf(f, "# your Anthropic API key (console.anthropic.com)\napi_key = %s\n\n", C.api_key);
    fprintf(f, "# claude-opus-5-5, claude-sonnet-5-5 or claude-haiku-5-5; effort: low, medium or high\n");
    fprintf(f, "model = %s\neffort = %s\n\n", C.model, E[C.effort > 2 ? 1 : C.effort]);
    fprintf(f, "# OpenRouter (openrouter.ai: a free key, free models end in :free), or another OpenAI-style API:\n");
    fprintf(f, "# NVIDIA https://integrate.api.nvidia.com/v1, Groq https://api.groq.com/openai/v1\n");
    fprintf(f, "openrouter_key = %s\nopenai_url = %s\nopenai_model = %s\n\n", C.oa_key, C.oa_url, C.oa_model);
    fprintf(f, "# a local server (Ollama: http://<computer>:11434) and its model\n");
    fprintf(f, "local_url = %s\nlocal_model = %s\n\n", C.local_url, C.local_model);
    fprintf(f, "# keep each chat as a Markdown file in /microai/chats\nsave_chats = %s\n\n", C.save_chats ? "yes" : "no");
    fprintf(f, "# a network to use besides the ones microDeck Home knows\nwifi_ssid = %s\nwifi_pass = %s\n\n", C.wifi_ssid, C.wifi_pass);
    fprintf(f, "# what the model is told about where it is\nsystem = %s\n", C.system);
    fclose(f);
}

void load()
{
    defaults();
    nvs_handle_t h;
    if (nvs_open("microai", NVS_READONLY, &h) == ESP_OK) {
        Config t;
        size_t n = sizeof t;
        if (nvs_get_blob(h, "cfg", &t, &n) == ESP_OK && n == sizeof t && t.version == VERSION) C = t;
        nvs_close(h);
    }
    if (sdcard::mounted()) {
        FILE *f = fopen(FILE_PATH, "r");
        if (f) { fclose(f); read_file(); }
        else write_file();   // a file to edit, with every setting explained
    }
    C.api_key[sizeof C.api_key - 1] = 0;
}

void save()
{
    nvs_handle_t h;
    if (nvs_open("microai", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "cfg", &C, sizeof C);
        nvs_commit(h);
        nvs_close(h);
    }
    write_file();
}

const char *model_label()
{
    static char b[64];
    if (C.provider == 1) { snprintf(b, sizeof b, "%s (local)", C.local_model); return b; }
    if (C.provider == 2) {
        if (strstr(C.oa_model, "nemotron-3-ultra")) return "Nemotron 3 Ultra";
        if (!strcmp(C.oa_model, "openrouter/free")) return "Free models";
        const char *m = strrchr(C.oa_model, '/');
        m = m ? m + 1 : C.oa_model;
        snprintf(b, sizeof b, "%s", m);
        char *c = strstr(b, ":free");
        if (c) *c = 0;
        return b;
    }
    for (int i = 0; i < 3; i++) if (!strcmp(C.model, MODELS[i])) return MODEL_LABELS[i];
    snprintf(b, sizeof b, "%s", C.model);
    return b;
}

const char *next_model(const char *m, int dir)
{
    int k = -1;
    for (int i = 0; i < 3; i++) if (!strcmp(m, MODELS[i])) k = i;
    k = k < 0 ? 0 : (k + dir + 3) % 3;
    return MODELS[k];
}

const char *next_free_model(const char *m, int dir)
{
    int k = -1;
    for (int i = 0; i < NFREE; i++) if (!strcmp(m, FREE[i])) k = i;
    k = k < 0 ? 0 : (k + dir + NFREE) % NFREE;
    return FREE[k];
}

bool has_key() { return strlen(key()) > 10; }
char *key() { return C.provider == 2 ? C.oa_key : C.api_key; }
int key_size() { return C.provider == 2 ? (int)sizeof C.oa_key : (int)sizeof C.api_key; }
bool openrouter() { return strstr(C.oa_url, "openrouter.ai") != nullptr; }

}  // namespace cfg
