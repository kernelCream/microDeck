// What the motion sensor says about how the deck lies. Lying flat: how much higher one side is than the other, both ways.
// Standing on an edge, whichever it is: how far that edge is from level.
//
// The sensor's axes, on the deck as you look at it: x to the left, y towards you, z up out of the screens. At rest it
// reads 1 g straight up.
#pragma once
#include <math.h>
#include <stdint.h>

struct Level {
    // ---- the reading, degrees
    bool have = false, edge = false;
    float x = 0, y = 0;        // flat: the right side is higher, the far side is higher (less: the other one)
    float e = 0;               // on edge: its right end is higher
    int quarter = 0;           // on edge: which way is up on the screen, in quarter turns clockwise from its top

    // One reading: a in g, at in ms. Steady when it lies still, quick when it's moved.
    void feed(const float a[3], uint32_t at)
    {
        const float n = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (!(n > 0.3f && n < 3)) return;   // falling, or knocked
        if (!have || at - at_ > 500) for (int i = 0; i < 3; i++) a_[i] = a[i];
        else {
            const float dt = (float)(at - at_) * 0.001f;
            const float far = fabsf(a[0] - a_[0]) + fabsf(a[1] - a_[1]) + fabsf(a[2] - a_[2]);
            const float k = 1 - expf(-dt * fminf(25, 5 + far * 150));
            for (int i = 0; i < 3; i++) a_[i] += (a[i] - a_[i]) * k;
        }
        at_ = at, have = true;
        work_out();
    }

private:
    float a_[3] = {0, 0, 1};
    uint32_t at_ = 0;
    static float clamp1(float v) { return v < -1 ? -1 : v > 1 ? 1 : v; }
    void work_out()
    {
        constexpr float DEG = 57.29578f;
        const float n = sqrtf(a_[0] * a_[0] + a_[1] * a_[1] + a_[2] * a_[2]);
        if (n < 0.1f) return;
        const float right = -a_[0] / n, far = -a_[1] / n, up = fabsf(a_[2]) / n;   // straight up, as the screens see it
        const bool was = edge;
        edge = up < (edge ? 0.62f : 0.55f);   // (and back again a little later, so it doesn't flicker between the two)
        x = asinf(clamp1(right)) * DEG, y = asinf(clamp1(far)) * DEG;
        if (!edge) return;
        const float t = atan2f(right, far) * DEG;   // up, clockwise from the top of the screen
        float d = t - (float)quarter * 90;
        d -= 360 * floorf((d + 180) / 360);
        if (!was || fabsf(d) > 50) quarter = ((int)floorf(t / 90 + 0.5f) + 4) % 4;
        d = t - (float)quarter * 90;
        e = d - 360 * floorf((d + 180) / 360);
    }
};

// A number of degrees as it's shown: tenths, that don't flicker between two of them.
struct Shown {
    float v = 0;
    float operator()(float now) { if (fabsf(now - v) > 0.07f) v = floorf(now * 10 + 0.5f) / 10; return v; }
};
