#include "scene.h"
#include "ui.h"
#include "material.h"

// where the CYD has got to (for its crash report); nothing elsewhere
__attribute__((weak)) void scene_crumb(int) {}
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static const float PI = 3.14159265f;

void Scene::init()
{
    memset(st, S_HOME, sizeof st);
    memset(pi, -1, sizeof pi);
    nfree = 0;
    for (int i = MAXPOSE - 1; i >= 0; i--) freel[nfree++] = (int16_t)i;
    memset(&s, 0, sizeof s);
}
void Scene::load(int lv)
{
    if (W.idx != lv) {
        size_t n;
        void *mem = gfx::scratch(&n);
        world_scratch(mem, n);
        scene_crumb(60);
        W.build(lv);
        scene_crumb(61);
        world_scratch(nullptr, 0);
        gfx::abandon();   // whatever the frame being drawn had there is gone
    }
    scene_crumb(62);
    CORE.build(W.L->core_a, W.L->core_b);
    scene_crumb(63);
    gfx_set_world(&W);
    level = lv;
    memset(st, S_HOME, sizeof st);
    memset(pi, -1, sizeof pi);
    nfree = 0;
    for (int i = MAXPOSE - 1; i >= 0; i--) freel[nfree++] = (int16_t)i;
    nfx = 0;
    pop_t = goal_t = grow_t = crash_t = time_t = 0;
}

// ================================================================ what the Cardputer says
void Scene::apply(const uint8_t *p, int len)
{
    if (len < (int)sizeof(ClState)) return;
    scene_crumb(70);
    ClState ns;
    memcpy(&ns, p, sizeof ns);
    if (ns.level >= NLEVELS) return;
    bool fresh = ns.level != level || ns.run != run;
    if (fresh) {
        load(ns.level);
        run = ns.run;
        ev_seen = ns.ev[0].seq;   // what happened before we arrived doesn't need fireworks
    }
    s = ns;
    have = true;
    // events, oldest first
    for (int k = 3; k >= 0; k--) {
        const ClEvent &e = s.ev[k];
        if (!e.seq) continue;
        int8_t ahead = (int8_t)(e.seq - ev_seen);
        if (ahead > 0) { event(e); ev_seen = e.seq; }
    }
    int n = s.nrec;
    if ((int)sizeof(ClState) + n * (int)sizeof(ObjRec) > len) n = (len - (int)sizeof(ClState)) / (int)sizeof(ObjRec);
    for (int k = 0; k < n; k++) {
        ObjRec r;
        memcpy(&r, p + sizeof(ClState) + k * sizeof(ObjRec), sizeof r);
        if (r.id >= W.n) continue;
        int i = r.id;
        if (r.st == S_ATT || r.st == S_LOOSE || r.st == S_REST) {
            if (pi[i] < 0) { if (!nfree) continue; pi[i] = freel[--nfree]; pose[pi[i]].born = -10; }
            Pose &ps = pose[pi[i]];
            if (st[i] != S_ATT && r.st == S_ATT) ps.born = t;
            ps.p = V3(r.p[0], r.p[1], r.p[2]);
            ps.k = r.k;
            memcpy(ps.q, r.q, 8);
        } else if (pi[i] >= 0) {
            // rolled in for good: it leaves its colour on the core, where it went in
            if (r.st == S_GONE && st[i] == S_ATT) paint_core(pose[pi[i]].p, type_color(W.obj[i].type));
            freel[nfree++] = pi[i];
            pi[i] = -1;
        }
        st[i] = r.st;
    }
}

void Scene::burst(const V3 &p, int n, uint32_t col, float speed, int kind)
{
    for (int k = 0; k < n && nfx < MAXFX; k++) {
        Fx &f = fx[nfx++];
        float a = fr() * 2 * PI, e = fr() * 1.2f;
        f.p = p;
        f.v = V3(cosf(a) * cosf(e), sinf(e) + 0.3f, sinf(a) * cosf(e)) * (speed * (0.5f + fr()));
        f.max = f.life = 0.35f + fr() * 0.4f;
        f.col = col;
        f.size = (uint8_t)(kind == 1 ? 3 : 2);
        f.kind = (uint8_t)kind;
    }
}
void Scene::event(const ClEvent &e)
{
    V3 at(e.x, e.y, e.z);
    float v = s.view > 0 ? s.view : 0.1f;
    switch (e.kind) {
        case EV_PICK:
            if (e.id < W.n) {
                snprintf(pop, sizeof pop, "%s", TYPES[W.obj[e.id].type].name);
                pop_t = 1.6f;
                pop_new = false;
            }
            burst(at, 7, 0xFFF4B0, v * 0.9f, 0);
            break;
        case EV_NEWKIND: pop_new = true; burst(at, 10, 0xFF80C0, v * 1.2f, 0); break;
        case EV_CRASH: crash_t = 0.5f; burst(at, 16, 0xE8E0D0, v * 1.4f, 1); break;
        case EV_BUMP: burst(at, 4, 0xFFFFFF, v * 0.6f, 0); break;
        case EV_GOAL: goal_t = 2.6f; break;
        case EV_GROW: grow_t = 1.6f; grow_v = e.k; break;
        case EV_DASH: burst(V3(s.p[0], 0.02f, s.p[2]), 10, 0xF0E8D8, v * 0.8f, 1); break;
        case EV_TIME: time_t = 2.5f; break;
    }
}
void Scene::step(float dt)
{
    t += dt;
    walk_phase += dt * (s.speed / fmaxf(0.01f, W.L ? W.L->start_d : 0.1f)) * 2.2f + dt * 0.5f;
    float g = 9.8f * fmaxf(0.3f, sqrtf(fmaxf(s.view, 0.01f) / 0.3f));
    int k = 0;
    for (int i = 0; i < nfx; i++) {
        Fx f = fx[i];
        f.life -= dt;
        if (f.life <= 0) continue;
        f.p += f.v * dt;
        f.v.y -= g * dt * (f.kind == 1 ? 0.2f : 0.6f);
        f.v *= 1 - 2.5f * dt;
        fx[k++] = f;
    }
    nfx = k;
    if (pop_t > 0) pop_t -= dt;
    if (goal_t > 0) goal_t -= dt;
    if (grow_t > 0) grow_t -= dt;
    if (crash_t > 0) crash_t -= dt;
    if (time_t > 0) time_t -= dt;
}

void Scene::paint_core(const V3 &dir, uint32_t rgb)
{
    const Mesh &m = CORE.m;
    if (!m.nt) return;
    V3 d = norm(dir);
    int best[3] = {-1, -1, -1};
    float bd[3] = {-2, -2, -2};
    for (int i = 0; i < m.nt; i++) {
        const MT &t = m.t[i];
        V3 c = norm(V3(m.v[t.a].x + m.v[t.b].x + m.v[t.c].x, m.v[t.a].y + m.v[t.b].y + m.v[t.c].y, m.v[t.a].z + m.v[t.b].z + m.v[t.c].z));
        float k = dot(c, d);
        for (int j = 0; j < 3; j++)
            if (k > bd[j]) {
                for (int q = 2; q > j; q--) { bd[q] = bd[q - 1]; best[q] = best[q - 1]; }
                bd[j] = k; best[j] = i;
                break;
            }
    }
    // the nearest face takes the colour, the next two a share of it
    for (int j = 0; j < 3; j++) {
        if (best[j] < 0) continue;
        MT &t = CORE.t[best[j]];
        uint32_t old = (uint32_t)((t.col >> 11) << 19 | ((t.col >> 5) & 63) << 10 | (t.col & 31) << 3);
        int k = j == 0 ? 256 : 110;
        uint32_t r = ((old >> 16 & 255) * (256 - k) + (rgb >> 16 & 255) * k) >> 8, g = ((old >> 8 & 255) * (256 - k) + (rgb >> 8 & 255) * k) >> 8, b = ((old & 255) * (256 - k) + (rgb & 255) * k) >> 8;
        t.col = gfx::rgb565(r << 16 | g << 8 | b);
    }
}

// ================================================================ the picture
void Scene::draw_obj(int type, const V3 &c, const M3 &rot, const Camera &cam, float scale, uint16_t tint)
{
    float rad = type_radius(type) * scale;
    V3 d = c - cam.eye;
    float z = dot(d, cam.f);
    if (z < -rad || z - rad > cam.farz) return;
    float x = dot(d, cam.r), y = dot(d, cam.u);
    float zz = z > cam.nearz ? z : cam.nearz;
    float lim = rad * 1.2f;
    if (fabsf(x) - lim > zz * (SCR_W * 0.5f / cam.F) || fabsf(y) - lim > zz * (SCR_H * 0.5f / cam.F)) return;
    float pr = rad * cam.F / zz;
    if (pr < 0.5f) return;
    if (pr < 2.6f / detail) { gfx::dot(c, type_color(type), rad * 0.6f); return; }
    gfx::mesh(pr < 16 / detail ? MESH_LO[type] : MESH_HI[type], rot, c, scale, -1, tint);
}

void Scene::draw_clump(const Camera &cam, const V3 &p, const Q4 &q, float R, bool items)
{
    M3 m = qmat(q);
    gfx::mesh(CORE.m, m, p, R * 0.8f);
    if (!items) { gfx::shadow(p.x, p.z, R * 0.92f, 96); return; }
    if (s.sup_obj < W.n) {
        // standing on something: the shadow lies on it (a darker patch of its own colour)
        V3 n(s.sup_n[0] / 127.0f, s.sup_n[1] / 127.0f, s.sup_n[2] / 127.0f);
        n = norm(n);
        uint32_t c = type_color(W.obj[s.sup_obj].type);
        uint32_t d = ((((c >> 16) & 255) * 140 >> 8) << 16) | ((((c >> 8) & 255) * 140 >> 8) << 8) | ((c & 255) * 140 >> 8);
        gfx::disc(p - n * (R * 0.99f), n, R * 0.8f, d);
    } else gfx::shadow(p.x, p.z, R * 0.92f, 96);
    V3 tocam = norm(cam.eye - p);
    for (int i = 0; i < W.n; i++) {
        if (st[i] != S_ATT || pi[i] < 0) continue;
        const Pose &ps = pose[pi[i]];
        int type = W.obj[i].type;
        V3 dirw = qrot(q, ps.p * (R + ps.k));
        float l = len(dirw);
        float rad = type_radius(type);
        if (l > 1e-6f && dot(dirw * (1 / l), tocam) < -0.35f && l + rad < R * 1.4f) continue;   // round the back: hidden
        float age = t - ps.born, sc = 1;
        if (age >= 0 && age < 0.25f) sc = 1 + 0.5f * (1 - age / 0.25f);
        draw_obj(type, p + dirw, qmat(qmul(q, q_unpack(ps.q))), cam, sc, age >= 0 && age < 0.12f ? 120 : 0);
    }
}

void Scene::draw_pusher(const Camera &cam, const V3 &p, float R, float heading, float speed)
{
    float H = W.L->start_d * 0.6f;
    V3 f(sinf(heading), 0, cosf(heading));
    // it stands where the clump stands (the floor, a book, a ramp, the table)
    float gy = s.sup_obj < W.n ? s.sup_y : fmaxf(0, p.y - R);
    V3 base = V3(p.x, gy, p.z) - f * (R * 0.92f + H * 0.3f);
    M3 rot = qmat(qyaw(heading));
    float bob = fabsf(sinf(walk_phase * 2)) * H * 0.05f * fminf(1, speed / (R + 0.01f));
    float lean = fminf(0.35f, speed / (R * 4 + 0.01f));
    M3 rl = qmat(qmul(qyaw(heading), qaxis(V3(1, 0, 0), lean)));
    gfx::mesh(MESH_HI[MX_BODY], rl, base + V3(0, bob, 0), H);
    gfx::mesh(MESH_HI[MX_HEAD], rl, base + V3(0, bob, 0) + f * (H * lean * 0.5f), H);
    float sw = sinf(walk_phase * 2) * fminf(1, speed / (R + 0.01f) * 2);
    V3 side = V3(-f.z, 0, f.x);
    for (int k = 0; k < 2; k++) {
        float s2 = k ? sw : -sw;
        V3 fp = base + side * (k ? H * 0.2f : -H * 0.2f) + f * (s2 * H * 0.18f) + V3(0, fmaxf(0, -s2) * H * 0.06f, 0);
        gfx::mesh(MESH_HI[MX_FOOT], rot, fp, H * 0.16f);
    }
    gfx::shadow(base.x, base.z, H * 0.3f, 70);
}

void Scene::draw_walls(const Camera &cam)
{
    const LevelDef &L = *W.L;
    if (!L.wall_h) return;
    float h = L.half * 0.001f, top = L.wall_h * 0.001f;
    bool fence = L.floor == FL_LAWN;
    int seg = fence ? 40 : 12;
    for (int side = 0; side < 4; side++)
        for (int k = 0; k < seg; k++) {
            float a = -h + 2 * h * k / seg, b = -h + 2 * h * (k + 1) / seg;
            V3 p0, p1;
            switch (side) {   // corners going round so the face looks inward
                case 0: p0 = V3(a, 0, h); p1 = V3(b, 0, h); break;
                case 1: p0 = V3(h, 0, b); p1 = V3(h, 0, a); break;
                case 2: p0 = V3(b, 0, -h); p1 = V3(a, 0, -h); break;
                default: p0 = V3(-h, 0, a); p1 = V3(-h, 0, b); break;
            }
            V3 mid = (p0 + p1) * 0.5f;
            if (dot(mid - cam.eye, cam.f) < -h * 2.0f / seg) continue;
            if (len(mid - cam.eye) > cam.farz * 1.2f) continue;
            if (fence) {
                uint32_t c = (k & 1) ? L.wall_rgb : (L.wall_rgb & 0xFEFEFE) - 0x101008;
                gfx::quad(p1, p0, p0 + V3(0, top, 0), p1 + V3(0, top, 0), c);
            } else {
                float w = 0.9f;
                uint32_t low = 0x5EC4C0, hi_ = L.wall_rgb;
                // a skirting board, tiles up to the counter, a rail, then paint
                gfx::quad(p1, p0, p0 + V3(0, 0.1f, 0), p1 + V3(0, 0.1f, 0), 0xF4EEE0);
                gfx::quad(p1 + V3(0, 0.1f, 0), p0 + V3(0, 0.1f, 0), p0 + V3(0, w, 0), p1 + V3(0, w, 0), low, false, MT_TILE);
                gfx::quad(p1 + V3(0, w, 0), p0 + V3(0, w, 0), p0 + V3(0, w + 0.06f, 0), p1 + V3(0, w + 0.06f, 0), 0xF8F0E0);
                gfx::quad(p1 + V3(0, w + 0.06f, 0), p0 + V3(0, w + 0.06f, 0), p0 + V3(0, top, 0), p1 + V3(0, top, 0), hi_, false, MT_WALLPAPER);
            }
        }
}

void Scene::build()
{
    const LevelDef &L = *W.L;
    Camera cam;
    float view = s.view > 0 ? s.view : L.start_d;
    V3 bp(s.p[0], s.p[1], s.p[2]);
    int16_t q4[4];
    memcpy(q4, s.q, 8);
    Q4 bq = q_unpack(q4);
    float R = s.R > 0 ? s.R : L.start_d * 0.5f;
    bool items = true;
    if (s.mode == M_TITLE || s.mode == M_SELECT) {
        // a slow look round the place
        view = L.goal_d * 0.6f;
        V3 c(L.sx * 0.001f, 0, L.sz * 0.001f);
        float a = t * 0.12f;
        V3 eye = c + V3(sinf(a) * view * 5, view * 2.2f, cosf(a) * view * 5);
        if (L.wall_h) {
            // indoors: round the middle of the room, looking at it all
            view = 0.5f;
            V3 mid(0.4f, 0.3f, 0.3f);
            eye = mid + V3(sinf(a) * 2.3f, 1.6f, cosf(a) * 2.3f);
            cam.look(eye, mid);
        } else cam.look(eye, c + V3(0, view * 0.3f, 0));
        R = L.start_d * 0.5f;
        bp = c + V3(0, R, 0);
        bq = qaxis(V3(1, 0, 0.3f), t * 1.5f);
        items = false;
    } else if (s.mode == M_ALBUM) {
        int type = s.last_pick ? s.last_pick - 1 : 0;
        if (type >= N_TYPES) type = 0;
        float rad = type_radius(type);
        V3 c(L.sx * 0.001f, TYPES[type].dy * 0.0005f, L.sz * 0.001f);
        cam.look(c + V3(0, rad * 0.9f, -rad * 2.6f), c);
        cam.F = 240;
        cam.nearz = rad * 0.05f; cam.farz = rad * 60; cam.fog0 = rad * 20; cam.fog1 = cam.farz;
        gfx::begin(cam, L, t);
        gfx::mesh(MESH_HI[type], qmat(qyaw(t * 0.8f)), c);
        gfx::shadow(c.x, c.z, rad * 0.7f, 80);
        gfx::end();
        return;
    } else if (s.mode == M_RESULT) {
        float a = t * 0.4f;
        V3 eye = bp + V3(sinf(a) * view * 2.4f, view * 0.9f, cosf(a) * view * 2.4f);
        cam.look(eye, bp + V3(0, view * 0.1f, 0));
    } else {
        cam.look(V3(s.eye[0], s.eye[1], s.eye[2]), V3(s.at[0], s.at[1], s.at[2]));
    }
    cam.F = 240;
    cam.nearz = fmaxf(0.0015f, view * 0.05f);
    float span = L.half * 0.0025f + 10;
    cam.farz = fminf(view * 70 * (0.4f + 0.6f * detail), span);
    if (L.wall_h) cam.farz = fmaxf(cam.farz, L.half * 0.003f * (0.6f + 0.4f * detail));   // indoors: always the whole room
    cam.fog0 = fminf(view * 9, cam.farz * 0.4f);
    if (L.wall_h) cam.fog0 = fmaxf(cam.fog0, L.half * 0.0012f);   // indoors: clear air, only the far side a touch hazy
    cam.fog1 = cam.farz;
    gfx::begin(cam, L, t);
    // ---- the clump and whoever pushes it
    draw_clump(cam, bp, bq, R, items);
    if (s.mode != M_TITLE && s.mode != M_SELECT && s.mode != M_RESULT) draw_pusher(cam, bp, R, s.heading, s.speed);
    // ---- everything else, nearest first (if triangles run out, the far ones go)
    static uint16_t vis[MAXOBJ], order[MAXOBJ];
    static uint8_t bkt[MAXOBJ];
    int nv = 0;
    float kz = 63.0f / fmaxf(cam.farz, 1e-3f);
    float tt = s.t_ms * 0.001f;
    float ballz = dot(bp - cam.eye, cam.f);
    for (int i = 0; i < W.n; i++) {
        uint8_t sti = st[i];
        if (sti == S_ATT || sti == S_GONE) continue;
        V3 c;
        float yaw = 0;
        if (sti == S_HOME) {
            const Obj &o = W.obj[i];
            c = W.home_pos(i, tt, &yaw);
        } else if (pi[i] >= 0) c = pose[pi[i]].p;
        else continue;
        V3 d = c - cam.eye;
        float rad = type_radius(W.obj[i].type);
        float z = dot(d, cam.f);
        if (z < -rad || z - rad > cam.farz) continue;
        // in the way of the camera (between it and the clump, or round the camera itself): out of the way
        if (z < ballz + rad && z > -rad) {
            V3 seg = bp - cam.eye;
            float tseg = clampf(dot(d, seg) / len2(seg), 0, 1);
            float dd = len(cam.eye + seg * tseg - c);
            if (dd < rad + R) {
                Q4 oq;
                if (sti == S_HOME) oq = W.home_q(i, yaw);
                else oq = q_unpack(pose[pi[i]].q);
                Q4 qi = qconj(oq);
                V3 a = qrot(qi, cam.eye - c), b = qrot(qi, bp - c);
                const ObjType &ty = TYPES[W.obj[i].type];
                V3 h(ty.dx * 0.00048f, ty.dy * 0.00048f, ty.dz * 0.00048f);
                // the segment from the camera to the clump against the box (slabs)
                float t0 = 0, t1 = 1;
                bool hit = true;
                const float *pa = &a.x, *pb = &b.x, *ph = &h.x;
                for (int ax = 0; ax < 3 && hit; ax++) {
                    float da = pb[ax] - pa[ax];
                    if (fabsf(da) < 1e-9f) { if (pa[ax] < -ph[ax] || pa[ax] > ph[ax]) hit = false; continue; }
                    float u0 = (-ph[ax] - pa[ax]) / da, u1 = (ph[ax] - pa[ax]) / da;
                    if (u0 > u1) { float k = u0; u0 = u1; u1 = k; }
                    t0 = fmaxf(t0, u0); t1 = fminf(t1, u1);
                    if (t0 > t1) hit = false;
                }
                if (hit) continue;
            }
        }
        int bk = (int)(z * kz);
        bkt[nv] = (uint8_t)(bk < 0 ? 0 : bk > 63 ? 63 : bk);
        vis[nv++] = (uint16_t)i;
    }
    // near to far, roughly (64 buckets by distance): enough for "drop the far ones first"
    {
        static uint16_t cnt[65];
        memset(cnt, 0, sizeof cnt);
        for (int a = 0; a < nv; a++) cnt[bkt[a] + 1]++;
        for (int b = 1; b <= 64; b++) cnt[b] += cnt[b - 1];
        for (int a = 0; a < nv; a++) order[cnt[bkt[a]]++] = vis[a];
    }
    int nshadow = 0;
    for (int k = 0; k < nv; k++) {
        int i = order[k];
        const Obj &o = W.obj[i];
        if (st[i] == S_HOME) {
            float yaw, sp = 0;
            V3 c;
            if (o.path) {
                c = W.home_pos(i, tt, &yaw, &sp);
                float hop = (TYPES[o.type].flags & F_VEHICLE) ? 0 : fabsf(sinf(tt * 9 + i)) * TYPES[o.type].dy * 0.00005f;
                c.y += hop;
                if (nshadow < 8 && len(c - cam.eye) < cam.fog0) {
                    gfx::shadow(c.x, c.z, (TYPES[o.type].dx > TYPES[o.type].dz ? TYPES[o.type].dx : TYPES[o.type].dz) * 0.00042f, 70);
                    nshadow++;
                }
                draw_obj(o.type, c, qmat(qyaw(yaw)), cam, 1, 0);
            } else {
                c = W.home_pos(i, tt, &yaw);
                draw_obj(o.type, c, qmat(W.home_q(i, yaw)), cam, 1, 0);
            }
        } else {
            const Pose &ps = pose[pi[i]];
            draw_obj(o.type, ps.p, qmat(q_unpack(ps.q)), cam, 1, 0);
        }
    }
    draw_walls(cam);
    // ---- sparkles
    for (int k = 0; k < nfx; k++) {
        const Fx &f = fx[k];
        gfx::spark(f.p, f.col, f.kind == 1 ? (f.life > f.max * 0.5f ? 4 : 3) : (f.life > f.max * 0.5f ? 3 : 2));
    }
    gfx::end();
}

// ================================================================ the words
void Scene::overlay(uint16_t *col, int y0, int y1)
{
    Surf sf{col, SCR_W, y0, y1, true};
    char b[48];
    const LevelDef &L = *W.L;
    switch (s.mode) {
        case M_TITLE: {
            if (y0 > 120) { ui::text_c(sf, 160, 222, "Cardputer: Enter to play", 0xFFFFFF, 1, 1, true); break; }
            static const uint32_t C[5] = {0xFF6A5A, 0xFFC040, 0x50D890, 0x50B0FF, 0xC070FF};
            static const char *const T[5] = {"C", "L", "U", "M", "P"};
            int x = 160 - ui::text_w("CLUMP", 2, 4) / 2;
            for (int k = 0; k < 5; k++) {
                int dy = (int)(sinf(t * 3 + k * 0.8f) * 4);
                x = ui::text(sf, x, 84 + dy, T[k], C[k], 2, 4, true);
            }
            ui::text_c(sf, 160, 108, "roll it all up", 0xFFFFFF, 1, 1, true);
            break;
        }
        case M_SELECT: {
            ui::rrect(sf, 40, 150, 240, 74, 10, 0x102030, 22);
            ui::text_c(sf, 160, 174, L.name, 0xFFE070, 2, 2, true);
            ui::text_c(sf, 160, 194, L.blurb, 0xFFFFFF, 0, 1);
            char g[24];
            fmt_size(g, sizeof g, L.goal_d);
            snprintf(b, sizeof b, "goal %s in %d:%02d", g, L.time_s / 60, L.time_s % 60);
            ui::text_c(sf, 160, 214, b, 0xC8E8FF, 0, 1);
            break;
        }
        case M_INTRO: case M_PLAY: case M_PAUSE: {
            // the size, and a ring that fills toward the goal
            float frac = clampf(s.D / fmaxf(0.001f, s.goal), 0, 1);
            if (y0 < 60) {
                ui::disc(sf, 30, 30, 25, 0x101820, 16);
                ui::ring(sf, 30, 30, 20, 25, frac, (s.flags & 1) ? 0xFFD040 : 0x60E0FF, 0x384450);
                // a little clump in the middle that grows with you
                int rr = 4 + (int)(14 * frac);
                ui::disc(sf, 30, 30, rr, L.core_a, 32);
                ui::disc(sf, 30 - rr / 3, 30 - rr / 3, rr / 3 + 1, 0xFFFFFF, 10);
                fmt_size(b, sizeof b, s.D);
                ui::text(sf, 62, 30, b, 0xFFFFFF, 2, 1, true);
                char g[24];
                fmt_size(g, sizeof g, s.goal);
                snprintf(b, sizeof b, "goal %s", g);
                ui::text(sf, 62, 46, b, (s.flags & 1) ? 0xFFD040 : 0xD0E4F0, 0, 1, true);
                // the clock
                int secs = (int)((s.left_ms + 999) / 1000);
                snprintf(b, sizeof b, "%d:%02d", secs / 60, secs % 60);
                bool hurry = secs <= 10;
                int w = ui::text_w(b, 2, 1);
                ui::rrect(sf, 308 - w - 12, 10, w + 16, 24, 11, hurry ? 0xC02030 : 0x101820, hurry ? 26 : 18);
                ui::text(sf, 308 - w - 4, 28, b, 0xFFFFFF, 2, 1, false);
                // what was just rolled up
                if (pop_t > 0) {
                    int a = pop_t > 0.3f ? 32 : (int)(pop_t / 0.3f * 32);
                    int pw = ui::text_w(pop, 1, 1) + (pop_new ? 36 : 0) + 18;
                    int px = 160 - pw / 2;
                    if (px < 62) px = 62;
                    ui::rrect(sf, px, 50, pw, 20, 9, 0x101820, a * 18 / 32);
                    ui::text(sf, px + 9, 64, pop, 0xFFFFFF, 1, 1, false, a);
                    if (pop_new) {
                        int nx = px + pw - 40;
                        ui::rrect(sf, nx, 53, 32, 14, 6, 0xFF4A8A, a);
                        ui::text(sf, nx + 4, 64, "NEW", 0xFFFFFF, 0, 1, false, a);
                    }
                }
            }
            // the middle: countdown, goal, milestones, pause
            if (s.mode == M_INTRO) {
                const char *w = s.intro >= 3 ? "3" : s.intro == 2 ? "2" : s.intro == 1 ? "1" : "ROLL!";
                ui::text_c(sf, 160, 140, w, 0xFFE070, 2, 4, true);
                ui::text_c(sf, 160, 176, L.name, 0xFFFFFF, 1, 1, true);
            } else if (s.mode == M_PAUSE) {
                ui::dim(sf, 0, 70, SCR_W, 120, 150);
                ui::text_c(sf, 160, 134, "PAUSED", 0xFFFFFF, 2, 3, true);
            } else if (goal_t > 0) {
                int dy = (int)(sinf(goal_t * 12) * 3);
                ui::text_c(sf, 160, 132 + dy, "GOAL SIZE!", 0xFFD040, 2, 3, true);
                ui::text_c(sf, 160, 156, "keep rolling: bigger is better", 0xFFFFFF, 1, 1, true);
            } else if (grow_t > 0) {
                fmt_size(b, sizeof b, grow_v);
                ui::text_c(sf, 160, 124, b, 0xFFFFFF, 2, 2, true);
            } else if (time_t > 0) {
                ui::text_c(sf, 160, 132, "TIME UP!", 0xFF6050, 2, 3, true);
            } else if (s.left_ms < 10000 && s.left_ms > 0 && s.mode == M_PLAY) {
                int secs = (int)((s.left_ms + 999) / 1000);
                snprintf(b, sizeof b, "%d", secs);
                ui::text_c(sf, 160, 132, b, 0xFF6050, 2, 3, true);
            }
            if (s.charge > 10 && y1 > 200) {
                int w = s.charge * 100 / 255;
                ui::rrect(sf, 108, 214, 104, 12, 5, 0x101820, 20);
                ui::rrect(sf, 110, 216, w, 8, 4, s.charge > 230 ? 0xFFE040 : 0xFF9040, 32);
                ui::text_c(sf, 160, 210, "dash!", 0xFFFFFF, 0, 1, true);
            }
            break;
        }
        case M_RESULT: {
            if (y0 > 70 && y1 < 160) break;
            ui::text_c(sf, 160, 40, s.D >= s.goal ? "WELL ROLLED!" : "TIME UP", s.D >= s.goal ? 0xFFD040 : 0xFF7060, 2, 2, true);
            fmt_size(b, sizeof b, s.D);
            ui::text_c(sf, 160, 196, b, 0xFFFFFF, 2, 2, true);
            for (int k = 0; k < 3; k++) ui::star(sf, 124 + k * 36, 64, 14, k < s.stars ? 0xFFD040 : 0x485060);
            snprintf(b, sizeof b, "%d things rolled up%s", s.items, s.result_new ? "  -  new best!" : "");
            ui::text_c(sf, 160, 218, b, 0xE0F0FF, 1, 1, true);
            break;
        }
        case M_ALBUM: {
            if (s.last_pick && s.last_pick <= N_TYPES) {
                ui::text_c(sf, 160, 30, TYPES[s.last_pick - 1].name, 0xFFFFFF, 2, 2, true);
                char g[24];
                fmt_size(g, sizeof g, type_size(s.last_pick - 1));
                ui::text_c(sf, 160, 222, g, 0xD0E4F0, 1, 1, true);
            }
            break;
        }
    }
}
