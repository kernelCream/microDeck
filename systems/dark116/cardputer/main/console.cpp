#include "console.h"
#include "board.h"
#include "kbd.h"
#include "lcd.h"
#include "hw.h"
#include "os.h"
#include "port.h"
#include "net.h"
#include "procfs.h"
#include "vtdraw.h"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <time.h>
#include <stdio.h>

namespace console {

static constexpr uart_port_t CYD_UART = UART_NUM_1;
static constexpr int LCD_STATUS_H = 15;

struct FontChoice { const char *name; const TermFont *f; };
static const FontChoice FONTS[] = {{"4x6", &f4x6}, {"4x8", &f4x8}, {"5x8", &f5x8}, {"6x10", &f6x10}, {"6x13", &f6x13}};

static vt::Term g_term;          // the screen as programs see it (mirrors what the CYD shows)
static SemaphoreHandle_t g_mx;
static vt::Palette g_pal;
static volatile bool g_cyd = false;
static volatile uint32_t g_cyd_seen = 0;
static volatile bool g_dirty = true, g_full = true;
static const TermFont *g_lcd_font = &f6x10;     // the Cardputer's font
static const TermFont *g_view_font = &f5x8;     // the Cardputer's font while the CYD is the main screen
static std::string g_cyd_font = "4x8", g_lcd_fname = "6x10";
static bool g_usb = false;
static bool g_lcd_on = true;
static int g_vx = 0, g_vy = 0;                  // viewport origin on the Cardputer when the CYD is main

static void lock() { xSemaphoreTakeRecursive(g_mx, portMAX_DELAY); }
static void unlock() { xSemaphoreGiveRecursive(g_mx); }

static const TermFont *font_by_name(const std::string &n)
{
    for (auto &f : FONTS)
        if (n == f.name) return f.f;
    return nullptr;
}

static void cyd_send(const char *s, size_t n)
{
    if (g_cyd) uart_write_bytes(CYD_UART, s, n);
}

// the terminal size follows the main display
static void apply_geometry()
{
    int rows, cols;
    if (g_cyd) {
        const TermFont *f = font_by_name(g_cyd_font);
        if (!f) f = &f4x8;
        cols = CYD_W / f->w;
        rows = CYD_H / f->h;
    } else {
        cols = LCD_W / g_lcd_font->w;
        rows = (LCD_H - LCD_STATUS_H) / g_lcd_font->h;
    }
    if (cols > vt::Term::MAXC) cols = vt::Term::MAXC;
    if (rows > vt::Term::MAXR) rows = vt::Term::MAXR;
    lock();
    g_term.resize(rows, cols);
    unlock();
    if (g_cyd) {
        char b[32];
        int n = snprintf(b, sizeof b, "\033[8;%d;%dt", rows, cols);
        uart_write_bytes(CYD_UART, b, n);
    }
    os::tty_set_winsize(rows, cols);
    g_full = g_dirty = true;
}

static void repaint_cyd()
{
    static char buf[24000];
    lock();
    size_t n = g_term.dump(buf, sizeof buf);
    unlock();
    uart_write_bytes(CYD_UART, buf, n);
}

void write(const char *s, size_t n)
{
    if (g_usb && usb_serial_jtag_is_connected()) usb_serial_jtag_write_bytes(s, n, 0);
    lock();
    g_term.feed(s, n);
    unlock();
    cyd_send(s, n);
    g_dirty = true;
}

// Replies (cursor position, DA) are typed in by the input task: the output path holds the tty's lock.
static char g_replies[256];
static volatile size_t g_rlen = 0;
static portMUX_TYPE g_rmux = portMUX_INITIALIZER_UNLOCKED;
static void term_reply(void *, const char *s, size_t n)
{
    // the Cardputer's own copy answers only when it is the main screen
    if (g_cyd) return;
    taskENTER_CRITICAL(&g_rmux);
    if (g_rlen + n <= sizeof g_replies) { memcpy(g_replies + g_rlen, s, n); g_rlen += n; }
    taskEXIT_CRITICAL(&g_rmux);
}

bool cyd_present() { return g_cyd; }

std::string info()
{
    int r, c;
    os::tty_winsize(&r, &c);
    std::string s = "tty1: " + std::to_string(c) + "x" + std::to_string(r);
    s += g_cyd ? " on the CYD (font " + g_cyd_font + "), Cardputer screen follows the cursor" : " on the Cardputer screen (font " + g_lcd_fname + "), no CYD on P1";
    if (usb_serial_jtag_is_connected()) s += "; also on USB serial";
    return s;
}

bool set_font(const char *name)
{
    const TermFont *f = font_by_name(name);
    if (!f) return false;
    if (g_cyd) {
        g_cyd_font = name;
        port::set_setting("font_cyd", name);
    } else {
        g_lcd_font = f;
        g_lcd_fname = name;
        port::set_setting("font_lcd", name);
    }
    apply_geometry();
    return true;
}

std::string font() { return g_cyd ? g_cyd_font : g_lcd_fname; }

void set_cyd_brightness(int pct)
{
    char b[32];
    int n = snprintf(b, sizeof b, "\033]777;bright;%d\007", pct);
    cyd_send(b, n);
}

void beep_visual() {}

// ---------------------------------------------------------------- the CYD link
static void cyd_hello()
{
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    g_cyd_seen = now;
    if (g_cyd) return;
    g_cyd = true;
    os::dmesg_log("console: CYD terminal answered on P1 (2 Mbaud): it is the main screen now");
    apply_geometry();
    set_cyd_brightness(atoi(port::setting("cyd_bright", "70").c_str()));
    repaint_cyd();
}

static void cyd_task(void *)
{
    uint8_t buf[128];
    std::string seq;
    bool in_seq = false;
    uint32_t last_probe = 0;
    for (;;) {
        int n = uart_read_bytes(CYD_UART, buf, sizeof buf, pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            char c = (char)buf[i];
            if (c == 27) { in_seq = true; seq = "\033"; continue; }
            if (!in_seq) continue;
            seq += c;
            if (seq.size() > 2 && ((c >= 0x40 && c <= 0x7e) || seq.size() > 30)) {
                in_seq = false;
                if (seq.size() > 3 && seq[1] == '[' && seq[2] == '?' && c == 'c') cyd_hello();
                else if (g_cyd) os::tty_input(seq.data(), seq.size());   // CPR and size reports go to the program
            }
        }
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
        // ask for a DA reply now and then: finds a CYD that was plugged in later, and notices it leaving
        if (now - last_probe > (g_cyd ? 4000u : 1500u)) {
            lock();
            bool ground = g_term.state == 0 && g_term.utf_left == 0;
            unlock();
            if (ground) {
                last_probe = now;
                uart_write_bytes(CYD_UART, "\033[c", 3);
            }
        }
        if (g_cyd && now - g_cyd_seen > 13000) {
            g_cyd = false;
            os::dmesg_log("console: CYD terminal stopped answering; the Cardputer screen is the main screen");
            apply_geometry();
        }
    }
}

// ---------------------------------------------------------------- keyboard
static void send_input(const char *s) { os::tty_input(s, strlen(s)); }

static void key_event(const kbd::Event &e)
{
    uint64_t held = kbd::held();
    bool alt = kbd::is_held(held, kbd::K_ALT) || kbd::is_held(held, kbd::K_OPT);
    bool opt = kbd::is_held(held, kbd::K_OPT);
    bool app = g_term.app_cursor;
    int k = e.key;
    if (k == kbd::K_G0) {
        g_lcd_on = !g_lcd_on;
        port::set_backlight(g_lcd_on ? atoi(port::setting("bright", "70").c_str()) : 0);
        return;
    }
    if (e.fn) {
        const char *s = nullptr;
        char buf[8];
        switch (k) {
            case kbd::K_SEMI: s = e.shift ? "\033[5~" : app ? "\033OA" : "\033[A"; break;
            case kbd::K_DOT: s = e.shift ? "\033[6~" : app ? "\033OB" : "\033[B"; break;
            case kbd::K_COMMA: s = e.shift ? "\033[H" : app ? "\033OD" : "\033[D"; break;
            case kbd::K_SLASH: s = e.shift ? "\033[F" : app ? "\033OC" : "\033[C"; break;
            case kbd::K_GRAVE: s = "\033"; break;
            case kbd::K_BS: s = "\033[3~"; break;
            case kbd::K_LBRACKET: s = "\033[5~"; break;
            case kbd::K_RBRACKET: s = "\033[6~"; break;
            case kbd::K_TAB: s = "\033[Z"; break;
            case kbd::K_ENTER: s = "\r"; break;
            case kbd::K_1: s = "\033OP"; break;
            case kbd::K_2: s = "\033OQ"; break;
            case kbd::K_3: s = "\033OR"; break;
            case kbd::K_4: s = "\033OS"; break;
            case kbd::K_5: s = "\033[15~"; break;
            case kbd::K_6: s = "\033[17~"; break;
            case kbd::K_7: s = "\033[18~"; break;
            case kbd::K_8: s = "\033[19~"; break;
            case kbd::K_9: s = "\033[20~"; break;
            case kbd::K_0: s = "\033[21~"; break;
            case kbd::K_MINUS: s = "\033[23~"; break;
            case kbd::K_EQUAL: s = "\033[24~"; break;
            default: {
                // Fn + letter: the shifted symbol (handy for | ~ { } on the small keyboard)
                char c = kbd::key_char(k, true);
                if (c) { buf[0] = c; buf[1] = 0; s = buf; }
            }
        }
        if (s) send_input(s);
        return;
    }
    if (opt && (k == kbd::K_SEMI || k == kbd::K_DOT)) {
        // scroll the CYD's history (like Shift+PgUp on a PC terminal)
        const char *s = k == kbd::K_SEMI ? "\033]777;scroll;5\007" : "\033]777;scroll;-5\007";
        cyd_send(s, strlen(s));
        return;
    }
    char out[4] = {0};
    switch (k) {
        case kbd::K_ENTER: send_input("\r"); return;
        case kbd::K_BS: send_input(alt ? "\033\177" : "\177"); return;
        case kbd::K_TAB: send_input("\t"); return;
        default: break;
    }
    char c = kbd::key_char(k, e.shift);
    if (!c) return;
    if (e.ctrl) {
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
        else if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 1);
        else if (c == ' ' || c == '@' || c == '2') c = 0;
        else if (c == '[' || c == '3') c = 27;
        else if (c == '\\' || c == '4') c = 28;
        else if (c == ']' || c == '5') c = 29;
        else if (c == '^' || c == '6') c = 30;
        else if (c == '/' || c == '_' || c == '-' || c == '7') c = 31;
        else if (c == '?' || c == '8') c = 127;
        if (c == 0) { os::tty_input("\0", 1); return; }
    }
    int n = 0;
    if (alt) out[n++] = 27;
    out[n++] = c;
    os::tty_input(out, n);
}

static void input_task(void *)
{
    uint32_t last_poll = 0;
    for (;;) {
        kbd::poll();
        kbd::Event e;
        while (kbd::next_event(&e, 0)) key_event(e);
        // USB serial: a PC terminal types too
        uint8_t b[64];
        int n = usb_serial_jtag_read_bytes(b, sizeof b, 0);
        if (n > 0) {
            g_usb = true;
            os::tty_input((const char *)b, n);
        }
        if (g_rlen) {
            char r[256];
            size_t rn;
            taskENTER_CRITICAL(&g_rmux);
            rn = g_rlen;
            memcpy(r, g_replies, rn);
            g_rlen = 0;
            taskEXIT_CRITICAL(&g_rmux);
            os::tty_input(r, rn);
        }
        vTaskDelay(pdMS_TO_TICKS(4));
        (void)last_poll;
    }
}

// ---------------------------------------------------------------- the Cardputer's screen
static uint16_t *g_rowbuf;

static void draw_status()
{
    static uint32_t last = 0;
    static std::string last_text;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - last < 1000 && !g_full) return;
    last = now;
    std::string left = procfs::hostname();
    net::WifiStatus w = net::wifi_status();
    std::string ip;
    for (auto &i : net::ifaces())
        if (!i.loopback && i.ip) ip = net::ntoa(i.ip);
    std::string mid = w.connected ? (ip.empty() ? w.ssid : ip) : (w.enabled ? "wifi: off-line" : "wifi off");
    time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    char clock[16];
    if (t > 1600000000) strftime(clock, sizeof clock, "%H:%M", &tm);
    else snprintf(clock, sizeof clock, "--:--");
    int bat = port::battery_pct();
    std::string right = std::string(clock) + (bat >= 0 ? " " + std::to_string(bat) + "%" : "");
    std::string text = left + "  " + mid;
    if (g_cyd) text += "  [CYD]";
    if (text == last_text && !g_full) return;
    last_text = text + right;
    auto &d = lcd::dev();
    lcd::lock();
    d.fillRect(0, 0, LCD_W, LCD_STATUS_H, 0x18E3);
    d.setFont(&lgfx::fonts::Font0);
    d.setTextColor(0xE71C, 0x18E3);
    d.setTextDatum(lgfx::middle_left);
    d.drawString(text.c_str(), 3, LCD_STATUS_H / 2);
    d.setTextDatum(lgfx::middle_right);
    d.setTextColor(0x9EFF, 0x18E3);
    d.drawString(right.c_str(), LCD_W - 3, LCD_STATUS_H / 2);
    lcd::unlock();
}

static void draw_term()
{
    auto &d = lcd::dev();
    const TermFont *f = g_cyd ? g_view_font : g_lcd_font;
    int vis_cols = LCD_W / f->w;
    int vis_rows = (LCD_H - LCD_STATUS_H) / f->h;
    lock();
    int rows = g_term.rows, cols = g_term.cols;
    // the viewport follows the cursor when the terminal is bigger than this screen
    int cx = g_term.x, cy = g_term.y;
    int vx = g_vx, vy = g_vy;
    if (cols <= vis_cols) vx = 0;
    else {
        if (cx < vx + 4) vx = cx - 4;
        if (cx >= vx + vis_cols - 4) vx = cx - vis_cols + 5;
        if (vx < 0) vx = 0;
        if (vx > cols - vis_cols) vx = cols - vis_cols;
    }
    if (rows <= vis_rows) vy = 0;
    else {
        if (cy < vy) vy = cy;
        if (cy >= vy + vis_rows) vy = cy - vis_rows + 1;
    }
    bool moved = vx != g_vx || vy != g_vy;
    g_vx = vx, g_vy = vy;
    bool full = g_full || moved;
    int nrows = rows < vis_rows ? rows : vis_rows;
    int ncols = cols - vx < vis_cols ? cols - vx : vis_cols;
    static int last_cur = -1;
    int pw = ncols * f->w;
    lcd::lock();
    for (int r = 0; r < nrows; r++) {
        int tr = vy + r;
        if (!full && !g_term.row_dirty(tr) && tr != last_cur && tr != cy) continue;
        vt::draw_row(g_term, tr, *f, g_pal, g_rowbuf, pw, vx, ncols, (g_term.cursor_on && tr == cy) ? cx : -1, true);
        d.pushImage(0, LCD_STATUS_H + r * f->h, pw, f->h, (lgfx::swap565_t *)g_rowbuf);
    }
    if (full) {
        int used_h = nrows * f->h;
        if (LCD_STATUS_H + used_h < LCD_H) d.fillRect(0, LCD_STATUS_H + used_h, LCD_W, LCD_H - LCD_STATUS_H - used_h, 0);
        if (pw < LCD_W) d.fillRect(pw, LCD_STATUS_H, LCD_W - pw, used_h, 0);
    }
    lcd::unlock();
    last_cur = cy;
    g_term.clear_dirty();
    unlock();
}

static void display_task(void *)
{
    for (;;) {
        if (g_dirty || g_full) {
            g_dirty = false;
            if (g_lcd_on) draw_term();
            else {
                lock();
                g_term.clear_dirty();
                unlock();
            }
        }
        if (g_lcd_on) draw_status();
        g_full = false;
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

void start()
{
    g_mx = xSemaphoreCreateRecursiveMutex();
    g_pal.swap_bytes = true;
    g_pal.init(0xd8d8d8, 0x000000);
    g_rowbuf = (uint16_t *)heap_caps_malloc(LCD_W * 13 * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    g_cyd_font = port::setting("font_cyd", "4x8");
    if (!font_by_name(g_cyd_font)) g_cyd_font = "4x8";
    g_lcd_fname = port::setting("font_lcd", "6x10");
    if (!font_by_name(g_lcd_fname)) g_lcd_fname = "6x10";
    g_lcd_font = font_by_name(g_lcd_fname);
    g_term.init((LCD_H - LCD_STATUS_H) / g_lcd_font->h, LCD_W / g_lcd_font->w);
    g_term.reply = term_reply;
    // USB serial: the PC side of the console
    usb_serial_jtag_driver_config_t uc = {};
    uc.tx_buffer_size = 4096;
    uc.rx_buffer_size = 1024;
    usb_serial_jtag_driver_install(&uc);
    g_usb = true;
    // the CYD link
    uart_config_t cfg = {};
    cfg.baud_rate = CYD_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(CYD_UART, 2048, 16384, 0, nullptr, 0);
    uart_param_config(CYD_UART, &cfg);
    uart_set_pin(CYD_UART, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    apply_geometry();
    os::tty_set_output(write);
    xTaskCreatePinnedToCore(input_task, "kbd", 4096, nullptr, 15, nullptr, 0);
    xTaskCreatePinnedToCore(display_task, "lcd", 4096, nullptr, 6, nullptr, 0);
    xTaskCreatePinnedToCore(cyd_task, "cydlink", 4096, nullptr, 12, nullptr, 0);
}

}  // namespace console
