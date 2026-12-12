// MicroKnowledge on the PC: the Cardputer's code and the CYD's code linked as on the deck (frames go
// straight across), driven by a script, both screens saved as pictures (Cardputer 2x left, CYD 1.5x right).
//
//   ./build/sim <sd folder> steps...
//     t:text     type it                 k:name   a key: enter back tab up down left right bs space
//     w:ms       let time pass                     pgup pgdn, ctrl+x, fn+up ..., 1..9, g0
//     s:name     save out/<name>.ppm     tap:x,y  a tap on the CYD
//     check:text the CYD's document must contain it (else exit 1)
#include "kn.h"
#include "kn_cyd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <deque>
#include <time.h>

static std::string g_root;
static uint32_t g_ms = 1000;
static kcyd::Cyd g_cyd;
struct Fr { uint8_t type; std::vector<uint8_t> p; };
static std::deque<Fr> to_cyd, to_cp;
static long g_bytes;

namespace plat {
void send(uint8_t type, const void *p, int n)
{
    to_cyd.push_back({type, std::vector<uint8_t>((const uint8_t *)p, (const uint8_t *)p + n)});
    g_bytes += n + 7;
}
uint32_t ms() { return g_ms; }
uint32_t now() { return getenv("NOCLOCK") ? 0 : 1796833887 + 3600 * 2 + g_ms / 1000; }
int battery() { return 76; }
bool charging() { return false; }
const char *root() { return g_root.c_str(); }
}

static void cyd_send(uint8_t type, const void *p, int n) { to_cp.push_back({type, std::vector<uint8_t>((const uint8_t *)p, (const uint8_t *)p + n)}); }

static void pump()
{
    for (int k = 0; k < 10000 && (!to_cyd.empty() || !to_cp.empty()); k++) {
        while (!to_cyd.empty()) { Fr f = to_cyd.front(); to_cyd.pop_front(); g_cyd.now = g_ms; g_cyd.frame(f.type, f.p.data(), (int)f.p.size()); }
        while (!to_cp.empty()) { Fr f = to_cp.front(); to_cp.pop_front(); kn::frame(f.type, f.p.data(), (int)f.p.size()); }
    }
}

static void step(int ms)
{
    for (int t = 0; t < ms; t += 20) {
        g_ms += 20;
        kn::tick();
        pump();
        g_cyd.now = g_ms;
        g_cyd.tick(0.02f);
        pump();
    }
}

// ---------------------------------------------------------------- keys
static const char *ROW[4] = {"`1234567890-=", "\tqwertyuiop[]\\", "\x01\x02" "asdfghjkl;'", "\x01\x02\x03zxcvbnm,./ "};
static const char *SROW[4] = {"~!@#$%^&*()_+", "\tQWERTYUIOP{}|", "\x01\x02" "ASDFGHJKL:\"", "\x01\x02\x03ZXCVBNM<>? "};
static const int BASE[4] = {0, 14, 28, 42};
static kbd::Nav nav_of(int key, bool fn)
{
    using namespace kbd;
    switch (key) {
        case K_SEMI: return N_UP;
        case K_DOT: return N_DOWN;
        case K_COMMA: return N_LEFT;
        case K_SLASH: return N_RIGHT;
        case K_ENTER: return N_OK;
        case K_GRAVE: return N_BACK;
        case K_G0: return N_BACK;
        case K_LBRACKET: return fn ? N_PGUP : N_NONE;
        case K_RBRACKET: return fn ? N_PGDN : N_NONE;
        default: return N_NONE;
    }
}
static char key_char(int key, bool shift)
{
    for (int r = 0; r < 4; r++) {
        int n = (int)strlen(ROW[r]);
        if (key >= BASE[r] && key < BASE[r] + n) {
            char c = (shift ? SROW : ROW)[r][key - BASE[r]];
            return c >= 0x20 && c < 0x7F ? c : 0;
        }
    }
    return 0;
}
static void press(int key, bool fn, bool shift, bool ctrl)
{
    kbd::Event e = {};
    e.key = (uint8_t)key;
    e.fn = fn, e.shift = shift, e.ctrl = ctrl;
    e.ch = fn ? 0 : key_char(key, shift);
    e.nav = nav_of(key, fn);
    kn::key(e);
    pump();
    step(40);
}
static bool key_of_char(char c, int *key, bool *shift)
{
    for (int r = 0; r < 4; r++)
        for (int i = 0; ROW[r][i]; i++) {
            if (ROW[r][i] == c && c >= 0x20) { *key = BASE[r] + i; *shift = false; return true; }
            if (SROW[r][i] == c && c >= 0x20) { *key = BASE[r] + i; *shift = true; return true; }
        }
    return false;
}
static void named(std::string n)
{
    using namespace kbd;
    bool fn = false, ctrl = false, shift = false;
    while (true) {
        if (!n.compare(0, 3, "fn+")) { fn = true; n = n.substr(3); }
        else if (!n.compare(0, 5, "ctrl+")) { ctrl = true; n = n.substr(5); }
        else if (!n.compare(0, 6, "shift+")) { shift = true; n = n.substr(6); }
        else break;
    }
    struct { const char *n; int k; } T[] = {{"enter", K_ENTER}, {"back", K_GRAVE}, {"tab", K_TAB}, {"up", K_SEMI}, {"down", K_DOT}, {"left", K_COMMA},
                                             {"right", K_SLASH}, {"bs", K_BS}, {"space", K_SPACE}, {"pgup", K_LBRACKET}, {"pgdn", K_RBRACKET}, {"g0", K_G0}};
    for (auto &t : T) if (n == t.n) { press(t.k, fn, shift, ctrl); return; }
    int k;
    bool sh;
    if (n.size() == 1 && key_of_char(n[0], &k, &sh)) { press(k, fn, shift || sh, ctrl); return; }
    fprintf(stderr, "unknown key %s\n", n.c_str());
    exit(2);
}

// ---------------------------------------------------------------- pictures
static void save(const char *name)
{
    static LGFX_Sprite a, b;
    if (!a.getBuffer()) { a.setColorDepth(16); a.createSprite(240, 135); b.setColorDepth(16); b.createSprite(320, 240); }
    Gfx ga{&a, 0}, gb{&b, 0};
    a.fillScreen(0);
    b.fillScreen(0);
    kn::draw(ga);
    if (g_cyd.ready()) g_cyd.draw(gb);
    const int W = 480 + 16 + 480, H = 360;
    static uint8_t img[W * H * 3];
    memset(img, 18, sizeof img);
    auto put = [&](LGFX_Sprite &s, int ox, int oy, float sc) {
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
    std::string path = std::string("out/") + name + ".ppm";
    FILE *f = fopen(path.c_str(), "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img, 1, sizeof img, f);
    fclose(f);
    printf("  %s  (CYD: rev %u, %d bytes, %d lines, scroll %.0f/%d)\n", path.c_str(), g_cyd.rev, g_cyd.len, g_cyd.lay.n, g_cyd.scroll, g_cyd.max_scroll());
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "sim <sd folder> steps...\n"); return 2; }
    g_root = argv[1];
    srand(7);
    static char buf[KL_DOC_MAX];
    static kmd::Line lines[2600];
    g_cyd.now = g_ms;
    g_cyd.begin(buf, sizeof buf, lines, 2600, cyd_send);
    kn::init();
    pump();
    step(400);
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (!a.compare(0, 2, "t:")) {
            for (char c : a.substr(2)) {
                int k;
                bool sh;
                if (key_of_char(c, &k, &sh)) press(k, false, sh, false);
            }
        } else if (!a.compare(0, 2, "k:")) named(a.substr(2));
        else if (!a.compare(0, 2, "w:")) step(atoi(a.c_str() + 2));
        else if (!a.compare(0, 2, "s:")) save(a.c_str() + 2);
        else if (!a.compare(0, 4, "tap:")) {
            int x = 0, y = 0;
            sscanf(a.c_str() + 4, "%d,%d", &x, &y);
            g_cyd.touch(true, x, y);
            step(60);
            g_cyd.touch(false, x, y);
            pump();
            step(200);
        } else if (!a.compare(0, 6, "check:")) {
            std::string want = a.substr(6), have(g_cyd.buf, g_cyd.len);
            if (have.find(want) == std::string::npos) { printf("FAIL: the CYD's page lacks \"%s\"\n", want.c_str()); return 1; }
            printf("  ok: \"%s\"\n", want.c_str());
        } else { fprintf(stderr, "unknown step %s\n", a.c_str()); return 2; }
    }
    kn::before_home();
    printf("link: %ld bytes to the CYD\n", g_bytes);
    return 0;
}
