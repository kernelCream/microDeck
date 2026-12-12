// PC test: what the CYD shows for a file, through the same messages the Cardputer sends.
//   shot FILE LINE COL [overlay: none|complete|palette|find|message] [out.ppm]
#include "editor.h"
#include "view.h"
#include "view_build.h"
#include "fuzzy.h"
#include <stdio.h>
#include <stdlib.h>
#include <fstream>
#include <sstream>
#include <vector>

static VModel M;
static void feed(uint8_t type, const uint8_t *p, int n) { bool f; vm_apply(M, type, p, n, &f); }
static void str(std::vector<uint8_t> &v, const char *s) { int n = (int)strlen(s); v.push_back((uint8_t)n); v.insert(v.end(), s, s + n); }

int main(int argc, char **argv)
{
    std::ifstream in(argv[1]);
    std::stringstream ss;
    ss << in.rdbuf();
    Buffer b;
    const char *nm = strrchr(argv[1], '/');
    b.name = nm ? nm + 1 : argv[1];
    b.lang = strstr(argv[1], ".lua") ? LANG_LUA : strstr(argv[1], ".md") ? LANG_MD : LANG_TEXT;
    b.set_text(ss.str());
    b.cur = b.anc = Pos(atoi(argv[2]), atoi(argv[3]));
    b.clamp(b.cur);
    b.anc = b.cur;
    const char *ov = argc > 4 ? argv[4] : "none";
    if (!strcmp(ov, "select")) { b.anc = Pos(b.cur.line, 2); b.cur = Pos(b.cur.line + 2, 10); b.sel = true; }
    if (!strcmp(ov, "error")) { b.err_line = b.cur.line; b.err_c0 = 2; b.err_c1 = 9; }
    b.scroll_to_cursor(CD_ROWS, CD_COLS);
    static uint8_t canvas[CD_W * CD_H];
    vm_init(M, canvas);
    Buffer b2; b2.name = "README.md"; b2.dirty = true;
    Buffer b3; b3.name = "notes.txt";
    Buffer *tabs[3] = {&b, &b2, &b3};
    ViewOpts o = {true, !strcmp(ov, "find") ? "ball" : nullptr, false, false};
    uint8_t buf[2048];
    int n = vb_state(&b, tabs, 3, 0, MODE_EDIT, o, 0, 0, 1, buf);
    feed(CD_STATE, buf, n);
    for (int r = 0; r < CD_ROWS; r++) { n = vb_row(b, r, o, buf); feed(CD_ROW, buf, n); }
    n = vb_mini(b, buf);
    feed(CD_MINI, buf, n);
    std::vector<uint8_t> v;
    CdOvl h = {};
    if (!strcmp(ov, "complete")) {
        const char *items[][3] = {{"scr.rectf", "scr.rectf(x, y, w, h, c)", "1"}, {"scr.rect", "", "1"}, {"scr.circf", "", "1"}, {"string.rep", "", "1"}, {"rnd", "", "1"}};
        h.kind = OV_COMPLETE; h.nitems = 5; h.sel = 0; h.total = 5;
        h.anchor_row = (uint8_t)(b.cur.line - b.top); h.anchor_col = (uint8_t)(b.cur.col - b.hs);
        v.assign((uint8_t *)&h, (uint8_t *)&h + sizeof h);
        str(v, "sc"); str(v, "scr.rectf(x, y, w, h, c)  filled rectangle on the CYD");
        for (auto &it : items) { uint32_t bits; fuzzy_score("rf", it[0], &bits); v.push_back(IK_FUNC); for (int k = 0; k < 4; k++) v.push_back((uint8_t)(bits >> (8 * k))); str(v, it[0]); str(v, ""); }
    } else if (!strcmp(ov, "palette")) {
        const char *items[][2] = {{"Run: Start", "Ctrl+R"}, {"File: Save", "Ctrl+S"}, {"View: Toggle Terminal", "Ctrl+`"}, {"Toggle Line Comment", "Ctrl+/"}, {"Go to Line...", "Ctrl+G"}};
        h.kind = OV_PALETTE; h.nitems = 5; h.sel = 0; h.total = 24; h.caret = 3;
        v.assign((uint8_t *)&h, (uint8_t *)&h + sizeof h);
        str(v, ">ru"); str(v, "");
        for (auto &it : items) { uint32_t bits; fuzzy_score("ru", it[0], &bits); v.push_back(IK_COMMAND); for (int k = 0; k < 4; k++) v.push_back((uint8_t)(bits >> (8 * k))); str(v, it[0]); str(v, it[1]); }
    } else if (!strcmp(ov, "find")) {
        h.kind = OV_FIND; h.nitems = 1; h.total = 7; h.caret = 4;
        v.assign((uint8_t *)&h, (uint8_t *)&h + sizeof h);
        str(v, "ball"); str(v, "");
        v.push_back(0); for (int k = 0; k < 4; k++) v.push_back(0); str(v, "2 of 7"); str(v, "");
    } else if (!strcmp(ov, "message")) {
        h.kind = OV_MESSAGE; h.nitems = 2; h.anchor_row = 2;
        v.assign((uint8_t *)&h, (uint8_t *)&h + sizeof h);
        str(v, ""); str(v, "bounce.lua:24: attempt to index a nil value");
        const char *ls[] = {"in function '_update'", "stopped: Ctrl+R to run again"};
        for (auto &l : ls) { v.push_back(0); for (int k = 0; k < 4; k++) v.push_back(0); str(v, l); str(v, ""); }
    }
    else if (!strcmp(ov, "confirm")) {
        h.kind = OV_CONFIRM; h.nitems = 3; h.sel = 0;
        v.assign((uint8_t *)&h, (uint8_t *)&h + sizeof h);
        str(v, "Your changes will be lost if you don't save them."); str(v, "Save changes to bounce.lua?");
        const char *bs[] = {"Save", "Don't Save", "Cancel"};
        for (auto &l : bs) { v.push_back(0); for (int k = 0; k < 4; k++) v.push_back(0); str(v, l); str(v, ""); }
    } else if (!strcmp(ov, "welcome") || !strcmp(ov, "running") || !strcmp(ov, "canvas")) {
        uint8_t sb[2048];
        if (!strcmp(ov, "welcome")) { int k = vb_state(nullptr, tabs, 0, 0, MODE_WELCOME, o, 0, 0, 1, sb); feed(CD_STATE, sb, k); }
        else {
            int k = vb_state(&b, tabs, 3, 0, !strcmp(ov, "canvas") ? MODE_CANVAS : MODE_EDIT, o, 0, 0, 1, sb);
            ((CdState *)sb)->running = 1;
            feed(CD_STATE, sb, k);
            if (!strcmp(ov, "canvas")) for (int i = 0; i < CD_W * CD_H; i++) canvas[i] = (uint8_t)(((i % CD_W) / 20 + (i / CD_W) / 20) & 15);
        }
    }
    if (!v.empty()) feed(CD_OVL, v.data(), (int)v.size());
    std::vector<uint16_t> img(CD_W * CD_H);
    for (int y = 0; y < CD_H; y += 16) vm_band(M, img.data() + y * CD_W, y, y + 16, false, 0);
    FILE *fp = fopen(argc > 5 ? argv[5] : "out.ppm", "wb");
    fprintf(fp, "P6 %d %d 255\n", CD_W, CD_H);
    for (uint16_t c : img) { uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, fp); }
    fclose(fp);
}
