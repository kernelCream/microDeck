// The whole Academy app on the PC (the CYD's side simulated, pictures too): ui ROOT step...  (t:text k:enter|bs|tab|esc|opt|up|down|left|right|space|[|] a:x c:x shot:NAME tap:x,y wait:ms)
#include "academy.h"
#include "view.h"
#include "render.h"
#include "wr.h"
#include "gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>
#include <vector>
void load_fonts(const char *dir);
void write_cyd(const char *out, const std::vector<uint8_t> &list, uint16_t bg, const View &v, bool cursor);
extern size_t g_cur, g_peak;
static std::string ROOT;
static uint32_t s_ms = 1000;
static std::vector<uint8_t> cyd_list, cyd_pend;
static uint16_t cyd_bg = 0xFFFF;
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
        else if (t == W_IMG_DATA && ln >= 12) {   // the CYD gathering a picture
            static std::vector<uint8_t> img;
            uint32_t id, total, off;
            memcpy(&id, pl, 4); memcpy(&total, pl + 4, 4); memcpy(&off, pl + 8, 4);
            if (!total) { rnd::img_fail(id); continue; }
            if (off == 0) img.clear();
            img.insert(img.end(), pl + 12, pl + ln);
            if (img.size() == total) rnd::img_add(id, img.data(), (int)img.size());
        }
    }
}
// what the CYD asks for after a new page
static void cyd_ask()
{
    rnd::set_list(cyd_list.data(), (int)cyd_list.size(), cyd_bg);
    uint32_t ids[16];
    int n = rnd::img_missing(ids, 16);
    if (n) academy::cyd_pictures(ids, n);
}
uint32_t ms() { return s_ms; }
uint32_t random32() { static uint32_t x = 12345; x = x * 1664525u + 1013904223u; return x >> 3; }
void brightness(int) {}
void go_home() {}
const char *root() { return ROOT.c_str(); }
size_t free_ram() { return 190 * 1024; }
void present() {}
}
static void shot(const std::string &name)
{
    for (int k = 0; k < 20; k++) { s_ms += 30; academy::tick(); plat::cyd_ask(); }
    academy::draw();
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
    write_cyd((p + "_cyd.ppm").c_str(), cyd_list, cyd_bg, v, false);
    printf("shot %s (%zu bytes)\n", name.c_str(), cyd_list.size());
}
static int key_of(char c)
{
    static const char *N = "`1234567890-=\b\tqwertyuiop[]\\\x01\x02" "asdfghjkl;'\n\x03\x04\x05zxcvbnm,./ ";
    c = (char)tolower(c);
    for (int i = 0; N[i]; i++) if (N[i] == c) return i;
    return kbd::K_SPACE;
}
int main(int argc, char **argv)
{
    ROOT = argc > 1 ? argv[1] : "sdroot";
    load_fonts(FONTDIR);
    gfx::init();
    academy::init();
    academy::cyd_hello();
    for (int i = 2; i < argc; i++) {
        std::string s = argv[i];
        s_ms += 300;
        kbd::Event e = {};
        if (!s.compare(0, 2, "t:")) {
            for (char c : s.substr(2)) { kbd::Event k = {}; k.key = (uint8_t)key_of(c); k.ch = c; academy::key(k); s_ms += 40; academy::tick(); }
            continue;
        } else if (!s.compare(0, 2, "k:")) {
            std::string k = s.substr(2);
            int key = kbd::K_SPACE;
            if (k == "enter") key = kbd::K_ENTER; else if (k == "bs") key = kbd::K_BS; else if (k == "tab") key = kbd::K_TAB;
            else if (k == "esc") key = kbd::K_GRAVE; else if (k == "opt") key = kbd::K_OPT; else if (k == "space") key = kbd::K_SPACE;
            else if (k == "up") key = kbd::K_SEMI; else if (k == "down") key = kbd::K_DOT; else if (k == "left") key = kbd::K_COMMA;
            else if (k == "right") key = kbd::K_SLASH; else if (k == "[") key = kbd::K_LBRACKET; else if (k == "]") key = kbd::K_RBRACKET;
            e.key = (uint8_t)key;
            if (key == kbd::K_SEMI) e.ch = ';'; if (key == kbd::K_DOT) e.ch = '.'; if (key == kbd::K_COMMA) e.ch = ','; if (key == kbd::K_SLASH) e.ch = '/';
            academy::key(e);
        } else if (!s.compare(0, 2, "a:") || !s.compare(0, 2, "c:")) {
            e.key = (uint8_t)key_of(s[2]);
            if (s[0] == 'a') e.alt = true; else e.ctrl = true;
            academy::key(e);
        } else if (!s.compare(0, 5, "shot:")) shot(s.substr(5));
        else if (s == "mem") { printf("heap now %zu KB, peak %zu KB\n", g_cur / 1024, g_peak / 1024); g_peak = g_cur; }
        else if (!s.compare(0, 4, "tap:")) { int x, y; sscanf(s.c_str() + 4, "%d,%d", &x, &y); academy::touch(1, x, y); s_ms += 80; academy::touch(0, x, y); }
        else if (!s.compare(0, 5, "wait:")) { int w = atoi(s.c_str() + 5); for (int k = 0; k < w / 20; k++) { s_ms += 20; academy::tick(); } }
        for (int k = 0; k < 15; k++) { s_ms += 30; academy::tick(); plat::cyd_ask(); }
    }
}
