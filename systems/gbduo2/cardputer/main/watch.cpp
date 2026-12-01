#include "watch.h"
#include "emu.h"
#include "board.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>
#include <algorithm>

namespace watch {
namespace {

enum Type { T_U8, T_U16, T_S8, T_HEX, T_BCD, T_BITS, T_BE };   // T_BE: big-endian, len bytes
struct Item {
    char name[20];
    uint8_t type, len;
    uint16_t addr;
};
constexpr int MAX = 8;
Item s_items[MAX];
int s_n;
int s_follow = -1;    // address of the map byte
int s_follow2 = -1;   // and of a second one (Pokemon Gold/Silver/Crystal: map group, then number)
int s_posx = -1, s_posy = -1, s_pos_unit = 16;   // the player's X and Y bytes, and pixels per step

char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

bool parse_addr(const char *s, uint16_t *out)
{
    char *end;
    if (s[0] == '$') s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    long v = strtol(s, &end, 16);
    if (end == s || v < 0 || v > 0xFFFF) return false;
    *out = (uint16_t)v;
    return true;
}

}  // namespace

void clear()
{
    s_n = 0;
    s_follow = s_follow2 = -1;
    s_posx = s_posy = -1;
    s_pos_unit = 16;
}

void load(const char *base)
{
    clear();
    char p[300];
    snprintf(p, sizeof p, DIR_GUIDES "/%s.watch", base);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[96];
    while (fgets(line, sizeof line, f) && s_n < MAX) {
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *name = trim(s), *rest = trim(eq + 1);
        uint16_t a;
        if (!strcasecmp(name, "pos")) {   // pos = XADDR YADDR [pixels per step]
            char *t1 = strtok(rest, " \t"), *t2 = strtok(nullptr, " \t"), *t3 = strtok(nullptr, " \t");
            uint16_t ax, ay;
            if (t1 && t2 && parse_addr(t1, &ax) && parse_addr(t2, &ay)) {
                s_posx = ax;
                s_posy = ay;
                if (t3) s_pos_unit = std::max(1, atoi(t3));
            }
            continue;
        }
        if (!strcasecmp(name, "map")) {
            if (parse_addr(rest, &a)) s_follow = a;
            const char *second = strpbrk(rest, " \t");
            uint16_t a2;
            if (s_follow >= 0 && second && parse_addr(trim((char *)second), &a2)) s_follow2 = a2;
            continue;
        }
        char *sp = strpbrk(rest, " \t");
        if (!sp) continue;
        *sp = 0;
        const char *type = rest, *addr = trim(sp + 1);
        if (!parse_addr(addr, &a)) continue;
        Item &it = s_items[s_n];
        it.addr = a;
        it.len = 1;
        if (!strcasecmp(type, "u8")) it.type = T_U8;
        else if (!strcasecmp(type, "u16")) { it.type = T_U16; it.len = 2; }
        else if (!strcasecmp(type, "u16be")) { it.type = T_BE; it.len = 2; }
        else if (!strcasecmp(type, "u24be")) { it.type = T_BE; it.len = 3; }
        else if (!strcasecmp(type, "s8")) it.type = T_S8;
        else if (!strcasecmp(type, "hex")) it.type = T_HEX;
        else if (!strcasecmp(type, "bits")) it.type = T_BITS;
        else if (!strncasecmp(type, "bcd", 3) && type[3] >= '1' && type[3] <= '4') { it.type = T_BCD; it.len = (uint8_t)(type[3] - '0'); }
        else continue;
        snprintf(it.name, sizeof it.name, "%s", name);
        s_n++;
    }
    fclose(f);
}

int count() { return s_n; }
const char *name(int i) { return i >= 0 && i < s_n ? s_items[i].name : ""; }

bool value(int i, char *out, size_t n)
{
    if (i < 0 || i >= s_n) return false;
    const Item &it = s_items[i];
    int b[4];
    for (int k = 0; k < it.len; k++) {
        b[k] = emu::peek((uint16_t)(it.addr + k));
        if (b[k] < 0) { snprintf(out, n, "-"); return false; }
    }
    switch (it.type) {
        case T_U8: snprintf(out, n, "%d", b[0]); break;
        case T_U16: snprintf(out, n, "%d", b[0] | b[1] << 8); break;
        case T_S8: snprintf(out, n, "%d", (int8_t)b[0]); break;
        case T_HEX: snprintf(out, n, "%02X", b[0]); break;
        case T_BITS: snprintf(out, n, "%d", __builtin_popcount((unsigned)b[0])); break;
        case T_BE: {
            uint32_t v = 0;
            for (int k = 0; k < it.len; k++) v = v << 8 | (uint32_t)b[k];
            snprintf(out, n, "%u", (unsigned)v);
            break;
        }
        case T_BCD: {
            uint32_t v = 0;
            for (int k = 0; k < it.len; k++) v = v * 100 + (b[k] >> 4) * 10 + (b[k] & 15);
            snprintf(out, n, "%u", (unsigned)v);
            break;
        }
    }
    return true;
}

int follow()
{
    if (s_follow < 0) return -1;
    int v = emu::peek((uint16_t)s_follow);
    if (v < 0 || s_follow2 < 0) return v;
    int w = emu::peek((uint16_t)s_follow2);
    return w < 0 ? -1 : v << 8 | w;
}

int follow_digits() { return s_follow2 >= 0 ? 4 : 2; }

bool position(int *x, int *y)
{
    if (s_posx < 0) return false;
    int a = emu::peek((uint16_t)s_posx), b = emu::peek((uint16_t)s_posy);
    if (a < 0 || b < 0) return false;
    *x = a * s_pos_unit + s_pos_unit / 2;
    *y = b * s_pos_unit + s_pos_unit / 2;
    return true;
}

}  // namespace watch
