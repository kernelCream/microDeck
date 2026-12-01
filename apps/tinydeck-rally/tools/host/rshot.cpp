// Render CYD frames on the PC: the robot drives a stage; at the given times, the frame is written.
//   rshot stage t1 [t2 ...] [-cam N]     -> /tmp/claude-1000/rally/shot_<stage>_<t>.ppm
#include "stage_impl.h"
#include "car.h"
#include "bot.h"
#include "render.h"
#include "camera.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <chrono>

static uint16_t frame[RW * RH];

static CarView view_of(const Car &c)
{
    CarView v;
    v.pos = P3(c.pos.x, c.pos.y, c.pos.z);
    v.r = P3(c.rot.r.x, c.rot.r.y, c.rot.r.z);
    v.u = P3(c.rot.u.x, c.rot.u.y, c.rot.u.z);
    v.f = P3(c.rot.f.x, c.rot.f.y, c.rot.f.z);
    for (int i = 0; i < 4; i++) {
        v.comp[i] = c.w[i].comp;
        v.steer[i] = c.w[i].steer;
        v.spin[i] = c.w[i].spin;
        v.skid[i] = (uint8_t)(fminf(1, c.w[i].skid) * 255);
        v.surf[i] = c.w[i].surf;
    }
    v.brake = false;
    v.reverse = c.gear < 0;
    v.damage = c.damage;
    return v;
}

static void save(const char *path)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", RW, RH);
    for (int i = 0; i < RW * RH; i++) {
        uint16_t c = (uint16_t)((frame[i] >> 8) | (frame[i] << 8));
        uint8_t px[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    stage_noise_init();
    int si = atoi(argv[1]);
    int cam_mode = CAM_CHASE;
    std::vector<float> times;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "-cam")) { cam_mode = atoi(argv[++i]); continue; }
        times.push_back(atof(argv[i]));
    }
    g_stage.build(si);
    render_init();
    if (!render_memory_ok()) { printf("render memory\n"); return 1; }
    render_stage_changed();
    Stage &st = g_stage;
    Car car;
    RoadPt p = st.at(st.start_s - 6);
    car.place(p.x, p.z, st.heading_at(st.start_s - 6));
    Input in;
    Bot bot;
    float t = 0, dt = 0.002f, s = st.start_s - 6;
    CamState cs;
    size_t next = 0;
    float last_frame = -1;
    double tot_ms = 0;
    int nf = 0;
    while (next < times.size() && t < 900) {
        RoadHit r;
        if (st.road(car.pos.x, car.pos.z, &r) && fabsf(r.s - s) < 30) s = r.s;
        bot.drive(car, in, s, dt);
        car.step(dt, in);
        t += dt;
        // the CYD's view, at 30 frames a second (so the camera and the dust move as they would)
        if (t - last_frame >= 1 / 30.0f && t > times[next] - 3) {
            float fdt = last_frame < 0 ? 0 : t - last_frame;
            last_frame = t;
            CarView cv = view_of(car);
            cv.brake = in.brake > 0.1f;
            Camera cam = make_camera(cv, cam_mode, cs, fdt, 0);
            auto t0 = std::chrono::steady_clock::now();
            render_begin(cam, &cv, nullptr, fdt);
            for (int by = 0; by < RH; by += BANDH) render_band(frame + by * RW, by, 0, RW);
            tot_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            nf++;
            if (t >= times[next]) {
                char path[128];
                snprintf(path, sizeof path, "/tmp/claude-1000/rally/shot_%d_%g.ppm", si, times[next]);
                save(path);
                int tris, trees, parts;
                render_stats(&tris, &trees, &parts);
                printf("%s  s %.0f  %.0f km/h  car tris %d  sprites %d  dust %d  (PC %.2f ms/frame; caches %u transform %u objects %u dust %u us)\n", path, s, len(car.vel) * 3.6f, tris, trees, parts,
                       tot_ms / nf, g_rus[0], g_rus[1], g_rus[2], g_rus[3]);
                next++;
            }
        }
    }
}
