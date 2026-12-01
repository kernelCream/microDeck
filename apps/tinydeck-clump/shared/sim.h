// The clump and everything it touches: a rigid body rolling on its core and on whatever sticks out
// of it, picking up what is small enough, bouncing off (and shedding things on) what isn't.
// Runs on the Cardputer (and on the PC for tests); the CYD only ever sees its results.
#pragma once
#include "world.h"
#include "clump.h"
#include "vmath.h"

#define MAXDYN 760
#define MAXSPIKE 20
#define ATT_CAP 140   // how many things can show on the surface at once
#define MAXLOOSE 40
#define SIM_GRID 64

struct Dyn {
    V3 p, v, w;          // ATT: p the direction (clump's frame), v.x the distance from the surface. LOOSE/REST: the world centre
    Q4 q;
    V3 tip;              // ATT: the far corner (clump frame)
    float out;           // ATT: how far that corner is from the centre
    float t;             // LOOSE: age (it can't be picked straight back up); REST: when it landed
    uint16_t obj;
    uint8_t calm;
};
struct Spike { V3 c; float r; };
struct Input { float fwd, side, turn; bool dash, quick; };

struct Sim {
    World *W = nullptr;
    // ---- every object
    uint8_t st[MAXOBJ];
    int16_t dy[MAXOBJ];
    Dyn pool[MAXDYN];
    int16_t freel[MAXDYN];
    int nfree;
    // ---- where the still things are, for finding what's near
    int16_t ghead[SIM_GRID * SIM_GRID], gnext[MAXOBJ];
    int16_t big[256];
    int nbig;
    float gcell;
    int16_t walkers[MAXPATH];
    int nwalk;
    V3 wpos[MAXPATH], wvel[MAXPATH];
    float wyaw[MAXPATH];
    // ---- the clump
    V3 p, v, w;
    Q4 q;
    float R, R0;
    float mass;          // the clump's mass (its volume, weighted by what it is made of)
    // the centre of mass is off-centre: sums of mass x position of what is stuck on (clump frame), kept
    // so they follow the surface as it grows: md (directions), mo_sum (offsets), mg (rolled in for good)
    V3 md, mo_sum, mg;
    Spike sp[MAXSPIKE];
    int nsp;
    float reach;
    bool grounded;
    int sup_obj;         // what the clump stands on (-1 the floor), where, and its slope
    float sup_y;
    V3 sup_n;
    int16_t att[MAXDYN];
    int natt;
    int16_t gone[MAXOBJ];
    int ngone;
    int16_t loose[MAXLOOSE];
    int nloose;
    int items;
    uint16_t kinds[N_TYPES];
    // ---- the player
    Input in;
    float yaw;
    float charge, dash_t, quick_t, knock_cd, bump_cd, stuck_t;
    float view, shake;
    V3 eye, at;
    // ---- the clock
    float t, left;
    bool goal_hit;
    float best_d;
    // ---- what happened
    void (*on_event)(const ClEvent &e, void *ctx) = nullptr;
    void *ctx = nullptr;
    ClEvent evq[4];
    uint8_t ev_seq;
    uint32_t rng;
    // ---- what the CYD still needs to hear
    uint16_t dirty[512];
    int dhead, dtail;
    int cursor;

    void load(World *world, int level);
    void step(float dt);
    float D() const { return 2 * R; }
    float top_speed() const { return 3.0f * D() + 0.04f; }
    bool pickable(int type) const;
    int stars() const;
    // the CYD's frame: ClState + records; returns its length
    int pack(uint8_t *out, int cap, uint8_t mode, uint8_t level, uint8_t run);
    // where an object is now (any state), for the map; false if it is gone or on the clump
    bool where(int i, V3 &pos) const;
    void attach(int i, const V3 &cp);   // stick object i on, touching at cp
    void respikes_pub() { bury(); respikes(); }
    void note(uint8_t kind, float k) { event(kind, -1, p, k); }   // an event from outside (the clock)

  private:
    float g_eff() const;
    float frand() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng >> 8) * (1.0f / 16777216.0f); }
    int dalloc();
    void dfree(int i);
    void grid_add(int i, float x, float z);
    void grid_del(int i);
    void mark(int i);
    void event(uint8_t kind, int id, const V3 &at, float k);
    void pose(int i, V3 &c, Q4 &qo) const;
    void knock(int count, const V3 &n);
    void release_on(int sup);
    int near_objs(const V3 &c, float r, int16_t *out, int max) const;
    void respikes();
    void bury();
    void bury_at(int k);
    V3 att_pos(const Dyn &d) const { return d.p * (R + d.v.x); }   // an item on the surface, now
    void step_loose(float dt);
    void camera(float dt);
};

// tuning (here so the bot and the game agree)
#define PICK_RATIO 0.55f     // something can be picked up if its size is under this much of the clump's diameter
#define GROW_K 6.0f          // how much a thing swells the clump, against its own volume
