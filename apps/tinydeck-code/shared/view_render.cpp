#include "view.h"
#include <stdlib.h>
#include <string.h>

static inline uint16_t C(uint32_t rgb) { return rgb565(rgb); }
static inline uint16_t mix(uint16_t fg, uint16_t bg, int a)   // a 0..32
{
    uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81F, b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81F;
    uint32_t r = (b + (((f - b) * (uint32_t)a) >> 5)) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}

static uint16_t ST565[ST_COUNT];

void vm_init(VModel &m, uint8_t *canvas)
{
    memset(&m, 0, sizeof m);
    m.canvas = canvas;
    for (int i = 0; i < 16; i++) m.pal[i] = C(GX_PAL16[i]);
    for (int i = 0; i < ST_COUNT; i++) ST565[i] = C(ST_RGB[i]);
    m.st.cur_row = 0xFF;
    m.st.mode = MODE_WELCOME;
    if (canvas) memset(canvas, 0, CD_W * CD_H);
}

// ---------------------------------------------------------------- the canvas
static inline void cpx(VModel &m, int x, int y, uint8_t c)
{
    x += m.cam_x; y += m.cam_y;
    if ((unsigned)x < CD_W && (unsigned)y < CD_H) m.canvas[y * CD_W + x] = c & 15;
}
static void chline(VModel &m, int x0, int x1, int y, uint8_t c)
{
    x0 += m.cam_x; x1 += m.cam_x; y += m.cam_y;
    if ((unsigned)y >= CD_H) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < 0) x0 = 0;
    if (x1 >= CD_W) x1 = CD_W - 1;
    if (x0 <= x1) memset(m.canvas + y * CD_W + x0, c & 15, x1 - x0 + 1);
}
static void cline(VModel &m, int x0, int y0, int x1, int y1, uint8_t c)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (int k = 0; k < 2000; k++) {
        cpx(m, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
static void ccirc(VModel &m, int cx, int cy, int r, uint8_t c, bool fill)
{
    if (r < 0) return;
    int x = r, y = 0, e = 1 - r;
    while (x >= y) {
        if (fill) {
            chline(m, cx - x, cx + x, cy + y, c); chline(m, cx - x, cx + x, cy - y, c);
            chline(m, cx - y, cx + y, cy + x, c); chline(m, cx - y, cx + y, cy - x, c);
        } else {
            cpx(m, cx + x, cy + y, c); cpx(m, cx - x, cy + y, c); cpx(m, cx + x, cy - y, c); cpx(m, cx - x, cy - y, c);
            cpx(m, cx + y, cy + x, c); cpx(m, cx - y, cy + x, c); cpx(m, cx + y, cy - x, c); cpx(m, cx - y, cy - x, c);
        }
        y++;
        if (e < 0) e += 2 * y + 1;
        else { x--; e += 2 * (y - x) + 1; }
    }
}
static void ctri(VModel &m, int x0, int y0, int x1, int y1, int x2, int y2, uint8_t c)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
    if (y0 > y2) { int t = y0; y0 = y2; y2 = t; t = x0; x0 = x2; x2 = t; }
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
    if (y2 == y0) { chline(m, x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2), x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2), y0, c); return; }
    for (int y = y0 < -m.cam_y ? -m.cam_y : y0; y <= y2 && y + m.cam_y < CD_H; y++) {
        int xa = x0 + (x2 - x0) * (y - y0) / (y2 - y0);
        int xb = y < y1 ? (y1 == y0 ? x1 : x0 + (x1 - x0) * (y - y0) / (y1 - y0)) : (y2 == y1 ? x1 : x1 + (x2 - x1) * (y - y1) / (y2 - y1));
        chline(m, xa, xb, y, c);
    }
}
static void ctext(VModel &m, int x, int y, const char *s, int n, uint8_t c, int scale)
{
    if (scale < 1) scale = 1;
    for (int k = 0; k < n; k++, x += MONO_W * scale) {
        const uint8_t *g = mono_cell(s[k]);
        for (int j = 0; j < MONO_H; j++)
            for (int i = 0; i < MONO_W; i++) {
                int q = j * MONO_W + i;
                int a = (g[q >> 1] >> ((q & 1) ? 0 : 4)) & 15;
                if (a < 7) continue;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++) cpx(m, x + i * scale + sx, y + j * scale + sy, c);
            }
    }
}
static inline int16_t rd16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

static bool gx_apply(VModel &m, const uint8_t *p, int len, bool *flip)
{
    if (!m.canvas) return false;
    int i = 0;
    while (i < len) {
        uint8_t op = p[i++];
        const uint8_t *a = p + i;
        switch (op) {
            case GX_CLS: if (i + 1 > len) return false; memset(m.canvas, a[0] & 15, CD_W * CD_H); i += 1; break;
            case GX_PSET: if (i + 5 > len) return false; cpx(m, rd16(a), rd16(a + 2), a[4]); i += 5; break;
            case GX_LINE: if (i + 9 > len) return false; cline(m, rd16(a), rd16(a + 2), rd16(a + 4), rd16(a + 6), a[8]); i += 9; break;
            case GX_RECT: case GX_RECTF: {
                if (i + 9 > len) return false;
                int x = rd16(a), y = rd16(a + 2), w = rd16(a + 4), h = rd16(a + 6);
                uint8_t c = a[8];
                if (op == GX_RECTF) for (int yy = y; yy < y + h; yy++) chline(m, x, x + w - 1, yy, c);
                else if (w > 0 && h > 0) { chline(m, x, x + w - 1, y, c); chline(m, x, x + w - 1, y + h - 1, c); cline(m, x, y, x, y + h - 1, c); cline(m, x + w - 1, y, x + w - 1, y + h - 1, c); }
                i += 9;
                break;
            }
            case GX_CIRC: case GX_CIRCF: if (i + 7 > len) return false; ccirc(m, rd16(a), rd16(a + 2), rd16(a + 4), a[6], op == GX_CIRCF); i += 7; break;
            case GX_TEXT: {
                if (i + 7 > len) return false;
                int n = a[6];
                if (i + 7 + n > len) return false;
                ctext(m, rd16(a), rd16(a + 2), (const char *)a + 7, n, a[4], a[5]);
                i += 7 + n;
                break;
            }
            case GX_PAL: if (i + 4 > len) return false; m.pal[a[0] & 15] = C((uint32_t)a[1] << 16 | a[2] << 8 | a[3]); i += 4; break;
            case GX_FLIP: if (flip) *flip = true; break;
            case GX_TRI: if (i + 13 > len) return false; ctri(m, rd16(a), rd16(a + 2), rd16(a + 4), rd16(a + 6), rd16(a + 8), rd16(a + 10), a[12]); i += 13; break;
            case GX_CAMERA: if (i + 4 > len) return false; m.cam_x = (int16_t)-rd16(a); m.cam_y = (int16_t)-rd16(a + 2); i += 4; break;
            default: return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------- messages
bool vm_apply(VModel &m, uint8_t type, const uint8_t *p, int len, bool *flip)
{
    switch (type) {
        case CD_STATE: {
            if (len < (int)sizeof(CdState)) return false;
            memcpy(&m.st, p, sizeof(CdState));
            int i = sizeof(CdState);
            if (m.st.ntabs > 8) m.st.ntabs = 8;
            for (int t = 0; t < m.st.ntabs && i < len; t++) {
                int n = p[i++];
                int k = n < 23 ? n : 23;
                memcpy(m.tab[t], p + i, k);
                m.tab[t][k] = 0;
                i += n;
            }
            return true;
        }
        case CD_ROW: {
            if (len < (int)sizeof(CdRow)) return false;
            CdRow h;
            memcpy(&h, p, sizeof h);
            if (h.row >= CD_ROWS || h.n > CD_COLS + 1 || len < (int)sizeof h + 2 * h.n) return false;
            VRow &r = m.rows[h.row];
            r.h = h;
            memcpy(r.c, p + sizeof h, h.n);
            memcpy(r.s, p + sizeof h + h.n, h.n);
            return true;
        }
        case CD_MINI: {
            if (len < 4) return false;
            int first = p[0] | p[1] << 8, n = p[2] | p[3] << 8;
            if (len < 4 + 2 * n) return false;
            for (int k = 0; k < n && first + k < CD_MINI_H; k++) { m.mini[first + k][0] = p[4 + 2 * k]; m.mini[first + k][1] = p[5 + 2 * k]; }
            return true;
        }
        case CD_OVL: {
            if (len < (int)sizeof(CdOvl)) return false;
            memcpy(&m.ov, p, sizeof(CdOvl));
            int i = sizeof(CdOvl);
            auto str = [&](char *dst, int cap) {
                if (i >= len) { dst[0] = 0; return; }
                int n = p[i++];
                int k = n < cap - 1 ? n : cap - 1;
                if (i + k > len) k = len - i;
                memcpy(dst, p + i, k);
                dst[k] = 0;
                i += n;
            };
            str(m.ov_input, sizeof m.ov_input);
            str(m.ov_title, sizeof m.ov_title);
            if (m.ov.nitems > VM_ITEMS) m.ov.nitems = VM_ITEMS;
            for (int k = 0; k < m.ov.nitems; k++) {
                VItem &it = m.item[k];
                if (i + 5 > len) { m.ov.nitems = k; break; }
                it.icon = p[i];
                it.bits = (uint32_t)p[i + 1] | p[i + 2] << 8 | p[i + 3] << 16 | (uint32_t)p[i + 4] << 24;
                i += 5;
                str(it.label, sizeof it.label);
                str(it.detail, sizeof it.detail);
            }
            return true;
        }
        case CD_GFX: return gx_apply(m, p, len, flip) && false;
    }
    return false;
}

// ---------------------------------------------------------------- drawing helpers
struct Band {
    uint16_t *buf;
    int y0, y1;
    inline bool in(int x, int y) const { return (unsigned)x < CD_W && y >= y0 && y < y1; }
    inline uint16_t &px(int x, int y) const { return buf[(y - y0) * CD_W + x]; }
};
static void fill(const Band &b, int x, int y, int w, int h, uint16_t c)
{
    int ya = y < b.y0 ? b.y0 : y, yb = y + h > b.y1 ? b.y1 : y + h;
    int xa = x < 0 ? 0 : x, xb = x + w > CD_W ? CD_W : x + w;
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) b.px(xx, yy) = c;
}
static void fill_a(const Band &b, int x, int y, int w, int h, uint16_t c, int a)
{
    int ya = y < b.y0 ? b.y0 : y, yb = y + h > b.y1 ? b.y1 : y + h;
    int xa = x < 0 ? 0 : x, xb = x + w > CD_W ? CD_W : x + w;
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) b.px(xx, yy) = mix(c, b.px(xx, yy), a);
}
static void frame(const Band &b, int x, int y, int w, int h, uint16_t c)
{
    fill(b, x, y, w, 1, c); fill(b, x, y + h - 1, w, 1, c); fill(b, x, y, 1, h, c); fill(b, x + w - 1, y, 1, h, c);
}
// a code character (6x12 cell) at x, y (top of the cell)
static inline void glyph(const Band &b, int x, int y, char ch, uint16_t col)
{
    if (ch == ' ' || y >= b.y1 || y + MONO_H <= b.y0) return;
    const uint8_t *g = mono_cell(ch);
    for (int j = 0; j < MONO_H; j++) {
        int yy = y + j;
        if (yy < b.y0 || yy >= b.y1) continue;
        const uint8_t *row = g + j * (MONO_W / 2);
        for (int i = 0; i < MONO_W; i++) {
            int a = (row[i >> 1] >> ((i & 1) ? 0 : 4)) & 15;
            if (!a || (unsigned)(x + i) >= CD_W) continue;
            uint16_t &p = b.px(x + i, yy);
            p = a == 15 ? col : mix(col, p, a * 2 + (a >> 3));
        }
    }
}
static void mono_text(const Band &b, int x, int y, const char *s, uint16_t col, int maxw = 9999)
{
    for (int k = 0; s[k] && k * CD_CW < maxw; k++) glyph(b, x + k * CD_CW, y, s[k], col);
}
static const CFont &UF(int f) { return f == 0 ? FONT_S : f == 1 ? FONT_M : FONT_B; }
static inline int gi(int c) { return c >= 32 && c < 32 + MONO_N ? c - 32 : '?' - 32; }
// interface text: y is the baseline. Characters whose bit is set in hl are drawn in hlcol.
static int ui_text(const Band &b, int x, int y, const char *s, uint16_t col, int font, int maxw = 9999, uint32_t hl = 0, uint16_t hlcol = 0)
{
    const CFont &fn = UF(font);
    int x0 = x;
    for (int k = 0; s[k]; k++) {
        const CGlyph &g = fn.g[gi((uint8_t)s[k])];
        if (x + g.adv - x0 > maxw) {   // no room: an ellipsis
            const CGlyph &e = fn.g[gi((uint8_t)CF_SYM(8))];
            (void)e;
            break;
        }
        uint16_t c = (k < 32 && (hl >> k) & 1) ? hlcol : col;
        int top = y - fn.ascent + g.yo;
        if (top + g.h > b.y0 && top < b.y1)
            for (int j = 0; j < g.h; j++) {
                int yy = top + j;
                if (yy < b.y0 || yy >= b.y1) continue;
                for (int i = 0; i < g.w; i++) {
                    int q = j * g.w + i;
                    int a = (fn.bits[g.off + (q >> 1)] >> ((q & 1) ? 0 : 4)) & 15;
                    int xx = x + g.xo + i;
                    if (!a || (unsigned)xx >= CD_W) continue;
                    b.px(xx, yy) = mix(c, b.px(xx, yy), a * 2 + (a >> 3));
                }
            }
        x += g.adv;
    }
    return x;
}
static void disc(const Band &b, int cx, int cy, int r, uint16_t c)
{
    for (int y = cy - r; y <= cy + r; y++)
        for (int x = cx - r; x <= cx + r; x++) {
            if (!b.in(x, y)) continue;
            int d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (d <= r * r) b.px(x, y) = c;
            else if (d <= r * r + 2 * r) b.px(x, y) = mix(c, b.px(x, y), 14);
        }
}

// a file's icon (like VS Code's Seti icons): Lua a blue moon, Markdown an "M", text lines
static void file_icon(const Band &b, int x, int y, const char *name)
{
    const char *dot = strrchr(name, '.');
    if (dot && !strcmp(dot, ".lua")) {
        disc(b, x + 4, y + 4, 4, C(0x519ABA));
        disc(b, x + 6, y + 2, 1, C(0xFFFFFF));
    } else if (dot && !strcmp(dot, ".md")) {
        ui_text(b, x - 1, y + 8, "M", C(0x519ABA), 2);
    } else {
        for (int k = 0; k < 3; k++) fill(b, x, y + 1 + k * 3, k == 2 ? 5 : 8, 1, C(0x9D9D9D));
    }
}
// a suggestion's kind: VS Code's symbol colours
static void kind_icon(const Band &b, int x, int y, uint8_t icon)
{
    uint32_t col;
    const char *t;
    switch (icon) {
        case IK_FUNC: col = 0xB180D7; t = "f"; break;
        case IK_VAR: col = 0x75BEFF; t = "x"; break;
        case IK_MODULE: col = 0xEE9D28; t = "{}"; break;
        case IK_KEYWORD: col = 0xCCCCCC; t = "k"; break;
        case IK_SNIPPET: col = 0xCCCCCC; t = "[]"; break;
        case IK_CONST: col = 0x75BEFF; t = "#"; break;
        case IK_COMMAND: col = 0x9D9D9D; t = ">"; break;
        case IK_FOLDER: col = 0xC09553; t = "/"; break;
        case IK_FILE: case IK_LUA: case IK_MD: case IK_TEXT: return;
        default: return;
    }
    ui_text(b, x + (strlen(t) > 1 ? -1 : 1), y, t, C(col), 2);
}

// ---------------------------------------------------------------- the editor
static void draw_tabs(const VModel &m, const Band &b)
{
    if (b.y0 >= CD_TABS_H + 1) return;
    fill(b, 0, 0, CD_W, CD_TABS_H, C(UI_CHROME_BG));
    fill(b, 0, CD_TABS_H - 1, CD_W, 1, C(UI_BORDER));
    int x[9];
    int total = tab_layout(m.tab, m.st.ntabs, m.st.active, x);
    // keep the active tab in view
    int shift = 0;
    if (m.st.ntabs && x[m.st.active + 1] > CD_TABS_W) shift = x[m.st.active + 1] - CD_TABS_W;
    (void)total;
    for (int t = 0; t < m.st.ntabs; t++) {
        int x0 = x[t] - shift, w = x[t + 1] - x[t];
        if (x0 + w <= 0 || x0 >= CD_TABS_W) continue;
        if (x0 + w > CD_TABS_W) w = CD_TABS_W - x0;
        bool act = t == m.st.active;
        bool dirty = (m.st.dirty >> t) & 1;
        fill(b, x0, 0, w, CD_TABS_H - (act ? 0 : 1), C(act ? UI_TAB_ACTIVE : UI_TAB_INACT));
        if (act) fill(b, x0, 0, w, 1, C(m.st.focus ? UI_ACCENT : 0x3C3C3C));
        fill(b, x0 + w - 1, 0, 1, CD_TABS_H, C(UI_BORDER));
        file_icon(b, x0 + 8, 7, m.tab[t]);
        ui_text(b, x0 + 21, 15, m.tab[t], C(act ? 0xFFFFFF : UI_TEXT_DIM), 0);
        if (dirty) disc(b, x0 + w - 12, 11, 3, C(act ? 0xFFFFFF : UI_TEXT_DIM));
        else if (act) ui_text(b, x0 + w - 15, 15, "\x83", C(UI_TEXT_DIM), 0);   // the close cross
    }
    // the buttons: run (stop while a program runs) and the command menu
    fill(b, CD_BTN_RUN_X, 0, CD_W - CD_BTN_RUN_X, CD_TABS_H - 1, C(UI_CHROME_BG));
    fill(b, CD_BTN_RUN_X, 0, 1, CD_TABS_H - 1, C(UI_BORDER));
    if (m.st.running) {
        fill(b, CD_BTN_RUN_X + 4, 3, CD_BTN_W - 8, CD_TABS_H - 7, C(UI_RUN));
        fill(b, CD_BTN_RUN_X + CD_BTN_W / 2 - 4, 7, 8, 8, C(0xFFFFFF));   // stop
    } else {
        // play: a triangle, pointing right
        int cx = CD_BTN_RUN_X + CD_BTN_W / 2 - 4, cy = 10;
        for (int dx = 0; dx < 9; dx++) { int half = (9 - dx) * 5 / 9; fill(b, cx + dx, cy - half, 1, 2 * half + 1, C(0x89D185)); }
    }
    for (int k = 0; k < 3; k++) disc(b, CD_BTN_MENU_X + CD_BTN_W / 2 - 6 + k * 6, 11, 1, C(UI_TEXT));   // the menu: three dots
}

static void draw_code(const VModel &m, const Band &b, uint32_t ms)
{
    const CdState &st = m.st;
    int r0 = (b.y0 - CD_CODE_Y) / CD_LH, r1 = (b.y1 - 1 - CD_CODE_Y) / CD_LH;
    if (r0 < 0) r0 = 0;
    if (r1 >= CD_ROWS) r1 = CD_ROWS - 1;
    // the strip between the tabs and the code
    if (b.y0 < CD_CODE_Y) fill(b, 0, CD_TABS_H, CD_W, CD_CODE_Y - CD_TABS_H, C(UI_EDITOR_BG));
    bool has_sel = false;
    for (int r = 0; r < CD_ROWS; r++) if (m.rows[r].h.sel0 != 0xFF && m.rows[r].h.lineno) has_sel = true;
    for (int r = r0; r <= r1; r++) {
        const VRow &row = m.rows[r];
        int y = CD_CODE_Y + r * CD_LH;
        if (y >= b.y1 || y + CD_LH <= b.y0) continue;
        fill(b, 0, y, CD_MINI_X, CD_LH, C(UI_EDITOR_BG));
        if (!row.h.lineno) continue;
        // the line
        if (row.h.flags & RF_RUNLINE) fill(b, 0, y, CD_MINI_X, CD_LH, C(0x4B1818));
        else if ((row.h.flags & RF_CURRENT) && !has_sel) {
            fill(b, CD_GUT_W + 2, y, CD_MINI_X - CD_GUT_W - 2, 1, C(UI_LINE_HI));
            fill(b, CD_GUT_W + 2, y + CD_LH - 1, CD_MINI_X - CD_GUT_W - 2, 1, C(UI_LINE_HI));
        }
        // the gutter
        char num[8];
        int ln = row.h.lineno, k = 0;
        char tmp[8];
        while (ln) { tmp[k++] = (char)('0' + ln % 10); ln /= 10; }
        for (int i = 0; i < k; i++) num[i] = tmp[k - 1 - i];
        num[k] = 0;
        mono_text(b, CD_GUT_W - 4 - k * CD_CW, y, num, C((row.h.flags & RF_CURRENT) ? UI_LINENO_ACT : UI_LINENO));
        if (row.h.flags & RF_ERROR) disc(b, 4, y + 6, 2, C(UI_ERROR));
        int tx = CD_TEXT_X;
        // the selection and search matches
        if (row.h.sel0 != 0xFF) {
            int a = row.h.sel0, e = row.h.sel1 == 0xFF ? CD_COLS + 1 : row.h.sel1;
            fill(b, tx + a * CD_CW, y, (e - a) * CD_CW + (row.h.sel1 == 0xFF ? 0 : 0), CD_LH, C(st.focus ? UI_SELECTION : UI_SEL_INACT));
        }
        if (row.h.find0 != 0xFF) {
            fill(b, tx + row.h.find0 * CD_CW, y, (row.h.find1 - row.h.find0) * CD_CW, CD_LH, C(UI_FIND_MATCH));
            frame(b, tx + row.h.find0 * CD_CW, y, (row.h.find1 - row.h.find0) * CD_CW, CD_LH, C(0xD18616));
        }
        // indent guides
        for (int g = 0; g < row.h.indent; g += 2) {
            int gx = tx + (g - st.hscroll) * CD_CW;
            if (gx >= tx && g < row.h.indent) fill(b, gx, y, 1, CD_LH, C(UI_GUIDE));
        }
        // brackets
        for (int k2 = 0; k2 < 2; k2++)
            if (st.br_row[k2] == r && st.br_col[k2] != 0xFF) {
                fill_a(b, tx + st.br_col[k2] * CD_CW, y + 1, CD_CW, CD_LH - 2, C(0x006400), 6);
                frame(b, tx + st.br_col[k2] * CD_CW, y + 1, CD_CW, CD_LH - 2, C(UI_BRACKET));
            }
        // the text
        for (int i = 0; i < row.h.n && i < CD_COLS; i++) glyph(b, tx + i * CD_CW, y, row.c[i], ST565[row.s[i] < ST_COUNT ? row.s[i] : 0]);
        if (row.h.n > CD_COLS) glyph(b, tx + CD_COLS * CD_CW - 2, y, CF_SYM(4), C(UI_LINENO));
        // a squiggle under the error
        if (row.h.err0 != 0xFF) {
            int xa = tx + row.h.err0 * CD_CW, xb = tx + (row.h.err1 > row.h.err0 ? row.h.err1 : row.h.err0 + 1) * CD_CW;
            for (int x = xa; x < xb && x < CD_MINI_X; x++) {
                int yy = y + CD_LH - 2 + (((x - xa) >> 1) & 1 ? 0 : 1) - 1;
                if (b.in(x, yy)) b.px(x, yy) = C(UI_ERROR);
            }
        }
    }
    // rows below the last
    int ylast = CD_CODE_Y + CD_ROWS * CD_LH;
    if (b.y1 > ylast) fill(b, 0, ylast, CD_MINI_X, CD_H - ylast, C(UI_EDITOR_BG));
    // the cursor
    if (st.cur_row < CD_ROWS && st.cur_col <= CD_COLS) {
        bool on = !st.focus || (ms / 530) % 2 == 0;
        int cx = CD_TEXT_X + st.cur_col * CD_CW - 1, cy = CD_CODE_Y + st.cur_row * CD_LH;
        if (on) fill(b, cx, cy, 2, CD_LH, C(st.focus ? 0xAEAFAD : 0x5A5A5A));
    }
    // a shadow when scrolled sideways
    if (st.hscroll) for (int k = 0; k < 4; k++) fill_a(b, CD_TEXT_X - 2 + k, CD_CODE_Y, 1, CD_ROWS * CD_LH, 0, 16 - k * 4);
}

static void draw_minimap(const VModel &m, const Band &b)
{
    int y0 = CD_CODE_Y, h = CD_MINI_H;
    if (b.y1 <= y0 && b.y0 >= y0 + h) return;
    fill(b, CD_MINI_X, y0 > b.y0 ? y0 : b.y0, CD_W - CD_MINI_X, 0, 0);
    for (int y = b.y0 < y0 ? y0 : b.y0; y < b.y1 && y < y0 + h; y++) {
        uint16_t *row = &b.px(CD_MINI_X, y);
        for (int x = 0; x < CD_W - CD_MINI_X; x++) row[x] = C(UI_EDITOR_BG);
        row[0] = C(0x2B2B2B);
        int k = y - y0;
        int off = m.mini[k][0] >> 4, w = m.mini[k][0] & 15, s = m.mini[k][1];
        if (s == 0xFF) { for (int x = 1; x < CD_W - CD_MINI_X; x++) row[x] = C(UI_ERROR); continue; }
        uint16_t c = mix(ST565[s < ST_COUNT ? s : 0], C(UI_EDITOR_BG), 18);
        for (int x = off; x < off + w && x + 2 < CD_W - CD_MINI_X; x++) row[2 + x] = c;
    }
    // the visible part
    const CdState &st = m.st;
    if (st.total) {
        int total = st.total;
        float per = total <= CD_MINI_H / 2 ? 2.0f : (float)CD_MINI_H / total;
        int sy = y0 + (int)(st.top * per), sh = (int)(CD_ROWS * per);
        if (sh < 6) sh = 6;
        if (sy + sh > y0 + h) sy = y0 + h - sh;
        if (total > CD_ROWS || per < 2) fill_a(b, CD_MINI_X + 1, sy, CD_W - CD_MINI_X - 1, sh, C(0x797979), 7);
    }
}

// ---------------------------------------------------------------- the pop-ups
static void shadow(const Band &b, int x, int y, int w, int h)
{
    for (int k = 1; k <= 4; k++) fill_a(b, x - k + 2, y + h + k - 1, w + 2 * k - 4, 1, 0, 14 - k * 3);
    for (int k = 1; k <= 3; k++) { fill_a(b, x - k, y + 2, 1, h, 0, 12 - k * 3); fill_a(b, x + w + k - 1, y + 2, 1, h, 0, 12 - k * 3); }
}
static void item_row(const Band &b, int x, int y, int w, int h, const VItem &it, bool sel, bool focus, bool compact)
{
    if (sel) {
        fill(b, x, y, w, h, C(focus ? UI_LIST_SEL : 0x37373D));
        if (focus) frame(b, x, y, w, h, C(UI_ACCENT));
    }
    int tx = x + 6;
    if (it.icon == IK_LUA || it.icon == IK_MD || it.icon == IK_TEXT || it.icon == IK_FILE) { file_icon(b, tx, y + (h - 9) / 2, it.label); tx += 14; }
    else if (it.icon != IK_NONE) { kind_icon(b, tx, y + h - 4, it.icon); tx += 14; }
    int dw = it.detail[0] ? ui_text_w(it.detail, 0) : 0;
    int room = w - (tx - x) - 8;
    if (dw > room / 2 && !sel) dw = 0;
    if (dw > room - 40) dw = room - 40 > 0 ? room - 40 : 0;
    ui_text(b, tx, y + h - 4, it.label, C(sel ? 0xFFFFFF : UI_TEXT), compact ? 0 : 1, room - dw - 6, it.bits, C(UI_MATCH_HL));
    if (dw) ui_text(b, x + w - dw - 6, y + h - 4, it.detail, C(UI_TEXT_DIM), 0, dw);
}

static void draw_overlay(const VModel &m, const Band &b, uint32_t ms)
{
    const CdOvl &o = m.ov;
    switch (o.kind) {
        case OV_PALETTE: case OV_QUICKOPEN: case OV_GOTO: case OV_INPUT: {
            OvlGeom G = ovl_geom(o);
            int w = G.w, x = G.x, y = G.y, ih = 18;
            int n = o.nitems, rowh = G.rowh;
            int h = G.h;
            if (b.y0 >= y + h + 6) return;
            shadow(b, x, y, w, h);
            fill(b, x, y, w, h, C(UI_WIDGET_BG));
            frame(b, x, y, w, h, C(0x454545));
            // the input
            int ix = x + 6, iy = y + 6;
            fill(b, ix, iy, w - 12, ih, C(UI_INPUT_BG));
            frame(b, ix, iy, w - 12, ih, C(UI_ACCENT));
            int ex = ui_text(b, ix + 5, iy + 13, m.ov_input, C(0xFFFFFF), 1, w - 24);
            if (!m.ov_input[0] && m.ov_title[0] && o.kind != OV_INPUT) ui_text(b, ix + 5, iy + 13, m.ov_title, C(0x989898), 1, w - 24);
            if ((ms / 530) % 2 == 0) {
                // the caret: after o.caret characters
                char tmp[64];
                int k = o.caret < sizeof tmp - 1 ? o.caret : sizeof tmp - 1;
                memcpy(tmp, m.ov_input, k);
                tmp[k] = 0;
                int cx = ix + 5 + ui_text_w(tmp, 1);
                (void)ex;
                fill(b, cx, iy + 3, 1, ih - 6, C(0xFFFFFF));
            }
            int ly = iy + ih + 4;
            if (o.kind == OV_INPUT || o.kind == OV_GOTO || !n) {
                ui_text(b, x + 10, ly + 12, o.kind == OV_INPUT ? m.ov_title : (n ? "" : (o.kind == OV_QUICKOPEN || o.kind == OV_PALETTE ? "No matching results" : m.ov_title)), C(UI_TEXT_DIM), 0, w - 20);
                ly += 18;
            }
            for (int k = 0; k < n; k++) item_row(b, G.row_x, G.list_y + k * rowh, G.row_w, rowh, m.item[k], k == o.sel - o.first, true, false);
            (void)ly;
            // "more" hint
            if (o.total > n) {
                char t[24];
                int a = o.first + 1, e = o.first + n, tt = o.total;
                int q = 0;
                auto put = [&](int v) { char d[8]; int k2 = 0; do { d[k2++] = (char)('0' + v % 10); v /= 10; } while (v); while (k2) t[q++] = d[--k2]; };
                put(a); t[q++] = '-'; put(e); t[q++] = ' '; t[q++] = 'o'; t[q++] = 'f'; t[q++] = ' '; put(tt); t[q] = 0;
                ui_text(b, x + w - ui_text_w(t, 0) - 10, iy + 13, t, C(UI_TEXT_DIM), 0);
            }
            break;
        }
        case OV_COMPLETE: {
            int n = o.nitems;
            if (!n) return;
            OvlGeom G = ovl_geom(o);
            int rowh = G.rowh, w = G.w, h = G.h, x = G.x, y = G.y;
            if (b.y1 <= y - 4 || b.y0 >= y + h + 6) return;
            shadow(b, x, y, w, h);
            fill(b, x, y, w, h, C(UI_WIDGET_BG));
            frame(b, x, y, w, h, C(0x454545));
            for (int k = 0; k < n; k++) item_row(b, x + 1, y + 1 + k * rowh, w - 2, rowh, m.item[k], k == o.sel - o.first, true, true);
            // the selected suggestion's details below
            if (m.ov_title[0]) {
                int dh = 18, dy = y + h + 2;
                if (dy + dh > CD_H) dy = y - dh - 2;
                fill(b, x, dy, w, dh, C(UI_WIDGET_BG));
                frame(b, x, dy, w, dh, C(0x454545));
                ui_text(b, x + 6, dy + 13, m.ov_title, C(UI_TEXT), 0, w - 12);
            }
            break;
        }
        case OV_FIND: {
            bool rep = m.ov_title[0] != 0 || o.anchor_row == 1;
            OvlGeom G = ovl_geom(o);
            int w = G.w, h = G.h, x = G.x, y = G.y;
            if (b.y0 >= y + h + 6) return;
            shadow(b, x, y, w, h);
            fill(b, x, y, w, h, C(UI_WIDGET_BG));
            fill(b, x, y, 3, h, C(0x454545));
            int ix = x + 8, iw = 128;
            for (int k = 0; k < (rep ? 2 : 1); k++) {
                int iy = y + 5 + k * 22;
                bool act = (o.caret & 0x80) ? k == 1 : k == 0;
                fill(b, ix, iy, iw, 18, C(UI_INPUT_BG));
                if (act) frame(b, ix, iy, iw, 18, C(UI_ACCENT));
                const char *s = k ? m.ov_title : m.ov_input;
                if (!s[0]) ui_text(b, ix + 4, iy + 13, k ? "Replace" : "Find", C(0x989898), 0);
                int ex = ui_text(b, ix + 4, iy + 13, s, C(0xFFFFFF), 0, iw - 8);
                if (act && (ms / 530) % 2 == 0) fill(b, ex + 1, iy + 3, 1, 12, C(0xFFFFFF));
            }
            // the match case toggle, the count, the arrows
            int ax = ix + iw - 22;
            if (o.anchor_col & 1) { fill(b, ax, y + 7, 18, 14, C(0x0B4A7F)); frame(b, ax, y + 7, 18, 14, C(UI_ACCENT)); }
            ui_text(b, ax + 2, y + 18, "Aa", C(UI_TEXT), 0);
            const char *cnt = m.item[0].label;
            ui_text(b, ix + iw + 6, y + 18, o.nitems ? cnt : "No results", C(o.total || !m.ov_input[0] ? UI_TEXT : UI_ERROR), 0, find_key_x(G, 0) - (ix + iw + 8));
            static const char *const KEYS[3] = {"\x8a", "\x8b", "\x83"};   // previous, next, close
            for (int k = 0; k < 3; k++) {
                int kx = find_key_x(G, k);
                fill(b, kx + 1, y + 4, FIND_KEY - 2, FIND_KEY - 2, C(0x2C2C2C));
                ui_text(b, kx + FIND_KEY / 2 - ui_text_w(KEYS[k], 0) / 2, y + 18, KEYS[k], C(UI_TEXT), 0);
            }
            if (rep) ui_text(b, ix + iw + 6, y + 40, "Enter / Ctrl+Enter: all", C(UI_TEXT_DIM), 0, w - iw - 20);
            break;
        }
        case OV_MESSAGE: {
            // a notification at the bottom right
            int n = o.nitems;
            OvlGeom G = ovl_geom(o);
            int w = G.w, h = G.h, x = G.x, y = G.y;
            if (b.y1 <= y - 4) return;
            shadow(b, x, y, w, h);
            fill(b, x, y, w, h, C(UI_WIDGET_BG));
            frame(b, x, y, w, h, C(0x454545));
            uint32_t ic = o.anchor_row == 2 ? UI_ERROR : o.anchor_row == 1 ? UI_WARN : 0x3794FF;
            disc(b, x + 13, y + 12, 6, C(ic));
            ui_text(b, x + 10, y + 16, o.anchor_row == 2 ? "\x83" : o.anchor_row == 1 ? "!" : "i", C(0x1F1F1F), 2);
            ui_text(b, x + 26, y + 16, m.ov_title, C(UI_TEXT), 0, w - 34);
            for (int k = 0; k < n; k++) ui_text(b, x + 26, y + 30 + k * 13, m.item[k].label, C(UI_TEXT_DIM), 0, w - 34);
            break;
        }
        case OV_CONFIRM: {
            int n = o.nitems;
            OvlGeom G = ovl_geom(o);
            int w = G.w, h = G.h, x = G.x, y = G.y;
            if (b.y1 <= y - 4 || b.y0 >= y + h + 6) return;
            fill_a(b, 0, b.y0, CD_W, b.y1 - b.y0, 0, 12);
            shadow(b, x, y, w, h);
            fill(b, x, y, w, h, C(UI_WIDGET_BG));
            frame(b, x, y, w, h, C(0x454545));
            disc(b, x + 16, y + 17, 7, C(UI_WARN));
            ui_text(b, x + 14, y + 21, "!", C(0x1F1F1F), 2);
            ui_text(b, x + 30, y + 21, m.ov_title, C(0xFFFFFF), 1, w - 38);
            ui_text(b, x + 30, y + 37, m.ov_input, C(UI_TEXT_DIM), 0, w - 38);
            const char *labels[VM_ITEMS];
            for (int k = 0; k < n && k < VM_ITEMS; k++) labels[k] = m.item[k].label;
            for (int k = 0; k < n && k < VM_ITEMS; k++) {
                int bx, bw;
                confirm_btn(G, labels, n, k, &bx, &bw);
                bool s = k == o.sel;
                int by = y + h - CONFIRM_BTN_H - 8;
                fill(b, bx, by, bw, CONFIRM_BTN_H, C(s ? UI_ACCENT : 0x313131));
                if (s) frame(b, bx, by, bw, CONFIRM_BTN_H, C(0x4DAAFC));
                ui_text(b, bx + bw / 2 - ui_text_w(labels[k], 0) / 2, by + 16, labels[k], C(0xFFFFFF), 0);
            }
            break;
        }
    }
}

// ---------------------------------------------------------------- the welcome page (nothing open)
static void draw_welcome(const VModel &m, const Band &b)
{
    (void)m;
    fill(b, 0, b.y0, CD_W, b.y1 - b.y0, C(UI_EDITOR_BG));
    // a big faint logo: brackets and a cursor
    int lx = 160, ly = 120;
    for (int k = 0; k < 3; k++) {
        fill(b, lx - 58 + k, ly - 34 + k * 0, 3, 68, C(0x262626));
    }
    ui_text(b, 22, 52, "TinyDeck Code", C(0xE0E0E0), 1);
    ui_text(b, 22, 68, "Editing evolved, pocket sized", C(UI_TEXT_DIM), 0);
    ui_text(b, 22, 90, "Start", C(0xE0E0E0), 2);
    // tap one, or use its keys
    struct L { const char *a, *k; };
    static const L S[CD_WEL_N] = {{"New File...", "Ctrl+N"}, {"Open File...", "Ctrl+P"}, {"The Examples", "Alt+E"}, {"All Commands", "Alt+P"}};
    for (int i = 0; i < CD_WEL_N; i++) {
        int y = CD_WEL_Y + i * (CD_WEL_H + 4);
        fill(b, CD_WEL_X, y, CD_WEL_W, CD_WEL_H, C(0x262626));
        fill(b, CD_WEL_X, y, 2, CD_WEL_H, C(0x4DAAFC));
        ui_text(b, CD_WEL_X + 12, y + 17, S[i].a, C(0x4DAAFC), 1);
        ui_text(b, CD_WEL_X + CD_WEL_W - 8 - ui_text_w(S[i].k, 0), y + 17, S[i].k, C(UI_TEXT_DIM), 0);
    }
    ui_text(b, 212, 112, "Lua 5.4: programs", C(UI_TEXT_DIM), 0);
    ui_text(b, 212, 126, "draw on this screen", C(UI_TEXT_DIM), 0);
    ui_text(b, 212, 140, "and the Cardputer's.", C(UI_TEXT_DIM), 0);
    ui_text(b, 212, 162, "\x8f runs, \x90 stops", C(UI_TEXT_DIM), 0);
}

void vm_band(const VModel &m, uint16_t *out, int y0, int y1, bool swap, uint32_t ms)
{
    Band b{out, y0, y1};
    if (m.st.mode == MODE_CANVAS && m.canvas) {
        for (int y = y0; y < y1; y++) {
            const uint8_t *src = m.canvas + y * CD_W;
            uint16_t *dst = out + (y - y0) * CD_W;
            for (int x = 0; x < CD_W; x++) dst[x] = m.pal[src[x]];
        }
        // the stop key (or, once the program ended, the way back to the editor), over the picture
        if (y1 > CD_STOP_Y && y0 < CD_STOP_Y + CD_STOP_H) {
            fill_a(b, CD_STOP_X, CD_STOP_Y, CD_STOP_W, CD_STOP_H, 0, 20);
            if (m.st.running) fill(b, CD_STOP_X + CD_STOP_W / 2 - 5, CD_STOP_Y + CD_STOP_H / 2 - 5, 10, 10, C(0xFFFFFF));
            else ui_text(b, CD_STOP_X + CD_STOP_W / 2 - 4, CD_STOP_Y + 17, "\x83", C(0xFFFFFF), 1);
        }
    } else if (m.st.mode == MODE_WELCOME || !m.st.ntabs) {
        draw_welcome(m, b);
        draw_overlay(m, b, ms);
    } else {
        draw_tabs(m, b);
        draw_code(m, b, ms);
        draw_minimap(m, b);
        draw_overlay(m, b, ms);
    }
    if (m.st.mode != MODE_CANVAS && m.ov.kind == OV_NONE) (void)0;
    if (swap)
        for (int i = 0; i < CD_W * (y1 - y0); i++) out[i] = (uint16_t)(out[i] << 8 | out[i] >> 8);
}
