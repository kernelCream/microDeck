#include "phys.h"
#include <math.h>

static const float ACC = 1500;        // pixels/s^2 for a tilt of 1 g (a real marble would be far quicker)
static const float VMAX = 430;
static const float REST = 0.42f;     // walls give back this much of the speed into them
static const float HOLE_R = 7.2f;

void Phys::reset(const World *wd)
{
    w = wd;
    int sx = 1, sy = 1;
    w->find(T_START, 0, &sx, &sy);
    board = 0;
    x = sx * TILE + 8.0f; y = sy * TILE + 8.0f;
    vx = vy = 0;
    q[0] = q[1] = q[2] = 0; q[3] = 1;
    gems = 0;
    gates = false;
    goal_open = w->ngems == 0;
    t = 0;
    st = P_ROLL;
    anim = 0;
    safe_board = 0; safe_x = x; safe_y = y;
    portal_block = 0;
    falls = 0;
}

int Phys::stars() const
{
    float s = t;
    return s <= w->L->par3 ? 3 : s <= w->L->par2 ? 2 : 1;
}

static void ev(Phys &p, int k, float x, float y, int s) { if (p.event) p.event(k, p.board, x, y, s); }

// the marble against a box: pushed out, bounced
static bool box(Phys &p, float bx, float by, float bw, float bh, float bvx, float bvy)
{
    float cx = p.x < bx ? bx : p.x > bx + bw ? bx + bw : p.x;
    float cy = p.y < by ? by : p.y > by + bh ? by + bh : p.y;
    float dx = p.x - cx, dy = p.y - cy, d2 = dx * dx + dy * dy;
    if (d2 >= BALL_R * BALL_R) return false;
    float d = sqrtf(d2), nx, ny;
    if (d < 1e-4f) {   // the centre inside the box: out the shortest way
        float l = p.x - bx, r = bx + bw - p.x, u = p.y - by, dn = by + bh - p.y;
        float m = fminf(fminf(l, r), fminf(u, dn));
        nx = m == l ? -1 : m == r ? 1 : 0;
        ny = m == u ? -1 : m == dn ? 1 : 0;
        d = -m;
    } else { nx = dx / d; ny = dy / d; }
    p.x += nx * (BALL_R - d);
    p.y += ny * (BALL_R - d);
    float rvx = p.vx - bvx, rvy = p.vy - bvy;
    float vn = rvx * nx + rvy * ny;
    if (vn < 0) {
        float impact = -vn;
        rvx -= (1 + REST) * vn * nx;
        rvy -= (1 + REST) * vn * ny;
        // a little scrub along the wall
        float tx = -ny, ty = nx, vt = rvx * tx + rvy * ty;
        rvx -= vt * 0.08f * tx;
        rvy -= vt * 0.08f * ty;
        p.vx = rvx + bvx;
        p.vy = rvy + bvy;
        if (impact > 40) ev(p, EV_HIT, p.x - nx * BALL_R, p.y - ny * BALL_R, (int)fminf(255, impact * 0.6f));
    }
    return true;
}

void Phys::step(float dt, float gx, float gy)
{
    t += dt;
    if (st == P_DONE) return;
    if (st == P_FALL) {
        anim += dt / 0.7f;
        if (anim >= 1) {   // back where it last stood safely; a second for the trouble
            board = safe_board; x = safe_x; y = safe_y; vx = vy = 0;
            st = P_ROLL; anim = 0; falls++;
            t += 2;
            portal_block = w->at(board, (int)(x / TILE), (int)(y / TILE));
        }
        return;
    }
    if (st == P_TRANSIT) {
        anim += dt / 0.28f;
        if (anim >= 1) {
            board = to_board; x = to_x; y = to_y;
            st = P_ROLL; anim = 0;
            safe_board = board; safe_x = x; safe_y = y;
            ev(*this, EV_PORTAL, x, y, 100);
        }
        return;
    }
    if (st == P_GOAL) {
        anim += dt / 0.9f;
        int gxi = 0, gyi = 0;
        for (int b = 0; b < 2; b++) if (w->find(T_GOAL, b, &gxi, &gyi) && b == board) break;
        x += (gxi * TILE + 8 - x) * fminf(1, dt * 6);
        y += (gyi * TILE + 8 - y) * fminf(1, dt * 6);
        if (anim >= 1) { anim = 1; st = P_DONE; }
        t -= dt;   // the clock stopped when it reached the goal
        return;
    }
    // in small steps
    int n = (int)ceilf(dt * 480);
    float h = dt / n;
    for (int k = 0; k < n && st == P_ROLL; k++) {
        int tx = (int)floorf(x / TILE), ty = (int)floorf(y / TILE);
        uint8_t under = w->at(board, tx, ty);
        float ax = gx * ACC, ay = gy * ACC;
        // the surface: how it holds the marble back
        float damp = 0.45f, roll = 11;
        surface = 0;
        if (under == T_ICE) { damp = 0.04f; roll = 3; surface = 1; }
        else if (under == T_SAND) { damp = 4.5f; roll = 90; surface = 2; }
        else if (under >= T_CONV_R && under <= T_CONV_D) {
            static const int8_t DX[4] = {1, -1, 0, 0}, DY[4] = {0, 0, -1, 1};
            ax += DX[under - T_CONV_R] * 700; ay += DY[under - T_CONV_R] * 700;
            surface = 3;
        }
        float sp = sqrtf(vx * vx + vy * vy);
        if (sp > 1e-3f) {
            float f = fminf(sp, roll * h);
            vx -= vx / sp * f; vy -= vy / sp * f;
        }
        vx += ax * h; vy += ay * h;
        vx -= vx * damp * h; vy -= vy * damp * h;
        sp = sqrtf(vx * vx + vy * vy);
        if (sp > VMAX) { vx *= VMAX / sp; vy *= VMAX / sp; }
        // holes: the rim draws it in, the middle takes it
        for (int j = ty - 1; j <= ty + 1; j++)
            for (int i = tx - 1; i <= tx + 1; i++) {
                if (w->at(board, i, j) != T_HOLE) continue;
                float hx = i * TILE + 8.0f - x, hy = j * TILE + 8.0f - y, d = sqrtf(hx * hx + hy * hy);
                if (d < HOLE_R && d > 1e-3f) {
                    float pull = 1100 * (1 - d / HOLE_R);
                    vx += hx / d * pull * h; vy += hy / d * pull * h;
                }
                if (d < 3.6f) {
                    st = P_FALL; anim = 0;
                    x = i * TILE + 8.0f; y = j * TILE + 8.0f;
                    ev(*this, EV_FALL, x, y, 200);
                    return;
                }
            }
        x += vx * h; y += vy * h;
        // walls and closed gates around it
        tx = (int)floorf(x / TILE); ty = (int)floorf(y / TILE);
        for (int j = ty - 1; j <= ty + 1; j++)
            for (int i = tx - 1; i <= tx + 1; i++)
                if (w->solid(board, i, j, gates)) box(*this, i * TILE, j * TILE, TILE, TILE, 0, 0);
        // the moving blocks
        for (int m = 0; m < w->L->nmoves; m++) {
            if (w->L->moves[m].board != board) continue;
            float bx, by, bw, bh, bx2, by2, d1, d2;
            w->block(m, (uint32_t)(t * 1000), &bx, &by, &bw, &bh);
            w->block(m, (uint32_t)(t * 1000) + 10, &bx2, &by2, &d1, &d2);
            box(*this, bx, by, bw, bh, (bx2 - bx) * 100, (by2 - by) * 100);
        }
        // bumpers: a kick
        for (int j = ty - 1; j <= ty + 1; j++)
            for (int i = tx - 1; i <= tx + 1; i++) {
                if (w->at(board, i, j) != T_BUMPER) continue;
                float bx = i * TILE + 8.0f, by = j * TILE + 8.0f, dx = x - bx, dy = y - by, d = sqrtf(dx * dx + dy * dy);
                float rr = 6.5f + BALL_R;
                if (d < rr && d > 1e-3f) {
                    float nx = dx / d, ny = dy / d;
                    x = bx + nx * rr; y = by + ny * rr;
                    float vn = vx * nx + vy * ny;
                    if (vn < 0) { vx -= 2 * vn * nx; vy -= 2 * vn * ny; }
                    vx += nx * 170; vy += ny * 170;
                    ev(*this, EV_BUMP, bx + nx * 6.5f, by + ny * 6.5f, 180);
                }
            }
    }
    // the marble rolls: it turns about the axis across its path
    {
        float wx = -vy / BALL_R, wy = vx / BALL_R;
        float a = sqrtf(wx * wx + wy * wy) * dt;
        if (a > 1e-5f) {
            float s = sinf(a / 2) / (a / dt), c = cosf(a / 2);
            float rx = wx * s, ry = wy * s, rz = 0, rw = c;
            float nx = rw * q[0] + rx * q[3] + ry * q[2] - rz * q[1];
            float ny = rw * q[1] - rx * q[2] + ry * q[3] + rz * q[0];
            float nz = rw * q[2] + rx * q[1] - ry * q[0] + rz * q[3];
            float nw = rw * q[3] - rx * q[0] - ry * q[1] - rz * q[2];
            float l = 1 / sqrtf(nx * nx + ny * ny + nz * nz + nw * nw);
            q[0] = nx * l; q[1] = ny * l; q[2] = nz * l; q[3] = nw * l;
        }
    }
    roll_speed = sqrtf(vx * vx + vy * vy);
    if (st != P_ROLL) return;
    // what's underfoot now
    int tx = (int)floorf(x / TILE), ty = (int)floorf(y / TILE);
    uint8_t under = w->at(board, tx, ty);
    float cx = tx * TILE + 8.0f, cy = ty * TILE + 8.0f, dc = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy));
    int g = w->gem(board, tx, ty);
    if (g >= 0 && !((gems >> g) & 1) && dc < 8) {
        gems |= 1u << g;
        ev(*this, EV_GEM, cx, cy, 200);
        bool all = true;
        for (int i = 0; i < w->ngems; i++) all &= (gems >> i) & 1;
        if (all && !goal_open) { goal_open = true; ev(*this, EV_GOAL_OPEN, cx, cy, 255); }
    }
    if (under == T_SWITCH && !gates && dc < 6) { gates = true; ev(*this, EV_SWITCH, cx, cy, 200); }
    if (under == T_GOAL && goal_open && dc < 6) { st = P_GOAL; anim = 0; vx = vy = 0; ev(*this, EV_GOAL, cx, cy, 255); return; }
    if (under == T_START || under == T_FLOOR) { /* a safe place to come back to after a fall: the last portal or the start */ }
    // the portals: in on one screen, out on the other
    if (portal_block && (under != portal_block || dc > 10)) portal_block = 0;
    if ((under == T_PORTAL_A || under == T_PORTAL_B) && under != portal_block && dc < 5) {
        int ox, oy;
        if (w->find(under, 1 - board, &ox, &oy)) {
            ev(*this, EV_PORTAL, cx, cy, 100);
            st = P_TRANSIT; anim = 0;
            to_board = 1 - board; to_x = ox * TILE + 8.0f; to_y = oy * TILE + 8.0f;
            portal_block = under;
            // out at a fair speed, the way it was going
            float sp = sqrtf(vx * vx + vy * vy);
            if (sp < 60) { float k = sp > 1 ? 60 / sp : 0; vx *= k; vy *= k; }
        }
    }
}
