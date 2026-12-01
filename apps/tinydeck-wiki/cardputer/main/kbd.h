// Cardputer ADV keyboard: TCA8418 matrix controller on I2C. Keys are numbered row * 14 + column
// as printed (4 rows x 14). held() is the live set (chords work); events() feeds the menus.
#pragma once
#include <stdint.h>

namespace kbd {

enum : uint8_t {
    K_GRAVE = 0, K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9, K_0, K_MINUS, K_EQUAL, K_BS,
    K_TAB = 14, K_Q, K_W, K_E, K_R, K_T, K_Y, K_U, K_I, K_O, K_P, K_LBRACKET, K_RBRACKET, K_BSLASH,
    K_FN = 28, K_SHIFT, K_A, K_S, K_D, K_F, K_G, K_H, K_J, K_K, K_L, K_SEMI, K_QUOTE, K_ENTER,
    K_CTRL = 42, K_OPT, K_ALT, K_Z, K_X, K_C, K_V, K_B, K_N, K_M, K_COMMA, K_DOT, K_SLASH, K_SPACE,
    K_COUNT = 56,
    K_G0 = 60,   // the side button, reported as a key
};

// Navigation meaning of a key press for menus (arrows are the printed ; . , / keys, with or without Fn).
enum Nav : uint8_t { N_NONE, N_UP, N_DOWN, N_LEFT, N_RIGHT, N_OK, N_BACK, N_PGUP, N_PGDN };

struct Event {
    uint8_t key;
    bool repeat;
    bool fn, shift, ctrl, alt;
    char ch;       // printable character with Shift applied, 0 if none
    Nav nav;
};

bool init();
void poll();                       // every few ms, from the input task
uint64_t held();                   // bit per key
inline bool is_held(uint64_t h, int k) { return (h >> k) & 1; }
bool next_event(Event *e, int wait_ms);
void flush_events();
const char *label(int key);
void dump(const char *why);        // log the last key events (diagnostics)        // short label for drawing ("A", "Ent", "Fn"...)
char key_char(int key, bool shift);

}  // namespace kbd
