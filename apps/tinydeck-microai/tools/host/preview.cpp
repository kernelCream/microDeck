// MicroAI on the PC: draws a scene on both screens (Cardputer 2x on the left, CYD 1.5x on the right) to
// out/<scene>.ppm, and checks the CYD drawn in 24-row bands, as the chip does, against the whole frame.
//   ./build.sh && ./build/preview <chat|thinking|empty|code|settings|key|long|offline>
#include "ai_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using namespace aview;

static const uint32_t NOW = 1795437120 + 3600 * 14;

static const char *Q1 = "How do I keep sourdough starter alive while I'm away for two weeks?";
static const char *A1 =
    "You have a few good options. The simplest is to **feed it, then refrigerate it**.\n\n"
    "## Before you leave\n"
    "1. Feed it at a *stiffer* ratio, about 1:5:5 (starter:flour:water).\n"
    "2. Let it sit out for an hour, then put it in the fridge.\n"
    "3. Use a jar with a loose lid so gas can escape.\n\n"
    "## When you're back\n"
    "- Pour off any grey liquid (`hooch`) on top.\n"
    "- Feed it twice a day for 2 to 3 days at room temperature.\n"
    "  - It's ready when it doubles within 6 hours.\n\n"
    "> A neglected starter is very hard to kill. If it smells of nail polish, it's just hungry.\n\n"
    "For longer trips, you can also [dry some on parchment](https://example.com/dry) as a backup.";
static const char *Q2 = "Write a Python function that counts words in a file.";
static const char *A2 =
    "Here is a short version:\n\n"
    "```python\n"
    "def count_words(path):\n"
    "    with open(path, encoding=\"utf-8\") as f:\n"
    "        return sum(len(line.split()) for line in f)\n"
    "```\n\n"
    "It reads the file **line by line**, so it works on big files too.\n\n"
    "| Approach | Memory | Speed |\n"
    "|---|---|---|\n"
    "| line by line | low | fast |\n"
    "| `read()` all | high | fast |\n\n"
    "---\n"
    "Want it to ignore punctuation as well?";

static void save(const char *path, lgfx::LGFX_Sprite &a, lgfx::LGFX_Sprite &b)
{
    const int W = 480 + 16 + 480, H = 360;
    static uint8_t img[W * H * 3];
    memset(img, 18, sizeof img);
    auto put = [&](lgfx::LGFX_Sprite &s, int ox, int oy, float sc) {
        int w = (int)(s.width() * sc), h = (int)(s.height() * sc);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint16_t c = (uint16_t)s.readPixel((int)(x / sc), (int)(y / sc));
                uint8_t *p = img + ((oy + y) * W + ox + x) * 3;
                p[0] = (uint8_t)((c >> 11) << 3), p[1] = (uint8_t)(((c >> 5) & 63) << 2), p[2] = (uint8_t)((c & 31) << 3);
            }
    };
    put(a, 0, (H - 270) / 2, 2.0f);
    put(b, 496, 0, 1.5f);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img, 1, sizeof img, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    std::string s = argc > 1 ? argv[1] : "chat";
    lgfx::LGFX_Sprite cpS, cydS, band;
    cpS.setColorDepth(16); cpS.createSprite(240, 135);
    cydS.setColorDepth(16); cydS.createSprite(320, 240);
    band.setColorDepth(16); band.createSprite(320, 24);

    std::vector<amd::Msg> m;
    uint8_t phase = AP_READY;
    const char *status = "Ready";
    float cyd_scroll = 0;
    int cp_scroll = 0;
    std::string input;
    if (s == "chat" || s == "long") { m = {{Q1, (int)strlen(Q1), AR_USER}, {A1, (int)strlen(A1), AR_AI}}; input = "And if it gets mouldy?"; }
    if (s == "code") { m = {{Q2, (int)strlen(Q2), AR_USER}, {A2, (int)strlen(A2), AR_AI}}; }
    if (s == "thinking") {
        static const char *N = "Stopped.";
        m = {{Q1, (int)strlen(Q1), AR_USER}, {A1, 120, AR_AI}, {N, (int)strlen(N), AR_NOTE}, {Q2, (int)strlen(Q2), AR_USER}, {"", 0, AR_AI}};
        phase = AP_THINKING;
    }
    if (s == "offline") { phase = AP_OFFLINE; status = "No Wi-Fi saved: add one in TinyDeck Home"; }

    // the layouts
    static amd::Line cl[1600], pl[1600];
    amd::Layout cyl, cpl;
    cyl.lines = cl, cyl.max = 1600;
    cpl.lines = pl, cpl.max = 1600;
    cyl.build(m.data(), (int)m.size(), cyd::style(), 0);
    cpl.build(m.data(), (int)m.size(), cp::style(), 0);

    cyd::View v;
    v.m = m.data(), v.nm = (int)m.size(), v.lay = &cyl;
    v.st.phase = phase, v.st.now = NOW, v.st.battery = 70, v.linked = true;
    snprintf(v.st.model, sizeof v.st.model, "Opus 5.5");
    snprintf(v.st.status, sizeof v.st.status, "%s", status);
    v.t = 0.4f;
    if (s == "long" || s == "code" || s == "thinking") cyd_scroll = (float)cyd::max_scroll(v);
    v.scroll = cyd_scroll;

    cp::Chat c;
    c.m = m.data(), c.nm = (int)m.size(), c.lay = &cpl;
    c.input = input.c_str(), c.input_n = (int)input.size(), c.cursor = c.input_n;
    c.phase = phase, c.status = status, c.model = "Opus 5.5", c.now = NOW, c.battery = 70, c.wifi = phase != AP_OFFLINE, c.t = 0.4f;
    int vh = cp::chat_view_h(c) - 3;
    cp_scroll = cpl.height - vh > 0 ? cpl.height - vh : 0;
    c.scroll = cp_scroll;

    Gfx gc{&cpS, 0}, gy{&cydS, 0};
    if (s == "settings") {
        cp::Row rows[] = {{"Provider", "Claude", false}, {"Model", "claude-opus-5-5", false}, {"Effort", "medium", false},
                          {"API key", "set (...a1B9)", false}, {"Local server", "http://192.168.1.20:11434", false},
                          {"Local model", "llama3.2", false}, {"Wi-Fi", "Home-5G", false}, {"New chat", "", true}};
        cp::draw_list(gc, "Settings", rows, 8, 1, 0, "Enter: change    `: back");
    } else if (s == "key") {
        const char *k = "sk-ant-api03-abcdefghijklmnopqrstuvwxyz0123456789a1B9";
        cp::draw_entry(gc, "API key", "Paste-free tip: put api_key=... in /microai/config.txt on the SD card from a computer.", k, (int)strlen(k), true, true);
    } else cp::draw_chat(gc, c);
    cyd::draw(gy, v);

    // the CYD in bands, as on the chip
    int diff = 0;
    for (int by = 0; by < 240; by += 24) {
        Gfx gb{&band, by};
        cyd::draw(gb, v);
        for (int y = 0; y < 24; y++)
            for (int x = 0; x < 320; x++)
                if (band.readPixel(x, y) != cydS.readPixel(x, by + y)) diff++;
    }
    char path[96];
    snprintf(path, sizeof path, "out/%s.ppm", s.c_str());
    save(path, cpS, cydS);
    printf("%s  (cyd lines %d, height %d; cardputer lines %d; band check: %d pixels differ)\n", path, cyl.n, (int)cyl.height, cpl.n, diff);
    return 0;
}
