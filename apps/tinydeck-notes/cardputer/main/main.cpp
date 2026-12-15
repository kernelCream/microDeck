// TinyDeck Notes, the Cardputer: the notes (on the SD card), the list, the editor and the keys. The
// CYD above shows the notes to touch (shared/notes_view.h draws both screens): it gets the list and the
// note on show, and asks for what its taps mean (NL_DO: open, new, write here, pin, delete, line style).
//
// List     ; .  up / down        Enter  open        type anything  a new note starting with it
//          Tab  pin / unpin      Del    delete      swipe on the CYD  next / previous note
// Editor   type to write         Enter  new line (lists carry on; Enter on an empty item ends it)
//          Fn ; . , /  move      Fn [ ]  page up / down      Ctrl Fn , /  start / end of line
//          Del  back             Fn Del  forward      Ctrl Del  word
//          Tab  line style: text, [ ] to do, - bullet, # heading      Ctrl Enter  tick / untick
//          `  done (back to the list)                Notes save themselves as you write.
// G0 held 2 s: TinyDeck Home.
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "board.h"
#include "sdcard.h"
#include "store.h"
#include "tdk_return.h"
#include "notes_view.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <string>
#include <vector>
#include <string.h>
#include <time.h>

using namespace nview;
using namespace kbd;
static const char *TAG = "notes";
static const uart_port_t PORT = UART_NUM_1;
static const uint8_t CYD_BRIGHT = 160;
static const int BRIGHT = 70, DIMMED = 6;

// ---------------------------------------------------------------- time
// TinyDeck Home's time zone: its "tdhome"/"prefs" blob (minutes east of UTC at byte 12, DST at 14)
static int tz_minutes()
{
    nvs_handle_t h;
    int tz = 0;
    if (nvs_open("tdhome", NVS_READONLY, &h) != ESP_OK) return 0;
    uint8_t b[20];
    size_t n = sizeof b;
    if (nvs_get_blob(h, "prefs", b, &n) == ESP_OK && n == 20) tz = (int16_t)(b[12] | b[13] << 8) + (b[14] ? 60 : 0);
    nvs_close(h);
    return tz;
}
static int s_tz;
static uint32_t local_now()
{
    time_t t = time(nullptr);
    return t > 1700000000 ? (uint32_t)(t + s_tz * 60) : 0;
}

// ---------------------------------------------------------------- the link
static SemaphoreHandle_t s_tx;
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[NL_MAX + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = nl_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
struct In { uint8_t type, len, d[8]; };
static QueueHandle_t s_in;
static volatile bool s_req = true;

static void rx_task(void *)
{
    nl_parser_t ps = {};
    uint8_t rx[128];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!nl_feed(&ps, rx[i], &type, &p, &len)) continue;
            if (type == NL_REQ) { s_req = true; continue; }
            In m = {type, (uint8_t)(len < 8 ? len : 8), {0}};
            memcpy(m.d, p, m.len);
            xQueueSend(s_in, &m, 0);
        }
    }
}

static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    s_in = xQueueCreate(16, sizeof(In));
    uart_config_t cfg = {};
    cfg.baud_rate = tdk_link_baud();   // 5 Mbaud to a CYD-S3, 2 to the classic CYD
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 8192, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "nlrx", 4096, nullptr, 11, nullptr, 0);
}

// ---------------------------------------------------------------- the notes
enum Mode { LIST, EDIT, CONFIRM, NOSD };
static Mode s_mode = LIST;
static std::vector<store::Row> s_rows;
static int s_sel, s_top;            // list: 0 is "New note", the notes follow
static std::string s_text;          // the note on show: picked in the list, or being written
static std::string s_file;          // its file ("": a new note, not on the card yet)
static uint32_t s_mtime;            // when it was last saved (local time, 0 unknown)
static uint16_t s_rev = 1;          // changes with every change of s_text
static uint16_t s_lrev = 1;         // changes with every scan of the list (the CYD shows it)
static uint16_t s_lrev_sent;        // the list the CYD has been sent
static bool s_dirty;
static uint32_t s_dirty_at;
static int s_cur, s_want_x = -1;    // the cursor (byte offset), and the column up / down aims for
static int s_scroll;                // the editor's scroll, pixels
static ntext::VLine s_el[900];      // the editor's lines
static int s_enl, s_eh;
static uint32_t s_last_key, s_opened_at, s_sel_at;
static int s_shown = -1;            // the list row whose note is in s_text
static bool s_dim;
static int s_battery = -1;
static bool s_charging;
static SemaphoreHandle_t s_mux;     // the note: the main loop, and the way home

static uint32_t ms() { return hw::millis(); }

static void relayout()
{
    s_enl = ntext::layout(s_text.data(), (int)s_text.size(), cp::style(), s_el, sizeof s_el / sizeof s_el[0], &s_eh);
}

static void keep_cursor_visible()
{
    const int VIEW = LCD_H - 21, LH = cp::style().lh;
    int li = ntext::line_of(s_el, s_enl, s_cur);
    int y = s_el[li].y;
    if (y < s_scroll) s_scroll = y;
    if (y + LH > s_scroll + VIEW) s_scroll = y + LH - VIEW;
    if (s_scroll < 0) s_scroll = 0;
}

static void changed()
{
    s_rev++;
    s_dirty = true;
    s_dirty_at = ms();
    relayout();
    keep_cursor_visible();
}

static bool blank(const std::string &t)
{
    for (char c : t) if (c != ' ' && c != '\n' && c != '\t') return false;
    return true;
}

static void save_now()
{
    if (!s_dirty) return;
    s_dirty = false;
    if (blank(s_text)) {   // an emptied note goes away
        if (!s_file.empty()) store::remove(s_file.c_str());
        s_file.clear();
        s_mtime = 0;
        return;
    }
    if (s_file.empty()) s_file = store::new_name();
    if (store::save(s_file.c_str(), s_text)) s_mtime = store::mtime(s_file.c_str());
    else { s_dirty = true; ESP_LOGW(TAG, "couldn't save %s", s_file.c_str()); }
}

static void rescan(const std::string &keep)
{
    store::scan(s_rows);
    s_lrev++;
    int n = (int)s_rows.size();
    if (!keep.empty())
        for (int i = 0; i < n; i++)
            if (keep == s_rows[i].file) { s_sel = i + 1; break; }
    if (s_sel > n) s_sel = n;
    if (s_sel < 0) s_sel = 0;
    s_shown = -1;
}

// the list's pick, on show (and on the CYD)
static void show_selected()
{
    s_shown = s_sel;
    s_dirty = false;
    if (s_sel == 0 || s_sel > (int)s_rows.size()) { s_text.clear(); s_file.clear(); s_mtime = 0; }
    else {
        const store::Row &r = s_rows[s_sel - 1];
        s_file = r.file;
        store::load(r.file, s_text);
        s_mtime = r.mtime;
    }
    s_rev++;
}

static void start_edit(bool fresh, const char *first)
{
    if (fresh) {
        s_file.clear();
        s_text = first ? first : "";
        s_mtime = 0;
        s_sel = 0;
    } else if (s_shown != s_sel) show_selected();
    s_cur = (int)s_text.size();
    s_want_x = -1;
    s_scroll = 0;
    s_mode = EDIT;
    s_opened_at = ms();
    relayout();
    keep_cursor_visible();
    s_rev++;
    if (fresh && first) { s_dirty = true; s_dirty_at = ms(); }
}

static void close_edit()
{
    save_now();
    std::string f = s_file;
    rescan(f);
    if (f.empty()) s_sel = s_rows.empty() ? 0 : 1;
    s_mode = LIST;
    show_selected();
}

// ---------------------------------------------------------------- editing
static int prev_char(int i) { if (i <= 0) return 0; i--; while (i > 0 && ((uint8_t)s_text[i] & 0xC0) == 0x80) i--; return i; }
static int next_char(int i) { int n = (int)s_text.size(); if (i >= n) return n; i++; while (i < n && ((uint8_t)s_text[i] & 0xC0) == 0x80) i++; return i; }
static void para(int i, int *ps, int *pe)
{
    int a = i, b = i, n = (int)s_text.size();
    while (a > 0 && s_text[a - 1] != '\n') a--;
    while (b < n && s_text[b] != '\n') b++;
    *ps = a, *pe = b;
}

static void insert(const std::string &s)
{
    if (s_text.size() + s.size() > NOTE_MAX) return;
    s_text.insert(s_cur, s);
    s_cur += (int)s.size();
    s_want_x = -1;
    changed();
}

static void backspace()
{
    if (s_cur <= 0) return;
    int p = prev_char(s_cur);
    s_text.erase(p, s_cur - p);
    s_cur = p;
    s_want_x = -1;
    changed();
}

static void delete_forward()
{
    int n = next_char(s_cur);
    if (n == s_cur) return;
    s_text.erase(s_cur, n - s_cur);
    s_want_x = -1;
    changed();
}

static void delete_word()
{
    int p = s_cur;
    while (p > 0 && (s_text[p - 1] == ' ' || s_text[p - 1] == '\n')) p--;
    while (p > 0 && s_text[p - 1] != ' ' && s_text[p - 1] != '\n') p--;
    if (p == s_cur) return;
    s_text.erase(p, s_cur - p);
    s_cur = p;
    s_want_x = -1;
    changed();
}

// Enter: a new line; in a list the next item starts by itself, and Enter on an empty item ends the list
static void new_line()
{
    int ps, pe, skip;
    para(s_cur, &ps, &pe);
    uint8_t k = ntext::classify(s_text.data() + ps, pe - ps, &skip);
    if ((k == ntext::K_BULLET || k == ntext::K_TODO || k == ntext::K_DONE) && s_cur >= ps + skip) {
        if (blank(s_text.substr(ps + skip, pe - ps - skip))) {   // an empty item: the list ends here
            s_text.erase(ps, pe - ps);
            s_cur = ps;
            changed();
            return;
        }
        std::string mark = s_text.substr(ps, skip);
        for (char &c : mark) if (c == 'x' || c == 'X') c = ' ';
        insert("\n" + mark);
        return;
    }
    insert("\n");
}

// the cursor's line: its marks (skip bytes from ps) become mark
static void restyle(int ps, int skip, const char *mark)
{
    int nl = (int)strlen(mark);
    s_text.replace(ps, skip, mark);
    s_cur = s_cur >= ps + skip ? s_cur + nl - skip : ps + nl;
    s_want_x = -1;
    changed();
}

// Tab: the line's style, round and round: text, to do, bullet, heading
static void cycle_style()
{
    int ps, pe, skip;
    para(s_cur, &ps, &pe);
    uint8_t k = ntext::classify(s_text.data() + ps, pe - ps, &skip);
    const char *next = k == ntext::K_TODO || k == ntext::K_DONE ? "- " : k == ntext::K_BULLET ? "# " : k == ntext::K_HEAD ? "" : "[ ] ";
    if (k == ntext::K_BLANK || k == ntext::K_TEXT) skip = 0;
    restyle(ps, skip, next);
}

// a style button on the CYD: the line becomes that (to do, bullet, heading), or plain text if it already is
static void set_style(uint8_t want)
{
    int ps, pe, skip;
    para(s_cur, &ps, &pe);
    uint8_t k = ntext::classify(s_text.data() + ps, pe - ps, &skip);
    if (k == ntext::K_BLANK || k == ntext::K_TEXT) skip = 0;
    bool same = k == want || (want == ntext::K_TODO && k == ntext::K_DONE);
    const char *mark = same ? "" : want == ntext::K_TODO ? "[ ] " : want == ntext::K_BULLET ? "- " : want == ntext::K_HEAD ? "# " : "";
    restyle(ps, skip, mark);
}

// ticks or unticks the box of the line starting at ps; make: turn a plain line into a to-do
static bool toggle(int ps, bool make)
{
    int a, pe, skip;
    if (ps < 0 || ps > (int)s_text.size()) return false;
    para(ps, &a, &pe);
    if (a != ps) return false;
    uint8_t k = ntext::classify(s_text.data() + ps, pe - ps, &skip);
    if (k == ntext::K_TODO || k == ntext::K_DONE) {
        size_t b = s_text.find('[', ps);
        if (b == std::string::npos || (int)b + 1 >= ps + skip) return false;
        s_text[b + 1] = k == ntext::K_TODO ? 'x' : ' ';
    } else if (make) {
        s_text.insert(ps, "[ ] ");
        if (s_cur >= ps) s_cur += 4;
    } else return false;
    changed();
    return true;
}

static void move_vertical(int lines)
{
    int li = ntext::line_of(s_el, s_enl, s_cur);
    const ntext::VLine &l = s_el[li];
    if (s_want_x < 0) s_want_x = nfont::width(nfont::EDIT, s_text.data() + l.src, s_cur - l.src);
    int t = li + lines;
    if (t < 0) { s_cur = 0; return; }
    if (t >= s_enl) { s_cur = (int)s_text.size(); return; }
    const ntext::VLine &m = s_el[t];
    int i = m.src, x = 0, e = m.src + m.len;
    while (i < e) {
        int k;
        uint32_t cp = nfont::utf8(s_text.data() + i, e - i, &k);
        int a = nfont::advance(nfont::EDIT, cp);
        if (x + a / 2 > s_want_x) break;
        x += a;
        i += k;
    }
    // a wrapped line's last space belongs to the next line: stay before it
    if (i == e && t + 1 < s_enl && s_el[t + 1].src == e && i > m.src) i = prev_char(i);
    s_cur = i;
}

static void edit_key(const Event &e)
{
    bool plain_grave = e.key == K_GRAVE && !e.shift && !e.fn && !e.ctrl;
    if (plain_grave || e.key == K_G0) { close_edit(); return; }
    if (e.fn && e.nav != N_NONE) {
        int li = ntext::line_of(s_el, s_enl, s_cur);
        switch (e.nav) {
            case N_UP: if (e.ctrl) s_cur = 0, s_want_x = -1; else move_vertical(-1); break;
            case N_DOWN: if (e.ctrl) s_cur = (int)s_text.size(), s_want_x = -1; else move_vertical(1); break;
            case N_LEFT: s_cur = e.ctrl ? s_el[li].src : prev_char(s_cur); s_want_x = -1; break;
            case N_RIGHT: s_cur = e.ctrl ? s_el[li].src + s_el[li].len : next_char(s_cur); s_want_x = -1; break;
            case N_PGUP: move_vertical(-5); break;
            case N_PGDN: move_vertical(5); break;
            case N_BACK: close_edit(); return;
            default: break;
        }
        if (e.nav != N_OK && e.nav != N_BACK) keep_cursor_visible();   // (the CYD follows the cursor in the state)
        if (e.nav != N_OK) return;
    }
    switch (e.key) {
        case K_ENTER: {
            if (e.ctrl || e.fn) { int ps, pe; para(s_cur, &ps, &pe); toggle(ps, true); }
            else new_line();
            return;
        }
        case K_BS:
            if (e.fn) delete_forward();
            else if (e.ctrl) delete_word();
            else backspace();
            return;
        case K_TAB: cycle_style(); return;
        default: break;
    }
    if (e.ch && !e.ctrl) insert(std::string(1, e.ch));
}

// the list's pick: pinned or not (Tab, or the pin on the CYD)
static void toggle_pin()
{
    if (s_sel < 1 || s_sel > (int)s_rows.size()) return;
    std::string f = s_rows[s_sel - 1].file;
    store::set_pinned(f.c_str(), !s_rows[s_sel - 1].pinned);
    rescan(f);
    show_selected();
}

// the question answered (Enter / ` or the CYD's Delete / Keep)
static void confirm_delete(bool yes)
{
    if (!yes) { s_mode = LIST; return; }
    if (s_sel > 0 && s_sel <= (int)s_rows.size()) store::remove(s_rows[s_sel - 1].file);
    int keep = s_sel;
    rescan("");
    s_sel = keep > (int)s_rows.size() ? (int)s_rows.size() : keep;
    s_mode = LIST;
    show_selected();
}

static void list_key(const Event &e)
{
    int n = (int)s_rows.size();
    switch (e.nav) {
        case N_UP: if (s_sel > 0) s_sel--; s_sel_at = ms(); return;
        case N_DOWN: if (s_sel < n) s_sel++; s_sel_at = ms(); return;
        case N_PGUP: s_sel = s_sel > 3 ? s_sel - 3 : 0; s_sel_at = ms(); return;
        case N_PGDN: s_sel = s_sel + 3 < n ? s_sel + 3 : n; s_sel_at = ms(); return;
        case N_RIGHT: case N_OK: start_edit(s_sel == 0, nullptr); return;
        case N_LEFT: case N_BACK: return;
        default: break;
    }
    if (e.key == K_TAB && s_sel > 0) { toggle_pin(); return; }
    if (e.key == K_BS && s_sel > 0) { s_mode = CONFIRM; return; }
    if (e.ch && !e.ctrl && !e.fn) {   // anything typed: a new note, starting with it
        char c[2] = {e.ch, 0};
        start_edit(true, e.ch == ' ' ? nullptr : c);
    }
}

static void confirm_key(const Event &e)
{
    if (e.key == K_ENTER || e.ch == 'y' || e.ch == 'Y') confirm_delete(true);
    else if (e.key == K_GRAVE || e.key == K_BS || e.key == K_G0 || e.ch == 'n' || e.ch == 'N') confirm_delete(false);
}

// a tap on the CYD asks (NL_DO)
static int u16(const uint8_t *p) { return p[0] | p[1] << 8; }
static void touch_do(const In &m)
{
    if (m.len < 1) return;
    const uint8_t *a = m.d + 1;
    int n = (int)s_rows.size(), na = m.len - 1;
    switch (m.d[0]) {
        case DO_OPEN:   // a note in the CYD's list: picked here too, on show at once
            if (s_mode == LIST && na >= 2 && u16(a) >= 1 && u16(a) <= n) { s_sel = u16(a); s_sel_at = 0; }
            break;
        case DO_NEW:
            if (s_mode == EDIT) close_edit();
            if (s_mode == LIST) start_edit(true, nullptr);
            break;
        case DO_EDIT: {   // write in the note on show, the cursor where the finger was
            if (s_mode != LIST || na < 6) break;
            int idx = u16(a), rev = u16(a + 2), off = u16(a + 4);
            if (idx != s_sel) break;
            if (idx == 0) { start_edit(true, nullptr); break; }
            if (s_shown != s_sel) break;
            bool same = rev == s_rev;   // the text the CYD measured the tap in
            start_edit(false, nullptr);
            if (same && off < (int)s_text.size()) { s_cur = off; keep_cursor_visible(); }
            break;
        }
        case DO_CURSOR:
            if (s_mode == EDIT && na >= 4 && u16(a) == s_rev && u16(a + 2) <= (int)s_text.size()) {
                s_cur = u16(a + 2);
                s_want_x = -1;
                keep_cursor_visible();
            }
            break;
        case DO_DONE: if (s_mode == EDIT) close_edit(); break;
        case DO_PIN: if (s_mode == LIST) toggle_pin(); break;
        case DO_DELETE: if (s_mode == LIST && s_sel > 0) s_mode = CONFIRM; break;
        case DO_CONFIRM: if (s_mode == CONFIRM && na >= 1) confirm_delete(a[0] != 0); break;
        case DO_STYLE: if (s_mode == EDIT && na >= 1) set_style(a[0]); break;
    }
}

// from the CYD: a box ticked, a swipe, a touch
static void cyd_message(const In &m)
{
    s_last_key = ms();
    if (m.type == NL_TOGGLE && m.len >= 4) {
        uint16_t rev = (uint16_t)(m.d[0] | m.d[1] << 8), off = (uint16_t)(m.d[2] | m.d[3] << 8);
        if (rev != s_rev || (s_mode != EDIT && s_mode != LIST)) return;
        if (s_mode == LIST && s_sel == 0) return;
        if (toggle(off, false) && s_mode == LIST) {   // in the list: straight onto the card
            save_now();
            std::string f = s_file;
            uint16_t keep_rev = s_rev;
            rescan(f);
            s_shown = s_sel;
            s_rev = keep_rev;
        }
    } else if (m.type == NL_SWIPE && m.len >= 1 && s_mode == LIST) {
        int n = (int)s_rows.size(), d = (int8_t)m.d[0];
        if (!n) return;
        s_sel += d;
        if (s_sel < 1) s_sel = 1;
        if (s_sel > n) s_sel = n;
        s_sel_at = 0;   // show it at once
    } else if (m.type == NL_DO) touch_do(m);
}

// ---------------------------------------------------------------- to the CYD
static void send_text()
{
    uint8_t b[NL_MAX];
    uint16_t rev = s_rev, n = (uint16_t)s_text.size();
    uint8_t h[4] = {(uint8_t)rev, (uint8_t)(rev >> 8), (uint8_t)n, (uint8_t)(n >> 8)};
    send(NL_TEXT_BEGIN, h, 4);
    const int CH = NL_MAX - 4;
    for (int off = 0; off < n; off += CH) {
        int k = n - off < CH ? n - off : CH;
        b[0] = (uint8_t)rev; b[1] = (uint8_t)(rev >> 8); b[2] = (uint8_t)off; b[3] = (uint8_t)(off >> 8);
        memcpy(b + 4, s_text.data() + off, k);
        send(NL_TEXT_DATA, b, k + 4);
    }
}

// the list, a row a frame (the CYD shows it to tap); a title or snippet cut where a character starts
static void send_list()
{
    uint16_t lr = s_lrev, n = (uint16_t)s_rows.size();
    uint8_t h[4] = {(uint8_t)lr, (uint8_t)(lr >> 8), (uint8_t)n, (uint8_t)(n >> 8)};
    send(NL_LIST_BEGIN, h, 4);
    uint8_t b[16 + 2 * 56];
    auto put = [&](int &k, const char *s) {
        int len = (int)strlen(s);
        if (len > 55) {
            len = 55;
            while (len > 0 && ((uint8_t)s[len] & 0xC0) == 0x80) len--;
        }
        b[k++] = (uint8_t)len;
        memcpy(b + k, s, len);
        k += len;
    };
    for (int i = 0; i < n; i++) {
        const store::Row &r = s_rows[i];
        int k = 0;
        b[k++] = (uint8_t)lr, b[k++] = (uint8_t)(lr >> 8), b[k++] = (uint8_t)i, b[k++] = (uint8_t)(i >> 8);
        memcpy(b + k, &r.mtime, 4);
        k += 4;
        b[k++] = r.pinned;
        put(k, r.title);
        put(k, r.snip);
        send(NL_LIST_ROW, b, k);
    }
    s_lrev_sent = lr;
}

static NState make_state()
{
    NState st = {};
    st.mode = s_mode == EDIT ? NM_EDIT : s_mode == CONFIRM ? NM_CONFIRM : s_mode == NOSD ? NM_NOSD : NM_LIST;
    bool pinned = !s_file.empty() && s_sel > 0 && s_sel <= (int)s_rows.size() && s_rows[s_sel - 1].pinned && s_file == s_rows[s_sel - 1].file;
    uint32_t now = ms();
    bool hints = s_mode == EDIT ? now - s_opened_at < 5000 : (s_mode == LIST && now - s_last_key < 12000);
    st.flags = (pinned ? NS_PINNED : 0) | (!s_dirty && !s_file.empty() ? NS_SAVED : 0) | (s_charging ? NS_CHARGING : 0) | (hints ? NS_ACTIVE : 0);
    st.rev = s_rev;
    st.cursor = (uint16_t)s_cur;
    st.index = (uint16_t)s_sel;
    st.count = (uint16_t)s_rows.size();
    st.words = (uint16_t)ntext::words(s_text.data(), (int)s_text.size());
    st.now = local_now();
    st.mtime = s_mtime;
    st.battery = (int8_t)s_battery;
    st.bright = CYD_BRIGHT;
    st.lrev = s_lrev_sent;
    return st;
}

// ---------------------------------------------------------------- the loop
static Screen s_screen(LCD_W, LCD_H, LCD_H);

static void before_home()
{
    xSemaphoreTake(s_mux, pdMS_TO_TICKS(500));
    save_now();
}

static void input_task(void *)
{
    for (;;) { kbd::poll(); vTaskDelay(pdMS_TO_TICKS(5)); }
}

static void main_task(void *)
{
    uint32_t last_text = 0, last_state = 0, last_batt = 0, last_mount = 0, frame = 0;
    uint16_t rev_sent = 0;
    NState sent = {};
    for (;;) {
        uint32_t now = ms();
        xSemaphoreTake(s_mux, portMAX_DELAY);
        // keys
        Event e;
        while (kbd::next_event(&e, 0)) {
            s_last_key = now;
            if (s_dim) { s_dim = false; lcd::brightness(BRIGHT); }
            switch (s_mode) {
                case LIST: list_key(e); break;
                case EDIT: edit_key(e); break;
                case CONFIRM: confirm_key(e); break;
                case NOSD: break;
            }
        }
        In m;
        while (xQueueReceive(s_in, &m, 0) == pdTRUE) {
            if (s_dim) { s_dim = false; lcd::brightness(BRIGHT); }
            cyd_message(m);
        }
        // the list's pick shows once the keys rest a moment
        if (s_mode == LIST && s_shown != s_sel && now - s_sel_at > 120) show_selected();
        // saving: shortly after the last change
        if (s_mode == EDIT && s_dirty && now - s_dirty_at > 1200) save_now();
        // no card: look again now and then
        if (s_mode == NOSD && now - last_mount > 2000) {
            last_mount = now;
            if (sdcard::mount()) { s_mode = LIST; rescan(""); s_sel = s_rows.empty() ? 0 : 1; show_selected(); }
        }
        if (now - last_batt > 5000 || !last_batt) {
            last_batt = now | 1;
            s_battery = hw::battery_pct();
            s_charging = hw::battery_volts() > 4.22f;
        }
        if (!s_dim && now - s_last_key > 60000) { s_dim = true; lcd::brightness(DIMMED); }
        // the CYD: the text first, then the state that goes with it
        bool req = s_req;
        if (req) s_req = false;
        if (req || (s_rev != rev_sent && now - last_text >= 50)) { send_text(); rev_sent = s_rev; last_text = now; }
        if (req || s_lrev != s_lrev_sent) send_list();
        NState st = make_state();
        if (req || (rev_sent == st.rev && memcmp(&st, &sent, sizeof st)) || now - last_state > 1000) {
            if (rev_sent != st.rev && !req) st.rev = rev_sent;   // still on its way: don't claim it
            send(NL_STATE, &st, sizeof st);
            sent = st;
            last_state = now;
        }
        // this screen
        if (s_mode == LIST && s_sel < s_top) s_top = s_sel;
        if (s_mode == LIST && s_sel >= s_top + 3) s_top = s_sel - 2;
        bool blink = ((now - s_last_key) % 1060) < 640;
        char title[64], snip[8];
        ntext::summary(s_text.data(), (int)(s_text.size() < 400 ? s_text.size() : 400), title, sizeof title, snip, sizeof snip);
        int n = (int)s_rows.size();
        s_screen.render([&](Gfx &g) {
            switch (s_mode) {
                case LIST: cp::draw_list(g, s_rows.data(), n, s_sel, s_top, st.now, s_battery, s_charging); break;
                case CONFIRM:
                    cp::draw_list(g, s_rows.data(), n, s_sel, s_top, st.now, s_battery, s_charging);
                    cp::draw_confirm(g, s_sel > 0 && s_sel <= n ? s_rows[s_sel - 1].title : "");
                    break;
                case EDIT:
                    cp::draw_edit(g, s_text.data(), (int)s_text.size(), s_el, s_enl, s_scroll, s_cur, blink, title, !s_dirty && !s_file.empty(), st.now,
                                  s_battery, s_charging);
                    break;
                case NOSD: cp::draw_nosd(g, st.now, s_battery, s_charging); break;
            }
        }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        xSemaphoreGive(s_mux);
        if (++frame == 10) esp_ota_mark_app_valid_cancel_rollback();
        vTaskDelay(pdMS_TO_TICKS(s_mode == EDIT ? 16 : 30));
    }
}

extern "C" void app_main()
{
    tdk_before_home = before_home;
    tdk_return_start();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    s_tz = tz_minutes();
    store::set_tz(s_tz);
    s_mux = xSemaphoreCreateMutex();
    hw::init();
    lcd::init();
    lcd::brightness(BRIGHT);
    kbd::init();
    link_start();
    s_screen.begin(&lcd::dev(), true);
    if (sdcard::mount()) {
        rescan("");
        s_sel = s_rows.empty() ? 0 : 1;
        show_selected();
    } else s_mode = NOSD;
    s_last_key = hw::millis();
    ESP_LOGI(TAG, "TinyDeck Notes: %d notes, clock %s", (int)s_rows.size(), local_now() ? "set" : "not set");
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 12, nullptr, 0);
    xTaskCreatePinnedToCore(main_task, "notes", 16384, nullptr, 8, nullptr, 1);
}
