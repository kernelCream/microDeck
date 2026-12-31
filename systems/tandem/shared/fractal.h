// The Mandelbrot set in whole numbers (4.28 fixed point): both chips work on the same picture and get the same pixels.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace fractal {

constexpr int ONE = 1 << 28;
struct Piece { int32_t x, y, step; uint16_t n, most; };   // n points from (x, y) to the right; most: rounds before a point counts as inside

// 0: inside. Otherwise 1..255, going round: four steps for each round it took to get away, the last of them told from how far it got.
inline void run(const Piece &p, uint8_t *o)
{
    const int32_t ci = p.y;
    int64_t cx = p.x;
    for (int i = 0; i < p.n; i++, cx += p.step) {
        const int32_t cr = (int32_t)cx;
        int32_t r = 0, m = 0;
        int k = 0;
        uint32_t far = 0;
        int32_t kr = 0, km = 0;    // where it was a while ago: back there, it goes round for ever
        for (; k < p.most; k++) {
            const int64_t rr = (int64_t)r * r, mm = (int64_t)m * m;
            far = (uint32_t)(rr >> 32) + (uint32_t)(mm >> 32);   // of 2^24
            if (far > 4u << 24) break;
            const int64_t rm = (int64_t)r * m;
            r = (int32_t)((rr - mm) >> 28) + cr;
            m = (int32_t)(rm >> 27) + ci;
            if (r == kr && m == km) { k = p.most; break; }
            if (!(k & (k - 1))) kr = r, km = m;
        }
        if (k >= p.most) { o[i] = 0; continue; }
        const uint32_t f = far >> 20;   // of 16
        const int part = f < 83 ? 3 : f < 114 ? 2 : f < 165 ? 1 : 0;
        o[i] = (uint8_t)(1 + (k * 4 + part) % 255);
    }
}

}  // namespace fractal
