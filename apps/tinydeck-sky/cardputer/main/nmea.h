// NMEA 0183, the sentences a GPS/BDS module like the ATGM336H sends: GGA (fix, altitude), RMC (position,
// speed, date), GSA (which satellites the fix uses), GSV (the satellites in view and their signal) and
// TXT (the antenna's state). Plain C++, no ESP-IDF: it can be fed from a file on the PC too.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { SYS_GP, SYS_BD, SYS_GL, SYS_GA, SYS_N, SYS_ANY = SYS_N };
static const char SYS_LETTER[SYS_N] = {'G', 'B', 'R', 'E'};   // GPS, BeiDou, GLONASS, Galileo

struct GpsSat { uint8_t sys, prn; int8_t elev; int16_t az; int8_t snr; };   // snr -1: not tracked

struct GpsSys {
    GpsSat sat[32];
    int n;
    uint32_t at;          // when the last full set came
    GpsSat pend[32];      // the set being received (a GSV run is several sentences)
    int pn;
};

struct Gps {
    bool have_time; int hh, mm, ss;
    bool have_date; int dd, mo, yy;
    bool rmc_valid;       // RMC status A
    int quality;          // GGA: 0 none, 1 GPS, 2 DGPS, 6 estimated
    int fix_type;         // GSA: 1 none, 2 2D, 3 3D
    int used;             // GGA's satellites in use
    float hdop, alt;
    bool have_alt;
    double lat, lon;
    bool have_pos;
    float speed_kmh, course;
    bool have_speed;
    uint32_t fix_at, gsa_at;
    uint8_t used_prn[SYS_N + 1][24];   // from GSA, per system ([SYS_ANY]: GSA that didn't say which)
    int used_n[SYS_N + 1];
    uint32_t used_at[SYS_N + 1];
    char antenna[24];     // "OK", "OPEN", "SHORT" (from TXT)
    GpsSys sys[SYS_N];
    uint32_t good, bad;   // sentences with a good / bad checksum
};

struct NmeaLine { char buf[100]; int n; bool in; };

static inline int nmea_hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

// One byte in. Returns 1 when a sentence with a good checksum is complete (in out, without CR LF),
// -1 for one with a bad checksum, else 0.
static inline int nmea_feed(NmeaLine &L, char c, char *out, int outn)
{
    if (c == '$') { L.in = true; L.n = 0; }
    if (!L.in) return 0;
    if (c == '\r' || c == '\n') {
        L.in = false;
        L.buf[L.n] = 0;
        const char *star = strchr(L.buf, '*');
        if (!star || star - L.buf < 6 || nmea_hex(star[1]) < 0 || nmea_hex(star[2]) < 0) return -1;
        uint8_t sum = 0;
        for (const char *p = L.buf + 1; p < star; p++) sum ^= (uint8_t)*p;
        if (sum != nmea_hex(star[1]) * 16 + nmea_hex(star[2])) return -1;
        strncpy(out, L.buf, outn - 1);
        out[outn - 1] = 0;
        return 1;
    }
    if (c < 0x20 || c > 0x7E || L.n >= (int)sizeof L.buf - 1) { L.in = false; return -1; }   // not text: wrong baud
    L.buf[L.n++] = c;
    return 0;
}

static inline int nmea_sys(const char *talker)
{
    if (!strncmp(talker, "GP", 2)) return SYS_GP;
    if (!strncmp(talker, "BD", 2) || !strncmp(talker, "GB", 2)) return SYS_BD;
    if (!strncmp(talker, "GL", 2)) return SYS_GL;
    if (!strncmp(talker, "GA", 2)) return SYS_GA;
    return SYS_ANY;
}

// ddmm.mmmm and a hemisphere letter, to degrees
static inline double nmea_deg(const char *v, const char *h)
{
    double x = atof(v);
    int d = (int)(x / 100);
    double deg = d + (x - d * 100) / 60.0;
    return (*h == 'S' || *h == 'W') ? -deg : deg;
}

static inline void nmea_time(Gps &g, const char *t)
{
    if (strlen(t) < 6) return;
    g.hh = (t[0] - '0') * 10 + t[1] - '0';
    g.mm = (t[2] - '0') * 10 + t[3] - '0';
    g.ss = (t[4] - '0') * 10 + t[5] - '0';
    g.have_time = true;
}

// A sentence from nmea_feed into the state. now: milliseconds.
static inline void nmea_parse(Gps &g, const char *line, uint32_t now)
{
    char tmp[100];
    strncpy(tmp, line + 1, sizeof tmp - 1);
    tmp[sizeof tmp - 1] = 0;
    const char *f[24];
    int n = 0;
    f[n++] = tmp;
    for (char *p = tmp; *p && n < 24; p++)
        if (*p == ',' || *p == '*') { bool end = *p == '*'; *p = 0; if (end) break; f[n++] = p + 1; }
    if (strlen(f[0]) != 5) return;
    const char *type = f[0] + 2;
    int sys = nmea_sys(f[0]);

    if (!strcmp(type, "GGA") && n >= 10) {
        nmea_time(g, f[1]);
        g.quality = atoi(f[6]);
        g.used = atoi(f[7]);
        g.hdop = *f[8] ? (float)atof(f[8]) : 0;
        g.have_alt = *f[9] != 0;
        g.alt = (float)atof(f[9]);
        if (g.quality > 0 && *f[2] && *f[4]) { g.lat = nmea_deg(f[2], f[3]); g.lon = nmea_deg(f[4], f[5]); g.have_pos = true; }
        g.fix_at = now;
    } else if (!strcmp(type, "RMC") && n >= 10) {
        nmea_time(g, f[1]);
        g.rmc_valid = *f[2] == 'A';
        if (g.rmc_valid && *f[3] && *f[5]) { g.lat = nmea_deg(f[3], f[4]); g.lon = nmea_deg(f[5], f[6]); g.have_pos = true; }
        g.have_speed = *f[7] != 0;
        g.speed_kmh = (float)atof(f[7]) * 1.852f;
        g.course = (float)atof(f[8]);
        if (strlen(f[9]) >= 6) {
            g.dd = (f[9][0] - '0') * 10 + f[9][1] - '0';
            g.mo = (f[9][2] - '0') * 10 + f[9][3] - '0';
            g.yy = (f[9][4] - '0') * 10 + f[9][5] - '0';
            g.have_date = true;
        }
        g.fix_at = now;
    } else if (!strcmp(type, "GSA") && n >= 15) {
        g.fix_type = atoi(f[2]);
        g.gsa_at = now;
        int s = sys;
        if (n >= 19 && *f[18]) { int id = atoi(f[18]); s = id == 1 ? SYS_GP : id == 2 ? SYS_GL : id == 3 ? SYS_GA : id == 4 ? SYS_BD : SYS_ANY; }
        if (now - g.used_at[s] > 400) g.used_n[s] = 0;   // a new second: start the list again
        g.used_at[s] = now;
        for (int i = 3; i < 15; i++)
            if (*f[i] && g.used_n[s] < 24) g.used_prn[s][g.used_n[s]++] = (uint8_t)atoi(f[i]);
    } else if (!strcmp(type, "GSV") && n >= 4 && sys < SYS_N) {
        GpsSys &S = g.sys[sys];
        int total = atoi(f[1]), num = atoi(f[2]);
        if (num == 1) S.pn = 0;
        for (int i = 4; i + 3 < n; i += 4) {   // prn, elevation, azimuth, snr (a lone last field is NMEA 4.1's signal id)
            if (!*f[i] || S.pn >= 32) continue;
            GpsSat &t = S.pend[S.pn++];
            t.sys = (uint8_t)sys;
            t.prn = (uint8_t)atoi(f[i]);
            t.elev = (int8_t)atoi(f[i + 1]);
            t.az = (int16_t)atoi(f[i + 2]);
            t.snr = (int8_t)(*f[i + 3] ? atoi(f[i + 3]) : -1);
        }
        if (num == total) { memcpy(S.sat, S.pend, sizeof S.sat); S.n = S.pn; S.at = now; }
    } else if (!strcmp(type, "TXT") && n >= 5) {
        const char *a = strstr(f[4], "ANTENNA");
        if (a) {
            a += 7;
            while (*a == ' ') a++;
            strncpy(g.antenna, a, sizeof g.antenna - 1);
        }
    }
}

static inline bool gps_used(const Gps &g, int sys, int prn, uint32_t now)
{
    for (int s : {sys, (int)SYS_ANY}) {
        if (now - g.used_at[s] > 3000) continue;
        for (int i = 0; i < g.used_n[s]; i++)
            if (g.used_prn[s][i] == prn) return true;
    }
    return false;
}
