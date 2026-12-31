#include "keys.h"
#include "theme.h"
#include <string.h>

static const char NORMAL[] = "`1234567890-=\b" "\tqwertyuiop[]\\" "\x01\x02" "asdfghjkl;'\n" "\x03\x04\x05" "zxcvbnm,./ ";
static const char SHIFTED[] = "~!@#$%^&*()_+\b" "\tQWERTYUIOP{}|" "\x01\x02" "ASDFGHJKL:\"\n" "\x03\x04\x05" "ZXCVBNM<>? ";
static const char *const LABELS[56] = {
    "Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Del", "Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "\\",
    "Fn", "Shift", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'", "Enter", "Ctrl", "Opt", "Alt", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "Space"};
const char *key_label(int raw) { return raw >= 0 && raw < 56 ? LABELS[raw] : raw == RAW_G0 ? "G0" : "?"; }
int key_raw(char c)
{
    for (int i = 0; i < 56; i++) if ((NORMAL[i] == c || SHIFTED[i] == c) && (c >= 0x20 || c == '\n' || c == '\t' || c == '\b')) return i;
    return -1;
}
bool key_shifted(char c) { int r = key_raw(c); return r >= 0 && NORMAL[r] != c; }

static uint8_t mod_of(int raw) { return raw == 28 ? M_FN : raw == 29 ? M_SHIFT : raw == 42 ? M_CTRL : raw == 43 ? M_OPT : raw == 44 ? M_ALT : 0; }

void Keyboard::send(int raw, bool repeat)
{
    Key k;
    k.raw = (uint8_t)raw;
    k.repeat = repeat;
    k.mods = held_ | latch_ | lock_;
    const char n = NORMAL[raw];
    k.code = n == '\b' ? (uint16_t)K_BKSP : n == '\t' ? (uint16_t)K_TAB : n == '\n' ? (uint16_t)K_ENTER : (uint16_t)(uint8_t)n;
    if (n >= 0x20) k.ch = (k.mods & M_SHIFT ? SHIFTED : NORMAL)[raw];
    switch (n) {
        case ';': k.nav = K_UP; break;
        case '.': k.nav = K_DOWN; break;
        case ',': k.nav = K_LEFT; break;
        case '/': k.nav = K_RIGHT; break;
        case '`': k.nav = K_ESC; break;
        default: break;
    }
    if (k.mods & M_FN) {   // the orange layer, the keys round the arrows, F1-F10
        uint16_t f = k.nav;
        if (n == '\b') f = K_DEL;
        else if (n == 'l') f = K_HOME;
        else if (n == '\'') f = K_END;
        else if (n == '[') f = K_PGUP;
        else if (n == ']') f = K_PGDN;
        else if (n >= '1' && n <= '9') f = (uint16_t)(K_F1 + n - '1');
        else if (n == '0') f = K_F10;
        if (f) { k.code = f; k.nav = 0; k.ch = 0; k.mods &= (uint8_t)~M_FN; }
    }
    if (k.mods & (M_CTRL | M_OPT | M_ALT | M_FN)) k.ch = 0;
    used_ |= held_;
    if (out) out(k);
}

void Keyboard::key(int raw, bool down, uint32_t now)
{
    if (raw == RAW_G0) {
        if (down && !g0_) g0_at_ = now ? now : 1;
        g0_ = down;
        return;
    }
    if (raw < 0 || raw >= 56) return;
    const uint64_t bit = 1ull << raw;
    if (((down_ & bit) != 0) == down) return;
    down_ = down ? down_ | bit : down_ & ~bit;
    if (const uint8_t m = mod_of(raw)) {
        const int i = __builtin_ctz(m);
        if (down) {
            if (esc_) esc_ = false, send(RAW_ESC, false);   // typed before it
            held_ |= m, used_ &= (uint8_t)~m, mod_at_[i] = now;
        } else {
            held_ &= (uint8_t)~m;
            if (!(used_ & m) && now - mod_at_[i] < 450) {   // a tap
                if (m == M_OPT) { Key k; k.code = K_OPT_TAP; k.raw = (uint8_t)raw; if (out) out(k); }
                else if (latching) {
                    if (lock_ & m) lock_ &= (uint8_t)~m;
                    else if (latch_ & m) latch_ &= (uint8_t)~m, lock_ |= m;
                    else latch_ |= m, latch_at_ = now;
                }
            }
        }
        if (mods_changed) mods_changed();
        return;
    }
    if (!down) {
        if (rep_ == raw) rep_ = -1;
        if (raw == RAW_ESC && esc_) esc_ = false, send(raw, false);
        return;
    }
    // While something is being typed Esc has to be held to go home, so what it types waits until it comes up, or until the next
    // key goes down in quick typing. With another key down it only types: keys held together can read as one that nobody pressed.
    if (esc_) esc_ = false, send(RAW_ESC, false);
    if (raw == RAW_ESC && typing && down_ == bit && !(latch_ | lock_)) { esc_ = true, esc_at_ = now, rep_ = -1; return; }
    send(raw, false);
    rep_ = raw == RAW_ESC ? -1 : raw, rep_at_ = now + (uint32_t)repeat_delay;
    if (latch_) { latch_ = 0; if (mods_changed) mods_changed(); }
}

void Keyboard::tick(uint32_t now)
{
    if (rep_ >= 0 && (int32_t)(now - rep_at_) >= 0) {
        send(rep_, true);
        rep_at_ = now + (uint32_t)repeat_every;
    }
    if (esc_ && now - esc_at_ >= (uint32_t)esc_hold) {
        esc_ = false;
        Key k; k.code = K_ESC_LONG; k.raw = RAW_ESC;
        if (out) out(k);
    }
    if (latch_ && now - latch_at_ > 4000) { latch_ = 0; if (mods_changed) mods_changed(); }
    if (g0_ && g0_at_ && now - g0_at_ > 900) {
        g0_at_ = 0;
        Key k; k.code = K_G0_LONG; k.raw = RAW_G0;
        if (out) out(k);
    }
}

int Keyboard::home_progress(uint32_t now) const
{
    const int t = esc_ ? (int)(now - esc_at_) - 150 : 0, all = esc_hold - 150;
    return t <= 0 || all <= 0 ? 0 : t >= all ? 100 : t * 100 / all;
}

void Keyboard::release_all(uint32_t now)
{
    esc_ = false;
    for (int i = 0; i < 56; i++) if (down_ >> i & 1) { used_ = 0xFF; key(i, false, now); }
    if (g0_) { g0_at_ = 0; g0_ = false; }
}

std::string key_bytes(const Key &k, bool app)
{
    std::string s;
    const char *lead = app ? "\033O" : "\033[";
    switch (k.code) {
        case K_UP: s = std::string(lead) + "A"; break;
        case K_DOWN: s = std::string(lead) + "B"; break;
        case K_RIGHT: s = std::string(lead) + "C"; break;
        case K_LEFT: s = std::string(lead) + "D"; break;
        case K_HOME: s = "\033[H"; break;
        case K_END: s = "\033[F"; break;
        case K_PGUP: s = "\033[5~"; break;
        case K_PGDN: s = "\033[6~"; break;
        case K_DEL: s = "\033[3~"; break;
        case K_ENTER: s = "\r"; break;
        case K_ESC: s = "\033"; break;
        case K_TAB: s = k.mods & M_SHIFT ? "\033[Z" : "\t"; break;
        case K_BKSP: s = k.mods & M_CTRL ? "\027" : "\177"; break;
        case K_F1: case K_F2: case K_F3: case K_F4: s = std::string("\033O") + (char)('P' + k.code - K_F1); break;
        case K_F5: s = "\033[15~"; break;
        case K_F6: case K_F7: case K_F8: s = "\033[" + std::to_string(17 + k.code - K_F6) + "~"; break;
        case K_F9: case K_F10: s = "\033[" + std::to_string(20 + k.code - K_F9) + "~"; break;
        default:
            if (k.code >= 0x20 && k.code < 0x7F) {
                char c = (char)k.code;
                if (k.mods & M_CTRL) {
                    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
                    else if (c == '[' || c == '\\' || c == ']') c = (char)(c - 64);
                    else if (c == ' ') c = 0;
                    else if (c == '-' || c == '/') c = 31;
                    else if (c == '6') c = 30;
                } else if (k.mods & M_SHIFT) c = SHIFTED[k.raw < 56 ? k.raw : 0];
                s = std::string(1, c);
            }
    }
    if ((k.mods & M_ALT) && !s.empty()) s = "\033" + s;
    return s;
}

// ---------------------------------------------------------------- the theme
Theme th;
const Accent ACCENTS[] = {{"Blue", 0x3D8BFF, 0x1E6BF0}, {"Teal", 0x14B8B0, 0x078C88}, {"Green", 0x2FBF62, 0x178F42}, {"Orange", 0xFF8A2A, 0xDA6200},
                          {"Pink", 0xFF5C93, 0xDE2F6E}, {"Violet", 0x9470FF, 0x6E44E6}, {"Graphite", 0x7F8CA8, 0x55607A}};
const int ACCENT_N = sizeof ACCENTS / sizeof ACCENTS[0];
static int s_accent;
Theme theme_as(bool dark)
{
    const int a = s_accent;
    Theme th;
    th.dark = dark;
    th.accent = hex(dark ? ACCENTS[a].dark : ACCENTS[a].light);
    if (dark) {   // a deep blue grey and soft white: black and white glare on this panel
        th.bg = hex(0x141A2B), th.panel = hex(0x1C2439), th.card = hex(0x2A3450), th.press = hex(0x3A4668), th.line = hex(0x2A334C);
        th.text = hex(0xE6EBF7), th.dim = hex(0xA3AFCB), th.faint = hex(0x6E7A9A);
        th.on_accent = hex(0xFFFFFF);
        th.good = hex(0x4FD07A), th.warn = hex(0xFFBE4A), th.bad = hex(0xFF6B72);
    } else {
        th.bg = hex(0xF2F5FC), th.panel = hex(0xFBFCFF), th.card = hex(0xE0E6F4), th.press = hex(0xC8D1E8), th.line = hex(0xD6DDEE);
        th.text = hex(0x1F2740), th.dim = hex(0x5E6985), th.faint = hex(0x929DB8);
        th.on_accent = hex(0xFFFFFF);
        th.good = hex(0x1F9A48), th.warn = hex(0xC47A00), th.bad = hex(0xDC3545);
    }
    th.sel = mix(th.bg, th.accent, dark ? 9 : 6);
    return th;
}
void theme_set(bool dark, int a) { s_accent = a < 0 || a >= ACCENT_N ? 0 : a; th = theme_as(dark); }
