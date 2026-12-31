#include "gfx.h"
#include <math.h>
#include <string.h>

void Gfx::fill(Rect r, Color c)
{
    r = r.meet(clip);
    if (r.empty()) return;
    Color *p = px + r.y * stride + r.x;
    for (int i = 0; i < r.w; i++) p[i] = c;
    for (int y = 1; y < r.h; y++) memcpy(p + y * stride, p, (size_t)r.w * 2);
}

void Gfx::tint(Rect r, Color c, int t)
{
    r = r.meet(clip);
    if (t >= 32) { fill(r, c); return; }
    for (int y = 0; y < r.h; y++) {
        Color *p = px + (r.y + y) * stride + r.x;
        for (int x = 0; x < r.w; x++) p[x] = mix(p[x], c, t);
    }
}

void Gfx::box(Rect r, Color c)
{
    hline(r.x, r.y, r.w, c), hline(r.x, r.b() - 1, r.w, c);
    vline(r.x, r.y + 1, r.h - 2, c), vline(r.r() - 1, r.y + 1, r.h - 2, c);
}

static inline int cover(float d) { return d <= 0 ? 0 : d >= 1 ? 32 : (int)(d * 32 + 0.5f); }

void Gfx::round(Rect r, int rad, Color c, int t)
{
    if (r.empty()) return;
    if (rad * 2 > r.w) rad = r.w / 2;
    if (rad * 2 > r.h) rad = r.h / 2;
    if (rad <= 0) { tint(r, c, t); return; }
    tint({r.x, r.y + rad, r.w, r.h - 2 * rad}, c, t);
    tint({r.x + rad, r.y, r.w - 2 * rad, rad}, c, t);
    tint({r.x + rad, r.b() - rad, r.w - 2 * rad, rad}, c, t);
    if (r.meet(clip).empty()) return;
    for (int j = 0; j < rad; j++)
        for (int i = 0; i < rad; i++) {
            const float dx = rad - i - 0.5f, dy = rad - j - 0.5f;
            const int a = cover(rad - sqrtf(dx * dx + dy * dy) + 0.5f) * t >> 5;
            if (!a) continue;
            dot(r.x + i, r.y + j, c, a), dot(r.r() - 1 - i, r.y + j, c, a);
            dot(r.x + i, r.b() - 1 - j, c, a), dot(r.r() - 1 - i, r.b() - 1 - j, c, a);
        }
}

// How much of pixel (i, j) a w x h box with corners of radius rad covers, 0..32.
static inline int corner(int i, int j, int w, int h, int rad)
{
    const int x = i < rad ? i : i >= w - rad ? w - 1 - i : -1, y = j < rad ? j : j >= h - rad ? h - 1 - j : -1;
    if (x < 0 || y < 0) return 32;
    const float dx = rad - x - 0.5f, dy = rad - y - 0.5f;
    return cover(rad - sqrtf(dx * dx + dy * dy) + 0.5f);
}

void Gfx::round_grad(Rect r, int rad, uint32_t a, uint32_t b)
{
    const Rect q = r.meet(clip);
    if (rad * 2 > r.w) rad = r.w / 2;
    if (rad * 2 > r.h) rad = r.h / 2;
    for (int y = q.y; y < q.b(); y++) {
        const int j = y - r.y, t = r.h > 1 ? j * 256 / (r.h - 1) : 0;
        const auto at = [&](int sh, int most) { const int u = a >> sh & 255, v = b >> sh & 255; return (u * 256 + (v - u) * t) * most / 255; };   // in steps of the colour, 8.8
        const int R = at(16, 31), G = at(8, 63), B = at(0, 31);
        const uint8_t *n = NOISE + (y & 63) * 64;
        const bool edge = j < rad || j >= r.h - rad;
        Color *p = px + y * stride;
        for (int x = q.x; x < q.r(); x++) {
            const int i = x - r.x, c = edge ? corner(i, j, r.w, r.h, rad) : 32;
            if (c <= 0) continue;
            const Color k = (Color)((R + n[(x + 21) & 63]) >> 8 << 11 | (G + n[x & 63]) >> 8 << 5 | (B + n[(x + 43) & 63]) >> 8);
            p[x] = c >= 32 ? k : mix(p[x], k, c);
        }
    }
}

void Gfx::round_blit(Rect r, int rad, const Color *src, int ss)
{
    const Rect q = r.meet(clip);
    for (int y = q.y; y < q.b(); y++) {
        const int j = y - r.y;
        const bool edge = j < rad || j >= r.h - rad;
        const Color *s = src + y * ss;
        Color *p = px + y * stride;
        if (!edge) { memcpy(p + q.x, s + q.x, (size_t)q.w * 2); continue; }
        for (int x = q.x; x < q.r(); x++) {
            const int c = corner(x - r.x, j, r.w, r.h, rad);
            if (c >= 32) p[x] = s[x]; else if (c > 0) p[x] = mix(p[x], s[x], c);
        }
    }
}

void Gfx::round_box(Rect r, int rad, Color ln, Color inside)
{
    round(r, rad, ln);
    round(r.in(1), rad - 1, inside);
}

void Gfx::circle(float cx, float cy, float r, Color c)
{
    const int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    for (int y = y0; y <= y1; y++) {
        if (y < clip.y || y >= clip.b()) continue;
        const float dy = y + 0.5f - cy, in = (r - 0.7f) * (r - 0.7f) - dy * dy;
        const int solid = in > 0 ? (int)sqrtf(in) : -1;
        const int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1);
        for (int x = x0; x <= x1; x++) {
            const float dx = x + 0.5f - cx;
            if (solid > 0 && fabsf(dx) < solid) { dot(x, y, c, 32); continue; }
            dot(x, y, c, cover(r - sqrtf(dx * dx + dy * dy) + 0.5f));
        }
    }
}

void Gfx::ring(float cx, float cy, float r, float width, Color c, float a0, float a1)
{
    const bool whole = a1 - a0 >= 360;
    const float o = r + width / 2, i = r - width / 2;
    const Rect area = Rect{(int)(cx - o - 1), (int)(cy - o - 1), (int)(2 * o + 3), (int)(2 * o + 3)}.meet(clip);
    for (int y = area.y; y < area.b(); y++)
        for (int x = area.x; x < area.r(); x++) {
            const float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d2 = dx * dx + dy * dy;
            if (d2 > (o + 1) * (o + 1) || (i > 1 && d2 < (i - 1) * (i - 1))) continue;
            const float d = sqrtf(d2);
            int a = cover(o - d + 0.5f) * cover(d - i + 0.5f) >> 5;
            if (!a) continue;
            if (!whole) {
                float t = atan2f(dx, -dy) * 57.29578f - a0;
                while (t < 0) t += 360;
                while (t >= 360) t -= 360;
                if (t > a1 - a0) {   // past the end: antialias over about a pixel
                    float past = t - (a1 - a0), before = 360 - t, e = (past < before ? past : before) * d / 57.3f;
                    a = a * cover(1 - e) >> 5;
                }
            }
            dot(x, y, c, a);
        }
}

void Gfx::line(float x0, float y0, float x1, float y1, float width, Color c)
{
    if (y1 < y0) { float t = x0; x0 = x1, x1 = t, t = y0, y0 = y1, y1 = t; }
    const float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy, hw = width / 2, pad = hw + 1;
    const float slant = fabsf(dy) > 0.01f ? pad * sqrtf(len2) / fabsf(dy) : 1e6f;   // how far a row's pixels lie from the line's x there
    int ya = (int)floorf(y0 - pad), yb = (int)ceilf(y1 + pad);
    if (ya < clip.y) ya = clip.y;
    if (yb > clip.b() - 1) yb = clip.b() - 1;
    const float lo = (x0 < x1 ? x0 : x1) - pad, hi = (x0 > x1 ? x0 : x1) + pad;
    for (int y = ya; y <= yb; y++) {
        const float py = y + 0.5f;
        float a = lo, b = hi;
        if (slant < 1e5f) {
            const float xm = x0 + dx * (py - y0) / dy;
            if (xm - slant > a) a = xm - slant;
            if (xm + slant < b) b = xm + slant;
        }
        int xa = (int)floorf(a), xb = (int)ceilf(b);
        if (xa < clip.x) xa = clip.x;
        if (xb > clip.r() - 1) xb = clip.r() - 1;
        for (int x = xa; x <= xb; x++) {
            const float qx = x + 0.5f - x0, qy = py - y0;
            float t = len2 > 0 ? (qx * dx + qy * dy) / len2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float ex = qx - t * dx, ey = qy - t * dy, d2 = ex * ex + ey * ey;
            if (d2 > pad * pad) continue;
            dot(x, y, c, cover(hw - sqrtf(d2) + 0.5f));
        }
    }
}

void Gfx::tri(float x0, float y0, float x1, float y1, float x2, float y2, Color c)
{
    const float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (area < 0) { float t = x1; x1 = x2, x2 = t, t = y1, y1 = y2, y2 = t; }
    const float l0 = hypotf(x1 - x0, y1 - y0), l1 = hypotf(x2 - x1, y2 - y1), l2 = hypotf(x0 - x2, y0 - y2);
    if (l0 < 0.01f || l1 < 0.01f || l2 < 0.01f) return;
    const float lox = fminf(x0, fminf(x1, x2)), hix = fmaxf(x0, fmaxf(x1, x2)), loy = fminf(y0, fminf(y1, y2)), hiy = fmaxf(y0, fmaxf(y1, y2));
    const Rect a = Rect{(int)lox - 1, (int)loy - 1, (int)(hix - lox) + 4, (int)(hiy - loy) + 4}.meet(clip);
    for (int y = a.y; y < a.b(); y++)
        for (int x = a.x; x < a.r(); x++) {
            const float X = x + 0.5f, Y = y + 0.5f;
            const float d0 = ((x1 - x0) * (Y - y0) - (y1 - y0) * (X - x0)) / l0, d1 = ((x2 - x1) * (Y - y1) - (y2 - y1) * (X - x1)) / l1,
                        d2 = ((x0 - x2) * (Y - y2) - (y0 - y2) * (X - x2)) / l2;
            dot(x, y, c, cover(fminf(d0, fminf(d1, d2)) + 0.5f));
        }
}

void Gfx::vgrad(Rect r, Color a, Color b)
{
    const Rect q = r.meet(clip);
    const int ar = a >> 11, ag = a >> 5 & 63, ab = a & 31, br = b >> 11, bg = b >> 5 & 63, bb = b & 31;
    for (int y = q.y; y < q.b(); y++) {
        const int t = (y - r.y) * 256 / (r.h > 1 ? r.h - 1 : 1);
        const int R = ar * 256 + (br - ar) * t, G = ag * 256 + (bg - ag) * t, B = ab * 256 + (bb - ab) * t;
        const uint8_t *n = NOISE + (y & 63) * 64;
        Color *p = px + y * stride;
        for (int x = q.x; x < q.r(); x++) p[x] = (Color)((R + n[(x + 21) & 63]) >> 8 << 11 | (G + n[x & 63]) >> 8 << 5 | (B + n[(x + 43) & 63]) >> 8);
    }
}

void Gfx::shadow(Rect r, int rad, int spread)
{
    for (int i = spread; i > 0; i--) {
        const Rect o = {r.x - i, r.y - i + spread / 2, r.w + 2 * i, r.h + 2 * i};
        const int t = 1 + 5 * (spread - i) / spread;   // the outlines add up towards the edge
        // only the frame outside r is touched
        tint({o.x + rad, o.y, o.w - 2 * rad, 1}, 0, t), tint({o.x + rad, o.b() - 1, o.w - 2 * rad, 1}, 0, t);
        tint({o.x, o.y + rad, 1, o.h - 2 * rad}, 0, t), tint({o.r() - 1, o.y + rad, 1, o.h - 2 * rad}, 0, t);
    }
}

// ---------------------------------------------------------------- text
uint32_t utf8_next(const char *&p)
{
    const uint8_t c = (uint8_t)*p;
    if (!c) return 0;
    p++;
    if (c < 0x80) return c;
    int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
    if (n < 0) return '?';
    uint32_t v = c & (0x3F >> n);
    while (n-- > 0) {
        if (((uint8_t)*p & 0xC0) != 0x80) return '?';
        v = v << 6 | ((uint8_t)*p++ & 0x3F);
    }
    return v;
}

static const Glyph *find_glyph(const Font &f, uint32_t cp)
{
    if (f.n > 95 && cp >= 0x20 && cp < 0x7F) return &f.g[cp - 0x20];
    int lo = 0, hi = f.n - 1;
    while (lo <= hi) {
        const int m = (lo + hi) / 2;
        if (f.cps[m] == cp) return &f.g[m];
        if (f.cps[m] < cp) lo = m + 1; else hi = m - 1;
    }
    if (cp == '?') return nullptr;
    return cp == 0xA0 ? find_glyph(f, ' ') : find_glyph(f, '?');
}

void Gfx::mask4(int x, int y, const uint8_t *bits, int mw, int mh, Color c)
{
    const Rect q = Rect{x, y, mw, mh}.meet(clip);
    for (int yy = q.y; yy < q.b(); yy++) {
        Color *p = px + yy * stride;
        int i = (yy - y) * mw + (q.x - x);
        for (int xx = q.x; xx < q.r(); xx++, i++) {
            const int a = i & 1 ? bits[i >> 1] & 15 : bits[i >> 1] >> 4;
            if (a == 15) p[xx] = c;
            else if (a) p[xx] = mix(p[xx], c, a * 2 + 1);
        }
    }
}

int text_w(const char *s, const Font &f)
{
    int w = 0;
    while (uint32_t cp = utf8_next(s)) if (const Glyph *g = find_glyph(f, cp)) w += g->adv;
    return w;
}

int letter_w(uint32_t cp, const Font &f) { const Glyph *g = find_glyph(f, cp); return g ? g->adv : 0; }
bool has_letter(uint32_t cp, const Font &f) { return cp == '?' || cp == 0xA0 || find_glyph(f, cp) != find_glyph(f, '?'); }

std::string fit_text(const std::string &s, const Font &f, int w)
{
    if (text_w(s, f) <= w) return s;
    const int dots = text_w("\xE2\x80\xA6", f);
    int x = 0;
    const char *p = s.c_str(), *b = p;
    while (*p) {
        const char *q = p;
        const Glyph *g = find_glyph(f, utf8_next(q));
        if (x + (g ? g->adv : 0) + dots > w) break;
        x += g ? g->adv : 0;
        p = q;
    }
    while (p > b && p[-1] == ' ') p--;
    return s.substr(0, (size_t)(p - b)) + "\xE2\x80\xA6";
}

int Gfx::text(int x, int y, const char *s, const Font &f, Color c, int maxw)
{
    if (maxw < 10000 && text_w(s, f) > maxw) return text(x, y, fit_text(s, f, maxw).c_str(), f, c);
    if (y >= clip.b() || y + f.h + 4 < clip.y) return text_w(s, f);
    const int base = y + (f.h - f.asc) / 2 + f.asc, x0 = x;
    while (uint32_t cp = utf8_next(s)) {
        const Glyph *g = find_glyph(f, cp);
        if (!g) continue;
        if (g->w && x < clip.r() && x + g->x + g->w > clip.x) mask4(x + g->x, base + g->y, f.bits + g->off, g->w, g->h, c);
        x += g->adv;
    }
    return x - x0;
}

void Gfx::text_in(Rect r, const char *s, const Font &f, Color c, Align a)
{
    std::string t = fit_text(s, f, r.w);
    const int w = a == LEFT ? 0 : text_w(t, f);
    text(a == LEFT ? r.x : a == CENTER ? r.x + (r.w - w) / 2 : r.r() - w, r.y + (r.h - f.h) / 2, t.c_str(), f, c);
}

int Gfx::wrap(Rect r, const char *s, const Font &f, Color c, bool draw)
{
    int y = r.y;
    while (*s) {
        const char *line = s, *brk = nullptr, *p = s;
        int w = 0;
        while (*p && *p != '\n') {
            const char *q = p;
            const Glyph *g = find_glyph(f, utf8_next(q));
            if (*p == ' ') brk = p;
            if (w + (g ? g->adv : 0) > r.w && p > line) break;
            w += g ? g->adv : 0;
            p = q;
        }
        const char *end = p;
        if (*p && *p != '\n' && brk) end = brk;
        if (draw) text(r.x, y, std::string(line, end).c_str(), f, c);
        y += f.h;
        s = end;
        if (*s == '\n') s++;
        else while (*s == ' ') s++;
    }
    return y - r.y;
}

// ---------------------------------------------------------------- the terminal's bitmap fonts
const TermFont &mono_font(int which)
{
    static const TermFont *const F[] = {&f4x6, &f4x8, &f5x8, &f6x10, &f6x13};
    return *F[which < 0 ? 0 : which > 4 ? 4 : which];
}

void Gfx::mono_glyph(int x, int y, uint8_t gl, const TermFont &f, Color fg, Color bg, bool bold)
{
    if (x < clip.x || y < clip.y || x + f.w > clip.r() || y + f.h > clip.b()) {
        if (Rect{x, y, f.w, f.h}.meet(clip).empty()) return;
        for (int j = 0; j < f.h; j++) {
            const uint8_t b = f.bits[gl * f.h + j];
            for (int i = 0; i < f.w; i++) dot(x + i, y + j, b >> (7 - i) & 1 || (bold && i && b >> (8 - i) & 1) ? fg : bg, 32);
        }
        return;
    }
    const uint8_t *b = f.bits + gl * f.h;
    Color *p = px + y * stride + x;
    for (int j = 0; j < f.h; j++, p += stride) {
        uint8_t v = b[j];
        if (bold) v |= v >> 1;
        for (int i = 0; i < f.w; i++, v <<= 1) p[i] = v & 0x80 ? fg : bg;
    }
}

int Gfx::mono(int x, int y, const char *s, int n, const TermFont &f, Color c)
{
    const char *p = s, *e = s + n;
    const int x0 = x;
    while (p < e && *p) {
        const uint32_t cp = utf8_next(p);
        const uint8_t gl = [&] {
            int lo = 0, hi = f.count - 1;
            while (lo <= hi) { const int m = (lo + hi) / 2; if (f.cps[m] == cp) return m; if (f.cps[m] < cp) lo = m + 1; else hi = m - 1; }
            return (int)('?' - 0x20);
        }();
        if (x + f.w > clip.x && x < clip.r())
            for (int j = 0; j < f.h; j++) {
                const uint8_t b = f.bits[gl * f.h + j];
                if (b) for (int i = 0; i < f.w; i++) if (b >> (7 - i) & 1) dot(x + i, y + j, c, 32);
            }
        x += f.w;
    }
    return x - x0;
}

void Gfx::icon(int x, int y, Icon i, Color c, int size)
{
    if (i == I_NONE || i >= I_COUNT) return;
    if (size == 32) mask4(x, y, ICON32[i], 32, 32, c);
    else if (size == 24) mask4(x, y, ICON24[i], 24, 24, c);
    else mask4(x, y, ICON16[i], 16, 16, c);
}

void Gfx::blit(int x, int y, const Color *src, int sw, int sh, int ss)
{
    const Rect q = Rect{x, y, sw, sh}.meet(clip);
    for (int yy = q.y; yy < q.b(); yy++) memcpy(px + yy * stride + q.x, src + (yy - y) * ss + (q.x - x), (size_t)q.w * 2);
}
