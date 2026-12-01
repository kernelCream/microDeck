#include "phys.h"
#include "game.h"
#include "sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
namespace sound { extern int counts[S_COUNT]; }
using namespace phys;
int main(int argc, char **argv)
{
    int games = argc > 1 ? atoi(argv[1]) : 5;
    static Table T;
    game::init(&T);
    T.build(game::S.gap_mm, game::S.off_mm);
    srand(11);
    const float dt = 0.0005f;
    for (int g = 0; g < games; g++) {
        game::start_game();
        float t = 0, hold[2] = {0, 0};
        char lastdmd[64] = "";
        float pull_at = -1;
        while (t < 1800) {
            // the bot: plunge when a ball sits on the plunger, flip at balls near the flippers
            if (game::mode() == game::M_PLAY && T.ball_on_plunger() && !T.pulling && pull_at < 0) pull_at = t + 0.5f;
            if (pull_at > 0 && t > pull_at) { T.pulling = true; pull_at = -1; }
            if (T.pulling && T.pull > 0.55f + (rand() % 40) / 100.0f) T.release_plunger();
            for (int s = 0; s < 2; s++) {
                Flipper &f = T.fl[s];
                bool want = false;
                for (Ball &b : T.ball) {
                    if (b.mode != BM_FREE) continue;
                    float rx = b.x - f.px, ry = b.y - f.py;
                    float along = rx * cosf(f.rest) + ry * sinf(f.rest);
                    if (along > 10 && along < f.len + 8 && ry > -40 && ry < 45 && b.vy > -50 && (rand() % 1000) < 80) want = true;
                }
                if (want) hold[s] = 0.15f + (rand() % 100) / 1000.0f;
                hold[s] -= 2 * dt;
                T.flip(s, hold[s] > 0);
            }
            T.step(dt); T.step(dt);
            Event e;
            while (T.next_event(&e)) game::on_event(e);
            game::tick(2 * dt);
            t += 2 * dt;
            const pb_dmd_t &d = game::dmd();
            char cur[64];
            snprintf(cur, sizeof cur, "%s|%s", d.text, d.sub);
            if (strcmp(cur, lastdmd) && d.mode != DMD_SCORE) { printf("  %6.1fs  ball %d  %-28s %s\n", t, d.ball, d.text, d.sub); strcpy(lastdmd, cur); }
            if (game::mode() == game::M_ENTRY) { game::entry_done("BOT"); }
            if (game::mode() == game::M_ATTRACT) break;
        }
        printf("GAME %d: score %u in %.0f s\n", g, game::score(), t);
    }
    const char *N[] = {"FLIP_UP", "FLIP_DOWN", "HIT_RAIL", "HIT_RUBBER", "HIT_FLIP", "BALLHIT", "BUMPER", "SLING", "DROP", "DROP_RESET", "STANDUP", "HOLE_IN", "HOLE_OUT", "SPIN", "LANE", "LANES_DONE", "LAUNCH", "PULL", "DRAIN", "SAVE", "JACKPOT", "MULTIBALL", "EXTRA", "TILT", "WARN", "SKILL", "ORBIT", "BONUS_TICK", "LOCK", "MYSTERY", "START", "GAMEOVER", "CLICK", "SUPER"};
    for (int i = 0; i < sound::S_COUNT; i++) printf("%s %d  ", N[i], sound::counts[i]);
    printf("\n");
}
