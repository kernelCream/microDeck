#include "kbd.h"
#include "hw.h"
#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "kbd";

namespace kbd {

static i2c_master_dev_handle_t s_dev;
static volatile uint64_t s_held;
static QueueHandle_t s_q;
static int s_rep_key = -1;
static uint32_t s_rep_at;

static const char *const NORMAL = "`1234567890-=\b" "\tqwertyuiop[]\\" "\x01\x02" "asdfghjkl;'\n" "\x03\x04\x05" "zxcvbnm,./ ";
static const char *const SHIFTED = "~!@#$%^&*()_+\b" "\tQWERTYUIOP{}|" "\x01\x02" "ASDFGHJKL:\"\n" "\x03\x04\x05" "ZXCVBNM<>? ";

static const char *const LABELS[K_COUNT] = {
    "`", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Del",
    "Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "\\",
    "Fn", "Sft", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'", "Ent",
    "Ctl", "Opt", "Alt", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "Spc",
};

const char *label(int key) { return key >= 0 && key < K_COUNT ? LABELS[key] : (key == K_G0 ? "G0" : "?"); }

char key_char(int key, bool shift)
{
    if (key < 0 || key >= K_COUNT) return 0;
    char c = (shift ? SHIFTED : NORMAL)[key];
    return (c >= 0x20 && c < 0x7F) ? c : 0;
}

static bool wr(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = {reg, val};
    return i2c_master_transmit(s_dev, b, 2, 20) == ESP_OK;
}

static int rd(uint8_t reg)
{
    uint8_t v = 0;
    if (i2c_master_transmit_receive(s_dev, &reg, 1, &v, 1, 20) != ESP_OK) return -1;
    return v;
}

bool init()
{
    s_q = xQueueCreate(32, sizeof(Event));
    s_dev = hw::i2c_dev(I2C_ADDR_KBD);
    if (!s_dev) return false;
    // Same register set as SnakeByte's working driver: all pins inputs, keypad rows 0-6 x cols 0-7.
    static const uint8_t init[][2] = {
        {0x23, 0}, {0x24, 0}, {0x25, 0}, {0x20, 0xFF}, {0x21, 0xFF}, {0x22, 0xFF},
        {0x26, 0}, {0x27, 0}, {0x28, 0}, {0x1A, 0xFF}, {0x1B, 0xFF}, {0x1C, 0xFF},
        {0x1D, 0x7F}, {0x1E, 0xFF},
    };
    for (auto &r : init)
        if (!wr(r[0], r[1])) { ESP_LOGE(TAG, "TCA8418 not answering"); return false; }
    for (int i = 0; i < 16 && rd(0x04) > 0; i++) {}
    wr(0x02, 3);
    int cfg = rd(0x01);
    wr(0x01, (cfg < 0 ? 0 : cfg) | 0x03);
    return true;
}

static Nav nav_of(int key, bool fn)
{
    switch (key) {
        case K_SEMI: return N_UP;
        case K_DOT: return N_DOWN;
        case K_COMMA: return N_LEFT;
        case K_SLASH: return N_RIGHT;
        case K_ENTER: return N_OK;
        case K_GRAVE: return N_BACK;
        case K_G0: return N_BACK;
        case K_LBRACKET: return fn ? N_PGUP : N_NONE;
        case K_RBRACKET: return fn ? N_PGDN : N_NONE;
        default: return N_NONE;
    }
}

static void emit(int key, bool repeat)
{
    uint64_t h = s_held;
    Event e = {};
    e.key = (uint8_t)key;
    e.repeat = repeat;
    e.fn = is_held(h, K_FN);
    e.shift = is_held(h, K_SHIFT);
    e.ctrl = is_held(h, K_CTRL);
    e.ch = e.fn ? 0 : key_char(key, e.shift);
    e.nav = nav_of(key, e.fn);
    xQueueSend(s_q, &e, 0);
}

static void on_key(int key, bool down)
{
    uint64_t bit = 1ULL << key;
    if (down) {
        s_held |= bit;
        if (key != K_FN && key != K_SHIFT && key != K_CTRL && key != K_ALT && key != K_OPT) {
            emit(key, false);
            s_rep_key = key;
            s_rep_at = hw::millis() + 380;
        }
    } else {
        s_held &= ~bit;
        if (s_rep_key == key) s_rep_key = -1;
    }
}

void poll()
{
    if (s_dev) {
        for (int i = 0; i < 10; i++) {
            int ev = rd(0x04);
            if (ev <= 0) break;
            int n = (ev & 0x7F) - 1;
            int tr = n / 10, tc = n % 10;
            if (tr > 6 || tc > 7) continue;
            int col = tr * 2 + (tc > 3 ? 1 : 0);
            int row = tc % 4;
            if (row < 4 && col < 14) on_key(row * 14 + col, ev & 0x80);
        }
        wr(0x02, 1);
    }
    // The side button counts as a key.
    static bool g0 = false;
    bool g = hw::g0_down();
    if (g != g0) {
        g0 = g;
        on_key(K_G0, g);
    }
    if (s_rep_key >= 0 && (int32_t)(hw::millis() - s_rep_at) >= 0) {
        emit(s_rep_key, true);
        s_rep_at = hw::millis() + 60;
    }
}

uint64_t held() { return s_held; }

bool next_event(Event *e, int wait_ms) { return xQueueReceive(s_q, e, pdMS_TO_TICKS(wait_ms)) == pdTRUE; }

void flush_events() { xQueueReset(s_q); }

}  // namespace kbd
