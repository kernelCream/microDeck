#include "phys.h"
#include <stdio.h>
static const char *EVN[] = {"hit", "gem", "fall", "goal", "portal", "bump", "switch", "goal-open"};
static void ev(int k, int b, float x, float y, int s) { printf("    event %-9s board %d at %.0f,%.0f (%d)\n", EVN[k], b, x, y, s); }
int main()
{
    static World w;
    Phys p;
    p.event = ev;
    w.load(0);
    p.reset(&w);
    printf("First Roll: start %.0f,%.0f; tilt right 0.3 g for 1.5 s\n", p.x, p.y);
    for (int i = 0; i < 90; i++) { p.step(1 / 60.0f, 0.3f, 0); if (i % 15 == 14) printf("  t %.2f  x %.1f y %.1f  v %.0f,%.0f\n", p.t, p.x, p.y, p.vx, p.vy); }
    printf("now down 0.3 g for 1 s\n");
    for (int i = 0; i < 60; i++) p.step(1 / 60.0f, 0, 0.3f);
    printf("  x %.1f y %.1f  gems %x\n", p.x, p.y, p.gems);
    // a hole
    w.load(1);
    p.reset(&w);
    p.x = 4 * 16 + 8; p.y = 3 * 16 + 8;   // next to the column of holes at x=5
    printf("Mind the Gap: beside a hole, tilt toward it\n");
    for (int i = 0; i < 120 && p.st == P_ROLL; i++) p.step(1 / 60.0f, 0.15f, 0);
    printf("  state %d (1 = falling)\n", p.st);
    for (int i = 0; i < 60; i++) p.step(1 / 60.0f, 0, 0);
    printf("  after the fall: board %d at %.0f,%.0f, falls %d, clock %.1f\n", p.board, p.x, p.y, p.falls, p.t);
    // the portal
    w.load(0);
    p.reset(&w);
    p.x = 17 * 16 + 8; p.y = 12 * 16 + 8;
    printf("First Roll: next to the portal, tilt right\n");
    for (int i = 0; i < 90; i++) p.step(1 / 60.0f, 0.2f, 0);
    printf("  board %d at %.0f,%.0f\n", p.board, p.x, p.y);
    // the quaternion stays unit
    printf("q = %.3f %.3f %.3f %.3f\n", p.q[0], p.q[1], p.q[2], p.q[3]);
}
