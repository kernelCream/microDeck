// The keyboard: raw key numbers from Core 1 in, key events out. Modifiers can be held, or tapped first (the next key gets
// them) or tapped twice (they stay), since two thumbs and three-key chords don't go together (docs/DESIGN.md).
#pragma once
#include <stdint.h>
#include <functional>
#include <string>

enum : uint8_t { M_FN = 1, M_SHIFT = 2, M_CTRL = 4, M_OPT = 8, M_ALT = 16 };
enum KeyCode : uint16_t {
    K_NONE = 0,   // printable keys are their own unshifted ASCII code: 'a', ';', ' '
    K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT, K_ENTER, K_ESC, K_TAB, K_BKSP, K_DEL, K_HOME, K_END, K_PGUP, K_PGDN,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10,
    K_OPT_TAP,    // Opt pressed and let go on its own
    K_G0_LONG,
    K_ESC_LONG,   // Esc held on its own while something is being typed: Home
};
struct Key {
    uint16_t code = 0;
    uint16_t nav = 0;     // what it is where nothing is being typed: ; , . / are arrows, the one at the top left is Esc
    char ch = 0;          // the character it types, 0 if none
    uint8_t mods = 0;
    bool repeat = false, down = true;
    uint8_t raw = 0xFF;   // the key itself, 0..55 (row * 14 + column)
};

struct Keyboard {
    std::function<void(const Key &)> out;
    std::function<void()> mods_changed;
    int repeat_delay = 380, repeat_every = 45;
    // Esc is one press where nothing is being typed. While something is it types too (`, and ~ with Shift), when it's let go,
    // and is K_ESC_LONG after this many ms.
    bool typing = false;
    int esc_hold = 600;
    bool latching = true;

    void key(int raw, bool down, uint32_t now);
    void tick(uint32_t now);           // repeats, and latches that ran out
    int due(uint32_t now) const { const int t = (int)(rep_at_ - now); return rep_ < 0 ? 1000 : t < 1 ? 1 : t; }   // ms until a held key comes again
    void release_all(uint32_t now);
    uint8_t held() const { return held_; }
    uint8_t latched() const { return latch_ | lock_; }
    uint8_t locked() const { return lock_; }
    uint64_t down() const { return down_; }
    // How far a held Esc has got, 0..100; 0 until it's clear that it isn't just being typed.
    int home_progress(uint32_t now) const;
    void clear_latch() { if (latch_ | lock_) { latch_ = lock_ = 0; if (mods_changed) mods_changed(); } }

private:
    uint64_t down_ = 0;
    uint8_t held_ = 0, latch_ = 0, lock_ = 0, used_ = 0;
    uint32_t mod_at_[5] = {}, latch_at_ = 0, rep_at_ = 0, g0_at_ = 0;
    int rep_ = -1;
    bool g0_ = false, esc_ = false;    // Esc is down and hasn't been typed yet: it's typed when it comes up
    uint32_t esc_at_ = 0;
    void send(int raw, bool repeat);
};

constexpr int RAW_G0 = 60, RAW_ESC = 0, RAW_ENTER = 41, RAW_DEL = 13, RAW_OPT = 43, RAW_ALT = 44, RAW_CTRL = 42, RAW_FN = 28;
const char *key_label(int raw);              // what's printed on it: "A", "Tab", "Fn"
int key_raw(char c);                         // the key that types c, -1 if none
bool key_shifted(char c);                    // whether it needs Shift
std::string key_bytes(const Key &k, bool app_cursor);   // what a terminal program gets
