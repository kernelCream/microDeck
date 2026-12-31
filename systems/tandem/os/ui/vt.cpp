#include "vt.h"
#include "fonts.h"
#include <stdio.h>
#include <initializer_list>

namespace vt {

// DEC special graphics (ESC ( 0): the line-drawing set used by curses programs
static const uint16_t DEC[32] = {0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba,
                                 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534, 0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7, ' '};

uint8_t Term::glyph_of(uint32_t cp)
{
    if (cp >= 0x20 && cp < 0x7f) return (uint8_t)(cp - 0x20);
    int lo = 0, hi = FONT_NCPS - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (FONT_CPS[m] == cp) return (uint8_t)m;
        if (FONT_CPS[m] < cp) lo = m + 1;
        else hi = m - 1;
    }
    // close substitutes
    if (cp >= 0x2500 && cp <= 0x257f) {
        if (cp == 0x2504 || cp == 0x2508 || cp == 0x254c) return glyph_of(0x2500);
        if (cp == 0x2506 || cp == 0x250a || cp == 0x254e) return glyph_of(0x2502);
        return glyph_of('+');
    }
    return (uint8_t)('?' - 0x20);
}

uint32_t Term::cp_of(uint8_t g) { return g < FONT_NCPS ? FONT_CPS[g] : '?'; }

uint32_t Term::rgb_of(uint8_t i)
{
    static const uint32_t base[16] = {0x000000, 0xcd3131, 0x0dbc79, 0xe5e510, 0x2472c8, 0xbc3fbc, 0x11a8cd, 0xe5e5e5,
                                      0x666666, 0xf14c4c, 0x23d18b, 0xf5f543, 0x3b8eea, 0xd670d6, 0x29b8db, 0xffffff};
    if (i < 16) return base[i];
    if (i >= 232) {
        int v = 8 + (i - 232) * 10;
        return (uint32_t)(v << 16 | v << 8 | v);
    }
    int n = i - 16;
    static const int lv[6] = {0, 95, 135, 175, 215, 255};
    return (uint32_t)(lv[n / 36] << 16 | lv[n / 6 % 6] << 8 | lv[n % 6]);
}

uint8_t Term::nearest(int r, int g, int b)
{
    auto q = [](int v) { return v < 48 ? 0 : v < 115 ? 1 : (v - 35) / 40; };
    int qr = q(r), qg = q(g), qb = q(b);
    uint8_t cube = (uint8_t)(16 + qr * 36 + qg * 6 + qb);
    // a grey may be closer
    int avg = (r + g + b) / 3;
    int gi = avg > 238 ? 23 : (avg - 3) / 10;
    if (gi < 0) gi = 0;
    uint8_t grey = (uint8_t)(232 + gi);
    auto dist = [&](uint8_t idx) {
        uint32_t c = rgb_of(idx);
        int dr = (int)(c >> 16) - r, dg = (int)(c >> 8 & 255) - g, db = (int)(c & 255) - b;
        return dr * dr + dg * dg + db * db;
    };
    return dist(grey) < dist(cube) ? grey : cube;
}

Cell Term::blank() const
{
    // erased cells take the current background (xterm's back-colour-erase)
    Cell c;
    c.ch = 0;
    c.attr = (uint8_t)(A_DEFFG | (attr & A_DEFBG));
    c.fg = 7;
    c.bg = bg;
    return c;
}

void Term::init(int r, int c)
{
    rows = r < 1 ? 1 : r > MAXR ? MAXR : r;
    cols = c < 1 ? 1 : c > MAXC ? MAXC : c;
    reset();
}

void Term::reset()
{
    attr = A_DEFFG | A_DEFBG;
    fg = 7, bg = 0;
    x = y = 0;
    pending_wrap = false;
    top = 0, bot = rows - 1;
    autowrap = true, origin = false, insert = false, cursor_on = true, app_cursor = false, app_keypad = false, reverse_screen = false, bracketed_paste = false;
    charset[0] = charset[1] = 0;
    gl = 0;
    for (int i = 0; i < MAXC; i++) tabs[i] = i % 8 == 0;
    alt = false;
    buf = main_buf;
    Cell b = blank();
    for (int i = 0; i < MAXR * MAXC; i++) main_buf[i] = alt_buf[i] = b;
    saved = {0, 0, attr, fg, bg, {0, 0}, 0, false, false};
    saved_alt = saved;
    state = 0;
    title[0] = 0;
    all_dirty = true;
}

void Term::resize(int r, int c)
{
    r = r < 2 ? 2 : r > MAXR ? MAXR : r;
    c = c < 10 ? 10 : c > MAXC ? MAXC : c;
    if (r == rows && c == cols) return;
    // keep the bottom of the screen when it shrinks (where the prompt is)
    if (r < rows && y >= r) {
        int shift = y - r + 1;
        if (scroll_out && !alt) for (int k = 0; k < shift; k++) scroll_out(ctx, main_buf + k * MAXC, cols);
        for (Cell *b : {main_buf, alt_buf}) {
            for (int k = 0; k < rows - shift; k++) memcpy(b + k * MAXC, b + (k + shift) * MAXC, sizeof(Cell) * MAXC);
        }
        y -= shift;
    }
    Cell bl = blank();
    for (Cell *b : {main_buf, alt_buf})
        for (int rr = 0; rr < MAXR; rr++)
            for (int cc = 0; cc < MAXC; cc++)
                if (rr >= r || cc >= c || rr >= rows || cc >= cols) b[rr * MAXC + cc] = bl;
    rows = r, cols = c;
    top = 0, bot = rows - 1;
    if (x >= cols) x = cols - 1;
    if (y >= rows) y = rows - 1;
    pending_wrap = false;
    all_dirty = true;
}

void Term::respond(const char *s)
{
    if (reply) reply(ctx, s, strlen(s));
}

void Term::clear_cells(int r, int c0, int c1)
{
    if (r < 0 || r >= rows) return;
    if (c0 < 0) c0 = 0;
    if (c1 > cols) c1 = cols;
    Cell b = blank();
    Cell *rw = row(r);
    for (int i = c0; i < c1; i++) rw[i] = b;
    touch(r);
}

void Term::index_up(int n)
{
    // scroll the region up by n lines
    for (int k = 0; k < n; k++) {
        if (top == 0 && bot == rows - 1 && !alt && scroll_out) scroll_out(ctx, row(0), cols);
        for (int r = top; r < bot; r++) memcpy(row(r), row(r + 1), sizeof(Cell) * MAXC);
        clear_cells(bot, 0, cols);
    }
    for (int r = top; r <= bot; r++) touch(r);
}

void Term::index_down(int n)
{
    for (int k = 0; k < n; k++) {
        for (int r = bot; r > top; r--) memcpy(row(r), row(r - 1), sizeof(Cell) * MAXC);
        clear_cells(top, 0, cols);
    }
    for (int r = top; r <= bot; r++) touch(r);
}

void Term::linefeed()
{
    if (y == bot) index_up();
    else if (y < rows - 1) y++;
    touch(y);
}

void Term::save_cursor()
{
    Saved &s = alt ? saved_alt : saved;
    s = {x, y, attr, fg, bg, {charset[0], charset[1]}, gl, origin, pending_wrap};
}

void Term::restore_cursor()
{
    Saved &s = alt ? saved_alt : saved;
    touch(y);
    x = s.x < cols ? s.x : cols - 1;
    y = s.y < rows ? s.y : rows - 1;
    attr = s.attr, fg = s.fg, bg = s.bg;
    charset[0] = s.charset[0], charset[1] = s.charset[1];
    gl = s.gl;
    origin = s.origin;
    pending_wrap = s.pending;
    touch(y);
}

void Term::put(uint32_t cp)
{
    if (charset[gl] == 1 && cp >= 0x5f && cp <= 0x7e) cp = DEC[cp - 0x5f];
    if (pending_wrap && autowrap) {
        x = 0;
        linefeed();
        pending_wrap = false;
    }
    Cell *rw = row(y);
    if (insert) {
        for (int i = cols - 1; i > x; i--) rw[i] = rw[i - 1];
    }
    Cell &c = rw[x];
    c.ch = glyph_of(cp);
    c.attr = attr;
    c.fg = fg;
    c.bg = bg;
    last_glyph = (uint16_t)cp;
    touch(y);
    // wide characters take two cells: the second is blank
    bool wide = (cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) || (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
                (cp >= 0xFF00 && cp <= 0xFF60) || (cp >= 0x1F300 && cp <= 0x1FAFF);
    if (wide && x + 1 < cols) {
        x++;
        rw[x] = c;
        rw[x].ch = 0;
    }
    if (x < cols - 1) x++;
    else pending_wrap = true;
}

void Term::sgr()
{
    if (nparams == 0) { attr = A_DEFFG | A_DEFBG; fg = 7; bg = 0; return; }
    for (int i = 0; i < nparams; i++) {
        int v = params[i] < 0 ? 0 : params[i];
        switch (v) {
            case 0: attr = A_DEFFG | A_DEFBG; fg = 7; bg = 0; break;
            case 1: attr |= A_BOLD; break;
            case 2: attr |= A_DIM; break;
            case 4: attr |= A_UNDER; break;
            case 5: case 6: attr |= A_BLINK; break;
            case 7: attr |= A_REV; break;
            case 8: attr |= A_INVIS; break;
            case 21: attr |= A_UNDER; break;
            case 22: attr &= ~(A_BOLD | A_DIM); break;
            case 24: attr &= ~A_UNDER; break;
            case 25: attr &= ~A_BLINK; break;
            case 27: attr &= ~A_REV; break;
            case 28: attr &= ~A_INVIS; break;
            case 39: attr |= A_DEFFG; fg = 7; break;
            case 49: attr |= A_DEFBG; bg = 0; break;
            case 38: case 48: {
                bool isfg = v == 38;
                uint8_t col = 0;
                if (i + 2 < nparams && params[i + 1] == 5) { col = (uint8_t)params[i + 2]; i += 2; }
                else if (i + 4 < nparams && params[i + 1] == 2) { col = nearest(params[i + 2], params[i + 3], params[i + 4]); i += 4; }
                else break;
                if (isfg) { fg = col; attr &= ~A_DEFFG; }
                else { bg = col; attr &= ~A_DEFBG; }
                break;
            }
            default:
                if (v >= 30 && v <= 37) { fg = (uint8_t)(v - 30); attr &= ~A_DEFFG; }
                else if (v >= 40 && v <= 47) { bg = (uint8_t)(v - 40); attr &= ~A_DEFBG; }
                else if (v >= 90 && v <= 97) { fg = (uint8_t)(v - 90 + 8); attr &= ~A_DEFFG; }
                else if (v >= 100 && v <= 107) { bg = (uint8_t)(v - 100 + 8); attr &= ~A_DEFBG; }
        }
    }
}

void Term::set_mode(bool on)
{
    for (int i = 0; i < (nparams ? nparams : 1); i++) {
        int m = nparams ? params[i] : 0;
        if (priv == '?') {
            switch (m) {
                case 1: app_cursor = on; break;
                case 5: reverse_screen = on; all_dirty = true; break;
                case 6: origin = on; x = 0; y = on ? top : 0; break;
                case 7: autowrap = on; break;
                case 25: cursor_on = on; touch(y); break;
                case 47: case 1047: case 1049:
                    if (on == alt) break;
                    if (m == 1049 && on) save_cursor();
                    alt = on;
                    buf = alt ? alt_buf : main_buf;
                    if (on) for (int r = 0; r < rows; r++) clear_cells(r, 0, cols);
                    if (m == 1049 && !on) restore_cursor();
                    all_dirty = true;
                    break;
                case 1048: if (on) save_cursor(); else restore_cursor(); break;
                case 2004: bracketed_paste = on; break;
                default: break;
            }
        } else {
            if (m == 4) insert = on;
            else if (m == 20) lnm = on;
        }
    }
}

void Term::csi(char f)
{
    int n;
    switch (f) {
        case '@': n = p(0, 1); { Cell *rw = row(y); for (int i = cols - 1; i >= x; i--) rw[i] = i - n >= x ? rw[i - n] : blank(); touch(y); } break;
        case 'A': y -= p(0, 1); if (y < (origin ? top : 0)) y = origin ? top : 0; if (y < top && y + p(0, 1) >= top) y = top; break;
        case 'B': case 'e': y += p(0, 1); if (y > (origin ? bot : rows - 1)) y = origin ? bot : rows - 1; break;
        case 'C': case 'a': x += p(0, 1); if (x >= cols) x = cols - 1; break;
        case 'D': x -= p(0, 1); if (x < 0) x = 0; break;
        case 'E': y += p(0, 1); if (y > bot) y = bot; x = 0; break;
        case 'F': y -= p(0, 1); if (y < top) y = top; x = 0; break;
        case 'G': case '`': x = p(0, 1) - 1; if (x >= cols) x = cols - 1; break;
        case 'H': case 'f':
            y = p(0, 1) - 1 + (origin ? top : 0);
            x = p(1, 1) - 1;
            if (y >= rows) y = rows - 1;
            if (x >= cols) x = cols - 1;
            break;
        case 'I': for (int k = 0; k < p(0, 1); k++) { do x++; while (x < cols - 1 && !tabs[x]); } if (x >= cols) x = cols - 1; break;
        case 'Z': for (int k = 0; k < p(0, 1); k++) { do x--; while (x > 0 && !tabs[x]); } if (x < 0) x = 0; break;
        case 'J': {
            int m = nparams ? params[0] : 0;
            if (m == 0) { clear_cells(y, x, cols); for (int r = y + 1; r < rows; r++) clear_cells(r, 0, cols); }
            else if (m == 1) { for (int r = 0; r < y; r++) clear_cells(r, 0, cols); clear_cells(y, 0, x + 1); }
            else if (m == 2 || m == 3) for (int r = 0; r < rows; r++) clear_cells(r, 0, cols);
            break;
        }
        case 'K': {
            int m = nparams ? params[0] : 0;
            if (m == 0) clear_cells(y, x, cols);
            else if (m == 1) clear_cells(y, 0, x + 1);
            else clear_cells(y, 0, cols);
            break;
        }
        case 'L': if (y >= top && y <= bot) { int st = top; top = y; index_down(p(0, 1) > bot - y + 1 ? bot - y + 1 : p(0, 1)); top = st; x = 0; } break;
        case 'M': if (y >= top && y <= bot) { int st = top; top = y; bool so = scroll_out != nullptr; ScrollOutFn sv = scroll_out; scroll_out = nullptr; index_up(p(0, 1) > bot - y + 1 ? bot - y + 1 : p(0, 1)); scroll_out = sv; (void)so; top = st; x = 0; } break;
        case 'P': n = p(0, 1); { Cell *rw = row(y); for (int i = x; i < cols; i++) rw[i] = i + n < cols ? rw[i + n] : blank(); touch(y); } break;
        case 'S': index_up(p(0, 1)); break;
        case 'T': if (!priv) index_down(p(0, 1)); break;
        case 'X': clear_cells(y, x, x + p(0, 1)); break;
        case 'b': for (int k = 0; k < p(0, 1) && k < 1000; k++) put(last_glyph); break;
        case 'c':
            if (priv == '>') respond("\033[>41;380;0c");
            else respond("\033[?62;22c");
            break;
        case 'd': y = p(0, 1) - 1; if (y >= rows) y = rows - 1; break;
        case 'g': if (!nparams || params[0] == 0) tabs[x] = false; else if (params[0] == 3) for (auto &t : tabs) t = false; break;
        case 'h': set_mode(true); break;
        case 'l': set_mode(false); break;
        case 'm': if (!priv) sgr(); break;
        case 'n':
            if (p(0, 0) == 5) respond("\033[0n");
            else if (p(0, 0) == 6) {
                char b[32];
                snprintf(b, sizeof b, "\033[%d;%dR", y + 1 - (origin ? top : 0), x + 1);
                respond(b);
            }
            break;
        case 'r':
            if (priv) break;
            top = p(0, 1) - 1;
            bot = p(1, rows) - 1;
            if (bot >= rows) bot = rows - 1;
            if (top >= bot) { top = 0; bot = rows - 1; }
            x = 0;
            y = origin ? top : 0;
            break;
        case 's': if (!priv) save_cursor(); break;
        case 'u': if (!priv) restore_cursor(); break;
        case 't': {
            int op = p(0, 0);
            if (op == 8 && resized) resized(ctx, p(1, rows), p(2, cols));
            else if (op == 18) {
                char b[32];
                snprintf(b, sizeof b, "\033[8;%d;%dt", rows, cols);
                respond(b);
            }
            break;
        }
        case 'p':
            if (inter == '!') {   // DECSTR soft reset
                cursor_on = true, origin = false, autowrap = true, insert = false, app_cursor = false;
                top = 0, bot = rows - 1;
                attr = A_DEFFG | A_DEFBG;
                charset[0] = charset[1] = 0;
                gl = 0;
            }
            break;
        case 'q': break;   // cursor style
        default: break;
    }
    if (f != 'm' && f != 'h' && f != 'l' && f != 'n' && f != 'c' && f != 't' && f != 'q' && f != 's') pending_wrap = false;
}

void Term::esc(char c)
{
    switch (c) {
        case 'D': linefeed(); break;
        case 'E': x = 0; linefeed(); break;
        case 'M': if (y == top) index_down(); else if (y > 0) y--; break;
        case '7': save_cursor(); break;
        case '8': restore_cursor(); break;
        case 'c': reset(); break;
        case 'H': tabs[x] = true; break;
        case '=': app_keypad = true; break;
        case '>': app_keypad = false; break;
        default: break;
    }
    pending_wrap = false;
}

void Term::do_osc()
{
    osc[osclen] = 0;
    if ((osc[0] == '0' || osc[0] == '2') && osc[1] == ';') {
        strncpy(title, osc + 2, sizeof title - 1);
        title[sizeof title - 1] = 0;
    }
}

void Term::feed(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) feed((uint8_t)s[i]);
}

void Term::feed(uint8_t b)
{
    // states: 0 ground, 1 ESC, 2 CSI, 3 OSC, 4 OSC-ESC, 5 charset G0, 6 charset G1, 7 DCS/SOS/PM/APC (ignored), 8 DCS-ESC, 9 ESC #
    if (state == 3 || state == 4) {
        if (b == 7 || (state == 4 && b == '\\')) { do_osc(); state = 0; return; }
        if (b == 27) { state = 4; return; }
        state = 3;
        if (osclen < (int)sizeof osc - 1) osc[osclen++] = (char)b;
        return;
    }
    if (state == 7 || state == 8) {
        if (state == 8 && b == '\\') { state = 0; return; }
        state = b == 27 ? 8 : 7;
        return;
    }
    if (b < 0x20 || b == 0x7f) {
        // C0 controls act even inside sequences
        switch (b) {
            case 7: if (bell) bell(ctx); return;
            case 8: if (pending_wrap) pending_wrap = false; else if (x > 0) x--; touch(y); return;
            case 9: { int nx = x + 1; while (nx < cols - 1 && !tabs[nx]) nx++; x = nx >= cols ? cols - 1 : nx; return; }
            case 10: case 11: case 12: linefeed(); if (lnm) x = 0; pending_wrap = false; return;
            case 13: x = 0; pending_wrap = false; return;
            case 14: gl = 1; return;
            case 15: gl = 0; return;
            case 24: case 26: state = 0; return;
            case 27: state = 1; utf_left = 0; return;
            default: return;
        }
    }
    switch (state) {
        case 0:
            if (b < 0x80) { utf_left = 0; put(b); return; }
            if (utf_left && (b & 0xC0) == 0x80) {
                utf = utf << 6 | (b & 0x3f);
                if (--utf_left == 0) put(utf);
                return;
            }
            if ((b & 0xE0) == 0xC0) { utf = b & 0x1f; utf_left = 1; }
            else if ((b & 0xF0) == 0xE0) { utf = b & 0x0f; utf_left = 2; }
            else if ((b & 0xF8) == 0xF0) { utf = b & 0x07; utf_left = 3; }
            else { utf_left = 0; put(0xfffd); }
            return;
        case 1:
            if (b == '[') { state = 2; nparams = 0; param_started = false; priv = 0; inter = 0; for (int &v : params) v = -1; return; }
            if (b == ']') { state = 3; osclen = 0; return; }
            if (b == 'P' || b == 'X' || b == '^' || b == '_') { state = 7; return; }
            if (b == '(') { state = 5; return; }
            if (b == ')') { state = 6; return; }
            if (b == '#') { state = 9; return; }
            if (b == '*' || b == '+' || b == '-' || b == '.' || b == '/') { state = 5 + 10; return; }
            state = 0;
            esc((char)b);
            return;
        case 5: case 6: charset[state - 5] = b == '0' ? 1 : 0; state = 0; return;
        case 15: state = 0; return;
        case 9:
            state = 0;
            if (b == '8') {   // DECALN: fill with E
                for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) { row(r)[c] = blank(); row(r)[c].ch = (uint8_t)('E' - 0x20); }
                all_dirty = true;
            }
            return;
        case 2:
            if (b >= '0' && b <= '9') {
                if (nparams == 0) nparams = 1;
                int &v = params[nparams - 1];
                v = (v < 0 ? 0 : v) * 10 + (b - '0');
                if (v > 99999) v = 99999;
                return;
            }
            if (b == ';' || b == ':') {
                if (nparams == 0) nparams = 1;
                if (nparams < 16) nparams++;
                return;
            }
            if (b == '?' || b == '>' || b == '=' || b == '<') { priv = (char)b; return; }
            if (b >= 0x20 && b <= 0x2f) { inter = (char)b; return; }
            if (b >= 0x40 && b <= 0x7e) {
                touch(y);
                csi((char)b);
                touch(y);
                state = 0;
                return;
            }
            state = 0;
            return;
    }
}

size_t Term::dump(char *out, size_t cap)
{
    size_t n = 0;
    auto add = [&](const char *s) {
        size_t l = strlen(s);
        if (n + l < cap) { memcpy(out + n, s, l); n += l; }
    };
    add("\033[0m\033[H\033[2J");
    uint8_t la = A_DEFFG | A_DEFBG, lf = 7, lb = 0;
    for (int r = 0; r < rows; r++) {
        char pos[16];
        snprintf(pos, sizeof pos, "\033[%d;1H", r + 1);
        add(pos);
        int last = cols - 1;
        while (last >= 0 && row(r)[last].ch == 0 && (row(r)[last].attr & A_DEFBG)) last--;
        for (int c = 0; c <= last; c++) {
            Cell &cl = row(r)[c];
            if (cl.attr != la || cl.fg != lf || cl.bg != lb) {
                char s[48] = "\033[0";
                if (cl.attr & A_BOLD) strcat(s, ";1");
                if (cl.attr & A_DIM) strcat(s, ";2");
                if (cl.attr & A_UNDER) strcat(s, ";4");
                if (cl.attr & A_REV) strcat(s, ";7");
                if (!(cl.attr & A_DEFFG)) { char t[12]; snprintf(t, sizeof t, ";38;5;%d", cl.fg); strcat(s, t); }
                if (!(cl.attr & A_DEFBG)) { char t[12]; snprintf(t, sizeof t, ";48;5;%d", cl.bg); strcat(s, t); }
                strcat(s, "m");
                add(s);
                la = cl.attr, lf = cl.fg, lb = cl.bg;
            }
            uint32_t cp = cp_of(cl.ch);
            char u[5] = {0};
            if (cp < 0x80) u[0] = (char)cp;
            else if (cp < 0x800) { u[0] = (char)(0xC0 | cp >> 6); u[1] = (char)(0x80 | (cp & 63)); }
            else { u[0] = (char)(0xE0 | cp >> 12); u[1] = (char)(0x80 | (cp >> 6 & 63)); u[2] = (char)(0x80 | (cp & 63)); }
            add(u);
        }
    }
    char pos[32];
    snprintf(pos, sizeof pos, "\033[0m\033[%d;%dH%s", y + 1, x + 1, cursor_on ? "\033[?25h" : "\033[?25l");
    add(pos);
    return n;
}

}  // namespace vt
