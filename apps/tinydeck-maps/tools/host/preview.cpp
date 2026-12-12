// TinyDeck Maps on the PC: both screens of a scene, from a real pack: the Cardputer (2x, left) and the
// CYD (2x, right), to out/<scene>.ppm. Also checks the Cardputer drawn in 24-row bands against the
// whole frame (a difference would show as seams on the chip).
//   ./build.sh && ./build/preview <pack dir> <map|search|cities|empty|nosd|night>
#include "cpui.h"
#include "mapui.h"
#include "tilecache.h"
#include "../../cardputer/main/pack.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>

using namespace mrender;

static void merc(double lat, double lon, double *x, double *y)
{
    *x = (lon + 180) / 360 * 4294967296.0;
    double s = sin(lat * 3.14159265358979 / 180);
    *y = (0.5 - log((1 + s) / (1 - s)) / (4 * 3.14159265358979)) * 4294967296.0;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: preview <pack dir> <scene>\n"); return 1; }
    std::string scene = argv[2];
    pack::SdSource src;
    if (!src.rd.open(argv[1])) { fprintf(stderr, "can't open %s\n", argv[1]); return 1; }
    src.cache.budget = 4 << 20;
    const Pack &pk = src.rd.pk;
    bool night = scene == "night" || scene == "touchnight";
    // the CYD
    View v;
    merc(33.7845, -84.3730, &v.cx, &v.cy);   // Piedmont Park
    v.z = 15.5f;
    if (scene == "map" || scene == "night") merc(33.7700, -84.3870, &v.cx, &v.cy);
    static Renderer cyd;
    cyd.night = night;
    static uint8_t cfb[320 * 240];
    cyd.render(cfb, 320, 240, v, pk, src);
    char street[48], hood[48];
    cyd.nearest(src, pk, 160, 120, 36, street, sizeof street, hood, sizeof hood);
    bool pin = scene == "search";
    if (pin) mrender::pin(cyd.fr, 160, 120);
    attribution(cyd.fr);
    // the touch controls and lists (the CYD-S3)
    if (scene == "touch" || scene == "touchnight" || scene == "tcities" || scene == "tsearch") {
        mrender::pin(cyd.fr, 200, 150);
        mapui::draw_controls(cyd.fr, night, true, scene == "touch" ? mapui::B_ZIN : -1);
        mapui::List l;
        if (scene == "tcities") {
            l.kind = LK_CITIES, l.n = 3, l.sel = 0, l.flags = LF_BACK;
            const char *n[3] = {"Atlanta", "Savannah", "Toronto"}, *d[3] = {"Georgia, 9 MB", "Georgia, 2 MB", "Ontario, 15 MB"};
            for (int i = 0; i < 3; i++) snprintf(l.name[i], 44, "%s", n[i]), snprintf(l.detail[i], 40, "%s", d[i]);
        }
        if (scene == "tsearch") {
            msearch::Search se2;
            static msearch::Result r2[12];
            int nr = se2.run(argv[1], "piedmont", v.cx, v.cy, r2, 12);
            l.kind = LK_SEARCH, l.sel = 0, l.n = (uint8_t)(nr > 8 ? 8 : nr);
            snprintf(l.header, sizeof l.header, "piedmont");
            for (int i = 0; i < l.n; i++) snprintf(l.name[i], 44, "%s", r2[i].name), snprintf(l.detail[i], 40, "%s", r2[i].detail);
        }
        mapui::draw_list(cyd.fr, l, 0, -1);
    }
    // the Cardputer's overview
    static Renderer mini;
    mini.night = true;
    mini.label_scale = 0.25f;
    static uint8_t mfb[240 * cpui::MH];
    float mz = v.z - 3;
    View mv = {v.cx, v.cy, mz};
    mini.render(mfb, 240, cpui::MH, mv, pk, src);
    uint16_t pal[256], mpal[256];
    mstyle::palette(pal, true);
    for (int i = 0; i < 256; i++) {
        uint16_t c = pal[i];
        int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
        int y = (r * 77 + g * 150 + b * 29) >> 8;
        y = 12 + y * 9 / 10;
        c = th::c565(y, y, y);
        mpal[i] = (uint16_t)((c >> 8) | (c << 8));
    }
    cpui::State st;
    st.city = "Atlanta";
    st.clock = 14 * 3600 + 7 * 60;
    st.battery = 72;
    st.imperial = pk.hdr.units;
    st.mfb = mfb, st.mpal = mpal;
    st.mini_cx = v.cx, st.mini_cy = v.cy, st.mini_z = mz;
    st.have_view = true;
    st.vx = v.cx, st.vy = v.cy, st.vz = v.z;
    st.street = street, st.hood = hood;
    msearch::Search se;
    static msearch::Result res[12];
    std::vector<cpui::CityRow> rows = {{"Atlanta", "Georgia", 9200000}, {"Savannah", "Georgia", 2100000}, {"Toronto", "Ontario", 14800000}};
    if (scene == "search") {
        st.mode = cpui::SEARCH;
        st.query = "piedmont";
        st.caret = true;
        st.nres = se.run(argv[1], st.query, v.cx, v.cy, res, 12);
        st.res = res;
        st.rsel = 0;
    } else if (scene == "cities") {
        st.mode = cpui::CITIES;
        st.cities = rows.data(), st.ncities = (int)rows.size(), st.csel = 0;
    } else if (scene == "empty") {
        st.mode = cpui::CITIES;
    } else if (scene == "nosd") {
        st.mode = cpui::NOSD;
    } else if (scene == "hints") {
        st.hints = true;
    }
    lgfx::LGFX_Sprite cp, band;
    cp.setColorDepth(16); cp.createSprite(240, 135);
    band.setColorDepth(16); band.createSprite(240, 24);
    cp.fillScreen(0);
    Gfx g{&cp, 0};
    cpui::draw(g, st);
    int diff = 0;
    for (int by = 0; by < 135; by += 24) {
        band.fillScreen(0);
        Gfx gb{&band, by};
        cpui::draw(gb, st);
        for (int y = 0; y < 24 && by + y < 135; y++)
            for (int x = 0; x < 240; x++) diff += band.readPixel(x, y) != cp.readPixel(x, by + y);
    }
    // the picture
    uint16_t cpal[256];
    mstyle::palette(cpal, night);
    const int W = 480 + 24 + 640, H = 480;
    std::vector<uint8_t> img(W * H * 3, 24);
    for (int y = 0; y < 270; y++)
        for (int x = 0; x < 480; x++) {
            uint16_t c = (uint16_t)cp.readPixel(x / 2, y / 2);
            uint8_t *p = &img[((y + 105) * W + x) * 3];
            p[0] = (uint8_t)((c >> 11) << 3), p[1] = (uint8_t)(((c >> 5) & 63) << 2), p[2] = (uint8_t)((c & 31) << 3);
        }
    for (int y = 0; y < 480; y++)
        for (int x = 0; x < 640; x++) {
            uint16_t c = cpal[cfb[(y / 2) * 320 + x / 2]];
            uint8_t *p = &img[(y * W + 504 + x) * 3];
            p[0] = (uint8_t)((c >> 11) << 3), p[1] = (uint8_t)(((c >> 5) & 63) << 2), p[2] = (uint8_t)((c & 31) << 3);
        }
    char path[96];
    snprintf(path, sizeof path, "out/%s.ppm", scene.c_str());
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img.data(), 1, img.size(), f);
    fclose(f);
    printf("%s%s\n", path, diff ? "" : "  (bands match)");
    if (diff) printf("  %d pixels differ between bands and the whole frame\n", diff);
}
