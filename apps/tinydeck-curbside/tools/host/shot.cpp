// CURBSIDE, the CYD on the PC: a level, at some moment, to an image; drawn in 20-row bands like the
// CYD and again in 24-row ones (the two must match: nothing may depend on where a band starts).
//   shot <level 1..20> [car 0..3] [menu|drive|parked|crash|<0..1 along the solver's path>]  -> out/<level>_<what>.ppm
//   shot sheet [what]   every level, a contact sheet -> out/sheet_<what>.ppm
#include "scene.h"
#include "pack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <chrono>
using namespace cb;

static uint16_t fb[scene::W * scene::H], fb2[scene::W * scene::H];
static uint8_t scratch[9600];

static void save(const char *path, const uint16_t *px, int W, int H)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = (uint16_t)(px[i] << 8 | px[i] >> 8);
        uint8_t p[3] = {(uint8_t)((c >> 11) << 3 | (c >> 13)), (uint8_t)(((c >> 5) & 63) << 2 | ((c >> 9) & 3)), (uint8_t)((c & 31) << 3 | ((c >> 2) & 7))};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}


struct P3 { float x, y, a; int d; };
static std::vector<P3> load_path(int lv, int car)
{
    std::vector<P3> v;
    char path[64];
    snprintf(path, sizeof path, "out/path_%d_%d.txt", lv, car);
    FILE *f = fopen(path, "r");
    if (!f) return v;
    P3 p;
    while (fscanf(f, "%f %f %f %d", &p.x, &p.y, &p.a, &p.d) == 4) v.push_back(p);
    fclose(f);
    return v;
}

static double render(Game &g, const char *what, uint16_t *out, int band)
{
    static uint8_t pkt[PK_MAXPAY];
    uint8_t extra = !strcmp(what, "title") ? PF_TITLE : 0;
    pack_state(g, extra, 2, 0, pkt);
    const PkState &st = *(const PkState *)pkt;
    auto t0 = std::chrono::steady_clock::now();
    scene::prepare(st, (const PkCone *)(pkt + sizeof(PkState)), 1.3f);
    for (int y = 0; y < scene::H; y += band) {
        int y1 = y + band < scene::H ? y + band : scene::H;
        scene::band(out + y * scene::W, y, y1);
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

static void setup(Game &g, int lv, int car, const char *what)
{
    g.load(lv, car);
    auto t0 = std::chrono::steady_clock::now();
    if (scene::level() != lv || scene::car() != car) scene::load(lv, car, scratch);
    double bake = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (bake > 1) printf("bake %.1f ms on the PC\n", bake);
    Car &c = g.w.car;
    if (!strcmp(what, "menu") || !strcmp(what, "title")) { g.phase = PH_MENU; return; }
    if (!strcmp(what, "ready")) return;
    if (!strcmp(what, "parked")) {
        c.x = g.L.bay.x, c.y = g.L.bay.y;
        c.a = g.L.bay.a + (g.L.bay.need == NEED_REV ? PI : 0) + 0.02f;
        Keys k = {};
        g.phase = PH_DRIVE;
        for (int i = 0; i < 150 && g.phase == PH_DRIVE; i++) { k.brake = true; g.step(1 / 60.0f, k); }
        for (int i = 0; i < 90; i++) g.step(1 / 60.0f, k);
        return;
    }
    if (!strcmp(what, "crash")) {
        Keys k = {};
        k.gas = true;
        for (int i = 0; i < 600 && g.phase != PH_CRASHED; i++) g.step(1 / 60.0f, k);
        Keys none = {};
        for (int i = 0; i < 60; i++) g.step(1 / 60.0f, none);
        return;
    }
    float along = !strcmp(what, "drive") ? 0.55f : (float)atof(what);
    auto path = load_path(lv, car);
    if (path.size() > 1) {
        const P3 &p = path[(size_t)(along * (path.size() - 1))];
        c.x = p.x, c.y = p.y, c.a = p.a;
        c.gear = p.d < 0 ? G_R : G_D;
        c.hold = false;
        c.steer = 0.6f;
        g.phase = PH_DRIVE;
        g.t = 9.3f;
        g.since = 3;
        Keys k = {};
        k.brake = p.d < 0;
        k.right = true;
        g.step(1 / 60.0f, k);
    }
}

int main(int argc, char **argv)
{
    if (!scene::init()) { puts("no memory"); return 1; }
    static Game g;
    if (argc > 1 && !strcmp(argv[1], "sheet")) {
        const char *what = argc > 2 ? argv[2] : "menu";
        const int SW = scene::W / 2, SH = scene::H / 2, COLS = 5;
        static uint16_t sheet[SW * COLS * SH * 4];
        for (int lv = 0; lv < NLEVELS; lv++) {
            setup(g, lv, 0, what);
            render(g, what, fb, 20);
            int ox = (lv % COLS) * SW, oy = (lv / COLS) * SH;
            for (int y = 0; y < SH; y++)
                for (int x = 0; x < SW; x++) sheet[(oy + y) * SW * COLS + ox + x] = fb[(y * 2) * scene::W + x * 2];
        }
        char path[64];
        snprintf(path, sizeof path, "out/sheet_%s.ppm", what);
        save(path, sheet, SW * COLS, SH * 4);
        printf("%s\n", path);
        return 0;
    }
    int lv = argc > 1 ? atoi(argv[1]) - 1 : 0;
    int car = argc > 2 ? atoi(argv[2]) : 0;
    const char *what = argc > 3 ? argv[3] : "menu";
    setup(g, lv, car, what);
    double ms = render(g, what, fb, 20);
    // the same frame in other bands: they must agree
    setup(g, lv, car, what);
    render(g, what, fb2, 24);
    int diff = 0;
    for (int i = 0; i < scene::W * scene::H; i++) diff += fb[i] != fb2[i];
    char path[64];
    snprintf(path, sizeof path, "out/%d_%s.ppm", lv + 1, what);
    save(path, fb, scene::W, scene::H);
    printf("%s: %.2f ms a frame on the PC, %d pixels differ between band sizes  [%s at %.1f, %.1f]\n", path, ms, diff, g.L.name, g.w.car.x, g.w.car.y);
}
