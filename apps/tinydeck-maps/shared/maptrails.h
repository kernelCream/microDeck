// TinyDeck Maps: the trails and camps of a pack (/maps/<City>/trails.dat, made by tools/mkmap.py), read
// straight from the card (portable: the PC tests read it too).
//
//   header   "TDTR", u16 version (1), u16 pad, u32 count, u32 index offset (32), 16 bytes reserved
//   index    count x Entry (32 bytes): where it starts and ends, its record, length, time, kind, how hard
//   records  u8 len + name, u8 len + detail (the park, the neighbourhood), u16 len + description,
//            u8 surface (0 ?, 1 paved, 2 dirt), u8 dogs (0 ?, 1 yes, 2 no), u16 what a camp has (CF_),
//            u16 n, u32 x >> 5, u32 y >> 5, then n - 1 steps (zigzag varints, in 32 world units: ~25 cm)
// A trail's number is its place in the index; the map's markers carry it (mapfmt P_TRAIL, P_CAMP). Its
// line runs from where you start (a trailhead, a car park): at most MAX_PTS points.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "mapfmt.h"

namespace mtrails {

enum : uint8_t { TK_TRAIL, TK_ROUTE, TK_CAMP };          // a named path, a waymarked route, a camp
enum : uint8_t { TF_LOOP = 1, TF_PAVED = 2, TF_UNPAVED = 4 };
enum : uint16_t { CF_TENTS = 1, CF_RV = 2, CF_TOILETS = 4, CF_WATER = 8, CF_SHOWERS = 16, CF_FEE = 32, CF_FREE = 64,
                  CF_POWER = 128, CF_FIRE = 256, CF_DOGS = 512, CF_RESERVE = 1024 };
static const int MAX_PTS = 1000;
static const uint32_t NONE = 0xFFFFFFFFu;

struct Entry {
    uint32_t sx, sy, ex, ey;   // where it starts and ends (world units)
    uint32_t off;              // its record
    uint32_t len_m;
    uint16_t est_min;          // about how long it takes, one way
    uint8_t kind, flags, diff; // diff: 0 easy .. 3 expert (255: a camp)
    uint8_t pad[3];
};
static_assert(sizeof(Entry) == 32, "entry");

struct Info {
    uint32_t id = NONE;
    Entry e = {};
    char name[64] = "", detail[64] = "", desc[608] = "";
    uint8_t surface = 0, dog = 0;
    uint16_t facil = 0;
};

inline const char *difficulty(uint8_t d)
{
    static const char *const D[] = {"Easy", "Moderate", "Hard", "Expert"};
    return d < 4 ? D[d] : "";
}
inline bool is_camp(const Entry &e) { return e.kind == TK_CAMP; }
// metres per world unit at world y
inline double mpu(double y) { return 40075016.686 * cos(atan(sinh(3.14159265358979 * (1 - 2 * y / 4294967296.0)))) / 4294967296.0; }

class File {
public:
    uint32_t count = 0;
    bool open(const char *dir)
    {
        close();
        char p[160];
        snprintf(p, sizeof p, "%s/trails.dat", dir);
        f = fopen(p, "rb");
        if (!f) return false;
        uint8_t h[16];
        if (fread(h, 1, 16, f) != 16 || memcmp(h, "TDTR", 4) || (h[4] | h[5] << 8) != 1) { close(); return false; }
        count = (uint32_t)h[8] | (uint32_t)h[9] << 8 | (uint32_t)h[10] << 16 | (uint32_t)h[11] << 24;
        index = (uint32_t)h[12] | (uint32_t)h[13] << 8 | (uint32_t)h[14] << 16 | (uint32_t)h[15] << 24;
        return true;
    }
    void close()
    {
        if (f) fclose(f);
        f = nullptr;
        count = 0;
    }
    bool is_open() const { return f != nullptr; }
    ~File() { close(); }

    bool entry(uint32_t id, Entry &e)
    {
        return f && id < count && !fseek(f, index + 32L * id, SEEK_SET) && fread(&e, sizeof e, 1, f) == 1;
    }
    // what it is, and its line (x, y pairs into pts, at most maxpts; *npts how many)
    bool info(uint32_t id, Info &in, uint32_t *pts = nullptr, int maxpts = 0, int *npts = nullptr)
    {
        if (npts) *npts = 0;
        if (!entry(id, in.e) || fseek(f, in.e.off, SEEK_SET)) return false;
        in.id = id;
        if (!str(in.name, sizeof in.name, 1) || !str(in.detail, sizeof in.detail, 1) || !str(in.desc, sizeof in.desc, 2)) return false;
        uint8_t b[14];
        if (fread(b, 1, 14, f) != 14) return false;
        in.surface = b[0], in.dog = b[1], in.facil = (uint16_t)(b[2] | b[3] << 8);
        int n = b[4] | b[5] << 8;
        if (!pts || maxpts <= 0) return true;
        uint32_t qx = (uint32_t)b[6] | (uint32_t)b[7] << 8 | (uint32_t)b[8] << 16 | (uint32_t)b[9] << 24;
        uint32_t qy = (uint32_t)b[10] | (uint32_t)b[11] << 8 | (uint32_t)b[12] << 16 | (uint32_t)b[13] << 24;
        if (n > maxpts) n = maxpts;
        // the steps: n - 1 pairs of varints, read a little at a time
        rn = ri = 0, eof = false;
        int k = 0;
        pts[k * 2] = qx << 5 | 16, pts[k * 2 + 1] = qy << 5 | 16;
        for (k = 1; k < n && !eof; k++) {
            qx += (uint32_t)mapfmt::zigzag(vint());
            qy += (uint32_t)mapfmt::zigzag(vint());
            pts[k * 2] = qx << 5 | 16, pts[k * 2 + 1] = qy << 5 | 16;
        }
        if (eof) k--;
        if (npts) *npts = k;
        return true;
    }
    // The nearest to (x, y) (world units): camps, or trails (from either end of one that isn't a loop),
    // nearest first. ids and metres out; returns how many.
    int nearest(double x, double y, bool camps, uint32_t *ids, float *metres, int max)
    {
        if (!f || max <= 0) return 0;
        double m = mpu(y);
        int n = 0;
        static Entry buf[32];
        for (uint32_t base = 0; base < count; base += 32) {
            int k = count - base < 32 ? (int)(count - base) : 32;
            if (fseek(f, index + 32L * base, SEEK_SET) || fread(buf, sizeof(Entry), k, f) != (size_t)k) break;
            for (int i = 0; i < k; i++) {
                const Entry &e = buf[i];
                if (is_camp(e) != camps) continue;
                double d = hypot(e.sx - x, e.sy - y);
                if (!(e.flags & TF_LOOP) && !camps) d = fmin(d, hypot(e.ex - x, e.ey - y));
                float dm = (float)(d * m);
                if (n == max && dm >= metres[n - 1]) continue;
                int j = n < max ? n++ : n - 1;
                while (j > 0 && metres[j - 1] > dm) { metres[j] = metres[j - 1], ids[j] = ids[j - 1]; j--; }
                metres[j] = dm, ids[j] = base + i;
            }
        }
        return n;
    }
    // the trail that starts at (x, y) with this name (a search result: it has where a trail starts)
    uint32_t find(uint32_t x, uint32_t y, const char *name)
    {
        uint32_t ids[4];
        float d[4];
        for (int camps = 0; camps < 2; camps++) {
            int n = nearest(x, y, camps, ids, d, 4);
            for (int i = 0; i < n && d[i] < 5; i++) {
                Info in;
                if (info(ids[i], in) && !strcmp(in.name, name)) return ids[i];
            }
        }
        return NONE;
    }

private:
    FILE *f = nullptr;
    uint32_t index = 0;
    uint8_t rb[256];
    int rn = 0, ri = 0;
    bool eof = false;
    int byte()
    {
        if (ri >= rn) {
            rn = (int)fread(rb, 1, sizeof rb, f), ri = 0;
            if (rn <= 0) { eof = true; return 0; }
        }
        return rb[ri++];
    }
    uint32_t vint()
    {
        uint32_t v = 0;
        for (int s = 0; s <= 28 && !eof; s += 7) {
            int c = byte();
            v |= (uint32_t)(c & 0x7F) << s;
            if (!(c & 0x80)) break;
        }
        return v;
    }
    bool str(char *out, int cap, int lenbytes)
    {
        uint8_t l[2] = {0, 0};
        if (fread(l, 1, lenbytes, f) != (size_t)lenbytes) return false;
        int n = l[0] | l[1] << 8;
        int keep = n < cap - 1 ? n : cap - 1;
        if (fread(out, 1, keep, f) != (size_t)keep) return false;
        out[keep] = 0;
        if (n > keep) fseek(f, n - keep, SEEK_CUR);
        return true;
    }
};

}  // namespace mtrails
