// TinyDeck Code, the Cardputer: a small VS Code. The files, the editor and Lua live here; this
// screen is VS Code's side bar (Explorer, Search, Outline, Problems, Terminal) and status bar; the
// CYD is the editor (and a running program's canvas).
//
// Keys (as VS Code, with Fn + ; . , / as the arrows):
//   Ctrl+S save  Ctrl+N new file  Ctrl+W close  Ctrl+Tab next tab  Ctrl+P go to file  Ctrl+Shift+P commands
//   Ctrl+G go to line  Ctrl+Shift+O go to symbol  Ctrl+F find  Ctrl+H replace  Ctrl+R run  Esc (`) stop / close
//   Ctrl+Z / Ctrl+Y undo / redo  Ctrl+X C V  Ctrl+A  Ctrl+D select word / next  Ctrl+/ comment  Ctrl+] [ indent
//   Ctrl+Shift+K delete line  Alt+Fn+; . move line  Shift+Alt+Fn+; . copy line  Shift+Alt+F format  Ctrl+Space suggest
//   Fn+- / Fn+= home / end   Fn+[ ] page up / down   Ctrl+Fn+, / word left / right   Shift: select
//   Opt  the side bar (and back)   Ctrl+1..5  Explorer Search Outline Problems Terminal
#include "board.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "gfx.h"
#include "ws.h"
#include "luart.h"
#include "code.h"
#include "editor.h"
#include "view.h"
#include "view_build.h"
#include "fuzzy.h"
#include "api.h"
#include "tdk_return.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <algorithm>
#include <deque>
#include <string>
#include <vector>
#include <ctype.h>
#include <string.h>
#include <stdio.h>

using namespace kbd;
static const char *TAG = "code";
static const uart_port_t PORT = UART_NUM_1;
static inline uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// ================================================================ the link to the CYD
static SemaphoreHandle_t s_tx;
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[CD_MAXPAY + 8];
    if (n > CD_MAXPAY) return;
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = cd_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
struct Touch { uint8_t state; int16_t x, y; };
static QueueHandle_t s_touch;
static volatile bool s_resync = true;
static volatile uint32_t s_cyd_heard;
static volatile int s_cyd_fps;
static bool s_canvas;              // the CYD shows a program's canvas
static void rx_task(void *)
{
    static cd_parser_t ps;
    uint8_t rx[64];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(30));
        if (n > 0) {
            size_t more = 0;
            uart_get_buffered_data_len(PORT, &more);
            if (more) n += uart_read_bytes(PORT, rx + 1, more < sizeof rx - 1 ? more : sizeof rx - 1, 0);
        }
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!cd_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_cyd_heard = ms();
            if (type == CD_HELLO) s_resync = true;
            else if (type == CD_TOUCH && len >= 5) {
                Touch t = {p[0], (int16_t)(p[1] | p[2] << 8), (int16_t)(p[3] | p[4] << 8)};
                // the stop key over a running program's canvas: ours, not the program's
                static bool on_stop;
                if (t.state == 1) on_stop = s_canvas && t.x >= CD_STOP_X && t.x < CD_STOP_X + CD_STOP_W && t.y >= CD_STOP_Y - 4 && t.y < CD_STOP_Y + CD_STOP_H + 4;
                if (!on_stop) luart::touch(t.x, t.y, t.state != 0);
                xQueueSend(s_touch, &t, 0);
            } else if (type == CD_FPS && len >= 1) s_cyd_fps = p[0];
        }
    }
}
static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    s_touch = xQueueCreate(24, sizeof(Touch));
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
    xTaskCreatePinnedToCore(rx_task, "cdrx", 4096, nullptr, 11, nullptr, 0);
}

// ================================================================ state
static std::vector<Buffer *> T;   // the open editors
static int A = -1;                // the active one
static Buffer *cur() { return A >= 0 && A < (int)T.size() ? T[A] : nullptr; }
enum Focus { F_EDITOR, F_PANEL };
static Focus s_focus = F_EDITOR;
enum View { V_EXPLORER, V_SEARCH, V_OUTLINE, V_PROBLEMS, V_TERMINAL, V_COUNT };
static View s_view = V_EXPLORER;
static const char *const VIEW_NAME[V_COUNT] = {"EXPLORER", "SEARCH", "OUTLINE", "PROBLEMS", "TERMINAL"};
static bool s_dirty_ui = true;     // this screen needs drawing
static std::string s_clip;
static bool s_clip_line;
static bool s_lcd_prog;            // this screen belongs to the program
static SemaphoreHandle_t s_screen;  // this screen: the interface or a program, never both
static uint32_t s_edit_at;         // the last change (for checking and auto-saving)
static uint32_t s_checked_version = ~0u;
static int s_bright = 80;

// ---- the terminal
struct TLine { std::string s; uint8_t kind; };
static std::deque<TLine> s_term;
static std::string s_term_in;
static SemaphoreHandle_t s_term_mux;
static std::string s_term_pending;
static std::vector<std::string> s_hist;
static int s_hist_at = -1;
static void term_add(const std::string &s, uint8_t kind)
{
    // wrapped to the terminal's width
    const int W = 37;
    size_t a = 0;
    do {
        s_term.push_back({s.substr(a, W), kind});
        a += W;
    } while (a < s.size());
    while (s_term.size() > 150) s_term.pop_front();
    s_dirty_ui = true;
}
static void host_out(const char *s, int n, int kind)
{
    xSemaphoreTake(s_term_mux, portMAX_DELAY);
    s_term_pending.push_back((char)('0' + kind));
    s_term_pending.append(s, n);
    s_term_pending.push_back('\x01');
    xSemaphoreGive(s_term_mux);
}
static void term_pump()
{
    std::string p;
    xSemaphoreTake(s_term_mux, portMAX_DELAY);
    p.swap(s_term_pending);
    xSemaphoreGive(s_term_mux);
    size_t a = 0;
    while (a < p.size()) {
        size_t e = p.find('\x01', a);
        if (e == std::string::npos) break;
        uint8_t kind = (uint8_t)(p[a] - '0');
        std::string chunk = p.substr(a + 1, e - a - 1);
        size_t b = 0;
        while (b <= chunk.size()) {
            size_t nl = chunk.find('\n', b);
            if (nl == std::string::npos) { if (b < chunk.size()) term_add(chunk.substr(b), kind); break; }
            term_add(chunk.substr(b, nl - b), kind);
            b = nl + 1;
        }
        a = e + 1;
    }
}

// ---- notifications (bottom right of the CYD) and this screen's status line
struct Note { std::string title; std::vector<std::string> lines; int level; uint32_t until; };
static Note s_note;
static void notify(const std::string &t, int level = 0, std::vector<std::string> lines = {}, uint32_t for_ms = 2500)
{
    s_note = {t, lines, level, ms() + for_ms};
}

// ---- the explorer
struct Node { std::string path, name; bool dir; int depth; };
static std::vector<Node> s_tree;
static std::vector<std::string> s_open_dirs = {"examples"};
static int s_tree_sel, s_tree_top;
static void tree_add(const std::string &dir, int depth)
{
    std::vector<ws::Entry> es;
    if (depth > 5 || !ws::list(dir, es)) return;
    for (auto &e : es) {
        std::string p = dir.empty() ? e.name : dir + "/" + e.name;
        s_tree.push_back({p, e.name, e.dir, depth});
        if (e.dir && std::find(s_open_dirs.begin(), s_open_dirs.end(), p) != s_open_dirs.end()) tree_add(p, depth + 1);
    }
}
static void tree_refresh()
{
    std::string keep = s_tree_sel < (int)s_tree.size() ? s_tree[s_tree_sel].path : "";
    s_tree.clear();
    tree_add("", 0);
    for (int i = 0; i < (int)s_tree.size(); i++) if (s_tree[i].path == keep) s_tree_sel = i;
    if (s_tree_sel >= (int)s_tree.size()) s_tree_sel = (int)s_tree.size() - 1;
    if (s_tree_sel < 0) s_tree_sel = 0;
    s_dirty_ui = true;
}

// ---- search across files
struct Hit { std::string path, text; int line, col; };
static std::string s_search;
static std::vector<Hit> s_hits;
static int s_hit_sel, s_hit_top;
static bool s_searched;

// ---- problems
struct Problem { std::string file, msg; int line; bool runtime; };
static std::vector<Problem> s_problems;
static int s_prob_sel;
static luart::Result s_last_run;
static bool s_have_run_error;

// ================================================================ files
static Lang lang_of(const std::string &name)
{
    size_t d = name.rfind('.');
    std::string e = d == std::string::npos ? "" : name.substr(d);
    return e == ".lua" ? LANG_LUA : e == ".md" ? LANG_MD : LANG_TEXT;
}
static std::string base(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos ? p : p.substr(s + 1); }
static std::string dir_of(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos ? "" : p.substr(0, s); }

static void session_save()
{
    std::string s = std::to_string(A) + "\n";
    for (auto *b : T) s += b->path + "\t" + std::to_string(b->cur.line) + "\t" + std::to_string(b->cur.col) + "\n";
    nvs_handle_t h;
    if (nvs_open("tdcode", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "sess", s.c_str());
        nvs_set_i32(h, "bright", s_bright);
        nvs_commit(h);
        nvs_close(h);
    }
}
static int find_tab(const std::string &path)
{
    for (int i = 0; i < (int)T.size(); i++) if (!T[i]->path.empty() && T[i]->path == path) return i;
    return -1;
}
static void activate(int i)
{
    if (i < 0 || i >= (int)T.size()) return;
    A = i;
    s_focus = F_EDITOR;
    s_dirty_ui = true;
    session_save();
}
static bool open_file(const std::string &path, int line = -1, int col = 0)
{
    int i = find_tab(path);
    if (i < 0) {
        std::string text;
        if (!ws::read(path, text)) { notify("Can't open " + path, 2); return false; }
        Buffer *b = new Buffer();
        b->path = path;
        b->name = base(path);
        b->lang = lang_of(b->name);
        b->set_text(text);
        if (T.size() >= 8) {   // the oldest clean tab makes room
            for (int k = 0; k < (int)T.size(); k++)
                if (!T[k]->dirty && k != A) { delete T[k]; T.erase(T.begin() + k); if (A > k) A--; break; }
            if (T.size() >= 8) { delete b; notify("Too many open files: close one (Ctrl+W)", 1); return false; }
        }
        T.insert(T.begin() + (A < 0 ? 0 : A + 1), b);
        i = A < 0 ? 0 : A + 1;
    }
    activate(i);
    if (line >= 0) {
        Buffer *b = T[i];
        Pos p(line, col);
        b->clamp(p);
        b->move_to(p, false);
        b->top = std::max(0, line - CD_ROWS / 3);
    }
    return true;
}
static bool save(Buffer *b, bool quiet = false)
{
    if (!b || b->path.empty()) return false;
    if (!ws::have_card()) { if (!quiet) notify("No SD card: can't save", 2); return false; }
    if (!ws::write(b->path, b->text())) { notify("Couldn't save " + b->name, 2); return false; }
    b->mark_saved();
    s_dirty_ui = true;
    return true;
}
static void close_tab(int i, bool force = false);
static void session_load()
{
    nvs_handle_t h;
    if (nvs_open("tdcode", NVS_READONLY, &h) != ESP_OK) return;
    int32_t br;
    if (nvs_get_i32(h, "bright", &br) == ESP_OK) s_bright = br;
    size_t n = 0;
    if (nvs_get_str(h, "sess", nullptr, &n) == ESP_OK && n > 1) {
        std::string s(n, 0);
        nvs_get_str(h, "sess", &s[0], &n);
        s.resize(n ? n - 1 : 0);
        int act = atoi(s.c_str());
        size_t a = s.find('\n') + 1;
        while (a < s.size()) {
            size_t e = s.find('\n', a);
            std::string ln = s.substr(a, e - a);
            size_t t1 = ln.find('\t'), t2 = ln.find('\t', t1 + 1);
            if (t1 != std::string::npos && t2 != std::string::npos && ws::exists(ln.substr(0, t1)))
                open_file(ln.substr(0, t1), atoi(ln.c_str() + t1 + 1), atoi(ln.c_str() + t2 + 1));
            if (e == std::string::npos) break;
            a = e + 1;
        }
        if (act < (int)T.size()) A = act;
    }
    nvs_close(h);
}

// ================================================================ checking and running
static void check_now(Buffer *b)
{
    if (!b || b->lang != LANG_LUA || luart::busy()) return;
    std::string src = b->text();
    int line, c0, c1;
    std::string msg;
    bool ok = luart::check(src.data(), src.size(), b->name.c_str(), &line, &c0, &c1, &msg);
    if (b->err_runtime && b->version == s_checked_version) return;
    b->err_runtime = false;
    if (ok) { b->err_line = -1; b->err_msg.clear(); }
    else {
        b->err_line = line - 1;
        b->err_msg = msg;
        if (c0 < 0 && line - 1 < b->lines()) { c0 = b->indent_of(line - 1); c1 = (int)b->line(line - 1).size(); }
        b->err_c0 = c0; b->err_c1 = c1;
    }
    s_checked_version = b->version;
    s_dirty_ui = true;
}
static void problems_refresh()
{
    s_problems.clear();
    for (auto *b : T)
        if (b->err_line >= 0) s_problems.push_back({b->name, b->err_msg, b->err_line, b->err_runtime});
    if (s_prob_sel >= (int)s_problems.size()) s_prob_sel = 0;
}
static void run_active()
{
    Buffer *b = cur();
    if (!b) { notify("Open a .lua file to run it", 1); return; }
    if (b->lang != LANG_LUA) { notify("Only Lua files run", 1); return; }
    if (luart::busy()) { luart::stop(); vTaskDelay(pdMS_TO_TICKS(60)); }
    if (luart::busy()) return;
    save(b, true);
    for (auto *t : T) if (t->err_runtime) { t->err_line = -1; t->err_runtime = false; }
    term_add("> run " + b->name, 2);
    s_view = V_TERMINAL;
    s_canvas = false;
    luart::run(b->text(), b->name);
    s_dirty_ui = true;
}
static void run_finished(const luart::Result &r)
{
    if (!r.error) {
        term_add(r.msg == "stopped" ? "[stopped]" : "[done]", 2);
        if (s_canvas && r.msg != "stopped") notify("Finished: Esc returns to the editor", 0, {}, 3000);
        else s_canvas = false;
        return;
    }
    s_canvas = false;
    term_add(r.file.empty() ? r.msg : r.file + ":" + std::to_string(r.line) + ": " + r.msg, 1);
    size_t a = 0;
    int k = 0;
    while (a < r.trace.size() && k < 6) {
        size_t e = r.trace.find('\n', a);
        std::string ln = r.trace.substr(a, e == std::string::npos ? std::string::npos : e - a);
        while (!ln.empty() && (ln[0] == '\t' || ln[0] == ' ')) ln.erase(0, 1);
        if (ln.find("[C]") == std::string::npos && ln.compare(0, 16, "stack traceback:") != 0) { term_add("  " + ln, 1); k++; }
        if (e == std::string::npos) break;
        a = e + 1;
    }
    // to the line
    if (!r.file.empty() && r.line > 0) {
        int i = find_tab(r.file);
        if (i < 0) for (int q = 0; q < (int)T.size(); q++) if (T[q]->name == r.file) i = q;
        if (i < 0 && ws::exists(r.file)) { open_file(r.file); i = A; }
        if (i >= 0) {
            activate(i);
            Buffer *b = T[i];
            b->err_line = r.line - 1;
            b->err_runtime = true;
            b->err_msg = r.msg;
            b->err_c0 = b->indent_of(std::min(r.line - 1, b->lines() - 1));
            b->err_c1 = (int)b->line(std::min(r.line - 1, b->lines() - 1)).size();
            b->move_to(Pos(r.line - 1, b->err_c0), false);
            b->top = std::max(0, r.line - 1 - CD_ROWS / 3);
            s_checked_version = b->version;
        }
    }
    notify(r.file.empty() ? r.msg : r.file + ":" + std::to_string(r.line), 2, {r.msg.substr(0, 46), "Ctrl+R runs it again"}, 7000);
}

// the program's hooks
static void host_gfx(const uint8_t *p, int n) { send(CD_GFX, p, n); }
static void host_canvas(bool on) { s_canvas = on; }
static void host_lcd(bool on)
{
    if (on) { xSemaphoreTake(s_screen, portMAX_DELAY); s_lcd_prog = true; xSemaphoreGive(s_screen); }
    else { s_lcd_prog = false; s_dirty_ui = true; }
}
static void host_lcd_flip()
{
    xSemaphoreTake(s_screen, portMAX_DELAY);
    gfx::push();
    xSemaphoreGive(s_screen);
}
static bool host_read(const std::string &name, std::string &out)
{
    // an open editor's text first (it may not be saved yet)
    for (auto *b : T) if (b->path == name || b->name == name) { out = b->text(); return true; }
    return ws::read(name, out);
}

// ================================================================ the quick input, suggestions, find, questions
struct QItem { uint8_t icon; uint32_t bits; std::string label, detail, insert; int a, line; int score; };
enum QPurpose { Q_NONE, Q_PICK, Q_NEWFILE, Q_NEWFOLDER, Q_RENAME };
struct Quick { QPurpose p = Q_NONE; std::string in, title, arg; int caret = 0; std::vector<QItem> items; int sel = 0, first = 0; };
static Quick Q;
struct Comp { bool on = false; Pos start; std::vector<QItem> items; int sel = 0, first = 0; };
static Comp CP;
struct Find { bool on = false, rep = false, mc = false; std::string q, r; int field = 0; int count = 0, index = 0; };
static Find FD;
struct Confirm { bool on = false; std::string title, detail, arg; std::vector<std::string> btn; int sel = 0; void (*fn)(int, const std::string &) = nullptr; };
static Confirm CF;

struct Cmd { const char *name, *keys; void (*fn)(); };
extern const Cmd CMDS[];
extern const int NCMDS;

static void quick_refresh();
static void quick_open(QPurpose p, const std::string &in, const std::string &title = "", const std::string &arg = "")
{
    Q = Quick();
    Q.p = p;
    Q.in = in;
    Q.caret = (int)in.size();
    Q.title = title;
    Q.arg = arg;
    CP.on = false;
    quick_refresh();
}
static void sort_items(std::vector<QItem> &v)
{
    std::stable_sort(v.begin(), v.end(), [](const QItem &a, const QItem &b) { return a.score > b.score; });
}
static uint8_t icon_of(const std::string &name)
{
    Lang l = lang_of(name);
    return l == LANG_LUA ? IK_LUA : l == LANG_MD ? IK_MD : IK_TEXT;
}
static void quick_refresh()
{
    Q.items.clear();
    Q.sel = Q.first = 0;
    if (Q.p != Q_PICK) return;
    const std::string &in = Q.in;
    if (!in.empty() && in[0] == '>') {   // commands
        std::string q = in.substr(1);
        while (!q.empty() && q[0] == ' ') q.erase(0, 1);
        for (int i = 0; i < NCMDS; i++) {
            uint32_t bits = 0;
            int s = q.empty() ? 0 : fuzzy_score(q.c_str(), CMDS[i].name, &bits);
            if (s < 0) continue;
            Q.items.push_back({IK_COMMAND, bits, CMDS[i].name, CMDS[i].keys, "", i, 0, q.empty() ? -i : s});
        }
    } else if (!in.empty() && in[0] == ':') {   // a line
        Buffer *b = cur();
        Q.title = b ? "Go to line 1 - " + std::to_string(b->lines()) + "  (line:column)" : "Open a file first";
    } else if (!in.empty() && in[0] == '@') {   // symbols
        Buffer *b = cur();
        if (!b) return;
        std::vector<Outline> ol;
        b->outline(ol);
        std::string q = in.substr(1);
        for (auto &o : ol) {
            uint32_t bits = 0;
            int s = q.empty() ? 0 : fuzzy_score(q.c_str(), o.name.c_str(), &bits);
            if (s < 0) continue;
            Q.items.push_back({IK_FUNC, bits, o.name, "line " + std::to_string(o.line + 1), "", 0, o.line, q.empty() ? -o.line : s});
        }
        if (Q.items.empty() && q.empty()) Q.title = "No symbols in this file";
    } else {   // files
        std::vector<std::string> files;
        ws::all_files(files);
        for (auto &f : files) {
            std::string nm = base(f);
            uint32_t bits = 0;
            int s = in.empty() ? 0 : fuzzy_score(in.c_str(), nm.c_str(), &bits);
            if (s < 0 && !in.empty()) {   // the path, then
                s = fuzzy_score(in.c_str(), f.c_str(), nullptr);
                if (s < 0) continue;
                s /= 2;
                bits = 0;
            }
            // open editors first when nothing is typed
            int recent = find_tab(f) >= 0 ? 1000 : 0;
            Q.items.push_back({icon_of(nm), bits, nm, dir_of(f), f, 0, 0, s + (in.empty() ? recent : 0)});
        }
        if (Q.title.empty()) Q.title = "Search files by name (> commands, : line, @ symbols)";
    }
    sort_items(Q.items);
    if (Q.items.size() > 40) Q.items.resize(40);
}
static void quick_close() { Q.p = Q_NONE; }

// ---- suggestions
static std::string word_before(Buffer *b, int *start)
{
    const std::string &s = b->line(b->cur.line);
    int i = b->cur.col;
    while (i > 0 && (is_ident_char(s[i - 1]) || s[i - 1] == '.')) i--;
    while (i < b->cur.col && s[i] == '.') i++;
    *start = i;
    return s.substr(i, b->cur.col - i);
}
static void comp_update(bool forced)
{
    Buffer *b = cur();
    CP.on = false;
    if (!b || b->lang != LANG_LUA || b->has_sel()) return;
    int st;
    std::string w = word_before(b, &st);
    // not in a comment or a string
    std::vector<uint8_t> sty(b->line(b->cur.line).size() + 1);
    b->lex_styles(b->cur.line, sty.data());
    if (b->cur.col > 0 && (sty[b->cur.col - 1] == ST_COMMENT || sty[b->cur.col - 1] == ST_STRING)) return;
    if (w.empty() && !forced) return;
    if (!w.empty() && isdigit((unsigned char)w[0])) return;
    size_t dot = w.rfind('.');
    std::vector<QItem> &v = CP.items;
    v.clear();
    if (dot != std::string::npos) {
        std::string mod = w.substr(0, dot + 1), q = w.substr(dot + 1);
        for (int i = 0; i < NAPI; i++) {
            if (strncmp(API[i].name, mod.c_str(), mod.size()) != 0) continue;
            const char *m = API[i].name + mod.size();
            if (strchr(m, '.')) continue;
            uint32_t bits = 0;
            int s = q.empty() ? 0 : fuzzy_score(q.c_str(), m, &bits);
            if (s < 0) continue;
            v.push_back({API[i].kind, bits << mod.size(), API[i].name, API[i].detail, API[i].insert ? API[i].insert : API[i].name, 0, 0, s});
        }
    } else {
        for (int i = 0; i < NAPI; i++) {
            if (strchr(API[i].name, '.')) continue;
            uint32_t bits = 0;
            int s = w.empty() ? 0 : fuzzy_score(w.c_str(), API[i].name, &bits);
            if (s < 0) continue;
            if (API[i].kind == IK_SNIPPET) s -= 2;
            v.push_back({API[i].kind, bits, API[i].name, API[i].detail, API[i].insert ? API[i].insert : API[i].name, 0, 0, s});
        }
        std::vector<std::string> words;
        b->words(words, w);
        for (auto &x : words) {
            bool dup = false;
            for (auto &it : v) if (it.label == x) { dup = true; break; }
            if (dup) continue;
            uint32_t bits = 0;
            int s = w.empty() ? 0 : fuzzy_score(w.c_str(), x.c_str(), &bits);
            if (s < 0) continue;
            v.push_back({IK_VAR, bits, x, "", x, 0, 0, s - 1});
        }
    }
    sort_items(v);
    if (v.size() > 30) v.resize(30);
    // nothing to offer, or only what is already typed
    if (v.empty() || (v.size() == 1 && v[0].label == w)) return;
    CP.on = true;
    CP.start = Pos(b->cur.line, st);
    CP.sel = CP.first = 0;
}
static void comp_accept()
{
    Buffer *b = cur();
    if (!CP.on || !b || CP.sel >= (int)CP.items.size()) return;
    const QItem &it = CP.items[CP.sel];
    std::string ins = it.insert;
    // a snippet: the line's indent on each new line, and the cursor where the $ is
    std::string ind(b->indent_of(b->cur.line), ' ');
    std::string out;
    int mark = -1;
    for (char c : ins) {
        if (c == '$') { mark = (int)out.size(); continue; }
        out += c;
        if (c == '\n') out += ind;
    }
    Pos a = CP.start;
    b->replace(a, b->cur, out);
    if (mark >= 0) {
        // walk to the mark
        Pos p = a;
        for (int i = 0; i < mark; i++) { if (out[i] == '\n') { p.line++; p.col = 0; } else p.col++; }
        b->move_to(p, false);
    }
    b->break_group();
    CP.on = false;
}

// ---- find
static void find_count()
{
    Buffer *b = cur();
    FD.count = b && !FD.q.empty() ? b->count(FD.q, FD.mc) : 0;
    FD.index = 0;
    if (b && FD.count && b->has_sel()) {
        Pos a, e;
        b->range(a, e);
        int k = 0;
        Pos fa, fb, from(0, 0);
        for (int i = 0; i < FD.count && b->find(FD.q, from, true, FD.mc, &fa, &fb); i++) {
            k++;
            if (fa == a) { FD.index = k; break; }
            from = fb;
            if (fb.line < from.line) break;
        }
    }
}
static void find_next(bool forward)
{
    Buffer *b = cur();
    if (!b || FD.q.empty()) return;
    Pos a, e, fa, fb;
    b->range(a, e);
    Pos from = forward ? (b->has_sel() ? e : b->cur) : a;
    if (b->find(FD.q, from, forward, FD.mc, &fa, &fb)) {
        b->anc = fa; b->cur = fb; b->sel = true;
        b->scroll_to_cursor(CD_ROWS, CD_COLS);
        if (b->cur.line - b->top > CD_ROWS - 3) b->top = std::max(0, b->cur.line - CD_ROWS / 2);
    }
    find_count();
}
static void find_open(bool rep)
{
    Buffer *b = cur();
    if (!b) return;
    FD.on = true;
    FD.rep = rep;
    FD.field = 0;
    if (b->has_sel() && b->cur.line == b->anc.line) FD.q = b->selected();
    else if (FD.q.empty()) FD.q = b->word_at(b->cur);
    CP.on = false;
    find_count();
}

// ---- a question
static void ask(const std::string &title, const std::string &detail, std::vector<std::string> btn, void (*fn)(int, const std::string &), const std::string &arg = "")
{
    CF.on = true;
    CF.title = title; CF.detail = detail; CF.btn = btn; CF.sel = 0; CF.fn = fn; CF.arg = arg;
}

// ================================================================ commands
static void c_new_file() { quick_open(Q_NEWFILE, s_view == V_EXPLORER && s_focus == F_PANEL && s_tree_sel < (int)s_tree.size() ? (s_tree[s_tree_sel].dir ? s_tree[s_tree_sel].path + "/" : (dir_of(s_tree[s_tree_sel].path).empty() ? "" : dir_of(s_tree[s_tree_sel].path) + "/")) : "", "File name (e.g. game.lua): Enter to create"); }
static void c_new_folder() { quick_open(Q_NEWFOLDER, "", "Folder name: Enter to create"); }
static void c_save() { Buffer *b = cur(); if (b && save(b)) notify("Saved " + b->name, 0, {}, 1200); }
static void c_save_all() { int n = 0; for (auto *b : T) if (b->dirty && save(b, true)) n++; notify("Saved " + std::to_string(n) + " files", 0, {}, 1200); }
static void close_answer(int c, const std::string &arg)
{
    int i = find_tab(arg);
    if (i < 0) for (int k = 0; k < (int)T.size(); k++) if (T[k]->name == arg) i = k;
    if (i < 0) return;
    if (c == 0) { if (save(T[i])) close_tab(i, true); }
    else if (c == 1) close_tab(i, true);
}
static void close_tab(int i, bool force)
{
    if (i < 0 || i >= (int)T.size()) return;
    Buffer *b = T[i];
    if (b->dirty && !force) {
        ask("Save changes to " + b->name + "?", "They're lost if you don't save them.", {"Save", "Don't Save", "Cancel"}, close_answer, b->path.empty() ? b->name : b->path);
        return;
    }
    delete b;
    T.erase(T.begin() + i);
    if (A >= (int)T.size()) A = (int)T.size() - 1;
    else if (A > i) A--;
    CP.on = false;
    FD.on = false;
    s_dirty_ui = true;
    session_save();
}
static void c_close() { close_tab(A); }
static void c_next_tab() { if (!T.empty()) activate((A + 1) % (int)T.size()); }
static void c_prev_tab() { if (!T.empty()) activate((A + (int)T.size() - 1) % (int)T.size()); }
static void c_quick() { quick_open(Q_PICK, ""); }
static void c_palette() { quick_open(Q_PICK, ">"); }
static void c_goto_line() { quick_open(Q_PICK, ":"); }
static void c_goto_symbol() { quick_open(Q_PICK, "@"); }
static void c_find() { find_open(false); }
static void c_replace() { find_open(true); }
static void c_run() { run_active(); }
static void c_stop() { if (luart::busy()) luart::stop(); s_canvas = false; }
static void c_comment() { if (cur()) cur()->toggle_comment(); }
static void c_format() { Buffer *b = cur(); if (b) { int n = b->format(); notify(n ? "Formatted: " + std::to_string(n) + " lines re-indented" : "Already formatted", 0, {}, 1500); } }
static void c_undo() { if (cur()) cur()->undo(); }
static void c_redo() { if (cur()) cur()->redo(); }
static void c_view(View v) { s_view = v; s_focus = F_PANEL; s_dirty_ui = true; if (v == V_EXPLORER) tree_refresh(); if (v == V_PROBLEMS) problems_refresh(); }
static void c_explorer() { c_view(V_EXPLORER); }
static void c_search() { c_view(V_SEARCH); }
static void c_outline() { c_view(V_OUTLINE); }
static void c_problems() { c_view(V_PROBLEMS); }
static void c_terminal() { c_view(V_TERMINAL); }
static void c_bright(int d)
{
    s_bright = std::max(10, std::min(100, s_bright + d));
    lcd::brightness(s_bright);
    uint8_t v = (uint8_t)(s_bright * 255 / 100);
    send(CD_BRIGHT, &v, 1);
    notify("Brightness " + std::to_string(s_bright) + "%", 0, {}, 1000);
    session_save();
}
static void c_bright_up() { c_bright(10); }
static void c_bright_down() { c_bright(-10); }
static void c_indent(int n) { if (cur()) { cur()->indent = n; notify("Indent: " + std::to_string(n) + " spaces", 0, {}, 1000); } }
static void c_indent2() { c_indent(2); }
static void c_indent4() { c_indent(4); }
static void c_rename()
{
    Buffer *b = cur();
    std::string p = s_view == V_EXPLORER && s_focus == F_PANEL && s_tree_sel < (int)s_tree.size() ? s_tree[s_tree_sel].path : (b ? b->path : "");
    if (p.empty()) return;
    quick_open(Q_RENAME, base(p), "New name for " + base(p), p);
}
static void delete_answer(int c, const std::string &path)
{
    if (c != 0) return;
    int i = find_tab(path);
    if (i >= 0) close_tab(i, true);
    if (ws::remove(path)) notify("Deleted " + base(path), 0, {}, 1500);
    else notify("Couldn't delete " + base(path) + " (a folder must be empty)", 2);
    tree_refresh();
}
static void c_delete()
{
    Buffer *b = cur();
    std::string p = s_view == V_EXPLORER && s_focus == F_PANEL && s_tree_sel < (int)s_tree.size() ? s_tree[s_tree_sel].path : (b ? b->path : "");
    if (p.empty()) return;
    ask("Delete '" + base(p) + "'?", "It can't be undone.", {"Delete", "Cancel"}, delete_answer, p);
}
static void c_keys()
{
    static const char *K =
        "# Keyboard shortcuts\n\n"
        "Arrows are Fn + ; . , /   (hold Aa, the Shift key, to select)\n\n"
        "## Files\n- Ctrl+P  go to file\n- Ctrl+N  new file\n- Ctrl+S  save (it also saves by itself)\n- Ctrl+W  close\n- Ctrl+Tab  next tab\n\n"
        "## Editing\n- Ctrl+Z / Ctrl+Y  undo / redo\n- Ctrl+X C V  cut copy paste (no selection: the line)\n- Ctrl+D  select word, then the next one\n"
        "- Ctrl+/  comment\n- Ctrl+] / Ctrl+[  indent / outdent\n- Alt+K  delete line\n- Alt+Fn+; .  move line up / down\n"
        "- Aa+Alt+Fn+; .  copy line\n- Alt+L  format\n- Ctrl+Space  suggestions\n- Fn+- / Fn+=  home / end\n- Fn+[ / Fn+]  page up / down\n\n"
        "## Finding\n- Ctrl+F  find   Ctrl+H  replace\n- Ctrl+G  go to line   Alt+O  go to symbol\n- Alt+P (or Fn+1)  every command\n- Alt+F  search all files\n\n"
        "## Running\n- Ctrl+R  run   Esc (`)  stop\n\n## Panels (this screen)\n- Opt  in and out of the side bar\n- Alt+E / Alt+T  Explorer / Terminal\n- Ctrl+1..5  Explorer Search Outline Problems Terminal\n";
    Buffer *b = new Buffer();
    b->name = "Keyboard Shortcuts.md";
    b->lang = LANG_MD;
    b->set_text(K);
    b->readonly = true;
    T.insert(T.begin() + (A < 0 ? 0 : A + 1), b);
    activate(A < 0 ? 0 : A + 1);
}
static void c_about() { notify("microDeck Code", 0, {"Lua 5.4 (MIT), VS Code's look (MIT)", std::to_string(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024) + " KB free"}, 4000); }
static void c_home() { c_save_all(); vTaskDelay(pdMS_TO_TICKS(100)); tdk_go_home(); }
static void c_restore()
{
    int n = ws::restore_examples();
    // open editors of them: the restored text
    for (auto *b : T)
        if (b->path.compare(0, 9, "examples/") == 0) { std::string t; if (ws::read(b->path, t)) { int l = b->cur.line; b->set_text(t); b->move_to(Pos(l, 0), false); } }
    tree_refresh();
    notify(n ? "Restored " + std::to_string(n) + " examples" : "No SD card", n ? 0 : 2, {}, 2000);
}
static void c_clear_term() { s_term.clear(); s_dirty_ui = true; }
static void c_select_all() { if (cur()) cur()->select_all(); }
static void c_copy() { Buffer *b = cur(); if (!b) return; bool whole; s_clip = b->cut_or_copy(false, &whole); s_clip_line = whole; notify("Copied", 0, {}, 900); }
static void c_cut() { Buffer *b = cur(); if (!b) return; bool whole; s_clip = b->cut_or_copy(true, &whole); s_clip_line = whole; }
static void c_paste() { Buffer *b = cur(); if (b && !s_clip.empty()) b->paste(s_clip, s_clip_line); }

const Cmd CMDS[] = {
    {"Run: Start", "Ctrl+R", c_run},
    {"Run: Stop", "Esc (`)", c_stop},
    {"File: New File...", "Ctrl+N", c_new_file},
    {"File: New Folder...", "", c_new_folder},
    {"File: Save", "Ctrl+S", c_save},
    {"File: Save All", "", c_save_all},
    {"File: Rename...", "", c_rename},
    {"File: Delete", "", c_delete},
    {"View: Close Editor", "Ctrl+W", c_close},
    {"View: Next Editor", "Ctrl+Tab", c_next_tab},
    {"View: Previous Editor", "Ctrl+Aa+Tab", c_prev_tab},
    {"Go to File...", "Ctrl+P", c_quick},
    {"Go to Line...", "Ctrl+G", c_goto_line},
    {"Go to Symbol in Editor...", "Alt+O", c_goto_symbol},
    {"Find", "Ctrl+F", c_find},
    {"Replace", "Ctrl+H", c_replace},
    {"Toggle Line Comment", "Ctrl+/", c_comment},
    {"Format Document", "Alt+L", c_format},
    {"Undo", "Ctrl+Z", c_undo},
    {"Redo", "Ctrl+Y  Alt+Z", c_redo},
    {"Select All", "Ctrl+A", c_select_all},
    {"Edit: Copy", "Ctrl+C", c_copy},
    {"Edit: Cut", "Ctrl+X", c_cut},
    {"Edit: Paste", "Ctrl+V", c_paste},
    {"View: Show Explorer", "Alt+E  Ctrl+1", c_explorer},
    {"View: Show Search", "Alt+F  Ctrl+2", c_search},
    {"View: Show Outline", "Ctrl+3", c_outline},
    {"View: Show Problems", "Alt+M  Ctrl+4", c_problems},
    {"View: Toggle Terminal", "Alt+T  Ctrl+5", c_terminal},
    {"Terminal: Clear", "", c_clear_term},
    {"Preferences: Brightness Up", "Fn+Ctrl+=", c_bright_up},
    {"Preferences: Brightness Down", "Fn+Ctrl+-", c_bright_down},
    {"Preferences: Indent with 2 Spaces", "", c_indent2},
    {"Preferences: Indent with 4 Spaces", "", c_indent4},
    {"microDeck: Restore the Examples", "", c_restore},
    {"Help: Keyboard Shortcuts", "", c_keys},
    {"Help: About", "", c_about},
    {"microDeck: Back to Home", "G0 2 s", c_home},
};
const int NCMDS = sizeof(CMDS) / sizeof(CMDS[0]);

static void quick_accept()
{
    Quick q = Q;
    quick_close();
    if (q.p == Q_PICK) {
        if (!q.in.empty() && q.in[0] == ':') {
            Buffer *b = cur();
            int l = 0, c = 0;
            if (b && sscanf(q.in.c_str() + 1, "%d:%d", &l, &c) >= 1) {
                Pos p(l - 1, c > 0 ? c - 1 : b->indent_of(std::max(0, std::min(l - 1, b->lines() - 1))));
                b->clamp(p);
                b->move_to(p, false);
                b->top = std::max(0, p.line - CD_ROWS / 3);
            }
            return;
        }
        if (q.sel >= (int)q.items.size()) return;
        const QItem &it = q.items[q.sel];
        if (!q.in.empty() && q.in[0] == '>') CMDS[it.a].fn();
        else if (!q.in.empty() && q.in[0] == '@') {
            Buffer *b = cur();
            if (b) { b->move_to(Pos(it.line, b->indent_of(it.line)), false); b->top = std::max(0, it.line - CD_ROWS / 3); }
        } else open_file(it.insert);
        return;
    }
    std::string name = q.in;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    if (name.empty()) return;
    if (!ws::have_card()) { notify("No SD card", 2); return; }
    if (q.p == Q_NEWFILE) {
        if (ws::exists(name)) { open_file(name); return; }
        std::string d = dir_of(name);
        if (!d.empty() && !ws::exists(d)) ws::mkdir(d);
        if (name.find('.') == std::string::npos) name += ".lua";
        if (!ws::write(name, "")) { notify("Couldn't create " + name, 2); return; }
        if (!d.empty() && std::find(s_open_dirs.begin(), s_open_dirs.end(), d) == s_open_dirs.end()) s_open_dirs.push_back(d);
        tree_refresh();
        open_file(name);
    } else if (q.p == Q_NEWFOLDER) {
        if (ws::mkdir(name)) { s_open_dirs.push_back(name); tree_refresh(); } else notify("Couldn't create " + name, 2);
    } else if (q.p == Q_RENAME) {
        std::string to = dir_of(q.arg).empty() ? name : dir_of(q.arg) + "/" + name;
        if (to == q.arg) return;
        if (ws::rename(q.arg, to)) {
            int i = find_tab(q.arg);
            if (i >= 0) { T[i]->path = to; T[i]->name = base(to); T[i]->lang = lang_of(to); }
            tree_refresh();
            session_save();
        } else notify("Couldn't rename", 2);
    }
}

// ================================================================ keys
static bool alt_held() { return is_held(held(), K_ALT); }
static bool opt_held() { return is_held(held(), K_OPT); }

// text input for the boxes (quick input, find, search, terminal): true if the key was used
static bool edit_line(std::string &s, int &caret, const Event &e)
{
    if (caret > (int)s.size()) caret = (int)s.size();
    if (e.key == K_BS && !e.fn) { if (caret > 0) { s.erase(caret - 1, 1); caret--; } return true; }
    if (e.key == K_BS && e.fn) { if (caret < (int)s.size()) s.erase(caret, 1); return true; }
    if (e.fn && e.nav == N_LEFT) { if (caret > 0) caret--; return true; }
    if (e.fn && e.nav == N_RIGHT) { if (caret < (int)s.size()) caret++; return true; }
    if (e.fn && e.key == K_MINUS) { caret = 0; return true; }
    if (e.fn && e.key == K_EQUAL) { caret = (int)s.size(); return true; }
    char c = e.ch;
    if (e.key == K_GRAVE && e.fn) c = '`';
    if (c && !e.ctrl && s.size() < 60) { s.insert(s.begin() + caret, c); caret++; return true; }
    return false;
}
static int list_move(int sel, int n, const Event &e)
{
    if (e.nav == N_UP) return sel > 0 ? sel - 1 : n - 1;
    if (e.nav == N_DOWN) return sel + 1 < n ? sel + 1 : 0;
    if (e.nav == N_PGUP) return std::max(0, sel - 7);
    if (e.nav == N_PGDN) return std::min(n - 1, sel + 7);
    return sel;
}

static bool key_overlays(const Event &e)
{
    bool esc = e.key == K_GRAVE && !e.fn && !e.shift && !e.ctrl;
    if (CF.on) {
        if (esc) CF.on = false;
        else if (e.nav == N_LEFT || (e.key == K_TAB && e.shift)) CF.sel = (CF.sel + (int)CF.btn.size() - 1) % (int)CF.btn.size();
        else if (e.nav == N_RIGHT || e.key == K_TAB) CF.sel = (CF.sel + 1) % (int)CF.btn.size();
        else if (e.key == K_ENTER) { Confirm c = CF; CF.on = false; if (c.fn) c.fn(c.sel, c.arg); }
        return true;
    }
    if (Q.p != Q_NONE) {
        if (esc) { quick_close(); return true; }
        if (e.key == K_ENTER) { quick_accept(); return true; }
        if (e.fn && (e.nav == N_UP || e.nav == N_DOWN || e.nav == N_PGUP || e.nav == N_PGDN)) { if (!Q.items.empty()) Q.sel = list_move(Q.sel, (int)Q.items.size(), e); return true; }
        if (e.key == K_TAB && !Q.items.empty()) { Q.sel = (Q.sel + (e.shift ? (int)Q.items.size() - 1 : 1)) % (int)Q.items.size(); return true; }
        std::string before = Q.in;
        edit_line(Q.in, Q.caret, e);
        if (Q.in != before) quick_refresh();
        return true;
    }
    if (FD.on && s_focus == F_EDITOR) {
        Buffer *b = cur();
        if (esc) { FD.on = false; return true; }
        if (e.key == K_ENTER) {
            if (FD.rep && e.ctrl && b) { int n = b->replace_all(FD.q, FD.r, FD.mc); notify("Replaced " + std::to_string(n), 0, {}, 1500); find_count(); }
            else if (FD.rep && FD.field == 1 && b) {
                if (b->has_sel() && (FD.mc ? b->selected() == FD.q : strcasecmp(b->selected().c_str(), FD.q.c_str()) == 0)) { Pos a, x; b->range(a, x); b->replace(a, x, FD.r); }
                find_next(true);
            } else find_next(!e.shift);
            return true;
        }
        if (e.key == K_TAB && FD.rep) { FD.field ^= 1; return true; }
        if (e.key == K_C && alt_held()) { FD.mc = !FD.mc; find_count(); return true; }
        if (e.fn && (e.nav == N_UP || e.nav == N_DOWN)) { find_next(e.nav == N_DOWN); return true; }
        std::string &s = FD.field ? FD.r : FD.q;
        int caret = (int)s.size();
        std::string before = s;
        if (edit_line(s, caret, e)) {
            if (FD.field == 0 && s != before) {   // as you type: the next match from where the selection starts
                if (b) { Pos a, x; b->range(a, x); b->move_to(a, false); }
                find_next(true);
            }
            return true;
        }
        if (e.ctrl) return false;   // shortcuts still work
        return true;
    }
    if (CP.on && s_focus == F_EDITOR) {
        if (esc) { CP.on = false; return true; }
        if (e.fn && (e.nav == N_UP || e.nav == N_DOWN)) { CP.sel = list_move(CP.sel, (int)CP.items.size(), e); return true; }
        if ((e.key == K_TAB && !e.shift) || (e.key == K_ENTER && !e.ctrl && !e.shift)) { comp_accept(); return true; }
    }
    return false;
}

static void key_editor(const Event &e)
{
    Buffer *b = cur();
    if (!b) {
        if (e.ctrl && e.key == K_N) c_new_file();
        return;
    }
    bool sh = e.shift, ctl = e.ctrl, alt = alt_held();
    // moving
    if (e.fn && e.nav != N_NONE && e.nav != N_OK && e.nav != N_BACK) {
        CP.on = false;
        if (alt && (e.nav == N_UP || e.nav == N_DOWN)) { if (sh) b->copy_lines(e.nav == N_UP ? -1 : 1); else b->move_lines(e.nav == N_UP ? -1 : 1); return; }
        switch (e.nav) {
            case N_UP: b->up(1, sh); break;
            case N_DOWN: b->down(1, sh); break;
            case N_LEFT: if (ctl) b->word_left(sh); else b->left(sh); break;
            case N_RIGHT: if (ctl) b->word_right(sh); else b->right(sh); break;
            case N_PGUP: if (ctl) b->move_to(Pos(0, 0), sh); else { b->up(CD_ROWS - 1, sh); b->top = std::max(0, b->top - (CD_ROWS - 1)); } break;
            case N_PGDN: if (ctl) b->move_to(Pos(b->lines() - 1, (int)b->line(b->lines() - 1).size()), sh); else { b->down(CD_ROWS - 1, sh); b->top += CD_ROWS - 1; } break;
            default: break;
        }
        return;
    }
    if (e.fn && e.key == K_MINUS && !ctl) { b->home(sh); return; }
    if (e.fn && e.key == K_EQUAL && !ctl) { b->end(sh); return; }
    if (e.fn && ctl && e.key == K_EQUAL) { c_bright_up(); return; }
    if (e.fn && ctl && e.key == K_MINUS) { c_bright_down(); return; }
    if (e.fn && e.key == K_BS) { b->del(); return; }
    if (ctl) {
        switch (e.key) {
            case K_Z: if (sh) b->redo(); else b->undo(); CP.on = false; return;
            case K_Y: b->redo(); return;
            case K_X: case K_C: {
                bool whole;
                s_clip = b->cut_or_copy(e.key == K_X, &whole);
                s_clip_line = whole;
                return;
            }
            case K_V: b->paste(s_clip, s_clip_line); return;
            case K_A: b->select_all(); return;
            case K_D: b->select_word_or_next(); return;
            case K_L: { int l = b->cur.line; b->anc = Pos(l, 0); b->cur = l + 1 < b->lines() ? Pos(l + 1, 0) : Pos(l, (int)b->line(l).size()); b->sel = true; return; }
            case K_SLASH: b->toggle_comment(); return;
            case K_RBRACKET: { bool s0 = b->sel; Pos c0 = b->cur, a0 = b->anc; b->anc = Pos(b->cur.line, 0); b->sel = true; if (s0) b->anc = a0; else { b->anc = Pos(c0.line, 0); b->cur = Pos(c0.line, (int)b->line(c0.line).size()); } b->tab(false); if (!s0) { b->sel = false; b->cur = Pos(c0.line, c0.col + b->indent); b->clamp(b->cur); b->anc = b->cur; } return; }
            case K_LBRACKET: b->tab(true); return;
            case K_K: if (sh) b->delete_line(); return;
            case K_ENTER: {   // a new line below (Shift: above), wherever the cursor is
                if (sh) { b->move_to(Pos(b->cur.line, 0), false); b->replace(b->cur, b->cur, std::string(b->indent_of(b->cur.line), ' ') + "\n"); b->move_to(Pos(b->cur.line - 1, b->indent_of(b->cur.line - 1)), false); }
                else { b->end(false); b->newline(); }
                return;
            }
            case K_SPACE: comp_update(true); return;
            default: break;
        }
        return;
    }
    if (alt && sh && e.key == K_F) { c_format(); return; }
    // typing
    bool typed = false;
    if (e.key == K_ENTER) { b->newline(); CP.on = false; return; }
    if (e.key == K_BS) { b->backspace(); typed = true; }
    else if (e.key == K_TAB) { b->tab(sh); CP.on = false; return; }
    else {
        char c = e.ch;
        if (e.key == K_GRAVE && (e.fn || sh)) c = sh ? '~' : '`';
        if (!c) return;
        b->type(std::string(1, c));
        typed = true;
        if (!is_ident_char(c) && c != '.' && c != ':') { CP.on = false; typed = false; }
    }
    if (typed) comp_update(false);
}

static void key_panel(const Event &e)
{
    bool esc = e.key == K_GRAVE && !e.fn && !e.shift && !e.ctrl;
    if (esc) { s_focus = F_EDITOR; s_dirty_ui = true; return; }
    // lists move with ; . (with or without Fn) where nothing is typed
    Event n = e;
    if (s_view == V_EXPLORER || s_view == V_OUTLINE || s_view == V_PROBLEMS) n.fn = true;
    switch (s_view) {
        case V_EXPLORER: {
            int cnt = (int)s_tree.size();
            if (n.nav == N_UP || n.nav == N_DOWN || n.nav == N_PGUP || n.nav == N_PGDN) { if (cnt) s_tree_sel = list_move(s_tree_sel, cnt, n); break; }
            if (s_tree_sel >= cnt) break;
            Node nd = s_tree[s_tree_sel];
            bool open = std::find(s_open_dirs.begin(), s_open_dirs.end(), nd.path) != s_open_dirs.end();
            if (e.key == K_ENTER || (nd.dir && (n.nav == N_RIGHT || n.nav == N_LEFT))) {
                if (nd.dir) {
                    if (n.nav == N_RIGHT && open) break;
                    if (n.nav == N_LEFT && !open) break;
                    if (open) s_open_dirs.erase(std::find(s_open_dirs.begin(), s_open_dirs.end(), nd.path));
                    else s_open_dirs.push_back(nd.path);
                    tree_refresh();
                } else if (open_file(nd.path)) s_focus = F_EDITOR;
                break;
            }
            if (n.nav == N_LEFT && !nd.dir && nd.depth > 0) {   // to the folder
                for (int i = s_tree_sel; i >= 0; i--) if (s_tree[i].dir && s_tree[i].depth == nd.depth - 1) { s_tree_sel = i; break; }
                break;
            }
            if (e.key == K_N && !e.ctrl) { if (e.shift) c_new_folder(); else c_new_file(); }
            else if (e.key == K_R && !e.ctrl) c_rename();
            else if (e.key == K_BS) c_delete();
            break;
        }
        case V_SEARCH: {
            if (e.key == K_ENTER) {
                if (!s_hits.empty() && s_searched) {
                    Hit &h = s_hits[s_hit_sel];
                    if (open_file(h.path, h.line, h.col)) {
                        Buffer *b = cur();
                        b->anc = Pos(h.line, h.col); b->cur = Pos(h.line, h.col + (int)s_search.size()); b->sel = true; b->clamp(b->cur);
                        s_focus = F_EDITOR;
                    }
                    break;
                }
                // search every file
                s_hits.clear();
                s_hit_sel = s_hit_top = 0;
                std::vector<std::string> files;
                ws::all_files(files);
                for (auto &f : files) {
                    std::string text;
                    if (!host_read(f, text)) continue;
                    Buffer tmp;
                    tmp.set_text(text);
                    Pos a, x, from(0, 0);
                    int n2 = tmp.count(s_search, false);
                    for (int k = 0; k < n2 && s_hits.size() < 120; k++) {
                        if (!tmp.find(s_search, from, true, false, &a, &x)) break;
                        if (x < from) break;
                        s_hits.push_back({f, tmp.line(a.line), a.line, a.col});
                        from = x;
                    }
                }
                s_searched = true;
                break;
            }
            if (e.fn && (e.nav == N_UP || e.nav == N_DOWN || e.nav == N_PGUP || e.nav == N_PGDN)) { if (!s_hits.empty()) s_hit_sel = list_move(s_hit_sel, (int)s_hits.size(), e); break; }
            int caret = (int)s_search.size();
            std::string before = s_search;
            edit_line(s_search, caret, e);
            if (s_search != before) s_searched = false;
            break;
        }
        case V_OUTLINE: {
            Buffer *b = cur();
            if (!b) break;
            std::vector<Outline> ol;
            b->outline(ol);
            static int sel;
            if (n.nav == N_UP || n.nav == N_DOWN || n.nav == N_PGUP || n.nav == N_PGDN) { if (!ol.empty()) sel = list_move(sel, (int)ol.size(), n); }
            extern int g_outline_sel;
            g_outline_sel = sel;
            if (e.key == K_ENTER && sel < (int)ol.size()) { b->move_to(Pos(ol[sel].line, b->indent_of(ol[sel].line)), false); b->top = std::max(0, ol[sel].line - CD_ROWS / 3); s_focus = F_EDITOR; }
            break;
        }
        case V_PROBLEMS: {
            problems_refresh();
            if (n.nav == N_UP || n.nav == N_DOWN) { if (!s_problems.empty()) s_prob_sel = list_move(s_prob_sel, (int)s_problems.size(), n); }
            if (e.key == K_ENTER && s_prob_sel < (int)s_problems.size()) {
                Problem &p = s_problems[s_prob_sel];
                for (int i = 0; i < (int)T.size(); i++)
                    if (T[i]->name == p.file) { activate(i); T[i]->move_to(Pos(p.line, T[i]->err_c0), false); T[i]->top = std::max(0, p.line - CD_ROWS / 3); }
            }
            break;
        }
        case V_TERMINAL: {
            if (e.key == K_ENTER) {
                if (luart::busy() || s_term_in.empty()) break;
                term_add("> " + s_term_in, 2);
                s_hist.push_back(s_term_in);
                s_hist_at = -1;
                luart::repl(s_term_in);
                s_term_in.clear();
                break;
            }
            if (e.fn && (e.nav == N_UP || e.nav == N_DOWN) && !s_hist.empty()) {
                if (e.nav == N_UP) s_hist_at = s_hist_at < 0 ? (int)s_hist.size() - 1 : std::max(0, s_hist_at - 1);
                else s_hist_at = s_hist_at < 0 ? -1 : (s_hist_at + 1 < (int)s_hist.size() ? s_hist_at + 1 : -1);
                s_term_in = s_hist_at < 0 ? "" : s_hist[s_hist_at];
                break;
            }
            int caret = (int)s_term_in.size();
            edit_line(s_term_in, caret, e);
            break;
        }
        default: break;
    }
    s_dirty_ui = true;
}
int g_outline_sel;

static void handle_key(const Event &e)
{
    s_dirty_ui = true;
    bool esc = e.key == K_GRAVE && !e.fn && !e.shift && !e.ctrl;
    // a running program owns the keys (Esc stops it; Ctrl+R runs again)
    if (luart::busy() && luart::running_name()[0]) {
        luart::key_down(e.key);
        if (esc) { luart::stop(); return; }
        if (e.ctrl && e.key == K_R) { run_active(); return; }
        if (s_canvas || s_lcd_prog) return;
    }
    if (esc && s_canvas && !luart::busy()) { s_canvas = false; return; }
    if (key_overlays(e)) return;
    // shortcuts that work everywhere
    if (e.ctrl) {
        bool sh = e.shift;
        switch (e.key) {
            case K_S: c_save(); return;
            case K_N: if (!sh) { c_new_file(); return; } break;
            case K_W: c_close(); return;
            case K_TAB: if (sh) c_prev_tab(); else c_next_tab(); return;
            case K_P: if (sh) c_palette(); else c_quick(); return;
            case K_G: c_goto_line(); return;
            case K_O: if (sh) { c_goto_symbol(); return; } break;
            case K_F: if (sh) c_search(); else c_find(); return;
            case K_H: c_replace(); return;
            case K_R: c_run(); return;
            case K_M: if (sh) { c_problems(); return; } break;
            case K_E: if (sh) { c_explorer(); return; } break;
            case K_GRAVE: c_terminal(); return;
            case K_1: c_explorer(); return;
            case K_2: c_search(); return;
            case K_3: c_outline(); return;
            case K_4: c_problems(); return;
            case K_5: c_terminal(); return;
            default: break;
        }
    }
    if (e.fn && e.key == K_1) { c_palette(); return; }   // F1, as in VS Code
    if (alt_held() && !e.ctrl && !e.fn) {
        switch (e.key) {
            case K_P: c_palette(); return;
            case K_O: c_goto_symbol(); return;
            case K_F: if (e.shift) break; c_search(); return;
            case K_M: c_problems(); return;
            case K_K: if (cur()) cur()->delete_line(); return;
            case K_Z: c_redo(); return;
            case K_T: c_terminal(); return;
            case K_E: c_explorer(); return;
            case K_L: c_format(); return;
            default: break;
        }
    }
    if (esc && s_focus == F_EDITOR) {
        Buffer *b = cur();
        if (luart::busy()) luart::stop();
        else if (b && b->has_sel()) b->move_to(b->cur, false);
        else if (b && b->err_runtime) { b->err_line = -1; b->err_runtime = false; }
        s_note.until = 0;
        return;
    }
    if (s_focus == F_PANEL) key_panel(e);
    else key_editor(e);
}

// ---- touches on the CYD
// What's on the CYD is laid out the same on both sides (code.h, view.h's ovl_geom), so a touch is read
// against what was drawn: the tab bar's buttons and tabs, the pop-ups' rows and keys, the welcome page's
// buttons, the code. In the code: tap = the cursor (twice: a word), drag = scroll (up/down, or sideways
// for long lines), press and hold = select from there (drag to extend), then an edit menu.
static void build_overlay(std::vector<uint8_t> &v);
static void context_menu()   // after a selection by touch: the things to do with it
{
    quick_open(Q_PICK, ">");
    Q.items.clear();
    static const char *const N[] = {"Edit: Copy", "Edit: Cut", "Edit: Paste", "Select All", "Toggle Line Comment", "Undo"};
    for (const char *n : N)
        for (int i = 0; i < NCMDS; i++)
            if (!strcmp(CMDS[i].name, n)) Q.items.push_back({IK_COMMAND, 0, CMDS[i].name, CMDS[i].keys, "", i, 0, 0});
}
static Pos pos_at(Buffer *b, int x, int y)
{
    int row = (y - CD_CODE_Y) / CD_LH, col = (x - CD_TEXT_X + CD_CW / 2) / CD_CW;
    if (row < 0) row = 0;
    if (col < 0) col = 0;
    Pos p(b->top + row, b->hs + col);
    b->clamp(p);
    return p;
}
static void list_step(int d)   // a drag in a pop-up's list: the choice (and the rows shown) move with it
{
    if (Q.p != Q_NONE && !Q.items.empty()) Q.sel = std::max(0, std::min((int)Q.items.size() - 1, Q.sel + d));
    else if (CP.on && !CP.items.empty()) CP.sel = std::max(0, std::min((int)CP.items.size() - 1, CP.sel + d));
}
static bool in(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; }

// a tap at x, y (the finger came down and up there)
static void tap_at(int x, int y, const CdOvl &ov, const OvlGeom &g)
{
    static uint32_t last_tap;
    static int16_t ltx, lty;
    Buffer *b = cur();
    bool inbox = in(x, y, g.x, g.y, g.w, g.h);
    if (CF.on) {   // a question: its buttons; outside it, no
        std::vector<const char *> labels;
        for (auto &s2 : CF.btn) labels.push_back(s2.c_str());
        for (int k = 0; k < (int)labels.size(); k++) {
            int bx, bw;
            confirm_btn(g, labels.data(), (int)labels.size(), k, &bx, &bw);
            if (in(x, y, bx - 3, g.y + g.h - CONFIRM_BTN_H - 11, bw + 6, CONFIRM_BTN_H + 6)) { Confirm c = CF; CF.on = false; if (c.fn) c.fn(k, c.arg); return; }
        }
        if (!inbox) CF.on = false;
        return;
    }
    if (Q.p != Q_NONE) {   // the palette, quick open, a name to type: a row chooses; outside, it closes
        if (!inbox) { quick_close(); return; }
        if (g.n && in(x, y, g.row_x, g.list_y, g.row_w, g.n * g.rowh)) {
            Q.sel = Q.first + (y - g.list_y) / g.rowh;
            quick_accept();
        }
        return;
    }
    if (FD.on && ov.kind == OV_FIND && inbox) {   // find: previous, next, close; Aa; the fields
        for (int k = 0; k < 3; k++)
            if (in(x, y, find_key_x(g, k), g.y, FIND_KEY, FIND_KEY + 6)) {
                if (k == 2) FD.on = false;
                else find_next(k == 1);
                return;
            }
        if (in(x, y, g.x + 8 + 128 - 26, g.y, 26, 26)) { FD.mc = !FD.mc; find_count(); return; }
        if (FD.rep) FD.field = y >= g.y + 26 ? 1 : 0;
        return;
    }
    if (CP.on && ov.kind == OV_COMPLETE) {   // a suggestion: take it; elsewhere, it goes
        if (in(x, y, g.row_x, g.list_y, g.row_w, g.n * g.rowh)) { CP.sel = CP.first + (y - g.list_y) / g.rowh; comp_accept(); return; }
        CP.on = false;
    }
    if (ov.kind == OV_MESSAGE && inbox) { s_note.until = 0; s_dirty_ui = true; return; }
    // the tab bar: run / stop, the command menu, the tabs
    if (y < CD_TABS_H + 4) {
        if (x >= CD_BTN_MENU_X) { c_palette(); return; }
        if (x >= CD_BTN_RUN_X) { if (luart::busy()) c_stop(); else c_run(); return; }
        if (y >= CD_TABS_H) return;
        char names[8][24];
        int n = std::min((int)T.size(), 8);
        for (int i = 0; i < n; i++) { strncpy(names[i], T[i]->name.c_str(), 23); names[i][23] = 0; }
        int xs[9];
        tab_layout(names, n, A, xs);
        int shift = (A >= 0 && xs[A + 1] > CD_TABS_W) ? xs[A + 1] - CD_TABS_W : 0;
        for (int i = 0; i < n; i++)
            if (x + shift >= xs[i] && x + shift < xs[i + 1]) {
                if (i == A && x + shift > xs[i + 1] - 22) close_tab(i);
                else activate(i);
            }
        return;
    }
    // the welcome page: its buttons
    if (!b) {
        for (int i = 0; i < CD_WEL_N; i++)
            if (in(x, y, CD_WEL_X, CD_WEL_Y + i * (CD_WEL_H + 4) - 2, CD_WEL_W, CD_WEL_H + 4)) {
                if (i == 0) c_new_file();
                else if (i == 1) c_quick();
                else if (i == 2) c_explorer();
                else c_palette();
                return;
            }
        return;
    }
    // the code: the cursor there (a second tap: the word)
    if (y >= CD_CODE_Y && x < CD_MINI_X) {
        Pos p = pos_at(b, x, y);
        bool dbl = ms() - last_tap < 400 && abs(ltx - x) < 14 && abs(lty - y) < 14;
        b->move_to(p, false);
        if (dbl) b->select_word_or_next();
        last_tap = ms(); ltx = (int16_t)x; lty = (int16_t)y;
        s_focus = F_EDITOR;
        CP.on = false;
        s_dirty_ui = true;
    }
}

static void handle_touch(const Touch &t)
{
    enum Gesture { G_NONE, G_TAP, G_VSCROLL, G_HSCROLL, G_SELECT, G_MINI, G_LIST };
    static Gesture g = G_NONE;
    static int16_t x0, y0, lx, ly;
    static uint32_t t0;
    static int acc;
    static CdOvl ov;       // the pop-up as it was when the finger came down
    static OvlGeom og;
    Buffer *b = cur();
    if (t.state == 1) {
        x0 = lx = t.x; y0 = ly = t.y; t0 = ms(); acc = 0;
        g = G_TAP;
        if (s_canvas) return;
        std::vector<uint8_t> v;
        build_overlay(v);
        memcpy(&ov, v.data(), sizeof ov);
        og = ovl_geom(ov);
        bool list = (ov.kind == OV_PALETTE || ov.kind == OV_QUICKOPEN || ov.kind == OV_COMPLETE) && og.n &&
                    in(t.x, t.y, og.row_x, og.list_y, og.row_w, og.n * og.rowh);
        if (list) g = G_LIST;
        else if (b && ov.kind == OV_NONE && t.x >= CD_MINI_X && t.y >= CD_CODE_Y) g = G_MINI;
    }
    if (s_canvas) {   // a program has the screen; only its stop key (rx_task kept it from the program) is ours
        if (t.state == 0 && x0 >= CD_STOP_X && y0 < CD_STOP_Y + CD_STOP_H + 4) {
            if (luart::busy()) c_stop();
            else s_canvas = false;   // it had finished: back to the editor
            s_dirty_ui = true;
        }
        return;
    }
    if (g == G_MINI && b && t.state != 0) {   // the minimap: jump there
        int total = b->lines();
        float per = total <= CD_MINI_H / 2 ? 2.0f : (float)CD_MINI_H / total;
        b->top = std::max(0, std::min(total - 1, (int)((t.y - CD_CODE_Y) / per) - CD_ROWS / 2));
        s_dirty_ui = true;
        return;
    }
    if (t.state == 2) {
        int dx = t.x - x0, dy = t.y - y0;
        bool code = b && y0 >= CD_CODE_Y && x0 < CD_MINI_X && ov.kind != OV_CONFIRM && Q.p == Q_NONE;
        switch (g) {
            case G_LIST:
                acc += ly - t.y;
                while (acc >= og.rowh) { acc -= og.rowh; list_step(1); }
                while (acc <= -og.rowh) { acc += og.rowh; list_step(-1); }
                break;
            case G_TAP:
                if (abs(dx) > 8 || abs(dy) > 8) { if (code) g = abs(dy) >= abs(dx) ? G_VSCROLL : G_HSCROLL; else g = G_NONE; }
                else if (code && ms() - t0 > 450) {   // held: select from here (a word to start with)
                    g = G_SELECT;
                    b->move_to(pos_at(b, x0, y0), false);
                    b->select_word_or_next();
                    CP.on = false;
                    s_focus = F_EDITOR;
                    s_dirty_ui = true;
                }
                break;
            case G_VSCROLL: {
                int d = (ly - t.y) / CD_LH;
                if (d) { b->top = std::max(0, std::min(b->lines() - 1, b->top + d)); s_dirty_ui = true; }
                ly = (int16_t)(ly - d * CD_LH);
                return;
            }
            case G_HSCROLL: {
                int d = (lx - t.x) / CD_CW;
                if (d) { b->hs = std::max(0, std::min(200, b->hs + d)); s_dirty_ui = true; }
                lx = (int16_t)(lx - d * CD_CW);
                return;
            }
            case G_SELECT: {
                if (t.y < CD_CODE_Y + 8 && b->top > 0) b->top--;                    // at the edges: scroll on
                else if (t.y > CD_H - 8 && b->top < b->lines() - 1) b->top++;
                b->move_to(pos_at(b, t.x, t.y), true);
                s_dirty_ui = true;
                break;
            }
            default: break;
        }
        lx = t.x, ly = t.y;
        return;
    }
    if (t.state != 0) return;
    Gesture was = g;
    g = G_NONE;
    if (was == G_SELECT) { context_menu(); return; }
    if (was == G_LIST) {
        if (abs(t.y - y0) < 10) tap_at(x0, y0, ov, og);   // it didn't move: a tap on the row
        return;
    }
    if (was == G_TAP) tap_at(x0, y0, ov, og);
}

// ================================================================ the CYD's picture
static uint32_t s_row_hash[CD_ROWS], s_state_hash, s_ovl_hash, s_mini_ver = ~0u, s_mini_at;
static Buffer *s_mini_buf;
static uint8_t s_seq;
static void put_str(std::vector<uint8_t> &v, const std::string &s, int max = 60)
{
    int n = std::min((int)s.size(), max);
    v.push_back((uint8_t)n);
    v.insert(v.end(), s.begin(), s.begin() + n);
}
static void put_item(std::vector<uint8_t> &v, const QItem &it, int maxlabel = 50)
{
    v.push_back(it.icon);
    for (int k = 0; k < 4; k++) v.push_back((uint8_t)(it.bits >> (8 * k)));
    put_str(v, it.label, maxlabel);
    put_str(v, it.detail, 40);
}
static void build_overlay(std::vector<uint8_t> &v)
{
    CdOvl h = {};
    v.clear();
    v.resize(sizeof h);
    Buffer *b = cur();
    if (CF.on) {
        h.kind = OV_CONFIRM;
        h.nitems = (uint8_t)CF.btn.size();
        h.sel = (uint8_t)CF.sel;
        put_str(v, CF.detail);
        put_str(v, CF.title);
        for (auto &s : CF.btn) put_item(v, {IK_NONE, 0, s, "", "", 0, 0, 0});
    } else if (Q.p != Q_NONE) {
        bool line = !Q.in.empty() && Q.in[0] == ':';
        h.kind = Q.p == Q_PICK ? (line ? OV_GOTO : (!Q.in.empty() && Q.in[0] == '>' ? OV_PALETTE : OV_QUICKOPEN)) : OV_INPUT;
        const int VIS = 9;
        if (Q.sel < Q.first) Q.first = Q.sel;
        if (Q.sel >= Q.first + VIS) Q.first = Q.sel - VIS + 1;
        int n = std::min(VIS, (int)Q.items.size() - Q.first);
        if (n < 0) n = 0;
        h.nitems = (uint8_t)n;
        h.sel = (uint8_t)Q.sel;
        h.first = (uint8_t)Q.first;
        h.total = (uint8_t)std::min<size_t>(Q.items.size(), 255);
        h.caret = (uint8_t)Q.caret;
        put_str(v, Q.in);
        put_str(v, Q.title, 78);
        for (int k = 0; k < n; k++) put_item(v, Q.items[Q.first + k]);
    } else if (FD.on && b) {
        h.kind = OV_FIND;
        h.nitems = 1;
        h.total = (uint8_t)std::min(FD.count, 255);
        h.anchor_row = FD.rep;
        h.anchor_col = FD.mc;
        h.caret = (uint8_t)(FD.field ? 0x80 : 0);
        put_str(v, FD.q);
        put_str(v, FD.rep ? (FD.r.empty() ? std::string("") : FD.r) : "");
        std::string cnt = FD.count ? (FD.index ? std::to_string(FD.index) : "?") + " of " + std::to_string(FD.count) : "No results";
        put_item(v, {IK_NONE, 0, cnt, "", "", 0, 0, 0});
        if (FD.rep && FD.r.empty()) h.anchor_row = 1;
    } else if (CP.on && b) {
        h.kind = OV_COMPLETE;
        const int VIS = 7;
        if (CP.sel < CP.first) CP.first = CP.sel;
        if (CP.sel >= CP.first + VIS) CP.first = CP.sel - VIS + 1;
        int n = std::min(VIS, (int)CP.items.size() - CP.first);
        h.nitems = (uint8_t)n;
        h.sel = (uint8_t)CP.sel;
        h.first = (uint8_t)CP.first;
        h.total = (uint8_t)CP.items.size();
        h.anchor_row = (uint8_t)std::max(0, std::min(CD_ROWS - 1, CP.start.line - b->top));
        h.anchor_col = (uint8_t)std::max(0, std::min(CD_COLS, CP.start.col - b->hs));
        put_str(v, "");
        put_str(v, CP.items[CP.sel].detail, 78);
        for (int k = 0; k < n; k++) { QItem it = CP.items[CP.first + k]; it.detail = ""; put_item(v, it, 40); }
    } else if (s_note.until && (int32_t)(s_note.until - ms()) > 0) {
        h.kind = OV_MESSAGE;
        h.anchor_row = (uint8_t)s_note.level;
        h.nitems = (uint8_t)std::min<size_t>(s_note.lines.size(), 4);
        put_str(v, "");
        put_str(v, s_note.title, 78);
        for (int k = 0; k < h.nitems; k++) put_item(v, {IK_NONE, 0, s_note.lines[k], "", "", 0, 0, 0});
    } else h.kind = OV_NONE;
    memcpy(v.data(), &h, sizeof h);
}
static void sync_cyd()
{
    Buffer *b = cur();
    if (s_resync) {
        s_resync = false;
        memset(s_row_hash, 0, sizeof s_row_hash);
        s_state_hash = s_ovl_hash = 0;
        s_mini_ver = ~0u;
        uint8_t v = (uint8_t)(s_bright * 255 / 100);
        send(CD_BRIGHT, &v, 1);
    }
    ViewOpts o = {s_focus == F_EDITOR && Q.p == Q_NONE && !CF.on, FD.on && !FD.q.empty() ? FD.q.c_str() : nullptr, FD.mc, luart::busy() && luart::running_name()[0]};
    if (b) b->scroll_to_cursor(CD_ROWS, CD_COLS);
    // the rows (only those that changed)
    static uint8_t buf[CD_MAXPAY];
    if (b && !s_canvas) {
        for (int r = 0; r < CD_ROWS; r++) {
            int n = vb_row(*b, r, o, buf);
            uint32_t h = vb_hash(buf, n) | 1;
            if (h != s_row_hash[r]) { send(CD_ROW, buf, n); s_row_hash[r] = h; }
        }
        // the minimap, a moment after the text changes
        if ((b->version != s_mini_ver || s_mini_buf != b) && ms() - s_edit_at > 250) {
            int n = vb_mini(*b, buf);
            send(CD_MINI, buf, n);
            s_mini_ver = b->version;
            s_mini_buf = b;
        }
    }
    // the state
    Buffer *tabs[8];
    int nt = std::min((int)T.size(), 8);
    for (int i = 0; i < nt; i++) tabs[i] = T[i];
    int errs = 0;
    for (auto *t : T) if (t->err_line >= 0) errs++;
    uint8_t mode = s_canvas ? MODE_CANVAS : (T.empty() ? MODE_WELCOME : MODE_EDIT);
    int n = vb_state(b, tabs, nt, A, mode, o, (uint8_t)errs, 0, s_seq, buf);
    uint32_t h = vb_hash(buf, n) | 1;
    if (h != s_state_hash) { send(CD_STATE, buf, n); s_state_hash = h; }
    // the pop-up
    static std::vector<uint8_t> ov;
    build_overlay(ov);
    h = vb_hash(ov.data(), (int)ov.size()) | 1;
    if (h != s_ovl_hash) { send(CD_OVL, ov.data(), (int)ov.size()); s_ovl_hash = h; }
}

// ================================================================ this screen: VS Code's side bar and status bar
using gfx::rgb;
static const int AB_W = 18, SB_Y = 123, ROW_H = 13, LIST_Y = 15;
static void icon(int i, int cx, int cy, uint16_t c)
{
    switch (i) {
        case V_EXPLORER:   // two pages
            gfx::frame(cx - 4, cy - 5, 8, 10, c);
            gfx::frame(cx - 2, cy - 3, 8, 10, c);
            gfx::rect(cx - 1, cy - 2, 6, 8, rgb(UI_CHROME_BG));
            break;
        case V_SEARCH:   // a glass
            gfx::circle(cx - 1, cy - 1, 4, c, false);
            gfx::line(cx + 2, cy + 2, cx + 5, cy + 5, c);
            gfx::line(cx + 3, cy + 2, cx + 5, cy + 4, c);
            break;
        case V_OUTLINE:   // a list
            for (int k = 0; k < 3; k++) { gfx::rect(cx - 5, cy - 4 + k * 4, 2, 2, c); gfx::rect(cx - 1, cy - 4 + k * 4, 7, 1, c); }
            break;
        case V_PROBLEMS:   // a circle with a cross
            gfx::circle(cx, cy, 5, c, false);
            gfx::line(cx - 2, cy - 2, cx + 2, cy + 2, c);
            gfx::line(cx - 2, cy + 2, cx + 2, cy - 2, c);
            break;
        case V_TERMINAL:   // >_
            gfx::line(cx - 5, cy - 3, cx - 2, cy, c);
            gfx::line(cx - 2, cy, cx - 5, cy + 3, c);
            gfx::rect(cx, cy + 3, 5, 1, c);
            break;
    }
}
static void list_sel(int y, bool sel, bool focused)
{
    if (!sel) return;
    gfx::rect(AB_W, y, gfx::W - AB_W, ROW_H, rgb(focused ? UI_LIST_SEL : 0x37373D));
    if (focused) gfx::frame(AB_W, y, gfx::W - AB_W, ROW_H, rgb(UI_ACCENT));
}
static void file_dot(int x, int y, const std::string &name)
{
    Lang l = lang_of(name);
    if (l == LANG_LUA) { gfx::circle(x + 3, y + 4, 3, rgb(0x519ABA), true); gfx::pset(x + 4, y + 2, 0xFFFF); }
    else if (l == LANG_MD) gfx::text(x - 1, y + 8, "M", rgb(0x519ABA), 2);
    else for (int k = 0; k < 3; k++) gfx::rect(x, y + 1 + k * 3, k == 2 ? 4 : 7, 1, rgb(0x9D9D9D));
}
static void draw_ui()
{
    using namespace gfx;
    clear(rgb(UI_CHROME_BG));
    bool pf = s_focus == F_PANEL;
    int nprob = 0;
    for (auto *t : T) if (t->err_line >= 0) nprob++;
    // the activity bar
    rect(AB_W - 1, 0, 1, SB_Y, rgb(UI_BORDER));
    for (int i = 0; i < V_COUNT; i++) {
        int cy = 11 + i * 22;
        bool act = i == s_view;
        if (act) rect(0, cy - 9, 2, 18, rgb(UI_ACCENT));
        icon(i, 9, cy, rgb(act ? 0xFFFFFF : 0x868686));
        if (i == V_PROBLEMS && nprob) { circle(14, cy + 5, 4, rgb(UI_ACCENT), true); char d[4]; snprintf(d, sizeof d, "%d", std::min(nprob, 9)); text(12, cy + 8, d, 0xFFFF, 0); }
        if (i == V_TERMINAL && luart::busy()) circle(14, cy + 5, 3, rgb(0x89D185), true);
    }
    // the side bar's title
    text(AB_W + 8, 11, VIEW_NAME[s_view], rgb(pf ? 0xFFFFFF : UI_TEXT), 2);
    if (pf) rect(AB_W + 8, 13, text_w(VIEW_NAME[s_view], 2), 1, rgb(UI_ACCENT));
    const int rows = (SB_Y - LIST_Y) / ROW_H;
    char t[64];
    switch (s_view) {
        case V_EXPLORER: {
            text_right(W - 4, 11, ws::have_card() ? "SD: /code" : "no SD card", rgb(ws::have_card() ? 0x868686 : UI_WARN), 0);
            if (s_tree_sel < s_tree_top) s_tree_top = s_tree_sel;
            if (s_tree_sel >= s_tree_top + rows) s_tree_top = s_tree_sel - rows + 1;
            Buffer *b = cur();
            for (int r = 0; r < rows && s_tree_top + r < (int)s_tree.size(); r++) {
                const Node &nd = s_tree[s_tree_top + r];
                int y = LIST_Y + r * ROW_H;
                list_sel(y, s_tree_top + r == s_tree_sel, pf);
                int x = AB_W + 4 + nd.depth * 8;
                if (nd.dir) {
                    bool open = std::find(s_open_dirs.begin(), s_open_dirs.end(), nd.path) != s_open_dirs.end();
                    text(x, y + 10, open ? "\x81" : "\x80", rgb(UI_TEXT), 0);
                    text(x + 9, y + 10, nd.name.c_str(), rgb(UI_TEXT), 0);
                } else {
                    file_dot(x + 9, y + 2, nd.name);
                    bool active = b && b->path == nd.path;
                    int ti = find_tab(nd.path);
                    text(x + 20, y + 10, nd.name.c_str(), rgb(active ? 0xFFFFFF : UI_TEXT), 0, W - x - 34);
                    if (ti >= 0 && T[ti]->dirty) circle(W - 8, y + 6, 2, rgb(UI_TEXT), true);
                    if (ti >= 0 && T[ti]->err_line >= 0) text(W - 14, y + 10, "!", rgb(UI_ERROR), 2);
                }
            }
            if (s_tree.empty()) text(AB_W + 8, 34, ws::have_card() ? "No files yet: N for a new one" : "Insert an SD card to save files", rgb(UI_TEXT_DIM), 0);
            break;
        }
        case V_SEARCH: {
            rect(AB_W + 6, LIST_Y, W - AB_W - 12, 15, rgb(UI_INPUT_BG));
            if (pf) frame(AB_W + 6, LIST_Y, W - AB_W - 12, 15, rgb(UI_ACCENT));
            int ex = text(AB_W + 10, LIST_Y + 11, s_search.empty() ? "Search" : s_search.c_str(), rgb(s_search.empty() ? 0x989898 : 0xFFFFFF), 0);
            if (pf && (ms() / 530) % 2 == 0) rect(s_search.empty() ? AB_W + 10 : ex + 1, LIST_Y + 3, 1, 10, 0xFFFF);
            if (!s_searched) { text(AB_W + 8, LIST_Y + 30, "Enter searches every file", rgb(UI_TEXT_DIM), 0); break; }
            snprintf(t, sizeof t, "%d results", (int)s_hits.size());
            text(AB_W + 8, LIST_Y + 28, t, rgb(UI_TEXT_DIM), 0);
            int rows2 = rows - 2;
            if (s_hit_sel < s_hit_top) s_hit_top = s_hit_sel;
            if (s_hit_sel >= s_hit_top + rows2) s_hit_top = s_hit_sel - rows2 + 1;
            for (int r = 0; r < rows2 && s_hit_top + r < (int)s_hits.size(); r++) {
                const Hit &h = s_hits[s_hit_top + r];
                int y = LIST_Y + 31 + r * ROW_H;
                if (s_hit_top + r == s_hit_sel) { rect(AB_W, y, W - AB_W, ROW_H, rgb(pf ? UI_LIST_SEL : 0x37373D)); }
                snprintf(t, sizeof t, "%s:%d", base(h.path).c_str(), h.line + 1);
                int x = text(AB_W + 6, y + 10, t, rgb(0x868686), 0);
                // the line around the match, the match highlighted
                int from = std::max(0, h.col - 8);
                while (from < h.col && h.text[from] == ' ') from++;
                std::string seg = h.text.substr(from, 40);
                uint32_t bits = 0;
                for (int k = h.col - from; k < h.col - from + (int)s_search.size() && k < 32; k++) bits |= 1u << k;
                text(x + 6, y + 10, seg.c_str(), rgb(UI_TEXT), 0, W - x - 10, bits, rgb(0xF0A050));
            }
            break;
        }
        case V_OUTLINE: {
            Buffer *b = cur();
            if (!b) { text(AB_W + 8, 34, "No editor open", rgb(UI_TEXT_DIM), 0); break; }
            std::vector<Outline> ol;
            b->outline(ol);
            if (ol.empty()) { text(AB_W + 8, 34, "No functions in this file", rgb(UI_TEXT_DIM), 0); break; }
            int sel = std::min(g_outline_sel, (int)ol.size() - 1);
            int top = std::max(0, sel - rows + 1);
            // where the cursor is
            int here = -1;
            for (int i = 0; i < (int)ol.size(); i++) if (ol[i].line <= b->cur.line) here = i;
            for (int r = 0; r < rows && top + r < (int)ol.size(); r++) {
                const Outline &o = ol[top + r];
                int y = LIST_Y + r * ROW_H;
                list_sel(y, top + r == sel && pf, pf);
                text(AB_W + 6, y + 10, b->lang == LANG_MD ? "#" : "f", rgb(b->lang == LANG_MD ? 0x75BEFF : 0xB180D7), 2);
                text(AB_W + 18, y + 10, o.name.c_str(), rgb(top + r == here ? 0xFFFFFF : UI_TEXT), 0, 150);
                snprintf(t, sizeof t, "%d", o.line + 1);
                text_right(W - 6, y + 10, t, rgb(0x868686), 0);
            }
            break;
        }
        case V_PROBLEMS: {
            problems_refresh();
            if (s_problems.empty()) { text(AB_W + 8, 34, "No problems have been detected.", rgb(UI_TEXT_DIM), 0); break; }
            for (int r = 0; r < rows / 2 && r < (int)s_problems.size(); r++) {
                const Problem &p = s_problems[r];
                int y = LIST_Y + r * 2 * ROW_H;
                if (r == s_prob_sel) rect(AB_W, y, W - AB_W, 2 * ROW_H, rgb(pf ? UI_LIST_SEL : 0x37373D));
                circle(AB_W + 9, y + 6, 4, rgb(UI_ERROR), true);
                text(AB_W + 7, y + 9, "x", rgb(UI_CHROME_BG), 0);
                text(AB_W + 18, y + 10, p.msg.c_str(), rgb(UI_TEXT), 0, W - AB_W - 22);
                snprintf(t, sizeof t, "%s  [Ln %d]%s", p.file.c_str(), p.line + 1, p.runtime ? "  while running" : "");
                text(AB_W + 18, y + 22, t, rgb(0x868686), 0);
            }
            break;
        }
        case V_TERMINAL: {
            if (luart::busy() && luart::running_name()[0]) {
                snprintf(t, sizeof t, "lua %s", luart::running_name());
                text_right(W - 4, 11, t, rgb(0x89D185), 0);
            } else text_right(W - 4, 11, "lua", rgb(0x868686), 0);
            const int TR = 8;
            int nl = (int)s_term.size();
            int first = std::max(0, nl - (TR - 1));
            for (int r = 0; r < TR - 1 && first + r < nl; r++) {
                const TLine &l = s_term[first + r];
                uint16_t c = l.kind == 1 ? rgb(UI_ERROR) : l.kind == 2 ? rgb(0x9CDCFE) : rgb(UI_TEXT);
                mono(AB_W + 4, LIST_Y + r * 13, l.s.c_str(), (int)l.s.size(), c);
            }
            int y = LIST_Y + (TR - 1) * 13;
            if (luart::busy()) mono(AB_W + 4, y, "Esc stops", 9, rgb(0x868686));
            else {
                mono(AB_W + 4, y, ">", 1, rgb(UI_ACCENT));
                std::string in = s_term_in.size() > 33 ? s_term_in.substr(s_term_in.size() - 33) : s_term_in;
                mono(AB_W + 16, y, in.c_str(), (int)in.size(), 0xFFFF);
                if (pf && (ms() / 530) % 2 == 0) rect(AB_W + 16 + (int)in.size() * 6, y + 1, 2, 11, rgb(0xAEAFAD));
            }
            break;
        }
        default: break;
    }
    // the status bar
    bool running = luart::busy() && luart::running_name()[0];
    uint16_t sb = rgb(running ? UI_RUN : UI_CHROME_BG);
    rect(0, SB_Y, W, H - SB_Y, sb);
    rect(0, SB_Y, W, 1, rgb(running ? UI_RUN : UI_BORDER));
    uint16_t st = rgb(running ? 0xFFFFFF : UI_TEXT);
    Buffer *b = cur();
    int x = 4;
    if (running) {
        snprintf(t, sizeof t, "\x8f %s  (Esc stops)  %d KB", luart::running_name(), luart::mem_kb());
        text(x, H - 3, t, 0xFFFF, 0);
    } else {
        circle(x + 4, SB_Y + 6, 4, st, false);
        line(x + 2, SB_Y + 4, x + 6, SB_Y + 8, st);
        line(x + 2, SB_Y + 8, x + 6, SB_Y + 4, st);
        snprintf(t, sizeof t, "%d", nprob);
        x = text(x + 11, H - 3, t, st, 0) + 8;
        if (b) {
            if (b->has_sel()) { Pos a, e; b->range(a, e); int n = (int)b->selected().size(); snprintf(t, sizeof t, "Ln %d, Col %d (%d)", b->cur.line + 1, b->cur.col + 1, n); }
            else snprintf(t, sizeof t, "Ln %d, Col %d", b->cur.line + 1, b->cur.col + 1);
            int xr = text_right(W - 4, H - 3, b->lang == LANG_LUA ? "Lua" : b->lang == LANG_MD ? "Markdown" : "Plain Text", st, 0);
            (void)xr;
            int w2 = text_w(b->lang == LANG_LUA ? "Lua" : b->lang == LANG_MD ? "Markdown" : "Plain Text", 0);
            text_right(W - 14 - w2, H - 3, t, st, 0);
            if (b->err_line >= 0) text(x, H - 3, ("Ln " + std::to_string(b->err_line + 1) + ": " + b->err_msg).c_str(), rgb(0xF48771), 0, W - x - text_w(t, 0) - w2 - 24);
            else if (b->dirty && !ws::have_card()) text(x, H - 3, "not saved (no SD)", rgb(UI_WARN), 0);
        } else text(x, H - 3, "microDeck Code", st, 0);
    }
    if (ms() - s_cyd_heard > 3000) {   // Core 2 quiet: a badge in the corner
        const int w = text_w("Core 2?", 0) + 6;
        rect(W - w - 1, 1, w, 12, rgb(0x5A1D1D));
        text(W - w + 2, 10, "Core 2?", rgb(UI_ERROR), 0);
    }
}

// ================================================================ the loop
static void input_task(void *)
{
    for (;;) { kbd::poll(); vTaskDelay(pdMS_TO_TICKS(5)); }
}
static void ui_task(void *)
{
    TickType_t last = xTaskGetTickCount();
    uint32_t drawn_at = 0, frame = 0, version_seen = 0;
    Buffer *seen = nullptr;
    bool opt_was = false;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(25));
        term_pump();
        Event e;
        while (kbd::next_event(&e, 0)) {
            if (e.key == K_G0) continue;   // held 2 s: Home (tdk_return)
            handle_key(e);
        }
        // Opt on its own: in and out of the side bar
        bool opt = opt_held();
        if (opt && !opt_was && !luart::busy()) { s_focus = s_focus == F_EDITOR ? F_PANEL : F_EDITOR; if (s_focus == F_PANEL && s_view == V_EXPLORER) tree_refresh(); CP.on = false; s_dirty_ui = true; }
        opt_was = opt;
        Touch t;
        while (xQueueReceive(s_touch, &t, 0) == pdTRUE) handle_touch(t);
        luart::Result r;
        if (luart::take_result(&r)) { if (s_last_run.msg.size() || true) s_last_run = r; run_finished(r); s_dirty_ui = true; }
        // edits: check the code a moment later, save it a moment after that (VS Code's auto save: afterDelay)
        Buffer *b = cur();
        if (b && (b != seen || b->version != version_seen)) {
            if (b == seen) { s_edit_at = ms(); if (b->err_runtime) { b->err_runtime = false; b->err_line = -1; } }
            seen = b;
            version_seen = b->version;
            s_dirty_ui = true;
            s_seq++;
        }
        if (b && b->lang == LANG_LUA && b->version != s_checked_version && ms() - s_edit_at > 450) check_now(b);
        if (ms() - s_edit_at > 1500)
            for (auto *x : T) if (x->dirty && !x->path.empty() && ws::have_card() && !x->readonly) save(x, true);
        sync_cyd();
        // this screen (unless the program has it)
        if (!s_lcd_prog && (s_dirty_ui || ms() - drawn_at > 250)) {
            xSemaphoreTake(s_screen, portMAX_DELAY);
            if (!s_lcd_prog) { draw_ui(); gfx::push(); }
            xSemaphoreGive(s_screen);
            s_dirty_ui = false;
            drawn_at = ms();
        }
        if (++frame == 10) esp_ota_mark_app_valid_cancel_rollback();
    }
}

extern "C" void app_main()
{
    tdk_return_start();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    hw::init();
    lcd::init();
    kbd::init();
    gfx::init();
    s_screen = xSemaphoreCreateMutex();
    s_term_mux = xSemaphoreCreateMutex();
    link_start();
    {
        xSemaphoreTake(s_screen, portMAX_DELAY);
        gfx::clear(gfx::rgb(UI_CHROME_BG));
        gfx::text(60, 64, "microDeck Code", gfx::rgb(0xE0E0E0), 1);
        gfx::text(66, 80, "opening the SD card...", gfx::rgb(UI_TEXT_DIM), 0);
        gfx::push();
        xSemaphoreGive(s_screen);
    }
    ws::start();
    session_load();
    lcd::brightness(s_bright);
    tree_refresh();
    luart::Host h = {host_out, host_gfx, host_canvas, host_lcd, host_lcd_flip, host_read};
    luart::init(h);
    if (!ws::have_card()) notify("No SD card: the examples open read-only", 1, {"Insert a card and restart to save your code"}, 6000);
    term_add("Lua 5.4 - type Lua here, Enter runs it", 2);
    ESP_LOGI(TAG, "TinyDeck Code: %d files open, %u KB free", (int)T.size(), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    xTaskCreatePinnedToCore(input_task, "input", 3072, nullptr, 9, nullptr, 1);
    xTaskCreatePinnedToCore(ui_task, "ui", 16384, nullptr, 7, nullptr, 1);
}
