// Small drawing and file helpers shared by the Cardputer pages and the CYD screens.
#include "uihelp.h"
#include "library.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

void fmt_time(char *out, size_t n, uint32_t s)
{
    if (s >= 3600) snprintf(out, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(out, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

void fmt_size(char *out, size_t n, uint32_t b)
{
    if (b >= 1024 * 1024 && b % (1024 * 1024) == 0) snprintf(out, n, "%u MB", (unsigned)(b >> 20));
    else if (b >= 1024) snprintf(out, n, "%u KB", (unsigned)(b >> 10));
    else snprintf(out, n, "%u B", (unsigned)b);
}

const char *system_name(const RomInfo &ri)
{
    if (ri.cgb == 0xC0) return "Game Boy Color";
    if (ri.cgb & 0x80) return "Game Boy / Color";
    if (ri.sgb) return "Game Boy (Super GB)";
    return "Game Boy";
}

uint16_t accent_for(const RomInfo &ri) { return (ri.cgb & 0x80) ? col::ACCENT : col::GB; }

// Word wrap into at most `maxl` lines of width `w`; returns the line count.
int wrap(LGFX_Sprite *s, const IFont *f, const char *text, int w, char out[][64], int maxl)
{
    s->setFont(f);
    int n = 0;
    const char *p = text;
    while (*p && n < maxl) {
        while (*p == ' ') p++;
        int best = 0, i = 0;
        char buf[64];
        while (p[i] && i < 63) {
            buf[i] = p[i];
            buf[i + 1] = 0;
            if (s->textWidth(buf) > w) break;
            if (p[i + 1] == ' ' || p[i + 1] == 0 || p[i] == '-' || p[i] == '_') best = i + 1;
            i++;
        }
        if (!p[i] || i == 63) best = i;
        if (best == 0) best = i ? i : 1;
        if (n == maxl - 1 && p[best]) {   // last line: ellipsis
            int k = best;
            while (k > 0) {
                memcpy(out[n], p, k);
                strcpy(out[n] + k, "...");
                if (s->textWidth(out[n]) <= w) break;
                k--;
            }
            return n + 1;
        }
        memcpy(out[n], p, best);
        out[n][best] = 0;
        n++;
        p += best;
    }
    return n;
}

void ellipsize(LGFX_Sprite *s, const IFont *f, const char *in, int w, char *out, size_t n)
{
    s->setFont(f);
    snprintf(out, n, "%s", in);
    if (s->textWidth(out) <= w) return;
    for (int k = (int)strlen(out); k > 0; k--) {
        out[k] = 0;
        char tmp[96];
        snprintf(tmp, sizeof tmp, "%s...", out);
        if (s->textWidth(tmp) <= w) { snprintf(out, n, "%s", tmp); return; }
    }
}

bool find_file(const char *dir, const char *base, char *out, size_t n)
{
    static const char *const ext[] = {"png", "jpg", "jpeg", "bmp", "qoi", "PNG", "JPG", "BMP"};
    for (auto e : ext) {
        snprintf(out, n, "%s/%s.%s", dir, base, e);
        if (library::file_exists(out)) return true;
    }
    return false;
}

bool draw_image_file(LovyanGFX *dst, const char *p, int x, int y, int mw, int mh, int ox, int oy, float sc)
{
    const char *d = strrchr(p, '.');
    if (!d) return false;
    if (!strcasecmp(d, ".png")) return dst->drawPngFile(p, x, y, mw, mh, ox, oy, sc);
    if (!strcasecmp(d, ".jpg") || !strcasecmp(d, ".jpeg")) return dst->drawJpgFile(p, x, y, mw, mh, ox, oy, sc);
    if (!strcasecmp(d, ".bmp")) return dst->drawBmpFile(p, x, y, mw, mh, ox, oy, sc);
    if (!strcasecmp(d, ".qoi")) return dst->drawQoiFile(p, x, y, mw, mh, ox, oy, sc);
    return false;
}

// Picture size from its header, for fitting (PNG IHDR, BMP header, JPEG SOF).
bool image_size(const char *p, int *w, int *h)
{
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    uint8_t b[32];
    bool ok = false;
    if (fread(b, 1, 26, f) == 26) {
        if (b[0] == 0x89 && b[1] == 'P') {
            *w = b[16] << 24 | b[17] << 16 | b[18] << 8 | b[19];
            *h = b[20] << 24 | b[21] << 16 | b[22] << 8 | b[23];
            ok = true;
        } else if (b[0] == 'B' && b[1] == 'M') {
            *w = b[18] | b[19] << 8 | b[20] << 16 | b[21] << 24;
            int hh = (int32_t)(b[22] | b[23] << 8 | b[24] << 16 | (uint32_t)b[25] << 24);
            *h = hh < 0 ? -hh : hh;
            ok = true;
        } else if (b[0] == 0xFF && b[1] == 0xD8) {
            fseek(f, 2, SEEK_SET);
            for (int guard = 0; guard < 200 && !ok; guard++) {
                uint8_t m[9];
                if (fread(m, 1, 4, f) != 4 || m[0] != 0xFF) break;
                int len = m[2] << 8 | m[3];
                if ((m[1] >= 0xC0 && m[1] <= 0xC3) || (m[1] >= 0xC9 && m[1] <= 0xCB)) {
                    if (fread(m, 1, 5, f) != 5) break;
                    *h = m[1] << 8 | m[2];
                    *w = m[3] << 8 | m[4];
                    ok = true;
                } else if (fseek(f, len - 2, SEEK_CUR) != 0) break;
            }
        } else if (b[0] == 'q' && b[1] == 'o' && b[2] == 'i' && b[3] == 'f') {
            *w = b[4] << 24 | b[5] << 16 | b[6] << 8 | b[7];
            *h = b[8] << 24 | b[9] << 16 | b[10] << 8 | b[11];
            ok = true;
        }
    }
    fclose(f);
    return ok && *w > 0 && *h > 0;
}

