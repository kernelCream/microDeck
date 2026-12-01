#include "sky_astro.h"
#include <math.h>
#include <string.h>

astro_time_t sky_time_from_unix(double unix_s)
{
    // Astronomy Engine counts days from 2000-01-01 12:00 UTC
    return Astronomy_TimeFromDays((unix_s - 946728000.0) / 86400.0);
}

void sky_compute(sk_view_t &v, astro_time_t t, double lat, double lon, bool bodies)
{
    astro_observer_t obs = Astronomy_MakeObserver(lat, lon, 0);
    astro_rotation_t r = Astronomy_Rotation_EQJ_HOR(&t, obs);
    // h_i = sum_j rot[j][i] v_j  ->  m[3i + j] = rot[j][i]
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) v.m[3 * i + j] = (float)r.rot[j][i];
    v.lat = (float)lat;
    if (!bodies) return;
    static const astro_body_t B[SB_COUNT] = {BODY_SUN, BODY_MOON, BODY_MERCURY, BODY_VENUS, BODY_MARS, BODY_JUPITER, BODY_SATURN, BODY_URANUS, BODY_NEPTUNE};
    // apparent diameters (km) for the disc sizes
    static const double D[SB_COUNT] = {1392700, 3474.8, 4879, 12104, 6779, 139820, 116460, 50724, 49244};
    v.nbody = 0;
    for (int i = 0; i < SB_COUNT; i++) {
        astro_equatorial_t eq = Astronomy_Equator(B[i], &t, obs, EQUATOR_OF_DATE, ABERRATION);
        if (eq.status != ASTRO_SUCCESS) continue;
        astro_horizon_t h = Astronomy_Horizon(&t, obs, eq.ra, eq.dec, REFRACTION_NORMAL);
        sk_body_t &o = v.body[v.nbody++];
        memset(&o, 0, sizeof o);
        o.id = (uint8_t)i;
        o.az = (float)h.azimuth;
        o.alt = (float)h.altitude;
        double km = eq.dist * 149597870.7;
        o.size = (float)(2 * atan(D[i] / 2 / km) * 57.29578);
        if (i == SB_SUN) { o.mag10 = -268 > -128 ? -128 : -128; o.illum = 255; continue; }
        astro_illum_t il = Astronomy_Illumination(B[i], t);
        if (il.status == ASTRO_SUCCESS) {
            double m = il.mag * 10;
            o.mag10 = (int8_t)(m < -127 ? -127 : m > 127 ? 127 : m);
            o.illum = (uint8_t)(il.phase_fraction * 255 + 0.5);
        }
    }
}
