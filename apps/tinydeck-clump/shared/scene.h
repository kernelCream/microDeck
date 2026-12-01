// The CYD's side of the game: what it has heard from the Cardputer (the clump, the camera, every
// object that moved) and how that becomes a picture: the 3D frame and the words over it.
#pragma once
#include "world.h"
#include "clump.h"
#include "gfx.h"

#define MAXPOSE 400
#define MAXFX 120

struct Pose { V3 p; float k; int16_t q[4]; float born; };   // ATT: p a direction, k the distance from the surface
struct Fx { V3 p, v; float life, max; uint32_t col; uint8_t size, kind; };

struct Scene {
    World W;
    uint8_t st[MAXOBJ];
    int16_t pi[MAXOBJ];
    Pose pose[MAXPOSE];
    int16_t freel[MAXPOSE];
    int nfree;
    ClState s;
    bool have = false;
    int level = -1, run = -1;
    uint8_t ev_seen = 0;
    float t = 0;          // this side's clock (animation)
    float walk_phase = 0;
    Fx fx[MAXFX];
    int nfx = 0;
    char pop[40];
    float pop_t = 0;
    bool pop_new = false;
    float goal_t = 0, grow_t = 0, grow_v = 0, crash_t = 0, time_t = 0;
    int fps = 0;
    float detail = 1;     // 0.45..1: the CYD turns it down when frames take too long
    uint32_t rng = 12345;

    void init();
    void load(int level);
    void apply(const uint8_t *payload, int len);    // a CL_STATE frame
    void step(float dt);
    void build();                                   // the 3D frame (gfx::begin ... end)
    void overlay(uint16_t *col, int y0, int y1);    // words over a band (big-endian)
  private:
    float fr() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 8) * (1.0f / 16777216.0f); }
    void event(const ClEvent &e);
    void burst(const V3 &p, int n, uint32_t col, float speed, int kind);
    void draw_obj(int type, const V3 &c, const M3 &rot, const Camera &cam, float scale, uint16_t tint);
    void draw_clump(const Camera &cam, const V3 &p, const Q4 &q, float R, bool items);
    void draw_pusher(const Camera &cam, const V3 &p, float R, float heading, float speed);
    void draw_walls(const Camera &cam);
    void paint_core(const V3 &dir, uint32_t rgb);
};

void gfx_set_world(const World *w);
