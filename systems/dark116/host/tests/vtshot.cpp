// vtshot FONT ROWS COLS out.ppm < terminal-bytes : render what a terminal would show
#include "vtdraw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
int main(int argc, char **argv)
{
    const TermFont *f = &f4x8;
    if (argc > 1) { if (!strcmp(argv[1], "5x8")) f = &f5x8; else if (!strcmp(argv[1], "6x10")) f = &f6x10; else if (!strcmp(argv[1], "4x6")) f = &f4x6; else if (!strcmp(argv[1], "6x13")) f = &f6x13; }
    int rows = argc > 2 ? atoi(argv[2]) : 30, cols = argc > 3 ? atoi(argv[3]) : 80;
    static vt::Term t;
    t.init(rows, cols);
    std::vector<char> in;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof b, stdin)) > 0) in.insert(in.end(), b, b + n);
    t.feed(in.data(), in.size());
    vt::Palette pal;
    pal.swap_bytes = false;
    pal.init();
    int W = cols * f->w, H = rows * f->h;
    std::vector<uint16_t> px(W * H);
    for (int r = 0; r < rows; r++) vt::draw_row(t, r, *f, pal, px.data() + r * f->h * W, W, 0, cols, r == t.y && t.cursor_on ? t.x : -1, true);
    FILE *o = fopen(argc > 4 ? argv[4] : "shot.ppm", "wb");
    fprintf(o, "P6 %d %d 255\n", W, H);
    for (uint16_t v : px) { unsigned char c[3] = {(unsigned char)((v >> 11) << 3), (unsigned char)(((v >> 5) & 63) << 2), (unsigned char)((v & 31) << 3)}; fwrite(c, 1, 3, o); }
    fclose(o);
}
