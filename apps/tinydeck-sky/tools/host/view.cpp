// PC test: the CYD's picture for a real moment and place, through the same code both chips run.
//   view LAT LON "YYYY-MM-DD HH:MM" (UTC) AZ ALT FOV [flags] [out.ppm]
#include "sky.h"
#include "sky_astro.h"
#include "sky_render.h"
#include "sky_data.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <vector>
int main(int argc, char **argv)
{
    if (argc < 7) { fprintf(stderr, "view LAT LON \"YYYY-MM-DD HH:MM\" AZ ALT FOV [flags] [out]\n"); return 1; }
    double lat = atof(argv[1]), lon = atof(argv[2]);
    int Y, Mo, D, h, mi;
    sscanf(argv[3], "%d-%d-%d %d:%d", &Y, &Mo, &D, &h, &mi);
    astro_time_t t = Astronomy_MakeTime(Y, Mo, D, h, mi, 0);
    static sk_view_t v;
    memset(&v, 0, sizeof v);
    v.az = atof(argv[4]); v.alt = atof(argv[5]); v.fov = atof(argv[6]);
    v.flags = argc > 7 ? (uint16_t)strtol(argv[7], 0, 0) : (VF_LINES | VF_NAMES | VF_MILKY | VF_ATMOS | VF_GROUND | VF_DSO | VF_CONNAMES | VF_ECLIPTIC);
    sky_compute(v, t, lat, lon, true);
    for (int i = 0; i < v.nbody; i++) printf("  %-8s az %6.1f alt %6.1f mag %5.1f lit %3d%% size %.3f deg\n", (const char *[]){"Sun", "Moon", "Mercury", "Venus", "Mars", "Jupiter", "Saturn", "Uranus", "Neptune"}[v.body[i].id],
                                           v.body[i].az, v.body[i].alt, v.body[i].mag10 / 10.0, v.body[i].illum * 100 / 255, v.body[i].size);
    static SkyFrame f;
    sky_prepare(f, v, 1.0f);
    std::vector<uint16_t> img(SKW * SKH);
    for (int y = 0; y < SKH; y += SK_BAND) sky_band(f, img.data() + y * SKW, y, y + SK_BAND, false);
    printf("stars drawn %d, lines %d, labels %d, limit mag %.1f\n", f.nst, f.nseg, f.nlab, f.limmag);
    const char *out = argc > 8 ? argv[8] : "out.ppm";
    FILE *fp = fopen(out, "wb");
    fprintf(fp, "P6 %d %d 255\n", SKW, SKH);
    for (uint16_t c : img) { uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, fp); }
    fclose(fp);
}
