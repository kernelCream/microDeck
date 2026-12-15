// TinyDeck GPS: what a fix is good for besides where you are. Dates, the sun (NOAA's approximations, to a
// minute or so), distances on the earth, the Maidenhead grid square. Plain C++, both halves can use it.
#pragma once
#include <math.h>
#include <stdint.h>

static const double FUN_PI = 3.14159265358979323846, FUN_RAD = FUN_PI / 180;

// days since 1970-01-01 (proleptic Gregorian), and back
static inline int32_t fun_days(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static inline void fun_civil(int32_t z, int *y, int *m, int *d)
{
    z += 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + (mp < 10 ? 3 : -9);
    *y = yoe + era * 400 + (*m <= 2);
}
static const char *const FUN_WDAY[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *const FUN_MON[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
static inline int fun_wday(int32_t days) { return (int)(((days + 4) % 7 + 7) % 7); }

// The sun on a day (doy 1..366) at lat/lon: the equation of time (minutes) and declination (radians)
static inline void fun_sun_day(int doy, double utc_min, double *eqt, double *decl)
{
    double g = 2 * FUN_PI / 365 * (doy - 1 + (utc_min / 60 - 12) / 24);
    *eqt = 229.18 * (0.000075 + 0.001868 * cos(g) - 0.032077 * sin(g) - 0.014615 * cos(2 * g) - 0.040849 * sin(2 * g));
    *decl = 0.006918 - 0.399912 * cos(g) + 0.070257 * sin(g) - 0.006758 * cos(2 * g) + 0.000907 * sin(2 * g) - 0.002697 * cos(3 * g) +
            0.00148 * sin(3 * g);
}
// sunrise and sunset in UTC minutes of that day (may be < 0 or >= 1440). false: polar day or night.
static inline bool fun_sun_times(int doy, double lat, double lon, double *rise, double *set)
{
    double eqt, decl;
    fun_sun_day(doy, 720, &eqt, &decl);
    double c = cos(90.833 * FUN_RAD) / (cos(lat * FUN_RAD) * cos(decl)) - tan(lat * FUN_RAD) * tan(decl);
    if (c < -1 || c > 1) return false;
    double ha = acos(c) / FUN_RAD;
    *rise = 720 - 4 * (lon + ha) - eqt;
    *set = 720 - 4 * (lon - ha) - eqt;
    return true;
}
// where the sun is now: elevation above the horizon and azimuth (degrees, from north, clockwise)
static inline void fun_sun_now(int doy, double utc_min, double lat, double lon, double *elev, double *az)
{
    double eqt, decl;
    fun_sun_day(doy, utc_min, &eqt, &decl);
    double ha = ((utc_min + eqt + 4 * lon) / 4 - 180) * FUN_RAD, la = lat * FUN_RAD;
    double cz = sin(la) * sin(decl) + cos(la) * cos(decl) * cos(ha);
    cz = cz > 1 ? 1 : cz < -1 ? -1 : cz;
    double z = acos(cz);
    *elev = 90 - z / FUN_RAD;
    double s = sin(z) * cos(la);
    double ca = fabs(s) < 1e-9 ? 1 : (sin(la) * cz - sin(decl)) / s;
    ca = ca > 1 ? 1 : ca < -1 ? -1 : ca;
    double a = acos(ca) / FUN_RAD;   // from south, when ha > 0 west of it
    *az = ha > 0 ? fmod(a + 180, 360) : fmod(540 - a, 360);
}

// distance (m) and initial bearing (degrees) from one point to another
static inline double fun_dist(double la1, double lo1, double la2, double lo2)
{
    double p1 = la1 * FUN_RAD, p2 = la2 * FUN_RAD, dp = p2 - p1, dl = (lo2 - lo1) * FUN_RAD;
    double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    return 2 * 6371008.8 * atan2(sqrt(a), sqrt(1 - a));
}
static inline double fun_bearing(double la1, double lo1, double la2, double lo2)
{
    double p1 = la1 * FUN_RAD, p2 = la2 * FUN_RAD, dl = (lo2 - lo1) * FUN_RAD;
    double b = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)) / FUN_RAD;
    return fmod(b + 360, 360);
}
static inline const char *fun_compass(double deg)
{
    static const char *const P[16] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    return P[(int)floor(fmod(deg + 360 + 11.25, 360) / 22.5) & 15];
}

// the Maidenhead locator (radio amateurs' grid square), 6 characters
static inline void fun_grid(double lat, double lon, char out[7])
{
    double x = lon + 180, y = lat + 90;
    if (x >= 360) x = 359.9999;
    if (y >= 180) y = 179.9999;
    out[0] = (char)('A' + (int)(x / 20));
    out[1] = (char)('A' + (int)(y / 10));
    out[2] = (char)('0' + (int)fmod(x, 20) / 2);
    out[3] = (char)('0' + (int)fmod(y, 10));
    out[4] = (char)('a' + (int)(fmod(x, 2) * 12));
    out[5] = (char)('a' + (int)(fmod(y, 1) * 24));
    out[6] = 0;
}
