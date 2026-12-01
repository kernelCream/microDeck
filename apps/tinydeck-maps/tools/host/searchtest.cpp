// TinyDeck Maps on the PC: search a pack as the Cardputer does.  ./build/searchtest <pack dir> <query>...
#include "mapsearch.h"
#include <chrono>
int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: searchtest <pack dir> <query>...\n"); return 1; }
    double lat = 33.7490, lon = -84.3880;   // measured from the pack's centre (Atlanta)
    double cx = (lon + 180) / 360 * 4294967296.0, s = sin(lat * 3.14159265358979 / 180);
    double cy = (0.5 - log((1 + s) / (1 - s)) / (4 * 3.14159265358979)) * 4294967296.0;
    msearch::Search se;
    for (int a = 2; a < argc; a++) {
        msearch::Result r[8];
        auto t0 = std::chrono::steady_clock::now();
        int n = se.run(argv[1], argv[a], cx, cy, r, 8);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        printf("\"%s\" (%.1f ms)\n", argv[a], ms);
        for (int i = 0; i < n; i++) printf("   %-34s %-34s %5.1f km  z%d  imp %d\n", r[i].name, r[i].detail, r[i].metres / 1000, r[i].zoom, r[i].importance);
    }
}
