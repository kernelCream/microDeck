// PC harness: the real game and renderer, driven by a script of key presses. Writes frames of both
// screens as the TinyDeck shows them (the CYD above, the Cardputer below) to out/NNNN.ppm.
//
//   play LEVEL SCRIPT [every]      script lines: "<frames> <keys>"  keys: l r u d j s (held), !j !s !p (pressed
//                                   on the first frame), t<x>,<y> (touch at CYD logical pixels), T<x>,<y> (a second
//                                   finger's tap there, on the first frame: the CYD-S3), # comment
//   every N: write every Nth frame (default: only frames listed with "shot")
#include "game.h"
#include "render.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

static uint16_t fbL[160 * 120], fbS[120 * 68];
static Render rL, rS;
static Level cydLevel;   // the CYD keeps its own copy, changed only by what the snapshots say

static void write_frame(const char *path)
{
    const int W = 340, H = 240 + 16 + 136;
    std::vector<uint8_t> img(W * H * 3, 24);
    static uint16_t top[320 * 240], bot[240 * 136];
    render_scale(rL, top, 0, 240, 320, false);
    render_scale(rS, bot, 0, 136, 240, false);
    auto put = [&](int x, int y, uint16_t c) {
        uint8_t *p = &img[(y * W + x) * 3];
        p[0] = (uint8_t)((c >> 11) * 255 / 31); p[1] = (uint8_t)(((c >> 5) & 63) * 255 / 63); p[2] = (uint8_t)((c & 31) * 255 / 31);
    };
    for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) put(10 + x, y, top[y * 320 + x]);
    for (int y = 0; y < 135; y++) for (int x = 0; x < 240; x++) put(30 + x, 256 + y, bot[y * 240 + x]);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    fwrite(img.data(), 1, img.size(), f);
    fclose(f);
}

static const char *SFXN[] = {"jump", "land", "step", "shootL", "shootS", "hit", "ricochet", "killL", "killS", "phaseIn", "phaseOut",
                             "phaseFail", "hurt", "die", "soul", "heart", "check", "gate", "lever", "crate", "splash", "burn",
                             "crumble", "spit", "boom", "stomp", "swing", "hollow", "lurk", "exit", "menu", "select", "grab", "wisp"};
static bool verbose_sfx = false;
static int sfx_count[64];
static void sfx(int id, float, float)
{
    sfx_count[id]++;
    if (verbose_sfx && id != game::SFX_STEP) printf("  sfx %s\n", SFXN[id]);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: play LEVEL SCRIPT [every]\n"); return 1; }
    int level = atoi(argv[1]);
    int every = argc > 3 ? atoi(argv[3]) : 0;
    verbose_sfx = getenv("SFX") != nullptr;
    game::on_sfx = sfx;
    if (!game::load(level)) { fprintf(stderr, "no level %d\n", level); return 1; }
    cydLevel.load(level);
    render_init(rL, 160, 120, W_LIGHT, fbL);
    render_init(rS, 120, 68, W_SHADOW, fbS);
    render_level(rL, &cydLevel);
    render_level(rS, &game::lv);
    FILE *sf = fopen(argv[2], "r");
    if (!sf) { perror(argv[2]); return 1; }
    char line[256];
    int frame = 0, shots = 0, mode = -1, sel = 0;
    bool prev_touch = false;   // a finger held from the line before is still the same touch
    um_state_t s;
    static uint8_t wire[2048];
    if (system("mkdir -p out")) {}
    FILE *wf = getenv("WIRE") ? fopen(getenv("WIRE"), "wb") : nullptr;   // the frames the Cardputer would send
    while (fgets(line, sizeof line, sf)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        int n = 0;
        char keys[200] = "";
        if (strncmp(line, "mode ", 5) == 0) { sscanf(line + 5, "%d %d", &mode, &sel); continue; }
        if (strncmp(line, "tp ", 3) == 0) {   // tp <tile x> <tile y> <world 0/1>: stand on that tile
            int tx, ty, w;
            sscanf(line + 3, "%d %d %d", &tx, &ty, &w);
            game::debug_tp(tx * 8 + 4, (ty + 1) * 8, w);
            continue;
        }
        if (strncmp(line, "pos", 3) == 0) {
            printf("  f%d: player %.1f,%.1f %s hp %d souls %d deaths %d %s\n", frame, s.px / 16.0, s.py / 16.0, s.world ? "SHADOW" : "light", s.hp,
                   s.souls, s.deaths, game::cleared ? "CLEARED" : "");
            if (getenv("DUMP")) {
                printf("     camera %.1f,%.1f\n", s.camx / 16.0, s.camy / 16.0);
                for (int i = 0; i < s.nent; i++) printf("     ent %d at %d,%d flags %x\n", s.ent[i].type, s.ent[i].x, s.ent[i].y, s.ent[i].flags);
                printf("     tile changes so far: %d\n", s.chg_total);
                for (int i = 0; i < s.nbeam; i++) printf("     beam %d,%d -> %d,%d\n", s.beam[i].x0, s.beam[i].y0, s.beam[i].x1, s.beam[i].y1);
            }
            continue;
        }
        if (strncmp(line, "shot", 4) == 0) {
            char p[64];
            snprintf(p, sizeof p, "out/%04d.ppm", shots++);
            write_frame(p);
            printf("shot %s at frame %d: player %.0f,%.0f world %s hp %d souls %d deaths %d\n", p, frame, s.px / 16.0, s.py / 16.0,
                   s.world ? "SHADOW" : "light", s.hp, s.souls, s.deaths);
            continue;
        }
        sscanf(line, "%d %199[^\n]", &n, keys);
        game::Input in = {};
        int tx = -1, ty = -1, t2x = -1, t2y = -1;
        for (char *k = keys; *k; k++) {
            if (*k == '!') {
                k++;
                if (*k == 'j') in.jump_pressed = true;
                if (*k == 's') in.shoot_pressed = true;
                if (*k == 'p') in.phase_pressed = true;
                continue;
            }
            if (*k == 't') { sscanf(k + 1, "%d,%d", &tx, &ty); while (k[1] && k[1] != ' ') k++; continue; }
            if (*k == 'T') { sscanf(k + 1, "%d,%d", &t2x, &t2y); while (k[1] && k[1] != ' ') k++; continue; }
            if (*k == 'l') in.left = true;
            if (*k == 'r') in.right = true;
            if (*k == 'u') in.up = true;
            if (*k == 'd') in.down = true;
            if (*k == 'j') in.jump = true;
            if (*k == 's') in.shoot = true;
        }
        if (in.jump_pressed) in.jump = true;
        for (int f = 0; f < n; f++) {
            game::Input fi = in;
            if (f > 0) { fi.jump_pressed = fi.shoot_pressed = fi.phase_pressed = false; }
            if (tx >= 0) { fi.touch = true; fi.touch_pressed = f == 0 && !prev_touch; fi.tx = tx; fi.ty = ty; }
            if (t2x >= 0 && f == 0) { fi.tap2 = true; fi.t2x = t2x; fi.t2y = t2y; }
            prev_touch = tx >= 0;
            game::step(fi, 1 / 60.0f);
            game::snapshot(s, mode >= 0 ? mode : game::cleared ? M_CLEAR : M_PLAY);
            s.sel = (uint8_t)sel; s.unlocked = 2;
            // through the wire format, as the CYD gets it
            int len = um_pack(&s, wire);
            um_state_t c;
            if (!um_unpack(&c, wire, len)) { fprintf(stderr, "unpack failed\n"); return 1; }
            if (wf) { static uint8_t fr[2100]; int fl = um_frame(fr, UM_STATE, wire, len); fwrite(fr, 1, fl, wf); }
            render_frame(rL, c, 1 / 60.0f, &cydLevel);
            render_frame(rS, s, 1 / 60.0f, nullptr);
            frame++;
            if (every && frame % every == 0) {
                char p[64];
                snprintf(p, sizeof p, "out/%04d.ppm", shots++);
                write_frame(p);
            }
        }
    }
    printf("light shots %d, grabs %d\n", sfx_count[game::SFX_SHOOT_L], sfx_count[game::SFX_GRAB]);
    printf("frames %d, final: player %.0f,%.0f world %s hp %d souls %d/%d deaths %d cleared %d time %.1f\n", frame, s.px / 16.0, s.py / 16.0,
           s.world ? "SHADOW" : "light", s.hp, s.souls, game::total_souls(), s.deaths, game::cleared, game::level_time);
    return 0;
}
