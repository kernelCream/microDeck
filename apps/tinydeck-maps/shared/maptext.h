// TinyDeck Maps: text. The fonts (mapfont_data.h, 4-bit alpha, Latin-1) are measured here and drawn
// two ways:
//   on the map (8-bit frame): a label is rendered flat into a small alpha buffer with a halo around it,
//     then laid onto the frame at any angle. Its pixels become entries of a palette "ramp" (16 steps from
//     the halo's colour to the text's), so it stays anti-aliased in an 8-bit frame.
//   on the Cardputer's interface (16-bit, panel byte order): blended straight into the band.
// Strings are Latin-1 bytes (the map data is). UTF-8 from elsewhere goes through latin1() first.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include "mapfont_data.h"
#include "raster.h"

namespace mtext {

enum FontId : uint8_t { S, SB, M, L, XL, NFONTS };

struct Font {
    const mfont::Glyph *g;
    const uint8_t *bits;
    int asc, desc;
};

inline const Font &font(int id)
{
    static const Font F[NFONTS] = {
        {mfont::S_G, mfont::S_B, mfont::S_ASC, mfont::S_DESC},
        {mfont::SB_G, mfont::SB_B, mfont::SB_ASC, mfont::SB_DESC},
        {mfont::M_G, mfont::M_B, mfont::M_ASC, mfont::M_DESC},
        {mfont::L_G, mfont::L_B, mfont::L_ASC, mfont::L_DESC},
        {mfont::XL_G, mfont::XL_B, mfont::XL_ASC, mfont::XL_DESC},
    };
    return F[id < NFONTS ? id : 0];
}
inline int line_h(int id) { const Font &f = font(id); return f.asc + f.desc + 2; }

inline const mfont::Glyph &glyph(const Font &f, uint8_t c) { return f.g[mfont::MAP[c]]; }

// width of n bytes (track: extra pixels between letters)
inline int width(int id, const char *s, int n = -1, int track = 0)
{
    if (n < 0) n = (int)strlen(s);
    const Font &f = font(id);
    int w = 0;
    for (int i = 0; i < n; i++) w += glyph(f, (uint8_t)s[i]).adv + (i + 1 < n ? track : 0);
    return w;
}

// UTF-8 -> Latin-1 in place-ish (out may be s); anything else becomes '?'; an ellipsis becomes 0x85
inline void latin1(char *out, int on, const char *s)
{
    int k = 0;
    for (int i = 0; s[i] && k < on - 1;) {
        uint8_t c = (uint8_t)s[i];
        if (c < 0x80) { out[k++] = (char)c; i++; continue; }
        if ((c & 0xE0) == 0xC0 && s[i + 1]) {
            uint32_t cp = (uint32_t)(c & 0x1F) << 6 | (s[i + 1] & 0x3F);
            out[k++] = (char)(cp < 256 ? cp : '?');
            i += 2;
            continue;
        }
        if ((c & 0xF0) == 0xE0 && s[i + 1] && s[i + 2]) {
            uint32_t cp = (uint32_t)(c & 0x0F) << 12 | (uint32_t)(s[i + 1] & 0x3F) << 6 | (s[i + 2] & 0x3F);
            out[k++] = (char)(cp == 0x2026 ? 0x85 : cp == 0x2022 ? 0x95 : cp == 0x2019 ? '\'' : '?');
            i += 3;
            continue;
        }
        out[k++] = '?';
        i++;
        while (s[i] && ((uint8_t)s[i] & 0xC0) == 0x80) i++;
    }
    out[k] = 0;
}

// as much of s as fits in w px, ending in an ellipsis when cut
inline void fit(char *out, int on, const char *s, int id, int w)
{
    int n = (int)strlen(s);
    if (width(id, s, n) <= w) { snprintf(out, on, "%s", s); return; }
    const Font &f = font(id);
    int ell = glyph(f, 0x85).adv, x = 0, k = 0;
    while (k < n && k < on - 2) {
        int a = glyph(f, (uint8_t)s[k]).adv;
        if (x + a + ell > w) break;
        x += a;
        k++;
    }
    while (k > 0 && s[k - 1] == ' ') k--;
    memcpy(out, s, k);
    out[k] = (char)0x85;
    out[k + 1] = 0;
}

// ---------------------------------------------------------------- labels on the map
// A label raster: text alpha (0..15) and halo (0/1) for each pixel, w x h, the baseline at row base.
struct Label {
    static const int MAXW = 240, MAXH = 24;
    uint8_t a[MAXW * MAXH];
    uint8_t halo[MAXW * MAXH];
    int w = 0, h = 0, base = 0;

    // renders s flat; upper: in capitals; track: letter spacing. False if it is too wide.
    bool make(const char *s, int n, int id, bool upper = false, int track = 0)
    {
        const Font &f = font(id);
        int tw = 0;
        for (int i = 0; i < n; i++) tw += glyph(f, up(s[i], upper)).adv + (i + 1 < n ? track : 0);
        w = tw + 4;
        h = f.asc + f.desc + 4;
        if (w > MAXW || h > MAXH || n <= 0) return false;
        base = 2 + f.asc;
        memset(a, 0, w * h);
        int x = 2;
        for (int i = 0; i < n; i++) {
            const mfont::Glyph &g = glyph(f, up(s[i], upper));
            int gx = x + g.dx, gy = base + g.dy;
            for (int yy = 0; yy < g.h; yy++)
                for (int xx = 0; xx < g.w; xx++) {
                    int k = yy * g.w + xx;
                    uint8_t v = (f.bits[g.off + (k >> 1)] >> ((k & 1) * 4)) & 15;
                    int px = gx + xx, py = gy + yy;
                    if (v && px >= 0 && px < w && py >= 0 && py < h && v > a[py * w + px]) a[py * w + px] = v;
                }
            x += g.adv + track;
        }
        // the halo: a pixel around anything visible
        for (int y = 0; y < h; y++)
            for (int x2 = 0; x2 < w; x2++) {
                uint8_t m = 0;
                for (int dy = -1; dy <= 1 && !m; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int u = x2 + dx, v = y + dy;
                        if (u >= 0 && u < w && v >= 0 && v < h && a[v * w + u] > 3) { m = 1; break; }
                    }
                halo[y * w + x2] = m;
            }
        return true;
    }
    static uint8_t up(char c, bool upper)
    {
        uint8_t u = (uint8_t)c;
        if (!upper) return u;
        if (u >= 'a' && u <= 'z') return u - 32;
        if (u >= 0xE0 && u <= 0xFE && u != 0xF7) return u - 32;
        return u;
    }
};

// Lays a label onto the frame centred at (cx, cy) and turned by angle (radians), as palette entries
// ramp + 0 (halo) .. ramp + 15 (text). halo: draw the halo at all.
inline void put(raster::Frame &f, const Label &l, float cx, float cy, float angle, uint8_t ramp, bool halo = true)
{
    float c = cosf(angle), s = sinf(angle);
    float hw = l.w * 0.5f, hh = l.h * 0.5f;
    // the box it covers on the frame
    float ex = fabsf(c) * hw + fabsf(s) * hh, ey = fabsf(s) * hw + fabsf(c) * hh;
    int x0 = (int)floorf(cx - ex), x1 = (int)ceilf(cx + ex), y0 = (int)floorf(cy - ey), y1 = (int)ceilf(cy + ey);
    if (x0 < f.cx0) x0 = f.cx0;
    if (y0 < f.cy0) y0 = f.cy0;
    if (x1 > f.cx1) x1 = f.cx1;
    if (y1 > f.cy1) y1 = f.cy1;
    bool flat = fabsf(s) < 1e-3f && c > 0;
    for (int y = y0; y < y1; y++) {
        uint8_t *row = f.px + y * f.w;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float u = dx * c + dy * s + hw, v = -dx * s + dy * c + hh;   // into the label
            int a, hl;
            if (flat) {
                int iu = (int)floorf(u), iv = (int)floorf(v);
                if (iu < 0 || iu >= l.w || iv < 0 || iv >= l.h) continue;
                a = l.a[iv * l.w + iu];
                hl = l.halo[iv * l.w + iu];
            } else {
                // bilinear, so turned text stays smooth
                u -= 0.5f, v -= 0.5f;
                int iu = (int)floorf(u), iv = (int)floorf(v);
                if (iu < -1 || iu >= l.w || iv < -1 || iv >= l.h) continue;
                float fu = u - iu, fv = v - iv;
                auto A = [&](int uu, int vv) -> float { return (uu < 0 || uu >= l.w || vv < 0 || vv >= l.h) ? 0.f : l.a[vv * l.w + uu]; };
                auto H = [&](int uu, int vv) -> int { return (uu < 0 || uu >= l.w || vv < 0 || vv >= l.h) ? 0 : l.halo[vv * l.w + uu]; };
                float t = A(iu, iv) * (1 - fu) * (1 - fv) + A(iu + 1, iv) * fu * (1 - fv) + A(iu, iv + 1) * (1 - fu) * fv + A(iu + 1, iv + 1) * fu * fv;
                a = (int)(t + 0.5f);
                hl = H(iu + (fu > 0.5f), iv + (fv > 0.5f));
            }
            if (a > 0) row[x] = (uint8_t)(ramp + (a > 15 ? 15 : a));
            else if (hl && halo) row[x] = ramp;
        }
    }
}

// straight text onto the frame (no halo, for the overlays): x left, y baseline
inline int draw8(raster::Frame &f, int x, int y, const char *s, int id, uint8_t ramp, int n = -1)
{
    if (n < 0) n = (int)strlen(s);
    const Font &F = font(id);
    for (int i = 0; i < n; i++) {
        const mfont::Glyph &g = glyph(F, (uint8_t)s[i]);
        for (int yy = 0; yy < g.h; yy++) {
            int py = y + g.dy + yy;
            if (py < f.cy0 || py >= f.cy1) continue;
            for (int xx = 0; xx < g.w; xx++) {
                int px = x + g.dx + xx;
                if (px < f.cx0 || px >= f.cx1) continue;
                int k = yy * g.w + xx;
                uint8_t v = (F.bits[g.off + (k >> 1)] >> ((k & 1) * 4)) & 15;
                if (v) f.px[py * f.w + px] = (uint8_t)(ramp + v);
            }
        }
        x += g.adv;
    }
    return x;
}

// ---------------------------------------------------------------- the Cardputer's interface
// Blends text into a band of 16-bit pixels in panel byte order (LovyanGFX sprite), w wide, rows
// [oy, oy + bh) of the screen. x left, y baseline (screen coordinates). Returns the x after it.
inline uint16_t swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }
inline uint16_t blend565(uint16_t bg, uint16_t fg, int a)   // a 0..15
{
    if (a >= 15) return fg;
    if (a <= 0) return bg;
    int r = ((fg >> 11) * a + (bg >> 11) * (15 - a)) / 15;
    int g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * (15 - a)) / 15;
    int b = ((fg & 31) * a + (bg & 31) * (15 - a)) / 15;
    return (uint16_t)(r << 11 | g << 5 | b);
}
inline int draw16(uint16_t *buf, int w, int oy, int bh, int x, int y, const char *s, int id, uint16_t color, int n = -1, int track = 0, bool upper = false)
{
    if (n < 0) n = (int)strlen(s);
    const Font &F = font(id);
    if (y + F.desc < oy || y - F.asc - 2 >= oy + bh) return x + width(id, s, n, track);
    for (int i = 0; i < n; i++) {
        const mfont::Glyph &g = glyph(F, Label::up(s[i], upper));
        for (int yy = 0; yy < g.h; yy++) {
            int py = y + g.dy + yy - oy;
            if (py < 0 || py >= bh) continue;
            for (int xx = 0; xx < g.w; xx++) {
                int px = x + g.dx + xx;
                if (px < 0 || px >= w) continue;
                int k = yy * g.w + xx;
                uint8_t v = (F.bits[g.off + (k >> 1)] >> ((k & 1) * 4)) & 15;
                if (!v) continue;
                uint16_t &d = buf[py * w + px];
                d = swap16(blend565(swap16(d), color, v));
            }
        }
        x += g.adv + track;
    }
    return x;
}

}  // namespace mtext
