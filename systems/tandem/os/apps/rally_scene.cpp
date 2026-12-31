// Rally's picture (rally/scene.h).
#include "rally/scene.h"
#include "rally/render.h"
#include "os.h"
#include "port.h"
#include <atomic>
#include <condition_variable>
#include <math.h>
#include <mutex>

namespace rally {

// The pieces of a picture are taken by whichever of the two threads is free. A helper that was killed is simply missed.
struct Scene::Pool {
    std::mutex mx;
    std::condition_variable go, done;
    uint32_t round = 0;
    int busy = 0;                    // helpers at it
    bool quit = false, up = false;
    std::atomic<int> next{0};
    int count = 0;
    bool bands = false;              // pieces are bands, or the four parts of the preparations
    Color *out = nullptr;
    int stride = 0;
    void take(int who)
    {
        for (int i; (i = next.fetch_add(1)) < count;) if (bands) render_band(i, who, out, stride); else render_part(i);
    }
    void all(int n, bool b)
    {
        { std::lock_guard<std::mutex> lk(mx); count = n, bands = b, next = 0, round++; if (up) busy = 1; }
        go.notify_one();
        take(0);
        std::unique_lock<std::mutex> lk(mx);
        done.wait(lk, [&] { return !busy; });
    }
    int help()
    {
        std::unique_lock<std::mutex> lk(mx);
        up = true;
        for (uint32_t seen = round; !quit;) {
            go.wait_for(lk, std::chrono::milliseconds(200), [&] { return quit || round != seen; });
            if (round != seen) {
                seen = round;
                lk.unlock(), take(1), lk.lock();
                busy = 0;
                done.notify_all();
            } else if (os::fatal_pending()) break;
        }
        up = false;
        done.notify_all();
        return 0;
    }
};

bool Scene::open()
{
    if (!stage_open() || !render_open()) { render_close(), stage_close(); return false; }
    pool_ = std::make_shared<Pool>();
    auto p = pool_;
    os::spawn("rally-draw", "rally-draw", 14 * 1024, 0, [p] { return p->help(); });
    return true;
}
void Scene::close()
{
    if (!pool_) return;
    {
        std::unique_lock<std::mutex> lk(pool_->mx);
        pool_->quit = true;
        pool_->go.notify_all();
        pool_->done.wait_for(lk, std::chrono::seconds(2), [&] { return !pool_->up; });
    }
    pool_ = nullptr;
    render_close(), stage_close();
}

static P3 p3(const V3 &v) { return {v.x, v.y, v.z}; }

static CarView car_view(const Now &n, float dt)   // moved on by dt, to where it is by now
{
    const Car &c = n.car;
    CarView v;
    const P3 w = p3(c.angv), u0 = p3(c.rot.u), f0 = p3(c.rot.f);
    v.f = pnorm(f0 + pcross(w, f0) * dt);
    v.r = pnorm(pcross(u0 + pcross(w, u0) * dt, v.f));
    v.u = pcross(v.f, v.r);
    v.pos = p3(c.pos) + p3(c.vel) * dt;
    for (int i = 0; i < 4; i++) {
        const Wheel &q = c.w[i];
        v.comp[i] = q.comp, v.steer[i] = q.steer, v.spin[i] = q.spin + q.omega * dt;
        const float busy = fminf(1, (fabsf(c.speed) + fabsf(q.omega) * RL_WHEEL_R) / 4);   // a locked wheel that stands still raises nothing
        v.skid[i] = (uint8_t)(fminf(1, fmaxf(0, q.skid)) * busy * 255), v.surf[i] = q.contact ? q.surf : (uint8_t)SF_COUNT;
    }
    v.brake = n.phase == P_COUNTDOWN || n.phase == P_READY || n.braking, v.reverse = c.gear < 0, v.damage = c.damage, v.speed = fabsf(c.speed);
    return v;
}
static CarView ghost_view(const Pose &g)
{
    const float d = 0.0174533f, h = g.hdg * d, p = g.pitch * d, r = g.roll * d;
    CarView v;
    v.f = P3(sinf(h) * cosf(p), sinf(p), cosf(h) * cosf(p));
    const P3 r0 = pnorm(pcross(P3(0, 1, 0), v.f)), u0 = pcross(v.f, r0);
    v.r = r0 * cosf(r) - u0 * sinf(r), v.u = pcross(v.f, v.r), v.pos = {g.x, g.y, g.z};
    for (int i = 0; i < 4; i++) v.comp[i] = 0.07f, v.steer[i] = v.spin[i] = 0, v.skid[i] = 0, v.surf[i] = SF_COUNT;
    v.brake = v.reverse = false, v.damage = v.speed = 0;
    return v;
}

void Scene::draw(Gfx &g, Rect r, const Now &n, int cam, bool orbit, uint32_t now)
{
    if (!pool_ || n.phase < P_READY || r.empty()) return;
    const uint64_t t0 = port::micros();
    const float since = fminf((float)(t0 - n.at) * 1e-6f, 0.05f), dt = last_ms_ ? fminf((float)(now - last_ms_) / 1000, 0.2f) : 0.03f;
    last_ms_ = now;
    const CarView car = car_view(n, n.paused ? 0 : since);
    CarView ghost;
    if (n.ghost) ghost = ghost_view(n.ghost_at);
    if (cam != last_cam_ || orbit) cam_.init = false, last_cam_ = orbit ? -1 : cam;
    const float shake = n.paused ? 0 : fminf(1, n.car.hit) + (n.car.scrape > 0.1f ? 0.1f : 0);
    const Camera c = orbit ? orbit_camera(car, (float)(now % 1000000) / 1000) : make_camera(car, cam, cam_, n.paused ? 0.0001f : dt, shake);
    Pool &p = *pool_;
    render_livery((int)(livery >> 16 & 255) * 3 / 4, (int)(livery >> 8 & 255) * 3 / 4, (int)(livery & 255) * 3 / 4);
    p.out = g.px + r.y * g.stride + r.x, p.stride = g.stride;
    const int bands = render_setup(c, &car, n.ghost ? &ghost : nullptr, n.paused ? 0 : dt, r.w, r.h);
    if (!bands) return;
    p.all(4, false);
    render_finish();
    p.all(bands, true);
    const float took = (float)(port::micros() - t0) / 1000;
    ms = ms > 0 ? ms + (took - ms) * 0.1f : took;
}

void Chart::draw()
{
    const Stage &st = g_stage;
    const float size = fmaxf(st.maxx - st.minx, st.maxz - st.minz) * 1.1f + 40, cell = size / W;
    k = 1 / cell, x0 = (st.minx + st.maxx - size) / 2, z0 = (st.minz + st.maxz - size) / 2;
    // the land, lit on its slopes
    const float B[4][3] = {{46, 80, 44}, {150, 162, 182}, {158, 106, 62}, {62, 88, 58}};
    const float *b = B[st.theme & 3];
    float row[W + 1], above[W + 1];
    for (int x = 0; x <= W; x++) above[x] = st.natural(x0 + ((float)x + 0.5f) * cell, z0 + ((float)W + 0.5f) * cell);
    for (int y = 0; y < W; y++) {
        for (int x = 0; x <= W; x++) row[x] = st.natural(x0 + ((float)x + 0.5f) * cell, z0 + ((float)(W - 1 - y) + 0.5f) * cell);
        for (int x = 0; x < W; x++) {
            const float l = fmaxf(0.4f, fminf(1.35f, 0.75f - ((row[x + 1] - row[x]) * 0.6f + (above[x] - row[x]) * 0.5f) / cell * 0.9f + row[x] * 0.002f));
            auto c = [&](int i) { return (int)fminf(255, b[i] * l); };
            px[y * W + x] = rgb(c(0), c(1), c(2));
        }
        for (int x = 0; x <= W; x++) above[x] = row[x];
    }
    Gfx g(px, W, W);
    const Color road = hex(st.theme == TH_SNOW ? 0x2B3346 : 0xFFF6DC);
    for (int pass = 0; pass < 2; pass++) {
        float ax = 0, ay = 0;
        for (float s = st.start_s; s <= st.finish_s; s += 12) {
            const RoadPt p = st.at(s);
            float x, y;
            at(p.x, p.z, &x, &y);
            if (s > st.start_s) g.line(ax, ay, x, y, pass ? 1.6f : 3.4f, pass ? road : hex(st.theme == TH_SNOW ? 0xD8E0F0 : 0x1C2420));
            ax = x, ay = y;
        }
    }
    auto mark = [&](float s, uint32_t c) { const RoadPt p = st.at(s); float x, y; at(p.x, p.z, &x, &y); g.circle(x, y, 3.6f, 0xFFFF), g.circle(x, y, 2.5f, hex(c)); };
    mark(st.split_s[0], 0xFFB02E), mark(st.split_s[1], 0xFFB02E), mark(st.finish_s, 0xFF5A4F), mark(st.start_s, 0x3CCB5A);
}

}  // namespace rally
