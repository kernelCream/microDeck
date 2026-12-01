// The whole app on the PC: scripted keys -> both screens as pictures.
//   ui ROOT step step ...   (steps: t:text  k:enter|bs|tab|esc|opt|space|up|down|left|right|home|end|pgup|pgdn
//                             with S- (Aa) or C- (Ctrl) or A- (Alt) before: k:S-right ; c:b (Ctrl+B) ; a:t (Alt+T)
//                             shot:NAME  tap:x,y  hold:x,y  open:path  wait:ms)
#include "app.h"
#include "app_int.h"
#include "render.h"
#include "spell.h"
#include "wr.h"
#include "gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

void load_fonts(const char *dir);
void write_cyd(const char *out, const std::vector<uint8_t> &list, uint16_t bg, const View &v, bool cursor);

static std::string ROOT;
static uint32_t s_ms = 1000;
static std::vector<uint8_t> cyd_list, cyd_pend;
static uint16_t cyd_bg;
static struct { int x, y, h, w; bool on; } cyd_cur;
namespace plat {
void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[WR_MAXPAY + 8];
    static wr_parser_t ps;
    int len = wr_frame(buf, type, p, n);
    for (int i = 0; i < len; i++) {
        uint8_t t; const uint8_t *pl; int ln;
        if (!wr_feed(&ps, buf[i], &t, &pl, &ln)) continue;
        if (t == W_BEGIN) { cyd_pend.clear(); cyd_bg = (uint16_t)(pl[2] | pl[3] << 8); }
        else if (t == W_ITEMS) cyd_pend.insert(cyd_pend.end(), pl, pl + ln);
        else if (t == W_END) cyd_list = cyd_pend;
        else if (t == W_CURSOR) { cyd_cur.x = (int16_t)(pl[0] | pl[1] << 8); cyd_cur.y = (int16_t)(pl[2] | pl[3] << 8); cyd_cur.h = (int16_t)(pl[4] | pl[5] << 8); cyd_cur.w = pl[6]; cyd_cur.on = pl[9]; }
    }
}
uint32_t ms() { return s_ms; }
void brightness(int) {}
void go_home() { printf("(go home)\n"); }
int battery() { return 80; }
bool card() { return true; }
bool storage(uint64_t *t, uint64_t *f) { *t = 128ull << 30; *f = 100ull << 30; return true; }
const char *root() { return ROOT.c_str(); }
size_t free_ram() { return 180 * 1024; }
}
static void shot(const std::string &name)
{
    app::tick();
    app::draw();
    std::string p = ROOT + "/../" + name;
    FILE *f = fopen((p + "_cp.ppm").c_str(), "wb");
    fprintf(f, "P6\n%d %d\n255\n", gfx::W, gfx::H);
    for (int i = 0; i < gfx::W * gfx::H; i++) {
        uint16_t c = gfx::fb[i];
        uint8_t r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
        fputc(r | r >> 5, f); fputc(g | g >> 6, f); fputc(b | b >> 5, f);
    }
    fclose(f);
    View v;
    v.cur_x = cyd_cur.x; v.cur_y = cyd_cur.y; v.cur_h = cyd_cur.h;
    write_cyd((p + "_cyd.ppm").c_str(), cyd_list, cyd_bg, v, cyd_cur.on);
    printf("shot %s\n", name.c_str());
}
static kbd::Event ev(int key, char ch = 0)
{
    kbd::Event e = {};
    e.key = (uint8_t)key;
    e.ch = ch;
    return e;
}
static int key_of(char c)
{
    static const char *N = "`1234567890-=\b\tqwertyuiop[]\\\x01\x02" "asdfghjkl;'\n\x03\x04\x05zxcvbnm,./ ";
    c = (char)tolower(c);
    for (int i = 0; N[i]; i++) if (N[i] == c) return i;
    static const char *S = "~!@#$%^&*()_+";
    for (int i = 0; S[i]; i++) if (S[i] == c) return i;
    if (c == '{') return kbd::K_LBRACKET; if (c == '}') return kbd::K_RBRACKET; if (c == '|') return kbd::K_BSLASH;
    if (c == ':') return kbd::K_SEMI; if (c == '"') return kbd::K_QUOTE; if (c == '<') return kbd::K_COMMA; if (c == '>') return kbd::K_DOT; if (c == '?') return kbd::K_SLASH;
    return kbd::K_SPACE;
}
int main(int argc, char **argv)
{
    ROOT = argc > 1 ? argv[1] : "sdroot";
    load_fonts(FONTDIR);
    static std::vector<uint8_t> bloom;
    FILE *f = fopen(SPELL, "rb");
    if (f) { bloom.resize(1 << 18); if (fread(bloom.data(), 1, bloom.size(), f) != bloom.size()) bloom.clear(); fclose(f); spell::init(bloom.data(), bloom.size()); }
    gfx::init();
    app::init();
    app::cyd_hello();
    app::tick();
    for (int i = 2; i < argc; i++) {
        std::string s = argv[i];
        s_ms += 50;
        if (!s.compare(0, 2, "t:")) {
            for (char c : s.substr(2)) { kbd::Event e = ev(key_of(c), c); e.shift = isupper((unsigned char)c) || strchr("~!@#$%^&*()_+{}|:\"<>?", c); app::key(e); s_ms += 30; app::tick(); }
        } else if (!s.compare(0, 2, "k:")) {
            std::string k = s.substr(2);
            kbd::Event e = {};
            while (k.size() > 2 && k[1] == '-') {
                if (k[0] == 'S') e.shift = true; else if (k[0] == 'C') e.ctrl = true; else if (k[0] == 'A') e.alt = true;
                k = k.substr(2);
            }
            int key = kbd::K_SPACE;
            if (k == "enter") key = kbd::K_ENTER; else if (k == "bs") key = kbd::K_BS; else if (k == "tab") key = kbd::K_TAB;
            else if (k == "esc") key = kbd::K_GRAVE; else if (k == "opt") key = kbd::K_OPT; else if (k == "space") { key = kbd::K_SPACE; e.ch = ' '; }
            else if (k == "up") { key = kbd::K_SEMI; e.fn = true; } else if (k == "down") { key = kbd::K_DOT; e.fn = true; }
            else if (k == "left") { key = kbd::K_COMMA; e.fn = true; } else if (k == "right") { key = kbd::K_SLASH; e.fn = true; }
            else if (k == "home") { key = kbd::K_MINUS; e.fn = true; } else if (k == "end") { key = kbd::K_EQUAL; e.fn = true; }
            else if (k == "pgup") { key = kbd::K_LBRACKET; e.fn = true; } else if (k == "pgdn") { key = kbd::K_RBRACKET; e.fn = true; }
            else if (k == "del") { key = kbd::K_BS; e.fn = true; }
            else if (k.size() == 1) { key = key_of(k[0]); if (!e.ctrl && !e.alt) e.ch = k[0]; }
            e.key = (uint8_t)key;
            app::key(e);
        } else if (!s.compare(0, 2, "c:") || !s.compare(0, 2, "a:")) {
            kbd::Event e = ev(key_of(s[2]));
            if (s[0] == 'c') e.ctrl = true; else e.alt = true;
            e.shift = s.size() > 3 && s[3] == 'S';
            app::key(e);
        } else if (!s.compare(0, 5, "shot:")) shot(s.substr(5));
        else if (!s.compare(0, 4, "tap:")) { int x, y; sscanf(s.c_str() + 4, "%d,%d", &x, &y); app::touch(1, x, y); s_ms += 80; app::touch(0, x, y); }
        else if (!s.compare(0, 5, "drag:")) { int x, y, x2, y2; sscanf(s.c_str() + 5, "%d,%d,%d,%d", &x, &y, &x2, &y2); app::touch(1, x, y); for (int k = 1; k <= 8; k++) { s_ms += 30; app::touch(2, x + (x2 - x) * k / 8, y + (y2 - y) * k / 8); } app::touch(0, x2, y2); }
        else if (!s.compare(0, 5, "open:")) cmd_open_path(s.substr(5));
        else if (!s.compare(0, 5, "wait:")) s_ms += atoi(s.c_str() + 5);
        app::tick();
    }
}
