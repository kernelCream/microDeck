// The CYD's picture on the PC: shot OUT.ppm [web|print] [zoom] [scroll] [marks]
#include "doc.h"
#include "layout.h"
#include "view.h"
#include "render.h"
#include "wr.h"
#include "sample.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

static std::vector<uint8_t> slurp(const std::string &p)
{
    std::vector<uint8_t> v;
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) { fprintf(stderr, "no %s\n", p.c_str()); return v; }
    fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    fread(v.data(), 1, v.size(), f); fclose(f);
    return v;
}
static std::vector<uint8_t> F[12];
void load_fonts(const char *dir)
{
    const char *fam[3] = {"serif", "sans", "mono"};
    const uint8_t *p[12];
    for (int i = 0; i < 12; i++) { F[i] = slurp(std::string(dir) + "/" + fam[i / 4] + std::to_string(i % 4) + ".ttf"); p[i] = F[i].data(); }
    rnd::init(p, 1 << 20);
}
void write_cyd(const char *out, const std::vector<uint8_t> &list, uint16_t bg, const View &v, bool cursor)
{
    rnd::set_list(list.data(), (int)list.size(), bg);
    rnd::set_cursor(v.cur_x, v.cur_y, 1, v.cur_h, 0, cursor);
    static uint16_t px[WR_W * WR_H];
    for (int y = 0; y < WR_H; y += 16) rnd::band(px + y * WR_W, y, y + 16);
    FILE *f = fopen(out, "wb");
    fprintf(f, "P6\n%d %d\n255\n", WR_W, WR_H);
    for (int i = 0; i < WR_W * WR_H; i++) {
        uint16_t c = px[i];
        uint8_t r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
        fputc(r | r >> 5, f); fputc(g | g >> 6, f); fputc(b | b >> 5, f);
    }
    fclose(f);
}
static bool spell_test(const char *w, int n) { return (n == 3 && !strncmp(w, "Teh", 3)) || (n == 10 && !strncmp(w, "misspeled", 9)); }
#ifndef NO_MAIN
int main(int argc, char **argv)
{
    load_fonts(FONTDIR);
    Doc d;
    sample_doc(d);
    View v;
    v.web = argc > 2 ? !strcmp(argv[2], "web") : true;
    if (argc > 3) { int z = atoi(argv[3]); if (z > 0) { v.zoom = z; v.fit = 0; } else v.fit = (uint8_t)-z; }
    if (argc > 4) v.sy = (float)atof(argv[4]);
    if (argc > 5) v.marks = atoi(argv[5]) != 0;
    d.anchor = Pos{4, 4};
    Extras ex;
    ex.misspelled = spell_test;
    std::vector<uint8_t> list;
    view_build(d, v, list, ex);
    printf("%zu bytes, %d pages, %zu lines on screen, cursor %d,%d h%d\n", list.size(), d.F.pages, v.vis.size(), v.cur_x, v.cur_y, v.cur_h);
    write_cyd(argc > 1 ? argv[1] : "out.ppm", list, rgb565(v.web ? C_PAGE : C_APPBG), v, true);
}
#endif
