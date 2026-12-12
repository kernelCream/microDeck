// MicroAI's settings: kept in NVS, and in /sd/microai/config.txt (key = value) so they can be written on
// a computer, the API key above all. The file wins when both have a value; saving writes both.
#pragma once
#include <stdint.h>

namespace cfg {

struct Config {
    uint8_t version;
    uint8_t provider;       // aistream::Provider: 0 Claude, 1 a local server, 2 an OpenAI-style API (OpenRouter's free models)
    uint8_t effort;         // aistream::Effort
    uint8_t save_chats;     // each chat kept as a .md file in /sd/microai/chats
    char model[48];         // the Claude model
    char api_key[200];
    char local_url[100];    // the local server (Ollama): http://host:11434
    char local_model[48];
    char wifi_ssid[33];     // an extra network (TinyDeck Home's saved ones come first)
    char wifi_pass[65];
    char system[600];       // the system prompt
    char oa_url[100];       // an OpenAI-style API's base: https://openrouter.ai/api/v1
    char oa_key[200];
    char oa_model[80];      // nvidia/nemotron-3-ultra-550b-a55b:free
};
extern Config C;

void load();
void save();
const char *model_label();       // "Opus 5.5", "llama3.2 (local)"
const char *next_model(const char *m, int dir);   // the Claude models, round and round
const char *next_free_model(const char *m, int dir);   // OpenRouter's free models, round and round
bool has_key();             // for the provider in use
char *key();                // the provider in use's key (Claude's or the OpenAI-style one)
int key_size();
bool openrouter();          // the OpenAI-style API is OpenRouter (its free models router as a fallback)

}  // namespace cfg
