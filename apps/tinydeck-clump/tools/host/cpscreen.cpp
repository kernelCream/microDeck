// PC check of the Cardputer's screen: main.cpp itself, with the ESP-IDF stubbed out.
//   cpscreen out_prefix
#include "../../cardputer/main/main.cpp"
namespace hw { void init() {} }
namespace lcd { void init() {} void brightness(int) {} void push(const uint16_t *, int, int) {} }
namespace sound {
void start() {} void volume(int) {} void music_level(int) {} void music(int) {}
void roll(float, float, bool) {} void pick(float, bool) {} void bump(float) {} void crash(int) {}
void charge(float) {} void dash() {} void goal() {} void grow() {} void tick(bool) {}
void hurry() {} void time_up() {} void fanfare(int) {} void click() {} void nope() {}
}
namespace kbd {
bool init() { return true; }
void poll() {}
uint64_t held() { return 0; }
bool next_event(Event *, int) { return false; }
}
#include "botai.h"
static void dump_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", LW, LH);
    for (int i = 0; i < LW * LH; i++) { uint16_t c = (uint16_t)(s_fb[i] << 8 | s_fb[i] >> 8); uint8_t p[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)}; fwrite(p, 1, 3, f); }
    fclose(f);
}
int main(int argc, char **argv)
{
    const char *pre = argc > 1 ? argv[1] : "cp";
    char path[256];
    s_fb = (uint16_t *)malloc(LW * LH * 2);
    save_load();
    SAVE.stars[0] = 2; SAVE.best[0] = 0.52f; SAVE.stars[1] = 1; SAVE.best[1] = 2.7f;
    for (int t = 0; t < 40; t++) SAVE.album[t * 3 % N_TYPES] = (uint16_t)(t + 1);
    s_cyd_heard = 0;
    W.build(0);
    S.on_event = on_event;
    S.load(&W, 0);
    int screens[] = {SC_TITLE, SC_SELECT, SC_ALBUM, SC_HELP, SC_SETTINGS, SC_PLAY, SC_PAUSE, SC_RESULT};
    for (int k = 0; k < 8; k++) {
        s_scr = (uint8_t)screens[k];
        if (s_scr == SC_SELECT) s_sel = 1;
        if (s_scr == SC_ALBUM) s_album = 6;
        if (s_scr == SC_PLAY) {
            start_level(0);
            s_scr = SC_PLAY;
            static Bot bot;
            bot.reset(S, 3);
            for (int i = 0; i < 240 * 70; i++) { bot.drive(S, 1 / 240.0f); S.step(1 / 240.0f); }
            S.left = 131; s_last_t = 2; s_last_new = true;
        }
        if (s_scr == SC_RESULT) { s_result_stars = 2; s_end_t = 2; s_new_kinds = 7; s_new_best = true; }
        draw_screen(1.3f);
        snprintf(path, sizeof path, "%s_%d.ppm", pre, k);
        dump_ppm(path);
    }
}
