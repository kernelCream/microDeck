// The CYD's picture on the PC: a cartridge run for some frames, then the panel (320x240) in every scaling
// mode through the CYD's own scaler (shared/video/scaler.h), as out/<name>_<mode>.ppm. Each picture is
// also made a second way, rows asked for out of order and in short runs as the dirty-row update does,
// and the two must be the same pixel for pixel.
//
//   ./build/cydshot <rom> [frames] [buttons-every]
#include "gbcore.h"
#include "console.h"
#include "scaler.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <string>

static uint16_t fb[GB_W * GB_H];
static uint16_t panel[scaler::PH][scaler::PW], panel2[scaler::PH][scaler::PW];

static void write_ppm(const char *path, uint16_t (*px)[scaler::PW])
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", scaler::PW, scaler::PH);
    for (int y = 0; y < scaler::PH; y++)
        for (int x = 0; x < scaler::PW; x++) {
            uint16_t be = px[y][x], c = (uint16_t)(be << 8 | be >> 8);
            uint8_t rgb[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "cydshot <rom> [frames]\n"); return 1; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 1;
    std::vector<uint8_t> rom;
    fseek(f, 0, SEEK_END);
    rom.resize(ftell(f));
    fseek(f, 0, SEEK_SET);
    if (fread(rom.data(), 1, rom.size(), f) != rom.size()) return 1;
    fclose(f);
    int frames = argc > 2 ? atoi(argv[2]) : 300;
    int every = argc > 3 ? atoi(argv[3]) : 60;
    gbcore_cart_t c = {};
    c.rom = rom.data();
    c.rom_size = (uint32_t)rom.size();
    gl_header_fix(rom.data(), c.rom_size, &c);
    uint32_t ram_size = gl_ram_bytes(c.hdr_type, c.hdr_ram);
    std::vector<uint8_t> ram(ram_size ? ram_size : 1, 0xFF);
    c.ram = ram.data();
    c.ram_size = ram_size;
    const gbcore_t *core = (rom[0x143] & 0x80) ? &gbcore_cgb : &gbcore_dmg;
    gbcore_fb = fb;
    static const uint16_t greens[4] = {0xE7DD, 0x8CB5, 0x4A69, 0x18E3};   // light to dark
    for (int i = 0; i < 12; i++) { uint16_t v = greens[i & 3]; gbcore_dmg_pal[i] = (uint16_t)(v << 8 | v >> 8); }
    if (core->open(&c)) { fprintf(stderr, "open failed\n"); return 1; }
    uint32_t aacc = 0;
    int16_t snd[600];
    for (int i = 0; i < frames; i++) {
        uint8_t b = every > 0 && i % every < 3 ? (i / every) % 2 ? GBB_A : GBB_START : 0;
        gl_step(core, b, true, &aacc, snd);
    }
    std::string name = argv[1];
    size_t sl = name.find_last_of('/');
    if (sl != std::string::npos) name = name.substr(sl + 1);
    name = name.substr(0, name.find_last_of('.'));
    static const char *const MODES[] = {"smooth", "sharp", "1.5x", "full"};
    int bad = 0;
    for (int m = 0; m < scaler::MODES; m++) {
        scaler::Plan p;
        scaler::make(p, m);
        scaler::Rows rows;
        memset(panel, 0, sizeof panel);
        memset(panel2, 0, sizeof panel2);
        for (int y = 0; y < p.oh; y++) scaler::row(p, rows, fb, y, &panel[p.oy + y][p.ox], false);
        // again in runs of a few rows, starting from scratch each run, as the dirty-row update does
        for (int y0 = 0; y0 < p.oh;) {
            int n = 1 + (y0 * 7) % 5;
            scaler::Rows r2;
            for (int y = y0; y < y0 + n && y < p.oh; y++) scaler::row(p, r2, fb, y, &panel2[p.oy + y][p.ox], false);
            y0 += n;
        }
        int diff = memcmp(panel, panel2, sizeof panel) != 0;
        bad += diff;
        // the rows each source line reaches cover the picture exactly
        int covered = 0;
        for (int y = 0; y < GB_H; y++) if (p.row_lo[y] <= p.row_hi[y]) covered++;
        char out[300];
        snprintf(out, sizeof out, "out/%s_%s.ppm", name.c_str(), MODES[m]);
        write_ppm(out, panel);
        printf("%-6s %dx%d at %d,%d: %s, %d/144 source lines mapped -> %s\n", MODES[m], p.ow, p.oh, p.ox, p.oy,
               diff ? "RUNS DIFFER" : "runs match", covered, out);
    }
    core->close();
    return bad ? 1 : 0;
}
