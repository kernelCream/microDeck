// CURBSIDE: the cars, seen from above, painted into a small texture when a level loads (body shaded
// as a curved shell, glass with its reflections, roof, lights, mirrors, seams), in any colour. The CYD
// bakes the parked ones into the lot and keeps the player's to draw every frame at any angle.
#pragma once
#include "level.h"

namespace cb {

struct Tex {
    int w = 0, h = 0;            // texels: w along the car (rear to front), h across (left to right)
    float tpm = 24;              // texels a metre
    float ox = 0, oy = 0;        // the body's middle, in texels
    uint16_t *c = nullptr;       // native RGB565
    uint8_t *a = nullptr;        // alpha 0..255
    // the texel under a body point (x forward, y right, metres); false outside
    inline bool at(float x, float y, uint16_t &col, int &alpha) const
    {
        int i = (int)(x * tpm + ox), j = (int)(y * tpm + oy);
        if ((unsigned)i >= (unsigned)w || (unsigned)j >= (unsigned)h) return false;
        int k = j * w + i;
        alpha = a[k];
        col = c[k];
        return alpha != 0;
    }
};

void car_tex_size(uint8_t model, float tpm, int &w, int &h);
// paints model in paint into t (t.c and t.a must hold w * h)
void make_car(Tex &t, uint8_t model, uint32_t paint, float tpm);

}  // namespace cb
