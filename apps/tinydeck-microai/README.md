# MicroAI

A Wi-Fi chat with an AI for the microDeck. You type on the Cardputer, and the answer streams in a few
words at a time, formatted, on the CYD above: headings, lists, **bold**, *italic*, `code`, code blocks,
quotes and tables.

It talks to one of:
- **Claude**, through the Anthropic API over verified HTTPS (needs your API key from console.anthropic.com).
  The default model is Claude Opus 5.5; Sonnet 5.5 and Haiku 5.5 are a key press away.
- **Free models through OpenRouter**: a free key from openrouter.ai (no card), and models that cost nothing.
  The default is NVIDIA's Nemotron 3 Ultra; OpenRouter's Free Models Router steps in when it's busy. Free
  models have limits (about 20 requests a minute and 50 a day, December 2026), and free providers may keep
  what you send. Any other OpenAI-style API works too (`openai_url` in config.txt: NVIDIA build, Groq ...).
- **A model on your own network**: an [Ollama](https://ollama.com) server (`http://<computer>:11434`).
  Nothing leaves your network.

Wi-Fi comes from the networks TinyDeck Home already knows (Home: Settings > Wi-Fi). There is nothing to set
up here.

## First run

1. Put your API key on the SD card. MicroAI writes `/microai/config.txt` the first time it starts, with
   every setting explained. Open it on a computer and fill in `api_key = sk-ant-...`.
   You can also type the key on the Cardputer (Tab > API key), but it's long.
2. Start MicroAI from TinyDeck Home, type a question and press Enter.

## Keys

| Key | |
|---|---|
| type, Enter | write, send |
| Shift Enter or Ctrl Enter | a new line in what you write |
| `` ` `` | stop the answer |
| Fn `;` `.` | scroll the conversation (both screens), Fn `[` `]` a page |
| Fn `,` `/` | move in what you write (Ctrl: start / end) |
| Del, Fn Del, Ctrl Del | delete back, forward, a word |
| Ctrl N | new chat |
| Ctrl R | ask the last question again |
| Tab | settings |
| G0 | back to the end of the chat; held 2 s: TinyDeck Home |

On the CYD: drag to scroll; tap the header to go back to the end. While an answer comes in, the screens
follow it unless you have scrolled up.

## Settings (Tab)

| | |
|---|---|
| Provider | Claude, Free (OpenRouter), or Local (Ollama) |
| Model | Claude: Opus 5.5 / Sonnet 5.5 / Haiku 5.5; Free: Nemotron 3 Ultra, Free Models Router, Nemotron 3.5 Lightning, Gemma 4 31B, Nemotron 3.5 Super VL (Enter or `/` next, `,` back); Local: the model's name |
| Effort | low / medium / high: how hard Claude thinks before it answers (medium by default) |
| API key / OpenRouter key | the key for the provider in use, shown only by its last four characters |
| Local server | the Ollama server's address |
| Wi-Fi | which network it's on; Enter looks again |
| Keep chats on SD | each chat saved as Markdown in `/microai/chats/` |
| New chat | |

Every change is saved to NVS and to `/microai/config.txt`. Edits made to the file on a computer win.

## How it works

| Folder | |
|---|---|
| `cardputer/` | ESP-IDF: keys, the conversation, Wi-Fi, the request (`main/net.cpp`), settings (`main/cfg.cpp`). Drivers come from Notes and TinyDeck Home. |
| `cyd/` | PlatformIO / Arduino / LovyanGFX: keeps a copy of the conversation, lays it out, touch. |
| `shared/` | `ai_link.h` (the link), `ai_md.h` (Markdown layout and drawing), `ai_view.h` (both screens), `ai_font.h` + `ai_fonts.h` (Ubuntu Sans, Italic, Mono). |
| `cardputer/main/stream.h` | the requests and the stream readers, portable (the PC tests use it) |
| `tools/` | `mkfonts.py` (the fonts), `pack.sh` (build and lay out the SD app), `host/` (PC preview and tests) |

**Claude.** `POST https://api.anthropic.com/v1/messages` with `anthropic-version: 2026-10-21`.
- **Streaming:** the request streams (`"stream": true`). The Cardputer reads the server-sent events
  (`content_block_delta` text, `message_delta` stop reason) and forwards each new piece of the answer to
  the CYD.
- **Thinking and effort:** thinking is left to the model, which is adaptive and on by default on the
  current models. `output_config.effort` sets how much it thinks. While it thinks, both screens show
  "Thinking".
- **Fallbacks:** refusal fallbacks are switched on for Opus 5.5 and Sonnet 5.5
  (`anthropic-beta: server-side-fallback-2026-07-01`, `"fallbacks": "default"`). If the model's safety
  classifiers decline a request, the API answers with another model in the same call.
- **Refusals:** if the whole chain still declines (`stop_reason: "refusal"`), the partial answer is
  dropped and a note says so.
- **Length:** `max_tokens` is 8000, about 30 KB of text, which is what both screens keep of a chat. The
  oldest messages go first when a chat outgrows that.
- **Errors:** an invalid key, rate limits (with the wait time from `retry-after`), overload and network
  trouble each show as a short line in the chat and in the status.

**Free (OpenRouter).** `POST https://openrouter.ai/api/v1/chat/completions` with `Authorization: Bearer <key>`,
`"stream": true` and `"models": [<model>, "openrouter/free"]`, so a busy model falls back to any free one. The
answer streams as `data: {"choices":[{"delta":{"content":...}}]}` lines and ends with `data: [DONE]`.
Reasoning models send `delta.reasoning` first, which shows as "Thinking".

**Local.** `POST <server>/api/chat` (Ollama) with `"stream": true`: one JSON object per line.

**The link** (`shared/ai_link.h`, 2 Mbaud). The CYD keeps its own copy of the conversation. Messages only
grow while an answer streams, so the Cardputer sends just the new bytes. A new chat, or a message taken
back, resets the copy.

## Build, pack, send to the card

```
./tools/pack.sh                                                         # both halves -> release/sdcard
python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0   # Home on its home screen
```

PC checks:

```
cd tools/host && ./build.sh && ./build/preview chat        # both screens -> out/chat.ppm (also code, thinking, settings, key, offline)
g++ -std=c++17 -I../../cardputer/main -I$IDF_PATH/components/json/cJSON nettest.cpp $IDF_PATH/components/json/cJSON/cJSON.c -o build/nettest && ./build/nettest
```

`nettest` checks the request bodies, and the stream readers against an event stream cut at every byte
boundary. That stream includes thinking, a fallback boundary, a refusal, errors and Ollama's lines.
