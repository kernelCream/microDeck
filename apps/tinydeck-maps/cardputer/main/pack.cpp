#include "pack.h"
#include <dirent.h>
#include <string.h>
#include <sys/stat.h>
#include <algorithm>

namespace pack {

static const char *ROOT = "/sd/maps";

uint32_t id_of(const std::string &dir)
{
    struct stat st;
    std::string p = dir + "/map.tdm";
    uint32_t h = 2166136261u;
    for (char c : dir) h = (h ^ (uint8_t)c) * 16777619u;
    if (stat(p.c_str(), &st) == 0) h = (h ^ (uint32_t)st.st_size) * 16777619u ^ (uint32_t)st.st_mtime;
    return h ? h : 1;
}

void scan(std::vector<City> &out)
{
    out.clear();
    DIR *d = opendir(ROOT);
    if (!d) return;
    while (struct dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        City c;
        c.dir = std::string(ROOT) + "/" + e->d_name;
        std::string p = c.dir + "/map.tdm";
        FILE *f = fopen(p.c_str(), "rb");
        if (!f) continue;
        mapfmt::Header h;
        bool ok = fread(&h, sizeof h, 1, f) == 1 && h.magic == mapfmt::MAGIC;
        fseek(f, 0, SEEK_END);
        c.bytes = (uint32_t)ftell(f);
        fclose(f);
        if (!ok) continue;
        char nm[29];
        memcpy(nm, h.name, 28);
        nm[28] = 0;
        c.name = nm;
        FILE *i = fopen((c.dir + "/info.txt").c_str(), "r");
        if (i) {
            char line[160];
            while (fgets(line, sizeof line, i)) {
                if (!strncmp(line, "region=", 7)) {
                    c.region = line + 7;
                    while (!c.region.empty() && (c.region.back() == '\n' || c.region.back() == '\r')) c.region.pop_back();
                }
            }
            fclose(i);
        }
        out.push_back(c);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const City &a, const City &b) { return a.name < b.name; });
}

bool Reader::open(const std::string &d)
{
    close();
    dir = d;
    pk.ok = false;
    f = fopen((d + "/map.tdm").c_str(), "rb");
    if (!f) return false;
    setvbuf(f, nullptr, _IOFBF, 4096);
    if (fread(&pk.hdr, sizeof pk.hdr, 1, f) != 1 || pk.hdr.magic != mapfmt::MAGIC) { close(); return false; }
    pk.nlv = pk.hdr.nlevels > mapfmt::MAX_LEVELS ? mapfmt::MAX_LEVELS : pk.hdr.nlevels;
    if (fread(pk.lv, sizeof(mapfmt::Level), pk.nlv, f) != (size_t)pk.nlv) { close(); return false; }
    pk.ok = true;
    return true;
}

void Reader::close()
{
    if (f) fclose(f);
    f = nullptr;
    pk.ok = false;
}

int Reader::read(int li, int tx, int ty, uint8_t *buf, int cap)
{
    if (!f || li < 0 || li >= pk.nlv || !pk.has(li, tx, ty)) return 0;
    const mapfmt::Level &L = pk.lv[li];
    uint32_t ent[2];
    if (fseek(f, L.table + 8L * ((ty - L.ty0) * L.nx + (tx - L.tx0)), SEEK_SET) || fread(ent, 4, 2, f) != 2) return -1;
    if (!ent[1]) return 0;
    if ((int)ent[1] > cap) return -1;
    if (fseek(f, ent[0], SEEK_SET) || fread(buf, 1, ent[1], f) != ent[1]) return -1;
    return (int)ent[1];
}

const mapfmt::Tile *SdSource::tile(int li, int tx, int ty)
{
    cache.pk = &rd.pk;
    if (const mapfmt::Tile *t = cache.tile(li, tx, ty)) return t;
    if (cache.find(li, tx, ty)) return nullptr;   // known to be empty
    static uint8_t buf[mapfmt::MAX_TILE];
    int n = rd.read(li, tx, ty, buf, sizeof buf);
    if (n < 0) return nullptr;
    cache.piece(li, tx, ty, (uint32_t)n, 0, buf, n, 0);
    return cache.tile(li, tx, ty);
}

}  // namespace pack
