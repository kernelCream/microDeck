// The cartridges on the card: a few usual folders are scanned (names only, packed in one pool),
// and a cartridge's header is read when it is selected.
#include "library.h"
#include "board.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <algorithm>
#include <vector>
#include <string>

namespace library {

struct Ent {
    uint16_t dir;
    uint32_t name;   // offset in the pool
};

static std::vector<std::string> s_dirs;
static std::vector<char> s_pool;
static std::vector<Ent> s_ents;

static bool is_rom(const char *n)
{
    const char *d = strrchr(n, '.');
    if (!d || n[0] == '.') return false;
    return !strcasecmp(d, ".gb") || !strcasecmp(d, ".gbc") || !strcasecmp(d, ".cgb") || !strcasecmp(d, ".sgb");
}

static void scan_dir(const std::string &dir, int depth)
{
    DIR *d = opendir(dir.c_str());
    if (!d) return;
    int di = -1;
    std::vector<std::string> subs;
    struct dirent *e;
    while ((e = readdir(d)) != nullptr) {
        if (e->d_name[0] == '.') continue;
        if (e->d_type == DT_DIR) {
            if (depth > 0 && strcasecmp(e->d_name, "gbduo") && strcasecmp(e->d_name, "System Volume Information"))
                subs.push_back(dir + "/" + e->d_name);
            continue;
        }
        if (!is_rom(e->d_name)) continue;
        if (s_ents.size() >= 3000) break;
        if (di < 0) {
            di = (int)s_dirs.size();
            s_dirs.push_back(dir);
        }
        Ent en;
        en.dir = (uint16_t)di;
        en.name = (uint32_t)s_pool.size();
        s_pool.insert(s_pool.end(), e->d_name, e->d_name + strlen(e->d_name) + 1);
        s_ents.push_back(en);
    }
    closedir(d);
    for (auto &s : subs) scan_dir(s, depth - 1);
}

void free_all()
{
    std::vector<std::string>().swap(s_dirs);
    std::vector<char>().swap(s_pool);
    std::vector<Ent>().swap(s_ents);
}

int scan()
{
    free_all();
    static const struct { const char *dir; int depth; } where[] = {
        {SD_MOUNT "/gbduo/roms", 2}, {SD_MOUNT "/roms", 2}, {SD_MOUNT "/ROMs", 0}, {SD_MOUNT "/gb", 1},
        {SD_MOUNT "/gbc", 1}, {SD_MOUNT "/Game Boy", 1}, {SD_MOUNT "/Games", 2}, {SD_MOUNT, 0},
    };
    for (auto &w : where) {
        // FAT is case-blind: /sd/roms and /sd/ROMs are one folder, scan it once.
        bool dup = false;
        for (auto &d : s_dirs) if (!strcasecmp(d.c_str(), w.dir)) dup = true;
        if (!dup) scan_dir(w.dir, w.depth);
    }
    std::sort(s_ents.begin(), s_ents.end(), [](const Ent &a, const Ent &b) {
        return strcasecmp(&s_pool[a.name], &s_pool[b.name]) < 0;
    });
    // The same file seen twice (a folder reached two ways) is listed once.
    s_ents.erase(std::unique(s_ents.begin(), s_ents.end(), [](const Ent &a, const Ent &b) {
        return a.dir == b.dir && !strcmp(&s_pool[a.name], &s_pool[b.name]);
    }), s_ents.end());
    return (int)s_ents.size();
}

int count() { return (int)s_ents.size(); }

const char *name(int i) { return i >= 0 && i < count() ? &s_pool[s_ents[i].name] : ""; }

void path(int i, char *out, size_t n)
{
    if (i < 0 || i >= count()) { if (n) out[0] = 0; return; }
    snprintf(out, n, "%s/%s", s_dirs[s_ents[i].dir].c_str(), &s_pool[s_ents[i].name]);
}

int find(const char *p)
{
    char buf[300];
    for (int i = 0; i < count(); i++) {
        path(i, buf, sizeof buf);
        if (!strcmp(buf, p)) return i;
    }
    return -1;
}

bool ext_gbc(int i)
{
    const char *d = strrchr(name(i), '.');
    return d && (!strcasecmp(d, ".gbc") || !strcasecmp(d, ".cgb"));
}

void base_name(const char *p, char *out, size_t n)
{
    const char *s = strrchr(p, '/');
    s = s ? s + 1 : p;
    snprintf(out, n, "%s", s);
    char *d = strrchr(out, '.');
    if (d) *d = 0;
}

bool read_info(const char *p, RomInfo *ri)
{
    memset(ri, 0, sizeof *ri);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    uint8_t H[0x150];   // indexed by cartridge address
    fseek(f, 0, SEEK_END);
    ri->size = (uint32_t)ftell(f);
    bool ok = fseek(f, 0, SEEK_SET) == 0 && fread(H, 1, sizeof H, f) == sizeof H;
    fclose(f);
    if (!ok) return false;
    ri->cgb = H[0x143];
    int tl = (ri->cgb & 0x80) ? 15 : 16;
    for (int i = 0; i < tl; i++) {
        char c = (char)H[0x134 + i];
        if (!c) break;
        ri->title[i] = (c >= 0x20 && c < 0x7F) ? c : ' ';
    }
    uint8_t x = 0;
    for (int i = 0x134; i <= 0x143; i++) x += H[i];
    ri->title_hash = x;
    ri->sgb = H[0x146] == 0x03;
    ri->type = H[0x147];
    ri->rom_code = H[0x148];
    ri->ram_code = H[0x149];
    ri->licensee = H[0x14B];
    ri->version = H[0x14C];
    ri->hdr_sum = H[0x14D];
    uint8_t s = 0;
    for (int i = 0x134; i <= 0x14C; i++) s = (uint8_t)(s - H[i] - 1);
    ri->hdr_ok = s == H[0x14D];
    ri->logo_ok = H[0x104] == 0xCE && H[0x105] == 0xED;
    return true;
}

const char *cart_name(uint8_t t)
{
    switch (t) {
        case 0x00: return "ROM only";
        case 0x01: return "MBC1";
        case 0x02: return "MBC1+RAM";
        case 0x03: return "MBC1+RAM+Battery";
        case 0x05: return "MBC2";
        case 0x06: return "MBC2+Battery";
        case 0x08: return "ROM+RAM";
        case 0x09: return "ROM+RAM+Battery";
        case 0x0B: case 0x0C: case 0x0D: return "MMM01";
        case 0x0F: return "MBC3+Timer+Battery";
        case 0x10: return "MBC3+Timer+RAM+Batt";
        case 0x11: return "MBC3";
        case 0x12: return "MBC3+RAM";
        case 0x13: return "MBC3+RAM+Battery";
        case 0x19: return "MBC5";
        case 0x1A: return "MBC5+RAM";
        case 0x1B: return "MBC5+RAM+Battery";
        case 0x1C: return "MBC5+Rumble";
        case 0x1D: return "MBC5+Rumble+RAM";
        case 0x1E: return "MBC5+Rumble+RAM+Batt";
        case 0x20: return "MBC6";
        case 0x22: return "MBC7";
        case 0xFC: return "Pocket Camera";
        case 0xFD: return "TAMA5";
        case 0xFE: return "HuC3";
        case 0xFF: return "HuC1";
        default: return "Unknown";
    }
}

bool has_battery(uint8_t t)
{
    switch (t) {
        case 0x03: case 0x06: case 0x09: case 0x0D: case 0x0F: case 0x10: case 0x13:
        case 0x1B: case 0x1E: case 0x22: case 0xFF: return true;
        default: return false;
    }
}

bool has_rtc(uint8_t t) { return t == 0x0F || t == 0x10; }

bool supported(uint8_t t)
{
    switch (t) {
        case 0x0B: case 0x0C: case 0x0D: case 0x20: case 0x22: case 0xFC: case 0xFD: case 0xFE: return false;
        default: return true;
    }
}

uint32_t ram_bytes(uint8_t type, uint8_t code)
{
    if (type == 0x05 || type == 0x06) return 512;
    static const uint32_t sizes[6] = {0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000};
    return code < 6 ? sizes[code] : 0x8000;
}

bool file_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

}  // namespace library
