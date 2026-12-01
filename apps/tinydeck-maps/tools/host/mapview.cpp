// TinyDeck Maps on the PC: renders the map as the CYD would, from a pack, to out/<name>.ppm.
//   ./build/mapview <pack dir> <lat> <lon> <zoom> [night] [name] [w h]
// Prints how long the render took and what the centre is near (as the Cardputer would show it).
#include "maprender.h"
#include <stdio.h>
#include <stdlib.h>
#include <chrono>
#include <map>
#include <string>
#include <vector>

using namespace mrender;

struct FileSource : Source {
    FILE *f = nullptr;
    Pack pk;
    std::map<uint64_t, std::vector<uint8_t>> data;
    std::map<uint64_t, Tile *> tiles;
    size_t bytes = 0;
    bool open(const char *dir)
    {
        std::string p = std::string(dir) + "/map.tdm";
        f = fopen(p.c_str(), "rb");
        if (!f) return false;
        if (fread(&pk.hdr, sizeof pk.hdr, 1, f) != 1 || pk.hdr.magic != MAGIC) return false;
        pk.nlv = pk.hdr.nlevels;
        if (fread(pk.lv, sizeof(Level), pk.nlv, f) != (size_t)pk.nlv) return false;
        pk.ok = true;
        return true;
    }
    const Tile *tile(int li, int tx, int ty) override
    {
        uint64_t k = (uint64_t)li << 40 | (uint64_t)tx << 20 | ty;
        auto it = tiles.find(k);
        if (it != tiles.end()) return it->second;
        const Level &L = pk.lv[li];
        long e = L.table + 8L * ((ty - L.ty0) * L.nx + (tx - L.tx0));
        uint32_t ent[2];
        fseek(f, e, SEEK_SET);
        Tile *t = nullptr;
        if (fread(ent, 4, 2, f) == 2 && ent[1]) {
            std::vector<uint8_t> &d = data[k];
            d.resize(ent[1]);
            fseek(f, ent[0], SEEK_SET);
            if (fread(d.data(), 1, ent[1], f) == ent[1]) {
                t = new Tile;
                t->t = L.t, t->tx = (uint16_t)tx, t->ty = (uint16_t)ty;
                if (!t->open(d.data(), ent[1])) { delete t; t = nullptr; }
                else bytes += ent[1];
            }
        }
        tiles[k] = t;
        return t;
    }
};

static void merc(double lat, double lon, double *x, double *y)
{
    *x = (lon + 180) / 360 * 4294967296.0;
    double s = sin(lat * MAP_PI / 180);
    *y = (0.5 - log((1 + s) / (1 - s)) / (4 * MAP_PI)) * 4294967296.0;
}

int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: mapview <pack dir> <lat> <lon> <zoom> [night] [name] [w h]\n"); return 1; }
    FileSource src;
    if (!src.open(argv[1])) { fprintf(stderr, "can't open %s\n", argv[1]); return 1; }
    double lat = atof(argv[2]), lon = atof(argv[3]);
    float z = (float)atof(argv[4]);
    bool night = argc > 5 && !strcmp(argv[5], "night");
    const char *name = argc > 6 ? argv[6] : "map";
    int W = argc > 8 ? atoi(argv[7]) : 320, H = argc > 8 ? atoi(argv[8]) : 240;
    View v;
    merc(lat, lon, &v.cx, &v.cy);
    v.z = z;
    static Renderer r;
    r.night = night;
    r.clear_bl_w = 100, r.clear_bl_h = 26, r.clear_br_w = 96, r.clear_br_h = 14;
    std::vector<uint8_t> fb(W * H);
    // the first render reads the tiles; time a second one (the CYD has them in memory then)
    r.render(fb.data(), W, H, v, src.pk, src);
    auto t0 = std::chrono::steady_clock::now();
    const int N = 20;
    for (int i = 0; i < N; i++) r.render(fb.data(), W, H, v, src.pk, src);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / N;
    pin(r.fr, W / 2.0f, H / 2.0f);
    scale_bar(r.fr, v.cy, z, src.pk.hdr.units, 8, H - 8);
    attribution(r.fr);
    char street[64], hood[64];
    r.nearest(src, src.pk, W / 2.0f, H / 2.0f, 40, street, sizeof street, hood, sizeof hood);
    uint16_t pal[256];
    mstyle::palette(pal, night);
    std::vector<uint8_t> img(W * H * 3);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = pal[fb[i]];
        img[i * 3] = (uint8_t)((c >> 11) << 3), img[i * 3 + 1] = (uint8_t)(((c >> 5) & 63) << 2), img[i * 3 + 2] = (uint8_t)((c & 31) << 3);
    }
    char path[128];
    snprintf(path, sizeof path, "out/%s.ppm", name);
    FILE *o = fopen(path, "wb");
    fprintf(o, "P6\n%d %d\n255\n", W, H);
    fwrite(img.data(), 1, img.size(), o);
    fclose(o);
    printf("%s: level %d, %.2f ms a frame on the PC, %zu KB of tiles read, %d missing; near \"%s\" in \"%s\"\n", path, r.level, ms,
           src.bytes / 1024, r.nneed, street, hood);
}
