// What Rally's window shows of the stage, drawn by two threads: the window's own and a helper on the other processor.
#pragma once
#include <memory>
#include "camera.h"
#include "gfx.h"
#include "race.h"

namespace rally {

struct Scene {
    bool open();                     // memory and the helper; false: not enough memory
    void close();                    // the helper is gone when it returns
    // A picture of the stage and the car into r, which has to lie inside g. orbit: a slow circle round the car instead of cam.
    void draw(Gfx &g, Rect r, const Now &n, int cam, bool orbit, uint32_t ms);
    uint32_t livery = 0x1A46BE;      // the car's stripes
    float ms = 0;                    // what a picture took lately
private:
    struct Pool;
    std::shared_ptr<Pool> pool_;
    CamState cam_;
    int last_cam_ = -1;
    uint32_t last_ms_ = 0;
};

// The stage from above, for Core 1's screen.
struct Chart {
    static constexpr int W = 92;
    Color px[W * W];
    float x0 = 0, z0 = 0, k = 1;
    void draw();                     // of g_stage
    void at(float x, float z, float *px, float *py) const { *px = (x - x0) * k, *py = (float)W - (z - z0) * k; }
};

}  // namespace rally
