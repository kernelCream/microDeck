// PC test: runs a Lua program through the TinyDeck's bindings for some frames; draws what it sent to
// the CYD (through the CYD's renderer) and the Cardputer's screen.  runlua FILE [frames] [out-prefix]
#include "luart.h"
#include "view.h"
#include "gfx.h"
#include "code.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fstream>
#include <sstream>
#include <vector>
extern int g_frame_limit;
namespace luart { void run_now(const std::string &src, const std::string &name); }
static VModel M;
static uint8_t canvas[CD_W * CD_H];
static int s_flips;
static void out(const char *s, int n, int kind) { printf("%s%.*s", kind == 1 ? "[err] " : "", n, s); }
static void gx(const uint8_t *p, int n) { bool f = false; vm_apply(M, CD_GFX, p, n, &f); if (f) s_flips++; }
static void canvas_on(bool) {}
static void lcd_on(bool) {}
static void lcd_flip() {}
static bool rd(const std::string &n, std::string &o) { std::ifstream f("../../examples/" + n); if (!f) return false; std::stringstream s; s << f.rdbuf(); o = s.str(); return true; }
int main(int argc, char **argv)
{
    std::ifstream in(argv[1]);
    std::stringstream ss;
    ss << in.rdbuf();
    if (argc > 2) g_frame_limit = atoi(argv[2]);
    vm_init(M, canvas);
    M.st.mode = MODE_CANVAS;
    gfx::init();
    gfx::clear(0);
    luart::Host h = {out, gx, canvas_on, lcd_on, lcd_flip, rd};
    luart::init(h);
    const char *nm = strrchr(argv[1], '/');
    luart::run_now(ss.str(), nm ? nm + 1 : argv[1]);
    luart::Result r;
    if (luart::take_result(&r)) printf("result: %s %s:%d %s\n%s\n", r.error ? "ERROR" : "ok", r.file.c_str(), r.line, r.msg.c_str(), r.trace.c_str());
    printf("frames shown on the CYD: %d\n", s_flips);
    std::string pre = argc > 3 ? argv[3] : "run";
    std::vector<uint16_t> img(CD_W * CD_H);
    for (int y = 0; y < CD_H; y += 16) vm_band(M, img.data() + y * CD_W, y, y + 16, false, 0);
    FILE *fp = fopen((pre + "_cyd.ppm").c_str(), "wb");
    fprintf(fp, "P6 %d %d 255\n", CD_W, CD_H);
    for (uint16_t c : img) { uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, fp); }
    fclose(fp);
    fp = fopen((pre + "_cp.ppm").c_str(), "wb");
    fprintf(fp, "P6 %d %d 255\n", gfx::W, gfx::H);
    for (int i = 0; i < gfx::W * gfx::H; i++) { uint16_t c = gfx::fb[i]; uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, fp); }
    fclose(fp);
    return r.error ? 1 : 0;
}
