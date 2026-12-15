// TinyDeck Notes on the PC: draws a scene on both screens (Cardputer 2x on the left, CYD 1.5x on the
// right) to out/<scene>.ppm, and checks the CYD drawn in 24-row bands, as the chip does, against the
// whole frame (anything different would show as seams).
//   ./build.sh && ./build/preview <list|list2|note|edit|editlist|empty|confirm|nosd|long|press>
//   list, list2, empty, press: the CYD's list page; note, confirm, long: a note open on it
#include "notes_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using namespace nview;

static const uint32_t NOW = 1795437120 + 3600 * 14;   // a Sunday afternoon

static const char *GROCERIES = "Groceries\n[ ] Oat milk\n[x] Coffee beans, the dark roast from the market\n[ ] Lemons\n[ ] Basil\n[x] Bread\n\nFor Sunday\n- Pasta\n- Parmesan";
static const char *IDEAS =
    "Desk lamp ideas\n# Light\nWarm white strip under the shelf, dimmable from the deck.\n\n# Case\n- Walnut front\n- Brass screws\n- Felt feet\n\nAsk about the leftover oak at the workshop on Thursday.";

static std::vector<cp::Row> rows()
{
    std::vector<cp::Row> r(6);
    auto set = [](cp::Row &w, const char *t, const char *s, uint32_t m, int pin) { snprintf(w.title, 64, "%s", t); snprintf(w.snip, 64, "%s", s); w.mtime = m; w.pinned = pin; };
    set(r[0], "Groceries", "Oat milk", NOW - 1800, 1);
    set(r[1], "Desk lamp ideas", "Light", NOW - 86400 - 3000, 0);
    set(r[2], "Call the landlord about the heating", "Tuesday after 5", NOW - 3 * 86400, 0);
    set(r[3], "Books", "The Overstory", NOW - 20 * 86400, 0);
    set(r[4], "Wi-Fi for guests", "Network: Home-5G", NOW - 400 * 86400, 0);
    set(r[5], "", "", 0, 0);
    return r;
}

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
    const char *scene = argc > 1 ? argv[1] : "list";
    std::string s = scene;
    lgfx::LGFX_Sprite cpS, cydS, band;
    cpS.setColorDepth(16); cpS.createSprite(240, 135);
    cydS.setColorDepth(16); cydS.createSprite(320, 240);
    band.setColorDepth(16); band.createSprite(320, 24);
    Gfx gc{&cpS, 0};

    auto R = rows();
    const char *text = GROCERIES;
    NState st = {};
    st.now = NOW;
    st.battery = 64;
    st.mtime = NOW - 1800;
    st.flags = NS_SAVED | NS_PINNED;
    st.count = (uint16_t)R.size();
    st.index = 1;
    bool have = true;
    float hints = 0;
    uint8_t page = cyd::P_NOTE;
    int pressed = cyd::C_NONE, pressed_row = -1;
    if (s == "list" || s == "list2" || s == "note" || s == "press") {
        int sel = s == "list2" ? 3 : 1;
        cp::draw_list(gc, R.data(), (int)R.size(), sel, s == "list2" ? 1 : 0, NOW, 64, false);
        if (sel == 3) text = R[2].title, st.flags = NS_SAVED, st.mtime = R[2].mtime;
        hints = s == "note" ? 1 : 0;
        st.mode = NM_LIST;
        st.index = (uint16_t)sel;
        if (s != "note") page = cyd::P_LIST;
        if (s == "press") pressed_row = 3, pressed = cyd::C_NONE;
    } else if (s == "edit" || s == "editlist") {
        text = s == "edit" ? IDEAS : GROCERIES;
        int n = (int)strlen(text);
        static ntext::VLine l[200];
        int h;
        int nl = ntext::layout(text, n, cp::style(), l, 200, &h);
        int cur = s == "edit" ? 120 : 40;
        int cl = ntext::line_of(l, nl, cur);
        int scroll = l[cl].y > 3 * 19 ? l[cl].y - 3 * 19 : 0;
        cp::draw_edit(gc, text, n, l, nl, scroll, cur, true, s == "edit" ? "Desk lamp ideas" : "Groceries", s == "edit", NOW, 64, false);
        st.mode = NM_EDIT;
        st.cursor = (uint16_t)cur;
        st.flags = NS_SAVED;
        page = cyd::P_EDIT;
    } else if (s == "empty") {
        cp::draw_list(gc, nullptr, 0, 0, 0, NOW, 64, false);
        have = false;
        st.mode = NM_LIST;
        st.count = 0;
        st.index = 0;
        page = cyd::P_LIST;
        R.clear();
    } else if (s == "confirm") {
        cp::draw_list(gc, R.data(), (int)R.size(), 2, 0, NOW, 64, false);
        cp::draw_confirm(gc, "Desk lamp ideas");
        text = IDEAS;
        st.mode = NM_CONFIRM;
    } else if (s == "nosd") {
        cp::draw_nosd(gc, NOW, 64, false);
        st.mode = NM_NOSD;
    } else if (s == "long") {
        cp::draw_list(gc, R.data(), (int)R.size(), 2, 0, NOW, 18, false);
        text = IDEAS;
        st.mode = NM_LIST;
        st.battery = 18;
    } else {
        fprintf(stderr, "unknown scene %s\n", scene);
        return 1;
    }

    // the CYD's view of it
    static ntext::VLine lines[400];
    int n = (int)strlen(text), h = 0, te = 0;
    int nl = ntext::layout(text, n, cyd::style(), lines, 400, &h, &te);
    st.words = (uint16_t)ntext::words(text, n);
    cyd::View v;
    v.text = text; v.n = n; v.lines = lines; v.nl = nl; v.content_h = h; v.title_end = te;
    v.st = st; v.cursor_on = true; v.hints = hints; v.have = have;
    v.scroll = s == "long" ? (float)cyd::max_scroll(v) : 0;
    // the list the Cardputer sends
    static cyd::ListRow lrows[cyd::MAX_ROWS];
    for (size_t i = 0; i < R.size(); i++) {
        snprintf(lrows[i].title, sizeof lrows[i].title, "%s", R[i].title);
        snprintf(lrows[i].snip, sizeof lrows[i].snip, "%s", R[i].snip);
        lrows[i].mtime = R[i].mtime;
        lrows[i].pinned = R[i].pinned;
    }
    v.page = page; v.rows = lrows; v.nrows = (int)R.size();
    v.pressed = pressed; v.pressed_row = pressed_row;
    v.lscroll = s == "list2" ? (float)cyd::list_max_scroll(v) : 0;
    Gfx gy{&cydS, 0};
    cyd::draw(gy, v);
    // the same in bands
    int diff = 0, dx0 = 320, dy0 = 240, dx1 = -1, dy1 = -1;
    for (int by = 0; by < 240; by += 24) {
        band.fillScreen(0);
        Gfx gb{&band, by};
        cyd::draw(gb, v);
        for (int y = 0; y < 24; y++)
            for (int x = 0; x < 320; x++)
                if (band.readPixel(x, y) != cydS.readPixel(x, by + y)) {
                    diff++;
                    if (x < dx0) dx0 = x;
                    if (x > dx1) dx1 = x;
                    if (by + y < dy0) dy0 = by + y;
                    if (by + y > dy1) dy1 = by + y;
                }
    }
    if (diff) printf("  seam pixels within x %d..%d, y %d..%d\n", dx0, dx1, dy0, dy1);
    char path[96];
    snprintf(path, sizeof path, "out/%s.ppm", scene);
    save(path, cpS, cydS);
    printf("%s%s\n", path, diff ? "" : "  (bands match)");
    if (diff) printf("  %d pixels differ between bands and the whole frame\n", diff);
}
