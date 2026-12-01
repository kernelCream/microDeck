#include "stream.h"
#include "cyd.h"
#include "gbcore.h"
#include <string.h>

namespace stream {
namespace {

enum : uint8_t { G_BEGIN = 1, G_PAL = 2, G_ROW = 3, G_END = 4 };
constexpr int SEG = 16, NSEG = GB_W / SEG;

volatile bool s_full = true;
volatile int s_mode = 0;
volatile bool s_turned = false;
uint32_t s_seg[GB_H][NSEG];   // hash of every 16-pixel segment as last sent
uint32_t s_bytes;

// Palette: colours get indices in the order they first appear; the CYD keeps them. When 256 are used
// up the palette starts over with a whole frame (rare: a Game Boy frame has at most a few dozen).
struct Slot { uint16_t c; uint8_t i; bool used; };
Slot s_tab[1024];
int s_npal;
int s_pal_sent;   // indices below this are on the CYD
uint16_t s_pal[256];

uint8_t s_buf[5 + 600 + 2];
uint8_t *const P = s_buf + 5;

void send(uint8_t type, size_t n)
{
    cyd::send_game(type, s_buf, n);
    s_bytes += n + 7;
}

void pal_reset()
{
    memset(s_tab, 0, sizeof s_tab);
    s_npal = 0;
    s_pal_sent = 0;
}

// -1 when the palette is full
int index_of(uint16_t c)
{
    unsigned h = ((c * 0x9E37u) >> 6) & 1023;
    for (;;) {
        Slot &s = s_tab[h];
        if (!s.used) {
            if (s_npal >= 256) return -1;
            s.used = true;
            s.c = c;
            s.i = (uint8_t)s_npal;
            s_pal[s_npal++] = c;
            return s.i;
        }
        if (s.c == c) return s.i;
        h = (h + 1) & 1023;
    }
}

void flush_pal()
{
    while (s_pal_sent < s_npal) {
        int n = s_npal - s_pal_sent;
        if (n > 200) n = 200;
        P[0] = (uint8_t)s_pal_sent;
        P[1] = (uint8_t)n;
        for (int i = 0; i < n; i++) {
            uint16_t v = s_pal[s_pal_sent + i];   // native RGB565, little-endian on the wire
            P[2 + i * 2] = (uint8_t)v;
            P[3 + i * 2] = (uint8_t)(v >> 8);
        }
        send(G_PAL, 2 + n * 2);
        s_pal_sent += n;
    }
}

// Tokens: 10cccccc run (+ index), 00cccccc literal bytes, 01cccccc literal nibbles (all < 16).
int encode(const uint8_t *idx, int n, uint8_t *o)
{
    int k = 0, i = 0;
    while (i < n) {
        int j = i + 1;
        while (j < n && j - i < 64 && idx[j] == idx[i]) j++;
        if (j - i >= 3) {
            o[k++] = (uint8_t)(0x80 | (j - i - 1));
            o[k++] = idx[i];
            i = j;
            continue;
        }
        int e = i + 1;
        while (e < n && e - i < 64 && !(e + 2 < n && idx[e] == idx[e + 1] && idx[e] == idx[e + 2])) e++;
        int c = e - i;
        bool nib = true;
        for (int q = i; q < e; q++) nib = nib && idx[q] < 16;
        if (nib) {
            o[k++] = (uint8_t)(0x40 | (c - 1));
            for (int q = 0; q < c; q += 2) o[k++] = (uint8_t)(idx[i + q] << 4 | (q + 1 < c ? idx[i + q + 1] : 0));
        } else {
            o[k++] = (uint8_t)(c - 1);
            memcpy(o + k, idx + i, c);
            k += c;
        }
        i = e;
    }
    return k;
}

}  // namespace

void begin(int mode, bool turned)
{
    s_mode = mode;
    s_turned = turned;
    s_full = true;
}

void force_full() { s_full = true; }
uint32_t bytes_sent() { return s_bytes; }

void frame(const uint16_t *fb)
{
    bool full = s_full;
    if (full) {
        s_full = false;
        pal_reset();
        P[0] = (uint8_t)s_mode;
        P[1] = s_turned ? 1 : 0;
        P[2] = 1;   // clear
        send(G_BEGIN, 3);
    }
    uint8_t idx[GB_W];
    for (int y = 0; y < GB_H; y++) {
        const uint16_t *row = fb + y * GB_W;
        uint32_t h[NSEG];
        int s0 = -1, s1 = -1;
        for (int s = 0; s < NSEG; s++) {
            const uint32_t *w = (const uint32_t *)(row + s * SEG);
            uint32_t v = 2166136261u;
            for (int q = 0; q < SEG / 2; q++) v = (v ^ w[q]) * 16777619u;
            h[s] = v | 1;
            if (full || h[s] != s_seg[y][s]) {
                if (s0 < 0) s0 = s;
                s1 = s;
            }
        }
        if (s0 < 0) continue;
        int x0 = s0 * SEG, n = (s1 - s0 + 1) * SEG;
        for (int x = 0; x < n; x++) {
            uint16_t v = row[x0 + x];
            int i = index_of((uint16_t)(v >> 8 | v << 8));
            if (i < 0) {
                // Out of indices: start the palette and the picture over from the next frame.
                s_full = true;
                i = 0;
            }
            idx[x] = (uint8_t)i;
        }
        for (int s = s0; s <= s1; s++) s_seg[y][s] = h[s];
        flush_pal();
        P[0] = (uint8_t)y;
        P[1] = (uint8_t)x0;
        P[2] = (uint8_t)n;
        send(G_ROW, 3 + encode(idx, n, P + 3));
    }
    send(G_END, 0);
}

}  // namespace stream
