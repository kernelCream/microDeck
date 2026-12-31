#include "tui.h"
#include "../util.h"
#include <string.h>

namespace tui {

Raw::Raw(bool alt_screen, bool keep_isig) : alt(alt_screen)
{
    saved = os::tty_getattr();
    os::Termios t = saved;
    t.icanon = false;
    t.echo = false;
    t.isig = keep_isig;
    t.icrnl = false;
    os::tty_setattr(t);
    if (alt) os::out("\033[?1049h\033[H\033[2J");
    os::flush();
}

Raw::~Raw()
{
    if (alt) os::out("\033[?1049l");
    os::out("\033[?25h\033[0m");
    os::flush();
    os::tty_setattr(saved);
}

thread_local bool alt_keys = true;
static thread_local int t_push = -1;

static int getb(int timeout_ms)
{
    if (t_push >= 0) { int c = t_push; t_push = -1; return c; }
    os::FileP in = os::get(0);
    if (!in) return K_EOF;
    if (timeout_ms >= 0) {
        uint64_t until = os::micros() + (uint64_t)timeout_ms * 1000;
        while (!in->readable_now()) {
            if (os::micros() >= until) return K_NONE;
            if (os::fatal_pending()) return K_EOF;
            os::wait_change(10);
        }
    }
    os::flush();
    unsigned char c;
    long k = in->read(&c, 1);
    if (k <= 0) return K_EOF;
    return c;
}

int read_key(int timeout_ms)
{
    int c = getb(timeout_ms);
    if (c != 27) return c == 127 ? 8 : c == '\r' ? '\n' : c;
    int d = getb(60);
    if (d == K_NONE || d == K_EOF) return 27;
    if (d != '[' && d != 'O') {
        if (d == 27 || !alt_keys) { t_push = d; return 27; }
        return K_ALT | (d == 127 ? 8 : d);
    }
    std::string seq;
    for (int i = 0; i < 8; i++) {
        int x = getb(60);
        if (x < 0) break;
        seq += (char)x;
        if ((x >= 'A' && x <= 'Z') || (x >= 'a' && x <= 'z') || x == '~') break;
    }
    if (seq == "A") return K_UP;
    if (seq == "B") return K_DOWN;
    if (seq == "C") return K_RIGHT;
    if (seq == "D") return K_LEFT;
    if (seq == "H" || seq == "1~" || seq == "7~") return K_HOME;
    if (seq == "F" || seq == "4~" || seq == "8~") return K_END;
    if (seq == "5~") return K_PGUP;
    if (seq == "6~") return K_PGDN;
    if (seq == "3~") return K_DEL;
    if (seq == "2~") return K_INS;
    if (seq == "1;5A") return K_CUP;
    if (seq == "1;5B") return K_CDOWN;
    if (seq == "1;5C") return K_CRIGHT;
    if (seq == "1;5D") return K_CLEFT;
    if (seq == "P" || seq == "11~") return K_F1;
    if (seq == "Q" || seq == "12~") return K_F2;
    if (seq == "R" || seq == "13~") return K_F3;
    if (seq == "S" || seq == "14~") return K_F4;
    if (seq == "15~") return K_F5;
    if (seq == "17~") return K_F6;
    if (seq == "18~") return K_F7;
    if (seq == "19~") return K_F8;
    if (seq == "20~") return K_F9;
    if (seq == "21~") return K_F10;
    if (seq == "23~") return K_F11;
    if (seq == "24~") return K_F12;
    return K_NONE;
}

std::string key_name(int k)
{
    if (k >= 32 && k < 127) return std::string(1, (char)k);
    if (k < 32) return "^" + std::string(1, (char)(k + 64));
    return "?";
}

Screen::Screen() { resize(); }

void Screen::resize()
{
    int r, c;
    os::tty_winsize(&r, &c);
    if (r < 5) r = 5;
    if (c < 20) c = 20;
    if (r == rows && c == cols && (int)want.size() == rows) return;
    rows = r, cols = c;
    want.assign(rows, "");
    have.assign(rows, std::string("\x01"));   // never equal: everything is drawn once
}

void Screen::clear()
{
    for (auto &l : want) l.clear();
}

void Screen::put(int row, const std::string &text)
{
    if (row >= 0 && row < rows) want[row] = text;
}

void Screen::invalidate()
{
    for (auto &h : have) h = "\x01";
}

void Screen::flush()
{
    std::string o = "\033[?25l";
    for (int r = 0; r < rows; r++) {
        if (want[r] == have[r]) continue;
        o += "\033[" + std::to_string(r + 1) + ";1H" + want[r] + "\033[0m\033[K";
        have[r] = want[r];
    }
    o += "\033[" + std::to_string(cur_r + 1) + ";" + std::to_string(cur_c + 1) + "H";
    if (cursor) o += "\033[?25h";
    os::write(1, o.data(), o.size());
}

int visible_width(const std::string &s)
{
    std::string v;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\033') {
            if (i + 1 < s.size() && s[i + 1] == '[') {
                i += 2;
                while (i < s.size() && !(s[i] >= 0x40 && s[i] <= 0x7e)) i++;
            }
            continue;
        }
        v += s[i];
    }
    return util::utf8_width(v);
}

std::string fit(const std::string &s, int n, bool pad)
{
    std::string o;
    int w = 0;
    for (size_t i = 0; i < s.size() && w < n;) {
        unsigned char c = (unsigned char)s[i];
        size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        std::string ch = s.substr(i, len);
        int cw = util::utf8_width(ch);
        if (w + cw > n) break;
        o += ch;
        w += cw;
        i += len;
    }
    if (pad && w < n) o += std::string(n - w, ' ');
    return o;
}

}  // namespace tui
