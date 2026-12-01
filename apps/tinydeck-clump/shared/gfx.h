// The CYD's 3D: low-poly meshes made from the catalogue's parts, flat-shaded with a warm sun and a
// sky-coloured fog, z-buffered, drawn a band of rows at a time (two cores take alternate bands).
// The ground is cast row by row (tiles, mown lawn, paving, an island in the sea) with flat decals on it.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "vmath.h"
#include "world.h"

#define SCR_W 320
#define SCR_H 240
#define MAXTRI 1800
#define MAXSPARK 96
#define MAXSHADOW 16

// a mesh: int16 vertices (times k: metres from the box's centre), triangles with a normal and a colour
struct MV { int16_t x, y, z; };
struct MT { uint8_t a, b, c; int8_t n[3]; uint16_t col; };
struct MRun { uint16_t t0, n; uint8_t mat; };       // triangles [t0, t0+n) are made of material mat
struct Mesh { const MV *v; const MT *t; uint16_t nv, nt; float k; const MRun *mr; uint8_t nmr; };
// made on the PC by tools/host/mkmesh into meshes.cpp (flash): every kind, near and far, and the pusher
enum { MX_BODY = N_TYPES, MX_HEAD, MX_FOOT, MX_COUNT };
extern const Mesh MESH_HI[MX_COUNT], MESH_LO[MX_COUNT];
// the clump's core lives in RAM: what it rolls in leaves its colour on it
struct CoreMesh {
    MV v[96];
    MT t[160];
    uint16_t orig[160];
    Mesh m;
    void build(uint32_t ca, uint32_t cb);
    void reset();
};
extern CoreMesh CORE;

struct Camera {
    V3 eye, f, r, u;     // position and basis (forward, right, up)
    float F;             // focal length in pixels
    float nearz, farz, fog0, fog1;
    void look(const V3 &eye, const V3 &at);
    // to the screen: false if behind the near plane
    bool project(const V3 &p, float &sx, float &sy, float &z) const;
    V3 to_view(const V3 &p) const { V3 d = p - eye; return V3(dot(d, r), dot(d, u), dot(d, f)); }
};

struct Spark { float x, y; uint32_t z; uint16_t col; uint8_t size; };

namespace gfx {
bool init();
// a frame: start, add things, finish; then draw it band by band
void begin(const Camera &cam, const LevelDef &L, float t);
void mesh(const Mesh &m, const M3 &rot, const V3 &pos, float scale = 1, int fog_override = -1, uint16_t tint = 0);
void quad(const V3 &a, const V3 &b, const V3 &c, const V3 &d, uint32_t rgb, bool two_sided = false, int mat = 0);
void textures(bool on);          // the patterns (off when frames run slow)
void shadow(float x, float z, float r, int dark);          // on the floor; dark 0..255
void disc(const V3 &c, const V3 &n, float r, uint32_t rgb);  // a flat disc facing n (a shadow on a table)
void spark(const V3 &p, uint32_t rgb, int size);
void dot(const V3 &p, uint32_t rgb, float world_r);        // something too small for triangles
void end();
// rows [y0, y1) into col (big-endian RGB565, SCR_W wide) using z (scratch, same size)
void band(uint16_t *col, uint32_t *z, int y0, int y1);
int tris();          // last frame's triangle count
int dropped();       // ... and how many didn't fit
void *scratch(size_t *n);   // the triangle buffer, lent out between frames (a level being built)
void abandon();      // forget this frame's triangles (the buffer was lent out)
int capacity(int what);   // 0 triangles, 1 patterned triangles, 2 sparks: how many fit
uint16_t rgb565(uint32_t rgb);
uint16_t fogged(uint32_t rgb, float dist);                // native 565 with the fog applied
}
