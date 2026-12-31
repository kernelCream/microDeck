#include "jpeg.h"
#include <math.h>
#include <string.h>
#include <vector>

namespace jpeg {
namespace {
struct Huff { uint8_t count[17] = {}, sym[256] = {}; bool on = false; };
const uint8_t ZIG[64] = {0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
                         35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

struct Bits {
    const uint8_t *p, *end;
    uint32_t acc = 0;
    int n = 0;
    bool over = false;
    int bit()
    {
        if (!n) {
            if (p >= end) { over = true; return 0; }
            acc = *p++, n = 8;
            if (acc == 0xFF) { if (p < end && !*p) p++; else { over = true; return 0; } }   // a marker: the picture ends here
        }
        return (int)(acc >> --n & 1);
    }
    int bits(int k) { int v = 0; while (k--) v = v << 1 | bit(); return v; }
    int value(int k) { if (!k) return 0; const int v = bits(k); return v < 1 << (k - 1) ? v - (1 << k) + 1 : v; }
    int symbol(const Huff &h)
    {
        int code = 0, first = 0, at = 0;
        for (int l = 1; l <= 16 && !over; l++) {
            code |= bit();
            const int c = h.count[l];
            if (code - first < c) return h.sym[at + code - first];
            at += c, first = (first + c) << 1, code <<= 1;
        }
        over = true;
        return 0;
    }
};

void idct(const float *in, uint32_t used, float *out)   // used: which columns have anything below their first
{
    static float K[8][8];
    static bool made;
    if (!made) { for (int x = 0; x < 8; x++) for (int u = 0; u < 8; u++) K[x][u] = (u ? 0.5f : 0.35355339f) * cosf((float)((2 * x + 1) * u) * 0.19634954f); made = true; }
    float t[64];
    for (int u = 0; u < 8; u++)
        for (int y = 0; y < 8; y++) {
            float s = in[u] * K[y][0];
            if (used >> u & 1) for (int v = 1; v < 8; v++) s += in[v * 8 + u] * K[y][v];
            t[y * 8 + u] = s;
        }
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { float s = 0; for (int u = 0; u < 8; u++) s += t[y * 8 + u] * K[x][u]; out[y * 8 + x] = s; }
}
inline uint8_t clip(float v) { return v <= 0 ? 0 : v >= 255 ? 255 : (uint8_t)(v + 0.5f); }
}  // namespace

bool read(const uint8_t *p, size_t n, const Sink &to)
{
    const uint8_t *end = p + n;
    float q[4][64] = {};
    std::vector<Huff> dc(2), ac(2);
    int w = 0, h = 0, id[3] = {}, qt[3] = {}, hd[3] = {}, ha[3] = {};
    if (n < 4 || p[0] != 0xFF || p[1] != 0xD8) return false;
    for (p += 2;;) {
        if (end - p < 4 || p[0] != 0xFF) return false;
        const int m = p[1], len = p[2] << 8 | p[3];
        if (len < 2 || end - p < 2 + len) return false;
        const uint8_t *d = p + 4, *e = p + 2 + len;
        p = e;
        if (m == 0xDB) while (e - d >= 65) { const int k = *d++; if (k > 3) return false; for (int i = 0; i < 64; i++) q[k][ZIG[i]] = *d++; }
        else if (m == 0xC4) while (e - d >= 17) {
            const int k = *d++;
            if (k & 0xEE) return false;
            Huff &t = (k >> 4 ? ac : dc)[(size_t)(k & 1)];
            int all = 0;
            for (int i = 1; i <= 16; i++) all += t.count[i] = *d++;
            if (all > 256 || e - d < all) return false;
            memcpy(t.sym, d, (size_t)all), d += all, t.on = true;
        } else if (m == 0xC0) {
            if (e - d < 15 || d[0] != 8 || d[5] != 3) return false;
            h = d[1] << 8 | d[2], w = d[3] << 8 | d[4];
            for (int i = 0; i < 3; i++) { id[i] = d[6 + i * 3], qt[i] = d[8 + i * 3]; if (d[7 + i * 3] != 0x11 || qt[i] > 3) return false; }
        } else if (m == 0xDD) return false;
        else if (m > 0xC0 && m < 0xD0) return false;
        else if (m == 0xDA) {
            if (e - d < 10 || d[0] != 3) return false;
            for (int i = 0; i < 3; i++) { if (d[1 + i * 2] != id[i]) return false; hd[i] = d[2 + i * 2] >> 4 & 1, ha[i] = d[2 + i * 2] & 1; if (!dc[(size_t)hd[i]].on || !ac[(size_t)ha[i]].on) return false; }
            break;
        }
    }
    if (w != to.w || h != to.h || w <= 0 || h <= 0) return false;
    Bits b{p, end};
    const int cols = (w + 7) / 8;
    std::vector<uint8_t> band((size_t)(cols * 8 * 8 * 3));
    int last[3] = {};
    for (int y = 0; y < h; y += 8) {
        for (int c = 0; c < cols; c++) {
            float px[3][64];
            for (int k = 0; k < 3; k++) {
                float f[64] = {};
                uint32_t used = 0;
                last[k] += b.value(b.symbol(dc[(size_t)hd[k]]) & 15);
                f[0] = (float)last[k] * q[qt[k]][0];
                for (int i = 1; i < 64; i++) {
                    const int s = b.symbol(ac[(size_t)ha[k]]);
                    if (!(s & 15)) { if (s != 0xF0) break; i += 15; continue; }
                    i += s >> 4;
                    if (i > 63) return false;
                    const int z = ZIG[i];
                    f[z] = (float)b.value(s & 15) * q[qt[k]][z];
                    if (z > 7) used |= 1u << (z & 7);
                }
                idct(f, used, px[k]);
            }
            if (b.over) return false;
            for (int i = 0; i < 64; i++) {
                uint8_t *o = &band[(size_t)(((i >> 3) * cols * 8 + c * 8 + (i & 7)) * 3)];
                const float Y = px[0][i] + 128, B = px[1][i], R = px[2][i];
                o[0] = clip(Y + 1.402f * R), o[1] = clip(Y - 0.344136f * B - 0.714136f * R), o[2] = clip(Y + 1.772f * B);
            }
        }
        for (int j = 0; j < 8 && y + j < h; j++) to.row(to.ctx, y + j, &band[(size_t)(j * cols * 8 * 3)]);
    }
    return true;
}
}  // namespace jpeg
