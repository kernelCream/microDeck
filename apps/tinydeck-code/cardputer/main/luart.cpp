#include "luart.h"
#include "code.h"
#include "gfx.h"
#include "kbd.h"
#include "audio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <math.h>
#include <string.h>
#include <string>

extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}

namespace luart {

static Host H;
static volatile bool s_stop, s_busy;
static SemaphoreHandle_t s_res_mux;
static Result s_result;
static bool s_have_result;
static std::string s_name;
static QueueHandle_t s_jobs;
struct Job { int kind; std::string *src, *name; };   // kind 0 run, 1 repl

// ---------------------------------------------------------------- memory, with a ceiling
struct Mem { size_t used, limit; };   // each state counts its own
static Mem s_run, s_rep, s_chk;
static void *l_alloc(void *ud, void *ptr, size_t osize, size_t nsize)
{
    Mem *m = (Mem *)ud;
    if (!ptr) osize = 0;
    if (nsize == 0) { free(ptr); m->used -= osize; return nullptr; }
    if (m->used - osize + nsize > m->limit) return nullptr;
    void *p = realloc(ptr, nsize);
    if (p) m->used = m->used - osize + nsize;
    return p;
}
int mem_kb() { return (int)(s_run.used / 1024); }

// ---------------------------------------------------------------- input
static volatile uint64_t s_pressed;    // keys pressed since the last frame
static volatile int16_t s_tx, s_ty;
static volatile bool s_tdown;
void key_down(int key) { if (key < 64) s_pressed |= 1ULL << key; }
void touch(int x, int y, bool down) { s_tx = (int16_t)x; s_ty = (int16_t)y; s_tdown = down; }

struct KeyName { const char *n; uint8_t k; };
static const KeyName KEYS[] = {
    {"up", kbd::K_SEMI}, {"down", kbd::K_DOT}, {"left", kbd::K_COMMA}, {"right", kbd::K_SLASH}, {"enter", kbd::K_ENTER},
    {"space", kbd::K_SPACE}, {"del", kbd::K_BS}, {"tab", kbd::K_TAB}, {"shift", kbd::K_SHIFT}, {"ctrl", kbd::K_CTRL},
    {"alt", kbd::K_ALT}, {"opt", kbd::K_OPT}, {"fn", kbd::K_FN}, {"-", kbd::K_MINUS}, {"=", kbd::K_EQUAL},
    {"[", kbd::K_LBRACKET}, {"]", kbd::K_RBRACKET}, {"\\", kbd::K_BSLASH}, {"'", kbd::K_QUOTE}, {";", kbd::K_SEMI},
    {",", kbd::K_COMMA}, {".", kbd::K_DOT}, {"/", kbd::K_SLASH},
};
static int key_of(lua_State *L, int i)
{
    size_t n;
    const char *s = luaL_checklstring(L, i, &n);
    for (auto &k : KEYS) if (!strcmp(k.n, s)) return k.k;
    if (n == 1) {
        char c = s[0];
        static const char *ROW1 = "1234567890", *ROW2 = "qwertyuiop", *ROW3 = "asdfghjkl", *ROW4 = "zxcvbnm";
        const char *p;
        if ((p = strchr(ROW1, c))) return kbd::K_1 + (int)(p - ROW1);
        if ((p = strchr(ROW2, c))) return kbd::K_Q + (int)(p - ROW2);
        if ((p = strchr(ROW3, c))) return kbd::K_A + (int)(p - ROW3);
        if ((p = strchr(ROW4, c))) return kbd::K_Z + (int)(p - ROW4);
    }
    return luaL_error(L, "no key called '%s'", s);
}
static int l_btn(lua_State *L) { lua_pushboolean(L, kbd::is_held(kbd::held(), key_of(L, 1))); return 1; }
static int l_btnp(lua_State *L) { lua_pushboolean(L, (s_pressed >> key_of(L, 1)) & 1); return 1; }
static int l_touch(lua_State *L)
{
    lua_pushinteger(L, s_tx);
    lua_pushinteger(L, s_ty);
    lua_pushboolean(L, s_tdown);
    return 3;
}

// ---------------------------------------------------------------- time, chance
static int64_t s_t0;
static int l_time(lua_State *L) { lua_pushnumber(L, (lua_Number)((esp_timer_get_time() - s_t0) / 1e6)); return 1; }
static void check_stop(lua_State *L) { if (s_stop) luaL_error(L, "stopped"); }
static int l_sleep(lua_State *L)
{
    int64_t until = esp_timer_get_time() + (int64_t)(luaL_checknumber(L, 1) * 1e6);
    while (esp_timer_get_time() < until) {
        check_stop(L);
        int64_t left = (until - esp_timer_get_time()) / 1000;
        vTaskDelay(pdMS_TO_TICKS(left > 20 ? 20 : left > 0 ? left : 1));
    }
    return 0;
}
static int l_rnd(lua_State *L)
{
    float r = (esp_random() >> 8) / 16777216.0f;
    if (lua_istable(L, 1)) {
        lua_Integer n = luaL_len(L, 1);
        if (n < 1) return 0;
        lua_geti(L, 1, 1 + (lua_Integer)(r * n));
        return 1;
    }
    lua_pushnumber(L, r * (lua_Number)luaL_optnumber(L, 1, 1));
    return 1;
}
static int l_flr(lua_State *L) { lua_pushinteger(L, (lua_Integer)floorf((float)luaL_optnumber(L, 1, 0))); return 1; }
static int l_print(lua_State *L)
{
    int n = lua_gettop(L);
    std::string s;
    for (int i = 1; i <= n; i++) {
        size_t len;
        const char *p = luaL_tolstring(L, i, &len);
        if (i > 1) s += '\t';
        s.append(p, len);
        lua_pop(L, 1);
    }
    s += '\n';
    H.out(s.data(), (int)s.size(), 0);
    return 0;
}

// ---------------------------------------------------------------- the CYD: drawing commands
static uint8_t s_cmd[1000];
static int s_ncmd;
static bool s_canvas;
static int64_t s_last_flip;
static void cmd_flush()
{
    if (s_ncmd) H.gfx(s_cmd, s_ncmd);
    s_ncmd = 0;
}
static uint8_t *cmd(int n)
{
    if (!s_canvas) { s_canvas = true; H.canvas(true); }
    if (s_ncmd + n > (int)sizeof s_cmd) cmd_flush();
    uint8_t *p = s_cmd + s_ncmd;
    s_ncmd += n;
    return p;
}
static inline void put16(uint8_t *p, lua_Number v) { int x = (int)floorf((float)v); if (x < -32768) x = -32768; if (x > 32767) x = 32767; p[0] = (uint8_t)x; p[1] = (uint8_t)(x >> 8); }
static int col(lua_State *L, int i, int def) { return (int)luaL_optinteger(L, i, def) & 15; }
static int s_cls(lua_State *L) { uint8_t *p = cmd(2); p[0] = GX_CLS; p[1] = (uint8_t)col(L, 1, 0); return 0; }
static int s_pset(lua_State *L) { uint8_t *p = cmd(6); p[0] = GX_PSET; put16(p + 1, luaL_checknumber(L, 1)); put16(p + 3, luaL_checknumber(L, 2)); p[5] = (uint8_t)col(L, 3, 12); return 0; }
static int s_line(lua_State *L)
{
    uint8_t *p = cmd(10);
    p[0] = GX_LINE;
    for (int k = 0; k < 4; k++) put16(p + 1 + 2 * k, luaL_checknumber(L, 1 + k));
    p[9] = (uint8_t)col(L, 5, 12);
    return 0;
}
static int rect_(lua_State *L, uint8_t op)
{
    uint8_t *p = cmd(10);
    p[0] = op;
    for (int k = 0; k < 4; k++) put16(p + 1 + 2 * k, luaL_checknumber(L, 1 + k));
    p[9] = (uint8_t)col(L, 5, 12);
    return 0;
}
static int s_rect(lua_State *L) { return rect_(L, GX_RECT); }
static int s_rectf(lua_State *L) { return rect_(L, GX_RECTF); }
static int circ_(lua_State *L, uint8_t op)
{
    uint8_t *p = cmd(8);
    p[0] = op;
    for (int k = 0; k < 3; k++) put16(p + 1 + 2 * k, luaL_checknumber(L, 1 + k));
    p[7] = (uint8_t)col(L, 4, 12);
    return 0;
}
static int s_circ(lua_State *L) { return circ_(L, GX_CIRC); }
static int s_circf(lua_State *L) { return circ_(L, GX_CIRCF); }
static int s_tri(lua_State *L)
{
    uint8_t *p = cmd(14);
    p[0] = GX_TRI;
    for (int k = 0; k < 6; k++) put16(p + 1 + 2 * k, luaL_checknumber(L, 1 + k));
    p[13] = (uint8_t)col(L, 7, 12);
    return 0;
}
static int s_text(lua_State *L)
{
    // the numbers first: luaL_tolstring pushes onto the stack (a 5th argument that isn't there)
    lua_Number x = luaL_optnumber(L, 2, 0), y = luaL_optnumber(L, 3, 0);
    int c = col(L, 4, 12), scale = (int)luaL_optinteger(L, 5, 1);
    size_t n;
    const char *s = luaL_tolstring(L, 1, &n);
    if (n > 120) n = 120;
    uint8_t *p = cmd(8 + (int)n);
    p[0] = GX_TEXT;
    put16(p + 1, x);
    put16(p + 3, y);
    p[5] = (uint8_t)c;
    p[6] = (uint8_t)scale;
    p[7] = (uint8_t)n;
    memcpy(p + 8, s, n);
    lua_pop(L, 1);
    return 0;
}
static int s_pal(lua_State *L)
{
    uint8_t *p = cmd(5);
    p[0] = GX_PAL; p[1] = (uint8_t)col(L, 1, 0);
    p[2] = (uint8_t)luaL_checkinteger(L, 2); p[3] = (uint8_t)luaL_checkinteger(L, 3); p[4] = (uint8_t)luaL_checkinteger(L, 4);
    return 0;
}
static int s_camera(lua_State *L) { uint8_t *p = cmd(5); p[0] = GX_CAMERA; put16(p + 1, luaL_optnumber(L, 1, 0)); put16(p + 3, luaL_optnumber(L, 2, 0)); return 0; }
static void scr_flip()
{
    if (!s_canvas) return;
    uint8_t *p = cmd(1);
    p[0] = GX_FLIP;
    cmd_flush();
    // no faster than 60 a second
    int64_t now = esp_timer_get_time();
    if (now - s_last_flip < 16000) vTaskDelay(pdMS_TO_TICKS((16000 - (now - s_last_flip)) / 1000 + 1));
    s_last_flip = esp_timer_get_time();
}
static int s_flip(lua_State *L) { scr_flip(); check_stop(L); return 0; }

// ---------------------------------------------------------------- the Cardputer's screen
static bool s_lcd;
static uint16_t s_lpal[16];
static int s_lcx, s_lcy;
static void lcd_use()
{
    if (!s_lcd) { s_lcd = true; H.lcd(true); }
}
static uint16_t lc(lua_State *L, int i, int def) { return s_lpal[col(L, i, def)]; }
static int n_(lua_State *L, int i) { return (int)floorf((float)luaL_checknumber(L, i)); }
static int c_cls(lua_State *L) { lcd_use(); gfx::clear(lc(L, 1, 0)); return 0; }
static int c_pset(lua_State *L) { lcd_use(); gfx::pset(n_(L, 1) - s_lcx, n_(L, 2) - s_lcy, lc(L, 3, 12)); return 0; }
static int c_line(lua_State *L) { lcd_use(); gfx::line(n_(L, 1) - s_lcx, n_(L, 2) - s_lcy, n_(L, 3) - s_lcx, n_(L, 4) - s_lcy, lc(L, 5, 12)); return 0; }
static int c_rect(lua_State *L) { lcd_use(); gfx::frame(n_(L, 1) - s_lcx, n_(L, 2) - s_lcy, n_(L, 3), n_(L, 4), lc(L, 5, 12)); return 0; }
static int c_rectf(lua_State *L) { lcd_use(); gfx::rect(n_(L, 1) - s_lcx, n_(L, 2) - s_lcy, n_(L, 3), n_(L, 4), lc(L, 5, 12)); return 0; }
static int c_circ(lua_State *L) { lcd_use(); gfx::circle(n_(L, 1) - s_lcx, n_(L, 2) - s_lcy, n_(L, 3), lc(L, 4, 12), false); return 0; }
static int c_circf(lua_State *L) { lcd_use(); gfx::circle(n_(L, 1) - s_lcx, n_(L, 2) - s_lcy, n_(L, 3), lc(L, 4, 12), true); return 0; }
static int c_tri(lua_State *L)
{
    lcd_use();
    gfx::tri(n_(L, 1) - s_lcx, n_(L, 2) - s_lcy, n_(L, 3) - s_lcx, n_(L, 4) - s_lcy, n_(L, 5) - s_lcx, n_(L, 6) - s_lcy, lc(L, 7, 12));
    return 0;
}
static int c_text(lua_State *L)
{
    lcd_use();
    int x = (int)luaL_optnumber(L, 2, 0) - s_lcx, y = (int)luaL_optnumber(L, 3, 0) - s_lcy, scale = (int)luaL_optinteger(L, 5, 1);
    uint16_t c = lc(L, 4, 12);
    size_t n;
    const char *s = luaL_tolstring(L, 1, &n);
    gfx::mono(x, y, s, (int)n, c, scale);
    lua_pop(L, 1);
    return 0;
}
static int c_pal(lua_State *L)
{
    s_lpal[col(L, 1, 0)] = gfx::rgb((uint32_t)luaL_checkinteger(L, 2) << 16 | (uint32_t)luaL_checkinteger(L, 3) << 8 | (uint32_t)luaL_checkinteger(L, 4));
    return 0;
}
static int c_camera(lua_State *L) { s_lcx = (int)luaL_optnumber(L, 1, 0); s_lcy = (int)luaL_optnumber(L, 2, 0); return 0; }
static int c_flip(lua_State *L) { if (s_lcd) H.lcd_flip(); check_stop(L); return 0; }

// ---------------------------------------------------------------- sound: one voice
static volatile float s_freq;
static volatile int s_wave, s_left, s_total, s_vol;
static bool s_audio;
static void synth_task(void *)
{
    static int16_t buf[256];
    float ph = 0;
    uint32_t noise = 1;
    for (;;) {
        for (int i = 0; i < 256; i++) {
            float v = 0;
            if (s_left > 0) {
                float f = s_freq;
                ph += f / 16000.0f;
                if (ph >= 1) ph -= 1;
                switch (s_wave) {
                    case 1: v = sinf(ph * 6.2831853f); break;
                    case 2: v = ph < 0.5f ? ph * 4 - 1 : 3 - ph * 4; break;
                    case 3: v = ph * 2 - 1; break;
                    case 4: noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5; v = (int32_t)noise / 2147483648.0f; break;
                    default: v = ph < 0.5f ? 0.6f : -0.6f;
                }
                // a short fade in and out
                int done = s_total - s_left;
                float env = done < 80 ? done / 80.0f : 1;
                if (s_left < 400) env *= s_left / 400.0f;
                v *= env * s_vol / 100.0f;
                s_left = s_left - 1;
            }
            buf[i] = (int16_t)(v * 12000);
        }
        audio::write(buf, 256, true);
    }
}
static int l_tone(lua_State *L)
{
    if (!s_audio) {
        s_audio = true;
        audio::init(16000);
        audio::set_volume(7);
        xTaskCreatePinnedToCore(synth_task, "synth", 3072, nullptr, 9, nullptr, 0);
    }
    static const char *const W[] = {"sq", "sin", "tri", "saw", "noise", nullptr};
    s_freq = (float)luaL_checknumber(L, 1);
    s_wave = luaL_checkoption(L, 3, "sq", W);
    s_vol = (int)luaL_optinteger(L, 4, 70);
    int n = (int)(luaL_optnumber(L, 2, 150) * 16);
    s_total = n;
    s_left = n;
    return 0;
}
static int l_snd_stop(lua_State *) { s_left = 0; return 0; }

// ---------------------------------------------------------------- require (files in the workspace)
static int l_require(lua_State *L)
{
    const char *name = luaL_checkstring(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, "_LOADED_TD");
    lua_getfield(L, -1, name);
    if (!lua_isnil(L, -1)) return 1;
    lua_pop(L, 1);
    std::string file = std::string(name) + ".lua", src;
    for (auto &c : file) if (c == '.' && &c != &file[file.size() - 4]) c = '/';
    if (!H.read(file, src)) return luaL_error(L, "module '%s' not found (looked for %s)", name, file.c_str());
    if (luaL_loadbufferx(L, src.data(), src.size(), ("@" + file).c_str(), "t") != LUA_OK) return lua_error(L);
    lua_pushstring(L, name);
    lua_call(L, 1, 1);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_pushboolean(L, 1); }
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, name);
    return 1;
}

// ---------------------------------------------------------------- the state
static void hook(lua_State *L, lua_Debug *) { if (s_stop) luaL_error(L, "stopped"); }

static lua_State *new_state(Mem *m)
{
    lua_State *L = lua_newstate(l_alloc, m);
    if (!L) return nullptr;
    static const luaL_Reg LIBS[] = {{LUA_GNAME, luaopen_base}, {LUA_COLIBNAME, luaopen_coroutine}, {LUA_TABLIBNAME, luaopen_table},
                                    {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}};
    for (auto &l : LIBS) { luaL_requiref(L, l.name, l.func, 1); lua_pop(L, 1); }
    static const luaL_Reg G[] = {{"print", l_print}, {"time", l_time}, {"sleep", l_sleep}, {"rnd", l_rnd}, {"flr", l_flr}, {"btn", l_btn},
                                 {"btnp", l_btnp}, {"touch", l_touch}, {"cls", s_cls}, {"require", l_require}, {nullptr, nullptr}};
    lua_pushglobaltable(L);
    luaL_setfuncs(L, G, 0);
    lua_pop(L, 1);
    static const luaL_Reg SCR[] = {{"cls", s_cls}, {"pset", s_pset}, {"line", s_line}, {"rect", s_rect}, {"rectf", s_rectf}, {"circ", s_circ},
                                   {"circf", s_circf}, {"tri", s_tri}, {"text", s_text}, {"pal", s_pal}, {"camera", s_camera}, {"flip", s_flip},
                                   {nullptr, nullptr}};
    luaL_newlib(L, SCR);
    lua_pushinteger(L, CD_W); lua_setfield(L, -2, "w");
    lua_pushinteger(L, CD_H); lua_setfield(L, -2, "h");
    lua_setglobal(L, "scr");
    static const luaL_Reg LCD[] = {{"cls", c_cls}, {"pset", c_pset}, {"line", c_line}, {"rect", c_rect}, {"rectf", c_rectf}, {"circ", c_circ},
                                   {"circf", c_circf}, {"tri", c_tri}, {"text", c_text}, {"pal", c_pal}, {"camera", c_camera}, {"flip", c_flip},
                                   {nullptr, nullptr}};
    luaL_newlib(L, LCD);
    lua_pushinteger(L, gfx::W); lua_setfield(L, -2, "w");
    lua_pushinteger(L, gfx::H); lua_setfield(L, -2, "h");
    lua_setglobal(L, "lcd");
    static const luaL_Reg SND[] = {{"tone", l_tone}, {"stop", l_snd_stop}, {nullptr, nullptr}};
    luaL_newlib(L, SND);
    lua_setglobal(L, "snd");
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, "_LOADED_TD");
    lua_sethook(L, hook, LUA_MASKCOUNT, 2000);
    return L;
}

static int msgh(lua_State *L)
{
    const char *m = lua_tostring(L, 1);
    if (!m) m = luaL_tolstring(L, 1, nullptr);
    luaL_traceback(L, L, m, 1);
    return 1;
}

// "name.lua:12: message" -> file, line, message
static void parse_err(const std::string &full, Result &r)
{
    std::string first = full.substr(0, full.find('\n'));
    r.trace = full.find('\n') != std::string::npos ? full.substr(full.find('\n') + 1) : "";
    r.line = -1;
    r.msg = first;
    size_t c1 = first.find(':');
    if (c1 != std::string::npos) {
        size_t c2 = first.find(':', c1 + 1);
        if (c2 != std::string::npos && c2 > c1 + 1) {
            bool digits = true;
            for (size_t i = c1 + 1; i < c2; i++) digits &= isdigit((unsigned char)first[i]) != 0;
            if (digits) {
                r.file = first.substr(0, c1);
                r.line = atoi(first.c_str() + c1 + 1);
                r.msg = first.substr(c2 + 1);
                if (!r.msg.empty() && r.msg[0] == ' ') r.msg.erase(0, 1);
            }
        }
    }
}

// call a global function if it exists; false if it raised an error (left on the stack)
static int call_global(lua_State *L, const char *fn, bool *had)
{
    lua_pushcfunction(L, msgh);
    if (lua_getglobal(L, fn) != LUA_TFUNCTION) { lua_pop(L, 2); *had = false; return LUA_OK; }
    *had = true;
    int r = lua_pcall(L, 0, 0, -2);
    if (r == LUA_OK) lua_pop(L, 1);
    else lua_remove(L, -2);
    return r;
}

static void finish(lua_State *L, int status)
{
    Result r;
    r.error = status != LUA_OK;
    r.line = -1;
    if (r.error) {
        std::string m = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
        if (s_stop && m.find("stopped") != std::string::npos) { r.error = false; r.msg = "stopped"; }
        else parse_err(m, r);
    }
    xSemaphoreTake(s_res_mux, portMAX_DELAY);
    s_result = r;
    s_have_result = true;
    xSemaphoreGive(s_res_mux);
}

static void do_run(const std::string &src, const std::string &name)
{
    s_run.limit = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) - 36 * 1024;
    if (s_run.limit > 220 * 1024) s_run.limit = 220 * 1024;
    s_run.used = 0;
    s_pressed = 0;
    s_ncmd = 0;
    s_canvas = s_lcd = false;
    s_lcx = s_lcy = 0;
    for (int i = 0; i < 16; i++) s_lpal[i] = gfx::rgb(GX_PAL16[i]);
    s_t0 = esp_timer_get_time();
    lua_State *L = new_state(&s_run);
    if (!L) { H.out("not enough memory to start Lua\n", 31, 1); return; }
    lua_pushcfunction(L, msgh);
    int st = luaL_loadbufferx(L, src.data(), src.size(), ("@" + name).c_str(), "t");
    if (st == LUA_OK) st = lua_pcall(L, 0, 0, -2);
    if (st == LUA_OK) {
        lua_pop(L, 1);
        // the game loop, when there is one
        bool had_init, had_update = false, had_draw = false;
        st = call_global(L, "_init", &had_init);
        lua_getglobal(L, "_update"); had_update = lua_isfunction(L, -1); lua_pop(L, 1);
        lua_getglobal(L, "_draw"); had_draw = lua_isfunction(L, -1); lua_pop(L, 1);
        TickType_t last = xTaskGetTickCount();
        while (st == LUA_OK && (had_update || had_draw) && !s_stop) {
            bool h;
            st = call_global(L, "_update", &h);
            s_pressed = 0;
            if (st != LUA_OK) break;
            st = call_global(L, "_draw", &h);
            if (st != LUA_OK) break;
            if (s_canvas) { uint8_t *p = cmd(1); p[0] = GX_FLIP; cmd_flush(); }
            if (s_lcd) H.lcd_flip();
            vTaskDelayUntil(&last, pdMS_TO_TICKS(33));
        }
        if (s_stop && st == LUA_OK) { lua_pushstring(L, "stopped"); st = LUA_ERRRUN; }
    }
    if (st == LUA_OK) { cmd_flush(); if (s_canvas) { uint8_t f = GX_FLIP; H.gfx(&f, 1); } }
    finish(L, st);
    lua_close(L);
    s_left = 0;
    if (s_lcd) H.lcd(false);
}

static lua_State *R;   // the terminal's REPL keeps its state between lines
static void do_repl(const std::string &line)
{
    if (!R) {
        s_rep.limit = 96 * 1024;
        s_rep.used = 0;
        for (int i = 0; i < 16; i++) s_lpal[i] = gfx::rgb(GX_PAL16[i]);
        s_t0 = esp_timer_get_time();
        R = new_state(&s_rep);
        if (!R) return;
    }
    lua_State *L = R;
    lua_settop(L, 0);
    lua_pushcfunction(L, msgh);
    // an expression first ("1 + 2" prints 3), then a statement
    std::string ret = "return " + line;
    int st = luaL_loadbufferx(L, ret.data(), ret.size(), "=terminal", "t");
    if (st != LUA_OK) { lua_pop(L, 1); st = luaL_loadbufferx(L, line.data(), line.size(), "=terminal", "t"); }
    if (st == LUA_OK) st = lua_pcall(L, 0, LUA_MULTRET, 1);
    if (st != LUA_OK) {
        std::string m = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
        m = m.substr(0, m.find('\n'));
        m += '\n';
        H.out(m.data(), (int)m.size(), 1);
    } else if (lua_gettop(L) > 1) {
        std::string s;
        for (int i = 2; i <= lua_gettop(L); i++) {
            size_t n;
            const char *p = luaL_tolstring(L, i, &n);
            if (i > 2) s += '\t';
            s.append(p, n);
            lua_pop(L, 1);
        }
        s += '\n';
        H.out(s.data(), (int)s.size(), 2);
    }
    cmd_flush();
    lua_settop(L, 0);
    lua_gc(L, LUA_GCCOLLECT);
}

static void lua_task(void *)
{
    for (;;) {
        Job j;
        xQueueReceive(s_jobs, &j, portMAX_DELAY);
        s_stop = false;
        if (j.kind == 0) do_run(*j.src, *j.name);
        else do_repl(*j.src);
        delete j.src;
        delete j.name;
        s_busy = false;
    }
}

#ifdef HOST_TEST
void run_now(const std::string &src, const std::string &name) { s_name = name; do_run(src, name); }
#endif
void init(const Host &h)
{
    H = h;
    s_res_mux = xSemaphoreCreateMutex();
    s_jobs = xQueueCreate(2, sizeof(Job));
    xTaskCreatePinnedToCore(lua_task, "lua", 24576, nullptr, 3, nullptr, 0);
}
bool run(const std::string &src, const std::string &name)
{
    if (s_busy) return false;
    if (R) { lua_close(R); R = nullptr; }   // a program gets all the memory
    s_busy = true;
    s_name = name;
    Job j = {0, new std::string(src), new std::string(name)};
    xQueueSend(s_jobs, &j, portMAX_DELAY);
    return true;
}
void repl(const std::string &line)
{
    if (s_busy) return;
    s_busy = true;
    s_name = "";
    Job j = {1, new std::string(line), new std::string()};
    xQueueSend(s_jobs, &j, portMAX_DELAY);
}
void stop() { s_stop = true; s_left = 0; }
bool busy() { return s_busy; }
const char *running_name() { return s_name.c_str(); }
bool take_result(Result *r)
{
    bool got = false;
    xSemaphoreTake(s_res_mux, portMAX_DELAY);
    if (s_have_result) { *r = s_result; s_have_result = false; got = true; }
    xSemaphoreGive(s_res_mux);
    return got;
}

bool check(const char *src, size_t n, const char *name, int *line, int *c0, int *c1, std::string *msg)
{
    if (s_busy) return true;
    s_chk.limit = 64 * 1024;
    s_chk.used = 0;
    lua_State *L = lua_newstate(l_alloc, &s_chk);
    if (!L) return true;
    int st = luaL_loadbufferx(L, src, n, (std::string("@") + name).c_str(), "t");
    bool ok = st == LUA_OK;
    if (!ok && st == LUA_ERRSYNTAX) {
        Result r;
        parse_err(lua_tostring(L, -1), r);
        *line = r.line;
        *msg = r.msg;
        *c0 = *c1 = -1;
        // "near 'x'": find that in the line for the squiggle
        size_t k = r.msg.find("near '");
        if (k != std::string::npos) {
            std::string tok = r.msg.substr(k + 6);
            tok = tok.substr(0, tok.rfind('\''));
            // the line's text
            const char *p = src, *e = src + n;
            for (int l = 1; l < r.line && p < e; l++) { const char *q = (const char *)memchr(p, '\n', e - p); p = q ? q + 1 : e; }
            const char *le = (const char *)memchr(p, '\n', e - p);
            std::string ln(p, le ? le : e);
            size_t at = ln.rfind(tok);
            if (at != std::string::npos && !tok.empty()) { *c0 = (int)at; *c1 = (int)(at + tok.size()); }
        }
    } else if (!ok) ok = true;   // out of memory and such: not the code's fault
    lua_close(L);
    return ok;
}
}  // namespace luart
