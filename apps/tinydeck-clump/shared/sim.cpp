#include "sim.h"
#include <string.h>

static const float PI = 3.14159265f;

// ================================================================ shapes
struct Hit { V3 n; float d; };

static bool hit_box(const V3 &l, const V3 &bc, const V3 &bh, float r, Hit &h)
{
    V3 rel = l - bc;
    V3 qd(clampf(rel.x, -bh.x, bh.x), clampf(rel.y, -bh.y, bh.y), clampf(rel.z, -bh.z, bh.z));
    V3 diff = rel - qd;
    float d2 = len2(diff);
    if (d2 > r * r) return false;
    if (d2 > 1e-12f) {
        float d = sqrtf(d2);
        h.n = diff * (1 / d);
        h.d = r - d;
        return true;
    }
    float px = bh.x - fabsf(rel.x), py = bh.y - fabsf(rel.y), pz = bh.z - fabsf(rel.z);
    if (px < py && px < pz) { h.n = V3(rel.x < 0 ? -1.f : 1.f, 0, 0); h.d = px + r; }
    else if (py < pz) { h.n = V3(0, rel.y < 0 ? -1.f : 1.f, 0); h.d = py + r; }
    else { h.n = V3(0, 0, rel.z < 0 ? -1.f : 1.f); h.d = pz + r; }
    return true;
}
static bool hit_cyl(const V3 &l, const V3 &cc, float rc, float hh, float r, Hit &h)
{
    V3 rel = l - cc;
    float rad = sqrtf(rel.x * rel.x + rel.z * rel.z);
    float qx = rel.x, qz = rel.z;
    if (rad > rc) { qx *= rc / rad; qz *= rc / rad; }
    float qy = clampf(rel.y, -hh, hh);
    V3 diff(rel.x - qx, rel.y - qy, rel.z - qz);
    float d2 = len2(diff);
    if (d2 > r * r) return false;
    if (d2 > 1e-12f) {
        float d = sqrtf(d2);
        h.n = diff * (1 / d);
        h.d = r - d;
        return true;
    }
    float pr = rc - rad, py = hh - fabsf(rel.y);
    if (pr < py && rad > 1e-6f) { h.n = V3(rel.x / rad, 0, rel.z / rad); h.d = pr + r; }
    else { h.n = V3(0, rel.y < 0 ? -1.f : 1.f, 0); h.d = py + r; }
    return true;
}
static bool hit_sph(const V3 &l, float rs, float r, Hit &h)
{
    float d2 = len2(l), lim = rs + r;
    if (d2 > lim * lim) return false;
    float d = sqrtf(d2);
    h.n = d > 1e-6f ? l * (1 / d) : V3(0, 1, 0);
    h.d = lim - d;
    return true;
}
// a sphere against an object of type t whose box centre is oc, turned by oq: the normal points at the sphere
static bool hit_obj(const V3 &c, float r, int t, const V3 &oc, const Q4 &oq, Hit &h)
{
    const ObjType &ty = TYPES[t];
    V3 half(ty.dx * 0.0005f, ty.dy * 0.0005f, ty.dz * 0.0005f);
    V3 l = qrot(qconj(oq), c - oc);
    bool any = false;
    Hit best, k;
    best.d = -1;
    switch (ty.coll) {
        case C_BOX: any = hit_box(l, V3(), half, r, best); break;
        case C_CYL: any = hit_cyl(l, V3(), half.x < half.z ? half.x : half.z, half.y, r, best); break;
        case C_SPH: any = hit_sph(l, (half.x + half.y + half.z) * (1 / 3.0f), r, best); break;
        case C_POLE: any = hit_cyl(l, V3(), 0.14f * (half.x > half.z ? half.x : half.z), half.y, r, best); break;
        case C_TRACK: {
            if (hit_box(l, V3(), half, r, k)) { best = k; any = true; }
            for (int sd = -1; sd <= 1; sd += 2)
                if (hit_box(l, V3(sd * 0.92f * half.x, 1.5f * half.y, 0), V3(0.08f * half.x, 0.5f * half.y, half.z), r, k) && k.d > best.d) { best = k; any = true; }
            break;
        }
        case C_CHAIR: {
            if (hit_box(l, V3(0, 0, 0), V3(half.x, half.y * 0.06f, half.z), r, k)) { best = k; any = true; }
            if (hit_box(l, V3(0, half.y * 0.56f, -half.z * 0.9f), V3(half.x, half.y * 0.5f, half.z * 0.08f), r, k) && k.d > best.d) { best = k; any = true; }
            for (int s = 0; s < 4; s++) {
                V3 lc((s & 1 ? 0.88f : -0.88f) * half.x, -0.5f * half.y, (s & 2 ? 0.88f : -0.88f) * half.z);
                if (hit_cyl(l, lc, 0.09f * half.x, half.y * 0.5f, r, k) && k.d > best.d) { best = k; any = true; }
            }
            break;
        }
        case C_TABLE: {
            if (hit_box(l, V3(0, half.y * 0.88f, 0), V3(half.x, half.y * 0.12f, half.z), r, k)) { best = k; any = true; }
            float lr = 0.07f * (half.x < half.z ? half.x : half.z);
            for (int s = 0; s < 4; s++) {
                V3 lc((s & 1 ? 0.88f : -0.88f) * half.x, -0.12f * half.y, (s & 2 ? 0.88f : -0.88f) * half.z);
                if (hit_cyl(l, lc, lr, half.y * 0.88f, r, k) && k.d > best.d) { best = k; any = true; }
            }
            break;
        }
    }
    if (!any) return false;
    h.n = qrot(oq, best.n);
    h.d = best.d;
    return true;
}

// ================================================================ bookkeeping
static float dens(int t)
{
    uint16_t f = TYPES[t].flags;
    if (f & F_METAL) return 2.2f;
    if (f & F_BUILDING) return 1.6f;
    if (f & F_SOFT) return 0.45f;
    if (f & F_PLANT) return 0.6f;
    return 1.0f;
}
int Sim::dalloc() { return nfree ? freel[--nfree] : -1; }
void Sim::dfree(int i) { if (i >= 0 && nfree < MAXDYN) freel[nfree++] = (int16_t)i; }
void Sim::grid_add(int i, float x, float z)
{
    float r = type_radius(W->obj[i].type);
    if (r > gcell * 0.5f && nbig < 256) { big[nbig++] = (int16_t)i; return; }
    float h = W->L->half * 0.001f;
    int cx = (int)((x + h) / gcell), cz = (int)((z + h) / gcell);
    cx = cx < 0 ? 0 : cx >= SIM_GRID ? SIM_GRID - 1 : cx;
    cz = cz < 0 ? 0 : cz >= SIM_GRID ? SIM_GRID - 1 : cz;
    int c = cz * SIM_GRID + cx;
    gnext[i] = ghead[c];
    ghead[c] = (int16_t)i;
}
void Sim::grid_del(int i)
{
    for (int k = 0; k < nbig; k++)
        if (big[k] == i) { big[k] = big[--nbig]; return; }
    for (int c = 0; c < SIM_GRID * SIM_GRID; c++) {
        int16_t *pp = &ghead[c];
        while (*pp >= 0) {
            if (*pp == i) { *pp = gnext[i]; return; }
            pp = &gnext[*pp];
        }
    }
}
void Sim::mark(int i)
{
    int nx = (dtail + 1) % 512;
    if (nx == dhead) return;   // full: the background sweep will catch it
    dirty[dtail] = (uint16_t)i;
    dtail = nx;
}
void Sim::event(uint8_t kind, int id, const V3 &at, float k)
{
    for (int j = 3; j > 0; j--) evq[j] = evq[j - 1];
    ClEvent &e = evq[0];
    e.seq = ++ev_seq;
    if (!e.seq) e.seq = ++ev_seq;
    e.kind = kind; e.id = (uint16_t)id; e.x = at.x; e.y = at.y; e.z = at.z; e.k = k;
    if (on_event) on_event(e, ctx);
}
void Sim::pose(int i, V3 &c, Q4 &qo) const
{
    if (st[i] == S_HOME) {
        float yw;
        int pi = W->obj[i].path;
        if (pi) { c = wpos[pi - 1]; yw = wyaw[pi - 1]; }
        else { c = W->home_pos(i, t, &yw); qo = W->home_q(i, yw); return; }
        qo = qyaw(yw);
    } else {
        const Dyn &d = pool[dy[i]];
        if (st[i] == S_ATT) { c = p + qrot(q, att_pos(d)); qo = qmul(q, d.q); }
        else { c = d.p; qo = d.q; }
    }
}
bool Sim::where(int i, V3 &pos) const
{
    if (st[i] == S_ATT || st[i] == S_GONE) return false;
    Q4 qo;
    pose(i, pos, qo);
    return true;
}
bool Sim::pickable(int type) const { return type_size(type) <= PICK_RATIO * D(); }
float Sim::g_eff() const { return 9.81f * clampf(sqrtf(D() / 0.3f), 0.55f, 5.0f); }
int Sim::stars() const
{
    float k = D() / W->L->goal_d;
    return k >= 1.7f ? 3 : k >= 1.33f ? 2 : k >= 1.0f ? 1 : 0;
}

// ================================================================ start
void Sim::load(World *world, int level)
{
    W = world;
    if (W->idx != level) W->build(level);
    const LevelDef &L = *W->L;
    memset(st, S_HOME, sizeof st);
    memset(dy, -1, sizeof dy);
    nfree = 0;
    for (int i = MAXDYN - 1; i >= 0; i--) freel[nfree++] = (int16_t)i;
    memset(ghead, -1, sizeof ghead);
    nbig = 0;
    gcell = L.half * 0.002f / SIM_GRID;
    nwalk = 0;
    for (int i = 0; i < W->n; i++) {
        if (W->obj[i].path) { if (nwalk < MAXPATH) walkers[nwalk++] = (int16_t)i; continue; }
        grid_add(i, W->obj[i].x * 0.001f, W->obj[i].z * 0.001f);
    }
    t = 0;
    for (int k = 0; k < W->npath; k++) wpos[k] = V3();
    for (int k = 0; k < nwalk; k++) { int i = walkers[k], pi = W->obj[i].path - 1; float sp; wpos[pi] = W->home_pos(i, 0, &wyaw[pi], &sp); wvel[pi] = V3(); }
    R0 = R = L.start_d * 0.5f;
    p = V3(L.sx * 0.001f, R, L.sz * 0.001f);
    v = w = V3();
    q = Q4();
    mass = 4.18879f * R * R * R;
    md = mo_sum = mg = V3();
    nsp = 0; reach = R;
    natt = ngone = nloose = 0;
    items = 0;
    memset(kinds, 0, sizeof kinds);
    in = Input{};
    yaw = 0;
    charge = dash_t = quick_t = knock_cd = bump_cd = stuck_t = 0;
    view = D(); shake = 0;
    left = (float)L.time_s;
    goal_hit = false;
    best_d = D();
    memset(evq, 0, sizeof evq);
    rng = L.seed ^ 0x9E3779B9u;
    dhead = dtail = 0;
    cursor = 0;
    grounded = true;
    camera(1);
}

// ================================================================ sticking on, falling off
void Sim::respikes()
{
    nsp = 0;
    reach = R;
    for (int k = 0; k < natt; k++) {
        const Dyn &d = pool[dy[att[k]]];
        V3 tipv = att_pos(d) + d.tip;
        float out = len(tipv);
        if (out < R * 1.12f) continue;
        const ObjType &ty = TYPES[W->obj[att[k]].type];
        float mn = (float)(ty.dx < ty.dy ? (ty.dx < ty.dz ? ty.dx : ty.dz) : (ty.dy < ty.dz ? ty.dy : ty.dz)) * 0.0005f;
        float r = clampf(mn, R * 0.05f, R * 0.35f);
        Spike s;
        V3 dir = norm(tipv);
        // for rolling, a spike counts for 70% of how far it sticks out (it still looks its full length)
        float tip = R + (out - R) * 0.7f;
        s.c = dir * fmaxf(R * 0.5f, tip - r);
        s.r = r;
        if (nsp < MAXSPIKE) sp[nsp++] = s;
        else {   // keep the ones that stick out furthest
            int lo = 0;
            for (int j = 1; j < nsp; j++) if (len(sp[j].c) + sp[j].r < len(sp[lo].c) + sp[lo].r) lo = j;
            if (len(sp[lo].c) + sp[lo].r < out) sp[lo] = s;
        }
        if (out > reach) reach = out;
    }
}
// an item rolled in for good: it stops showing (and leaves its colour on the core, on the CYD)
void Sim::bury_at(int k)
{
    int i = att[k];
    Dyn &d = pool[dy[i]];
    int type = W->obj[i].type;
    float mo = type_volume(type) * dens(type);
    V3 lp = att_pos(d);
    md -= d.p * mo;
    mo_sum -= d.p * (mo * d.v.x);
    mg += lp * mo;
    dfree(dy[i]);
    dy[i] = -1;
    st[i] = S_GONE;
    if (ngone < MAXOBJ) gone[ngone++] = (int16_t)i;
    att[k] = att[--natt];
    mark(i);
}
// Things stay on the surface as the clump grows (they ride outward with it): they only go under when
// they have become specks against it, or when there are too many showing (the smallest go first).
void Sim::bury()
{
    float Dn = D();
    for (int k = 0; k < natt;) {
        if (type_size(W->obj[att[k]].type) < Dn * 0.035f) bury_at(k);
        else k++;
    }
    while (natt > ATT_CAP) {
        int lo = 0;
        float ls = 1e9f;
        for (int k = 0; k < natt; k++) { float sz = type_size(W->obj[att[k]].type); if (sz < ls) { ls = sz; lo = k; } }
        bury_at(lo);
    }
}
void Sim::attach(int i, const V3 &cp)
{
    int di = st[i] == S_HOME ? dalloc() : dy[i];
    if (di < 0) return;
    int type = W->obj[i].type;
    const ObjType &ty = TYPES[type];
    V3 c;
    Q4 qo;
    pose(i, c, qo);
    if (st[i] == S_HOME && !W->obj[i].path) grid_del(i);
    if (st[i] == S_REST) grid_del(i);
    if (st[i] == S_HOME) release_on(i);
    if (st[i] == S_LOOSE) for (int k = 0; k < nloose; k++) if (loose[k] == i) { loose[k] = loose[--nloose]; break; }
    V3 d = c - p;
    if (len2(d) < R * R * 0.01f) d = cp - p;
    d = norm(d);
    V3 half(ty.dx * 0.0005f, ty.dy * 0.0005f, ty.dz * 0.0005f);
    // long thin things go in at a slant and stick out: that is what makes a clump spiky
    float hv[3] = {half.x, half.y, half.z};
    int la = hv[0] >= hv[1] && hv[0] >= hv[2] ? 0 : hv[1] >= hv[2] ? 1 : 2;
    float a = hv[la], b = 0;
    for (int k = 0; k < 3; k++) if (k != la && hv[k] > b) b = hv[k];
    V3 ax[3] = {qrot(qo, V3(1, 0, 0)), qrot(qo, V3(0, 1, 0)), qrot(qo, V3(0, 0, 1))};
    V3 cw;
    if (a > 2.6f * b) {
        V3 u = ax[la];
        if (dot(u, d) < 0) u = -u;
        V3 tan = u - d * dot(u, d);
        tan = len2(tan) > 1e-8f ? norm(tan) : norm(cross(d, V3(0.3f, 1, 0.1f)));
        float th = (12 + 28 * frand()) * (PI / 180);
        V3 u2 = tan * cosf(th) + d * sinf(th);
        V3 axis = cross(u, u2);
        float sn = len(axis), cs = dot(u, u2);
        if (sn > 1e-6f) qo = qmul(qaxis(axis, atan2f(sn, cs)), qo);
        cw = p + d * R + u2 * (a * 0.5f);
    } else {
        float ed = fabsf(dot(d, ax[0])) * half.x + fabsf(dot(d, ax[1])) * half.y + fabsf(dot(d, ax[2])) * half.z;
        cw = p + d * (R - ed * 0.25f);
    }
    Dyn &dd = pool[di];
    dd = Dyn{};
    dd.obj = (uint16_t)i;
    Q4 qi = qconj(q);
    // it sits on the surface: kept as a direction and how far it is from the surface, so it rides
    // outward as the clump grows instead of sinking in
    V3 lp = qrot(qi, cw - p);
    float l0 = len(lp);
    dd.p = l0 > 1e-9f ? lp * (1 / l0) : V3(0, 1, 0);
    dd.v.x = l0 - R;
    dd.q = qnorm(qmul(qi, qo));
    // the corner that sticks out furthest (kept relative to its centre)
    M3 m = qmat(dd.q);
    float best = -1;
    for (int s = 0; s < 8; s++) {
        V3 cl((s & 1 ? 1 : -1) * half.x, (s & 2 ? 1 : -1) * half.y, (s & 4 ? 1 : -1) * half.z);
        V3 cb = lp + mmul(m, cl);
        float l = len(cb);
        if (l > best) { best = l; dd.tip = cb - lp; }
    }
    if (ty.coll == C_SPH) dd.tip = dd.p * ((half.x + half.y + half.z) * (1 / 3.0f));
    // whatever it lands on top of (smaller, about where it went) is covered: it goes under
    {
        float ang = atan2f(type_radius(type) * 0.8f, R);
        float cmin = cosf(ang * 0.8f), mysz = type_size(type);
        for (int k = 0; k < natt;) {
            const Dyn &o = pool[dy[att[k]]];
            if (dot(o.p, dd.p) > cmin && type_size(W->obj[att[k]].type) <= mysz * 1.1f) bury_at(k);
            else k++;
        }
    }
    dy[i] = (int16_t)di;
    st[i] = S_ATT;
    att[natt++] = (int16_t)i;
    // bigger, heavier, lopsided
    float vo = type_volume(type), mo = vo * dens(type);
    float r3 = R * R * R + W->L->grow * vo * (3 / (4 * PI));
    R = cbrtf(r3);
    mass += mo;
    md += dd.p * mo;
    mo_sum += dd.p * (mo * dd.v.x);
    items++;
    bool fresh = kinds[type] == 0;
    if (kinds[type] < 65535) kinds[type]++;
    mark(i);
    event(EV_PICK, i, cw, type_size(type) / D());
    if (fresh) event(EV_NEWKIND, i, cw, (float)type);
    // the clump keeps its feet: it grew from the middle, so lift it to stay on the ground
    if (p.y < R) p.y = R;
    // milestones
    float dd2 = D();
    static const float STEPS[] = {0.1f, 0.2f, 0.3f, 0.5f, 1, 2, 3, 5, 10, 20, 30, 50, 100, 200};
    for (float s : STEPS)
        if (best_d < s && dd2 >= s) event(EV_GROW, -1, p, s);
    if (dd2 > best_d) best_d = dd2;
    if (!goal_hit && dd2 >= W->L->goal_d) { goal_hit = true; event(EV_GOAL, -1, p, dd2); }
    bury();
    respikes();
}
// the still things (at home or come to rest) whose centres are within r (+ their own size) of c
int Sim::near_objs(const V3 &c, float r, int16_t *out, int max) const
{
    int n = 0;
    float hh = W->L->half * 0.001f;
    float rq = r + gcell * 0.5f;
    int x0 = (int)((c.x - rq + hh) / gcell), x1 = (int)((c.x + rq + hh) / gcell);
    int z0 = (int)((c.z - rq + hh) / gcell), z1 = (int)((c.z + rq + hh) / gcell);
    x0 = x0 < 0 ? 0 : x0; z0 = z0 < 0 ? 0 : z0; x1 = x1 >= SIM_GRID ? SIM_GRID - 1 : x1; z1 = z1 >= SIM_GRID ? SIM_GRID - 1 : z1;
    for (int cz = z0; cz <= z1; cz++)
        for (int cx = x0; cx <= x1; cx++)
            for (int k = ghead[cz * SIM_GRID + cx]; k >= 0 && n < max; k = gnext[k]) {
                if (st[k] != S_HOME && st[k] != S_REST) continue;
                V3 oc;
                Q4 oq;
                pose(k, oc, oq);
                float lim = r + type_radius(W->obj[k].type);
                if (len2(oc - c) < lim * lim) out[n++] = (int16_t)k;
            }
    for (int k = 0; k < nbig && n < max; k++) {
        int i = big[k];
        if (st[i] != S_HOME && st[i] != S_REST) continue;
        V3 oc;
        Q4 oq;
        pose(i, oc, oq);
        float lim = r + type_radius(W->obj[i].type);
        if (len2(oc - c) < lim * lim) out[n++] = (int16_t)i;
    }
    return n;
}

// whatever was sitting on i (still where the level put it) has nothing under it now: it falls
void Sim::release_on(int sup)
{
    for (int j = 0; j < W->n; j++) {
        if (W->obj[j].on != sup + 1 || st[j] != S_HOME) continue;
        int di = dalloc();
        if (di < 0) return;
        V3 c;
        Q4 qo;
        pose(j, c, qo);
        if (!W->obj[j].path) grid_del(j);
        Dyn &d = pool[di];
        d = Dyn{};
        d.obj = (uint16_t)j;
        d.p = c; d.q = qo;
        d.w = V3(frand() - 0.5f, frand() - 0.5f, frand() - 0.5f) * 2.0f;
        d.t = 0.5f;
        dy[j] = (int16_t)di;
        st[j] = S_LOOSE;
        if (nloose < MAXLOOSE) loose[nloose++] = (int16_t)j;
        else { st[j] = S_REST; grid_add(j, c.x, c.z); }
        mark(j);
        release_on(j);
    }
}

void Sim::knock(int count, const V3 &n)
{
    V3 side = -n;
    int lost = 0;
    for (int c = 0; c < count; c++) {
        int pick = -1;
        float best = -1e9f;
        V3 wp;
        for (int k = 0; k < natt; k++) {
            const Dyn &d = pool[dy[att[k]]];
            V3 dw = qrot(q, d.p);
            float s = dot(dw, side) * 2 + frand() * 0.6f + (len(att_pos(d) + d.tip) / R - 1) * 1.5f;
            if (s > best) { best = s; pick = k; }
        }
        int i;
        V3 c0;
        Q4 qo;
        if (pick >= 0) {
            i = att[pick];
            att[pick] = att[--natt];
            const Dyn &d = pool[dy[i]];
            c0 = p + qrot(q, att_pos(d));
            qo = qmul(q, d.q);
        } else if (ngone > 0) {
            // nothing on the outside left: dig out something that was rolled in
            int k = (int)(frand() * ngone) % ngone;
            i = gone[k];
            gone[k] = gone[--ngone];
            int di = dalloc();
            if (di < 0) continue;
            dy[i] = (int16_t)di;
            V3 dir = norm(side + V3(frand() - 0.5f, frand() * 0.8f, frand() - 0.5f));
            c0 = p + dir * (R + type_radius(W->obj[i].type) * 0.5f);
            qo = qnorm(Q4(frand() - 0.5f, frand() - 0.5f, frand() - 0.5f, frand() - 0.5f));
        } else break;
        int type = W->obj[i].type;
        float vo = type_volume(type), mo = vo * dens(type);
        Dyn &d = pool[dy[i]];
        if (st[i] == S_ATT) { md -= d.p * mo; mo_sum -= d.p * (mo * d.v.x); }
        mass -= mo;
        if (mass < 4.18879f * R0 * R0 * R0) mass = 4.18879f * R0 * R0 * R0;
        float r3 = R * R * R - W->L->grow * vo * (3 / (4 * PI));
        float mn = R0 * 0.9f;
        R = r3 > mn * mn * mn ? cbrtf(r3) : mn;
        V3 out = norm(c0 - p);
        float kick = sqrtf(g_eff() * D()) * (0.9f + 0.8f * frand());
        if (nloose >= MAXLOOSE) {   // too many in the air: it lands at once
            d.p = c0; d.q = qo; d.v = V3(); d.w = V3(); d.t = 9;
            st[i] = S_LOOSE;
        } else {
            loose[nloose++] = (int16_t)i;
            st[i] = S_LOOSE;
            d.p = c0; d.q = qo;
            d.v = v * 0.4f + out * kick + n * (kick * 0.6f) + V3(0, kick * 0.9f, 0);
            float spin = 9.0f / sqrtf(clampf(type_radius(type) / R0, 0.2f, 50));
            d.w = V3((frand() - 0.5f) * spin, (frand() - 0.5f) * spin, (frand() - 0.5f) * spin);
            d.t = 0;
        }
        d.calm = 0;
        mark(i);
        lost++;
    }
    if (lost) {
        if (p.y < R) p.y = R;
        bury();
        respikes();
    }
}

// ================================================================ things flying off
void Sim::step_loose(float dt)
{
    float g = g_eff();
    float h = W->L->half * 0.001f;
    for (int k = 0; k < nloose;) {
        int i = loose[k];
        Dyn &d = pool[dy[i]];
        const ObjType &ty = TYPES[W->obj[i].type];
        V3 half(ty.dx * 0.0005f, ty.dy * 0.0005f, ty.dz * 0.0005f);
        d.t += dt;
        d.v.y -= g * dt;
        d.p += d.v * dt;
        float wl = len(d.w);
        if (wl > 1e-5f) d.q = qnorm(qmul(qaxis(d.w, wl * dt), d.q));
        // the lowest corner against the ground
        M3 m = qmat(d.q);
        float ext = fabsf(m.m[3]) * half.x + fabsf(m.m[4]) * half.y + fabsf(m.m[5]) * half.z;
        float low = d.p.y - ext;
        bool ground = false;
        float floor_y = 0;
        if (low < 0) {
            d.p.y -= low;
            if (d.v.y < 0) d.v.y *= -0.3f;
            d.v.x *= 1 - 6 * dt; d.v.z *= 1 - 6 * dt;
            d.w *= 1 - 5 * dt;
            ground = true;
        } else {
            // tables, books, ramps: it lands on them (a ball as big as its lowest reach, for this)
            static int16_t nb[48];
            int n = near_objs(d.p, ext + 0.01f, nb, 48);
            for (int j = 0; j < n; j++) {
                int o = nb[j];
                if (o == i) continue;
                V3 oc;
                Q4 oq;
                pose(o, oc, oq);
                Hit hh;
                if (!hit_obj(d.p, ext, W->obj[o].type, oc, oq, hh)) continue;
                d.p += hh.n * hh.d;
                float vn = dot(d.v, hh.n);
                if (vn < 0) d.v -= hh.n * (vn * 1.3f);
                if (hh.n.y > 0.5f) {
                    d.v.x *= 1 - 6 * dt; d.v.z *= 1 - 6 * dt;
                    d.w *= 1 - 5 * dt;
                    ground = true;
                    floor_y = d.p.y - ext;
                }
            }
        }
        // the walls
        if (W->L->floor == FL_ISLAND) {
            float rr = sqrtf(d.p.x * d.p.x + d.p.z * d.p.z), lim = h * 0.96f;
            if (rr > lim) { d.p.x *= lim / rr; d.p.z *= lim / rr; d.v.x = -d.v.x * 0.3f; d.v.z = -d.v.z * 0.3f; }
        } else {
            float lim = h - type_radius(W->obj[i].type) * 0.5f;
            if (d.p.x > lim) { d.p.x = lim; d.v.x = -fabsf(d.v.x) * 0.3f; }
            if (d.p.x < -lim) { d.p.x = -lim; d.v.x = fabsf(d.v.x) * 0.3f; }
            if (d.p.z > lim) { d.p.z = lim; d.v.z = -fabsf(d.v.z) * 0.3f; }
            if (d.p.z < -lim) { d.p.z = -lim; d.v.z = fabsf(d.v.z) * 0.3f; }
        }
        float slow = sqrtf(g * (ext + 0.001f)) * 0.35f;
        if (ground && len(d.v) < slow) d.calm++;
        else d.calm = 0;
        if (d.calm > 20 || d.t > 5) {
            // settle: lie flat on whichever face is most nearly down
            M3 mm = qmat(d.q);
            int best = 0;
            float by = 0;
            for (int a = 0; a < 3; a++) { float y = mm.m[3 + a]; if (fabsf(y) > fabsf(by)) { by = y; best = a; } }
            V3 axw(mm.m[best], mm.m[3 + best], mm.m[6 + best]);
            V3 up(0, by > 0 ? 1.f : -1.f, 0);
            V3 cr = cross(axw, up);
            float sn = len(cr);
            if (sn > 1e-6f) d.q = qnorm(qmul(qaxis(cr, atan2f(sn, dot(axw, up))), d.q));
            float hv[3] = {half.x, half.y, half.z};
            d.p.y = floor_y + hv[best];
            d.v = d.w = V3();
            d.t = t;
            st[i] = S_REST;
            grid_add(i, d.p.x, d.p.z);
            loose[k] = loose[--nloose];
            mark(i);
            continue;
        }
        k++;
    }
}

// ================================================================ the camera
void Sim::camera(float dt)
{
    float target = D() * 0.8f + reach * 0.4f;
    view += (target - view) * clampf(dt * 1.6f, 0, 1);
    V3 f(sinf(yaw), 0, cosf(yaw));
    float dist = view * 2.3f, hgt = view * 1.3f;
    at = p + V3(0, view * 0.05f, 0) + f * (view * 0.7f);
    eye = p - f * dist + V3(0, hgt, 0);
    // stay inside the room
    float h = W->L->half * 0.001f - view * 0.2f;
    if (W->L->wall_h && W->L->floor != FL_ISLAND) {
        eye.x = clampf(eye.x, -h, h);
        eye.z = clampf(eye.z, -h, h);
        float top = W->L->wall_h * 0.001f * 0.97f;
        if (eye.y > top) eye.y = top;
    }
    if (shake > 0.001f) {
        float s = shake * view * 0.12f;
        eye += V3((frand() - 0.5f) * s, (frand() - 0.5f) * s, (frand() - 0.5f) * s);
        shake -= dt * 2.5f;
        if (shake < 0) shake = 0;
    }
}

// ================================================================ a step of the world
struct Contact { V3 r, n; float d, e, mu, vn0, jn, jt; V3 vo; int obj; };

void Sim::step(float dt)
{
    t += dt;
    const LevelDef &L = *W->L;
    float g = g_eff();
    float Dm = D();
    float vmax = top_speed();
    // ---- the walkers
    for (int k = 0; k < nwalk; k++) {
        int i = walkers[k];
        if (st[i] != S_HOME) continue;
        int pi = W->obj[i].path - 1;
        float sp;
        V3 np = W->home_pos(i, t, &wyaw[pi], &sp);
        wvel[pi] = (np - wpos[pi]) * (1 / dt);
        wpos[pi] = np;
    }
    // ---- the keys
    if (quick_t > 0) {
        float a = fminf(dt, quick_t);
        yaw += PI * a / 0.28f;
        quick_t -= a;
    } else if (in.quick) {
        quick_t = 0.28f;
        v = v * 0.5f;
    }
    float turn = in.turn * 2.3f * dt;
    yaw += turn;
    // the heading of what is rolling turns with the camera, a little (it feels like steering)
    {
        float c = cosf(turn * 0.55f), s = sinf(turn * 0.55f);
        float vx = v.x * c + v.z * s, vz = -v.x * s + v.z * c;
        v.x = vx; v.z = vz;
    }
    V3 f(sinf(yaw), 0, cosf(yaw)), right(-cosf(yaw), 0, sinf(yaw));
    V3 push = f * in.fwd + right * in.side;
    float pl = len(push);
    if (pl > 1) push = push * (1 / pl);
    // the dash: hold to wind up (it digs in and spins), let go to fly
    if (in.dash) {
        charge = fminf(1, charge + dt / 0.7f);
        v.x *= 1 - 5 * dt; v.z *= 1 - 5 * dt;
        V3 ax = right * -1.0f;
        w = w + ax * (charge * 40 / sqrtf(R / 0.05f) * dt);
        push = V3();
    } else if (charge > 0) {
        if (charge > 0.25f) {
            float boost = vmax * (1.2f + 1.3f * charge);
            v.x = f.x * boost; v.z = f.z * boost;
            dash_t = 0.6f + charge * 0.6f;
            event(EV_DASH, -1, p, charge);
        }
        charge = 0;
    }
    if (dash_t > 0) dash_t -= dt;
    // pushing: it heads for the speed asked for, as hard as a push can (enough to heave it over what sticks out)
    float acc = 0.6f * g + 3.0f * Dm;
    float ctrl = grounded ? 1.0f : 0.3f;
    float vh = sqrtf(v.x * v.x + v.z * v.z);
    float cap = dash_t > 0 ? vmax * 2.4f : vmax;
    if (pl > 0.05f) {
        V3 tv = push * cap;
        float dx = tv.x - v.x, dz = tv.z - v.z, dl = sqrtf(dx * dx + dz * dz), lim = acc * ctrl * dt;
        if (dash_t > 0 && vh > cap * 0.5f) lim *= 0.15f;   // a dash carries on
        if (dl > lim) { dx *= lim / dl; dz *= lim / dl; }
        v.x += dx; v.z += dz;
    } else if (grounded && vh > 0) {
        float dec = fminf(vh, (dash_t > 0 ? 0.6f : 1.6f) * Dm * dt);
        v.x -= v.x / vh * dec; v.z -= v.z / vh * dec;
    }
    v.y -= g * dt;
    // the lopsided pull: the centre of mass is off-centre, and gravity turns it down
    float I = 0.4f * R * R * 1.15f;
    V3 cw = qrot(q, (md * R + mo_sum + mg) * (1 / mass));
    w += cross(cw, V3(0, -g, 0)) * (0.75f * dt / I * R * R / (R * R + len2(cw)));
    w *= 1 - 0.4f * dt;
    p += v * dt;
    float wl = len(w);
    if (wl > 1e-6f) q = qnorm(qmul(qaxis(w, wl * dt), q));
    // ---- contacts: the core and the spikes, against the ground, the walls and the things around
    static Contact C[48];
    int nc = 0;
    static int16_t near[160];
    int nn = 0;
    {
        float hh = L.half * 0.001f;
        float rq = reach + gcell * 0.5f;
        int x0 = (int)((p.x - rq + hh) / gcell), x1 = (int)((p.x + rq + hh) / gcell);
        int z0 = (int)((p.z - rq + hh) / gcell), z1 = (int)((p.z + rq + hh) / gcell);
        x0 = x0 < 0 ? 0 : x0; z0 = z0 < 0 ? 0 : z0; x1 = x1 >= SIM_GRID ? SIM_GRID - 1 : x1; z1 = z1 >= SIM_GRID ? SIM_GRID - 1 : z1;
        for (int cz = z0; cz <= z1; cz++)
            for (int cx = x0; cx <= x1; cx++)
                for (int k = ghead[cz * SIM_GRID + cx]; k >= 0 && nn < 160; k = gnext[k]) {
                    if (st[k] != S_HOME && st[k] != S_REST) continue;
                    V3 c;
                    Q4 qo;
                    pose(k, c, qo);
                    float lim = reach + type_radius(W->obj[k].type);
                    if (len2(c - p) < lim * lim) near[nn++] = (int16_t)k;
                }
        for (int k = 0; k < nbig && nn < 160; k++) {
            int i = big[k];
            if (st[i] != S_HOME && st[i] != S_REST) continue;
            V3 c;
            Q4 qo;
            pose(i, c, qo);
            float lim = reach + type_radius(W->obj[i].type);
            if (len2(c - p) < lim * lim) near[nn++] = (int16_t)i;
        }
        for (int k = 0; k < nwalk && nn < 160; k++) {
            int i = walkers[k];
            if (st[i] != S_HOME) continue;
            float lim = reach + type_radius(W->obj[i].type);
            if (len2(wpos[W->obj[i].path - 1] - p) < lim * lim) near[nn++] = (int16_t)i;
        }
    }
    int picks[4], npick = 0;
    V3 pick_at[4];
    grounded = false;
    sup_obj = -1; sup_y = 0; sup_n = V3(0, 1, 0);
    float climb = 0;
    bool spike_down = false;
    for (int s = -1; s < nsp; s++) {
        V3 c = s < 0 ? p : p + qrot(q, sp[s].c);
        float r = s < 0 ? R : sp[s].r;
        V3 rr = c - p;
        // ground
        if (c.y < r && nc < 48) {
            Contact &k = C[nc++];
            k.n = V3(0, 1, 0); k.d = r - c.y; k.r = rr - V3(0, r, 0); k.e = 0.1f; k.mu = 1.0f; k.vo = V3(); k.obj = -1;
            grounded = true;
            if (s < 0) { sup_obj = -1; sup_y = 0; sup_n = V3(0, 1.001f, 0); }
            else spike_down = true;
        }
        // walls
        float hh = L.half * 0.001f;
        if (L.floor == FL_ISLAND) {
            float rad = sqrtf(c.x * c.x + c.z * c.z), lim = hh * 0.97f;
            if (rad + r > lim && nc < 48) {
                Contact &k = C[nc++];
                k.n = V3(-c.x / rad, 0, -c.z / rad); k.d = rad + r - lim; k.r = rr + k.n * -r; k.e = 0.3f; k.mu = 0.3f; k.vo = V3(); k.obj = -2;
            }
        } else {
            for (int a = 0; a < 4; a++) {
                float pos = a < 2 ? c.x : c.z, sg = (a & 1) ? -1.f : 1.f;
                float d = sg * pos + r - hh;
                if (d > 0 && nc < 48) {
                    Contact &k = C[nc++];
                    k.n = a < 2 ? V3(-sg, 0, 0) : V3(0, 0, -sg); k.d = d; k.r = rr + k.n * -r; k.e = 0.3f; k.mu = 0.3f; k.vo = V3(); k.obj = -2;
                }
            }
        }
        // things
        for (int k = 0; k < nn; k++) {
            int i = near[k];
            if (st[i] != S_HOME && st[i] != S_REST) continue;
            V3 oc;
            Q4 qo;
            pose(i, oc, qo);
            float lim = r + type_radius(W->obj[i].type);
            if (len2(oc - c) > lim * lim) continue;
            Hit h;
            if (!hit_obj(c, r, W->obj[i].type, oc, qo, h)) continue;
            if (pickable(W->obj[i].type)) {
                bool dup = false;
                for (int j = 0; j < npick; j++) dup |= picks[j] == i;
                if (!dup && npick < 4) { pick_at[npick] = c - h.n * r; picks[npick++] = i; }
                continue;
            }
            if (nc >= 48) continue;
            if (s >= 0) spike_down = true;   // a spike caught on something
            Contact &ct = C[nc++];
            ct.n = h.n; ct.d = h.d; ct.r = rr + h.n * -r;
            ct.e = (TYPES[W->obj[i].type].flags & F_SOFT) ? 0.12f : 0.32f;
            ct.mu = 0.4f; ct.obj = i;
            // a ledge in the way while pushing at it (a book's edge, the end of a ruler): ride up over it
            float edge = (c - h.n * r).y - (p.y - R);
            V3 hn(-h.n.x, 0, -h.n.z);
            bool ledge = s < 0 && pl > 0.1f && edge > R * 0.15f && edge < R * 0.62f && len2(hn) > 1e-6f && dot(push, norm(hn)) > 0.25f;
            if (ledge) { ct.e = 0; ct.mu = 1.0f; if (edge > climb) climb = edge; }
            else if (h.n.y > 0.55f) {
                // something to stand on: a table top, a book, a ramp
                ct.e = 0.08f; ct.mu = 1.0f;
                grounded = true;
                if (s >= 0) spike_down = true;
                if (s < 0 && h.n.y > sup_n.y - 0.05f) { sup_obj = i; sup_y = (c - h.n * r).y; sup_n = h.n; }
            }
            ct.vo = (W->obj[i].path && st[i] == S_HOME) ? wvel[W->obj[i].path - 1] : V3();
        }
    }
    // ---- the loose things flying about can be caught again
    for (int k = 0; k < nloose && npick < 4; k++) {
        int i = loose[k];
        const Dyn &d = pool[dy[i]];
        if (d.t < 0.8f || !pickable(W->obj[i].type)) continue;
        float lim = reach + type_radius(W->obj[i].type) * 0.6f;
        if (len2(d.p - p) < lim * lim) { pick_at[npick] = d.p; picks[npick++] = i; }
    }
    // ---- solve: impulses at each contact, a few passes
    float invI = 1 / I;
    float hardest = 0;
    int hard_obj = -1;
    V3 hard_n;
    for (int k = 0; k < nc; k++) {
        Contact &c = C[k];
        V3 u = v + cross(w, c.r) - c.vo;
        c.vn0 = dot(u, c.n);
        c.jn = c.jt = 0;
        // how hard it drove into it: the clump's own speed into the thing (not a spike's tip whipping round)
        float drive = -dot(v - c.vo, c.n);
        if (c.obj >= 0 && fabsf(c.n.y) < 0.6f && drive > hardest) { hardest = drive; hard_obj = c.obj; hard_n = c.n; }
    }
    for (int it = 0; it < 6; it++)
        for (int k = 0; k < nc; k++) {
            Contact &c = C[k];
            V3 u = v + cross(w, c.r) - c.vo;
            float vn = dot(u, c.n);
            V3 rn = cross(c.r, c.n);
            float kn = 1 + len2(rn) * invI;
            float target = c.vn0 < -0.05f * Dm ? -c.e * c.vn0 : 0;
            target += fmaxf(0, c.d - 0.01f * R) * 4;   // push out of anything it sank into, gently
            float dj = (target - vn) / kn;
            float jn = fmaxf(0, c.jn + dj);
            dj = jn - c.jn;
            c.jn = jn;
            v += c.n * dj;
            w += rn * (dj * invI);
            // friction (this is what makes it roll)
            u = v + cross(w, c.r) - c.vo;
            V3 ut = u - c.n * dot(u, c.n);
            float utl = len(ut);
            if (utl > 1e-7f) {
                V3 tdir = ut * (1 / utl);
                V3 rt = cross(c.r, tdir);
                float kt = 1 + len2(rt) * invI;
                float jt = -utl / kt;
                float lim = c.mu * c.jn;
                float nj = clampf(c.jt + jt, -lim, lim);
                jt = nj - c.jt;
                c.jt = nj;
                v += tdir * jt;
                w += rt * (jt * invI);
            }
        }
    // out of the ground and the walls
    float lift = 0;
    for (int k = 0; k < nc; k++) {
        const Contact &c = C[k];
        if (c.obj == -1) { if (c.d > lift) lift = c.d; }
        else p += c.n * (c.d * 0.5f);
    }
    p.y += lift;
    // propped up on something sticking out and pushing hard without getting anywhere: a growing heave
    // over it (it takes a moment, so the shape still matters, but it never leaves you stuck)
    {
        float along = pl > 0.1f ? (v.x * push.x + v.z * push.z) / pl : 0;
        if (spike_down && pl > 0.5f && along < 0.3f * vmax) stuck_t += dt;
        else stuck_t = fmaxf(0, stuck_t - 2 * dt);
        float k = clampf((stuck_t - 0.15f) / 0.5f, 0, 1);
        if (k > 0) {
            V3 axis = norm(cross(V3(0, 1, 0), push));
            w += axis * (k * 1.2f * g / R * dt);
            v += push * (k * 0.35f * g * dt);
            v.y += k * 0.15f * g * dt;
        }
    }
    // over the edge it was pushing at: up it goes, as fast as it is rolling into it
    if (climb > 0) {
        float vh2 = sqrtf(v.x * v.x + v.z * v.z);
        float up = fmaxf(vh2 * 0.9f, sqrtf(2 * g * climb) * 0.8f);
        if (v.y < up) v.y = up;
    }
    // ---- what it ran into
    if (knock_cd > 0) knock_cd -= dt;
    if (bump_cd > 0) bump_cd -= dt;
    if (hard_obj >= 0) {
        // how hard, against how fast it can roll at all (so it means the same at every size)
        float s = hardest / vmax * 2.8f;
        V3 at_(p - hard_n * R);
        if (s > 2.3f && knock_cd <= 0) {
            int n = 1 + (int)((s - 2.3f) * 2.0f);
            if (n > 9) n = 9;
            knock_cd = 0.35f;
            shake = fminf(1, 0.4f + s * 0.12f);
            event(EV_CRASH, hard_obj, at_, (float)n);
            knock(n, hard_n);
        } else if (s > 0.5f && bump_cd <= 0) {
            bump_cd = 0.18f;
            event(EV_BUMP, hard_obj, at_, s);
            if (s > 0.8f) shake = fmaxf(shake, 0.25f);
        }
    }
    // ---- what it picked up
    for (int k = 0; k < npick; k++)
        if (st[picks[k]] == S_HOME || st[picks[k]] == S_REST || st[picks[k]] == S_LOOSE) attach(picks[k], pick_at[k]);
    step_loose(dt);
    camera(dt);
}

// ================================================================ the CYD's frame
int Sim::pack(uint8_t *out, int cap, uint8_t mode, uint8_t level, uint8_t run)
{
    ClState s;
    memset(&s, 0, sizeof s);
    s.mode = mode; s.level = level; s.run = run;
    s.flags = (uint8_t)((goal_hit ? 1 : 0) | (dash_t > 0 ? 2 : 0) | (in.dash ? 4 : 0) | 8);
    s.t_ms = (uint32_t)(t * 1000);
    s.left_ms = (uint32_t)(fmaxf(0, left) * 1000);
    s.p[0] = p.x; s.p[1] = p.y; s.p[2] = p.z;
    { int16_t t4[4]; q_pack(q, t4); memcpy(s.q, t4, 8); }
    s.R = R;
    s.eye[0] = eye.x; s.eye[1] = eye.y; s.eye[2] = eye.z;
    s.at[0] = at.x; s.at[1] = at.y; s.at[2] = at.z;
    s.view = view;
    s.speed = sqrtf(v.x * v.x + v.z * v.z);
    s.heading = yaw;
    s.D = D(); s.goal = W->L->goal_d;
    s.items = (uint16_t)items;
    s.stars = (uint8_t)stars();
    s.charge = (uint8_t)(charge * 255);
    s.shake = shake;
    memcpy(s.ev, evq, sizeof s.ev);
    s.sup_obj = (uint16_t)(sup_obj < 0 ? 0xFFFF : sup_obj);
    s.sup_y = sup_y;
    s.sup_n[0] = (int8_t)lrintf(sup_n.x * 127); s.sup_n[1] = (int8_t)lrintf(fminf(1, sup_n.y) * 127); s.sup_n[2] = (int8_t)lrintf(sup_n.z * 127);
    int maxrec = (cap - (int)sizeof s) / (int)sizeof(ObjRec);
    if (maxrec > CL_MAXREC) maxrec = CL_MAXREC;
    ObjRec *r = (ObjRec *)(out + sizeof s);
    int n = 0;
    auto put = [&](int i) {
        for (int j = 0; j < n; j++) if (r[j].id == i) return;
        ObjRec &o = r[n++];
        memset(&o, 0, sizeof o);
        o.id = (uint16_t)i;
        o.st = st[i];
        if (st[i] == S_ATT || st[i] == S_LOOSE || st[i] == S_REST) {
            const Dyn &d = pool[dy[i]];
            o.p[0] = d.p.x; o.p[1] = d.p.y; o.p[2] = d.p.z;
            o.k = st[i] == S_ATT ? d.v.x : 0;
            int16_t t4[4]; q_pack(d.q, t4); memcpy(o.q, t4, 8);
        }
    };
    // what is flying moves every frame
    for (int k = 0; k < nloose && n < maxrec / 2; k++) put(loose[(k + cursor) % nloose]);
    // what changed
    while (dhead != dtail && n < maxrec - 2) { put(dirty[dhead]); dhead = (dhead + 1) % 512; }
    // and a sweep over everything that isn't where the level put it, in case a frame was lost
    for (int tries = 0; tries < W->n && n < maxrec; tries++) {
        cursor = (cursor + 1) % (W->n ? W->n : 1);
        if (st[cursor] != S_HOME) { put(cursor); if (n >= maxrec) break; if (tries > 40) break; }
    }
    s.nrec = (uint8_t)n;
    memcpy(out, &s, sizeof s);
    return (int)sizeof s + n * (int)sizeof(ObjRec);
}
