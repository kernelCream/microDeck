// TinyDeck Maps on the PC: both screens of a scene, from a real pack: the Cardputer (2x, left) and the
// CYD (2x, right), to out/<scene>.ppm. Also checks the Cardputer drawn in 24-row bands against the
// whole frame (a difference would show as seams on the chip).
//   ./build.sh && ./build/preview <pack dir> <map|search|cities|empty|nosd|night>
#include "cpui.h"
#include "mapui.h"
#include "hike.h"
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
    // trails: the ones near the view (argv[3]: part of the one to pick's name)
    bool tlist = scene == "tlist" || scene == "camps" || scene == "tpage2";
    bool tscene = tlist || scene == "trails" || scene == "camps" || scene == "tcard" || scene == "tcardx" ||
                  scene == "camp" || scene == "hike" || scene == "stats" || scene == "done" || scene == "offtrail";
    mtrails::File tf;
    static uint32_t pts[mtrails::MAX_PTS * 2];
    int npts = 0;
    static mapui::TrailCard tc;
    static mapui::List tl;
    static hike::Track track;
    static hike::Hike hk;
    MlHike mh = {};
    if (tscene && tf.open(argv[1])) {
        bool camps = scene == "camps" || scene == "camp";
        static uint32_t ids[240];
        static float dm[240];
        int n = tf.nearest(v.cx, v.cy, camps, ids, dm, 240), pick = 0;
        int first = scene == "tpage2" && n > mapui::T_PAGE ? mapui::T_PAGE : 0, end = n < first + mapui::T_PAGE ? n : first + mapui::T_PAGE;
        tl.kind = LK_TRAILS, tl.flags = LF_BACK | (camps ? LF_CAMPS : 0) | (end < n ? LF_MORE : 0);
        tl.first = (uint8_t)first, tl.n = (uint8_t)(end - first), tl.sel = (uint8_t)(first + 1);
        snprintf(tl.header, sizeof tl.header, n > mapui::T_PAGE ? "near the map \x95 %d-%d" : "near the map", first + 1, end);
        printf("%d %s near here\n", n, camps ? "camps" : "trails");
        for (int i = 0; i < n; i++) {
            mtrails::Info in;
            if (!tf.info(ids[i], in)) continue;
            if (argc > 3 && !pick && strstr(in.name, argv[3])) pick = i;
            if (i < first || i >= end) continue;
            snprintf(tl.name[i - first], sizeof tl.name[i - first], "%s", in.name);
            mapui::row_detail(tl.detail[i - first], sizeof tl.detail[i - first], in, dm[i], pk.hdr.units);
        }
        mtrails::Info in;
        if (n && tf.info(ids[pick], in, pts, mtrails::MAX_PTS, &npts)) {
            static uint8_t m[ML_MAX];
            int k = hike::trail_to_link(m, sizeof m, in, dm[pick], TS_FIT);
            mapui::trail_unpack(tc, m, k);
            tc.expanded = scene == "tcardx";
            printf("trail %u: %s, %d points, %u m\n", in.id, in.name, npts, in.e.len_m);
            if (scene != "trails" && !tlist)
                mapui::fit_track(pts, npts, 320, 240, scene == "tcard" || scene == "camp" ? 0 : 62, scene == "tcard" || scene == "camp" ? mapui::CARD_Y : 240, &v.cx, &v.cy, &v.z);
        }
        if (scene == "hike" || scene == "stats" || scene == "done" || scene == "offtrail") {   // a walk most of the way along it
            track.n = npts;
            memcpy(track.pt, pts, npts * 8);
            track.measure();
            hk.begin(in.id, track, 4.0f, true, 0);
            float stop = scene == "done" ? track.total + 1 : track.total * 0.46f;
            uint32_t t = 0;
            for (float d = 0; d < stop; d += 1.3f, t += 1000) {
                int i = 0;
                while (i + 2 < track.n && track.cum[i + 1] < d) i++;
                float l = track.cum[i + 1] - track.cum[i], u = l > 0 ? (d - track.cum[i]) / l : 0;
                u = u > 1 ? 1 : u;
                double x = track.pt[i * 2] + u * ((double)track.pt[i * 2 + 2] - track.pt[i * 2]);
                double y = track.pt[i * 2 + 1] + u * ((double)track.pt[i * 2 + 3] - track.pt[i * 2 + 1]);
                if (scene == "offtrail" && d > stop - 120) y -= 90 / track.m;   // wandered off
                hk.fix(t, (uint32_t)x, (uint32_t)y, 5, 4.7f, true, 290 + 25 * sinf(d / 300));
            }
            hk.to_link(mh, in.name, in.e.flags & mtrails::TF_LOOP, 14 * 3600 + 7 * 60);
            printf("hike: %.0f of %.0f m, walked %.0f m, %u s, up %.0f m, state %d\n", hk.along, hk.total(), hk.walked, mh.elapsed_s, hk.up, mh.state);
            if (scene != "done") v.cx = track.pt[hk.seg * 2], v.cy = track.pt[hk.seg * 2 + 1], v.z = 15.5f;
        }
    }
    static Renderer cyd;
    cyd.night = night;
    static uint8_t cfb[320 * 240];
    cyd.render(cfb, 320, 240, v, pk, src);
    char street[48], hood[48];
    cyd.nearest(src, pk, 160, 120, 36, street, sizeof street, hood, sizeof hood);
    bool pin = scene == "search";
    if (pin) mrender::pin(cyd.fr, 160, 120);
    attribution(cyd.fr);
    if (tscene) {
        bool hiking = mh.state == HK_ON;
        if (scene == "tcard" || scene == "hike" || scene == "offtrail" || scene == "tcardx") mapui::draw_track(cyd.fr, cyd, pts, npts, hiking, mh.seg, mh.frac / 255.0f);
        if (scene == "hike" || scene == "offtrail") {
            float mx, my;
            cyd.to_screen(v.cx, v.cy, &mx, &my);
            raster::disc(cyd.fr, mx, my, 8.6f, mstyle::C_ME_EDGE), raster::disc(cyd.fr, mx, my, 6.4f, mstyle::C_ME);
        }
        if (!tlist && scene != "stats" && scene != "done" && !tc.expanded)
            mapui::draw_controls(cyd.fr, night, false, -1, true, hiking, hiking);
        if (scene == "trails") printf("%d markers on the map\n", cyd.nmarks);
        if (tlist) mapui::draw_list(cyd.fr, tl, scene == "tpage2" ? 0 : mapui::list_max_scroll(tl, 240), scene == "tpage2" ? -7 : 1);
        if (scene == "tcard" || scene == "tcardx" || scene == "camp") mapui::draw_trail_card(cyd.fr, tc, pk.hdr.units, HK_OFF, 0, -1);
        if (scene == "hike" || scene == "offtrail") mapui::draw_hud(cyd.fr, mh, pk.hdr.units, false);
        if (scene == "stats" || scene == "done") mapui::draw_stats(cyd.fr, mh, pk.hdr.units, -1, false);
    }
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
    static mtrails::Info tinfo;
    if (tscene) {
        st.tname = tl.name, st.tdetail = tl.detail, st.ntrails = tl.first + tl.n, st.tfirst = tl.first, st.tsel = tl.sel, st.camps = tl.flags & LF_CAMPS;
        st.hike = &mh;
        if (tlist) st.mode = cpui::TRAILS;
        if (scene == "tcard" || scene == "tcardx" || scene == "camp") {
            st.mode = cpui::TRAIL;
            tf.info(tc.t.id, tinfo);
            st.trail = &tinfo, st.trail_away = tc.t.away_m;
        }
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
