"""Paints the Nebula table: the playfield, the lit lamps, and a lamp map, for each screen.

Everything is drawn in world units at 3x supersampling and averaged down, so both screens get crisp,
antialiased art at their own pixel density, and the art matches the physics exactly (same geometry).
"""
import math
import numpy as np
from PIL import Image, ImageDraw, ImageFont
import geo

FONT_B = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
FONT_LOGO = "/usr/share/fonts/truetype/ubuntu/Ubuntu-Italic[wdth,wght].ttf"


def box_blur(a, r):
    """Approximate gaussian: three box blurs of radius r (pixels), separable."""
    r = int(max(1, round(r)))
    out = a.astype(np.float32)
    for _ in range(3):
        for ax in (0, 1):
            pad = [(0, 0)] * out.ndim
            pad[ax] = (r + 1, r)
            p = np.pad(out, pad, mode="edge")
            c = np.cumsum(p, axis=ax, dtype=np.float64)
            if ax == 0:
                out = ((c[2 * r + 1:] - c[:-2 * r - 1]) / (2 * r + 1)).astype(np.float32)
            else:
                out = ((c[:, 2 * r + 1:] - c[:, :-2 * r - 1]) / (2 * r + 1)).astype(np.float32)
    return out


# value noise in world coordinates, so the art runs on across the gap between the screens
_rng = np.random.default_rng(7)
_GRID = _rng.random((256, 256)).astype(np.float32)


def vnoise(x, y):
    xi, yi = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = x - xi, y - yi
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    g = _GRID
    a = g[yi & 255, xi & 255]; b = g[yi & 255, (xi + 1) & 255]
    c = g[(yi + 1) & 255, xi & 255]; d = g[(yi + 1) & 255, (xi + 1) & 255]
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy


def fbm(x, y, oct=5):
    s, amp, tot = 0, 1.0, 0
    for o in range(oct):
        s = s + vnoise(x * (2 ** o) + o * 17.3, y * (2 ** o) - o * 9.1) * amp
        tot += amp
        amp *= 0.5
    return s / tot


def C(hexs):
    hexs = hexs.lstrip("#")
    return np.array([int(hexs[i:i + 2], 16) / 255 for i in (0, 2, 4)], np.float32)


class Canvas:
    def __init__(self, wpx, hpx, scale, ox=0.0, oy=0.0, ss=3):
        self.wpx, self.hpx, self.ss = wpx, hpx, ss
        self.W, self.H = wpx * ss, hpx * ss
        self.k = scale * ss
        self.ox, self.oy = ox, oy
        self.img = np.zeros((self.H, self.W, 3), np.float32)
        ys, xs = np.mgrid[0:self.H, 0:self.W].astype(np.float32)
        self.wx = (xs + 0.5) / self.k + ox      # world coordinates of each (supersampled) pixel
        self.wy = (ys + 0.5) / self.k + oy

    def P(self, x, y):
        return ((x - self.ox) * self.k, (y - self.oy) * self.k)

    def u(self, units):
        return units * self.k

    def mask(self, fn):
        m = Image.new("L", (self.W, self.H), 0)
        fn(ImageDraw.Draw(m), self)
        return np.asarray(m, np.float32) / 255

    # shapes (world units)
    def m_poly(self, pts):
        return self.mask(lambda d, c: d.polygon([c.P(*p) for p in pts], fill=255))

    def m_circle(self, x, y, r):
        return self.mask(lambda d, c: d.ellipse([c.P(x - r, y - r), c.P(x + r, y + r)], fill=255))

    def m_ring(self, x, y, r0, r1):
        return np.clip(self.m_circle(x, y, r1) - self.m_circle(x, y, r0), 0, 1)

    def m_lines(self, pts, w):
        def f(d, c):
            P = [c.P(*p) for p in pts]
            d.line(P, fill=255, width=max(1, int(round(c.u(w)))), joint="curve")
            for p in P:
                r = c.u(w) / 2
                d.ellipse([p[0] - r, p[1] - r, p[0] + r, p[1] + r], fill=255)
        return self.mask(f)

    def m_text(self, x, y, text, size, font=FONT_B, anchor="mm", angle=0, variation=None):
        def f(d, c):
            fnt = ImageFont.truetype(font, max(4, int(c.u(size))))
            if variation:
                try:
                    fnt.set_variation_by_name(variation)
                except Exception:
                    pass
            if angle == 0:
                d.text(c.P(x, y), text, font=fnt, fill=255, anchor=anchor)
            else:
                tw = int(c.u(size) * len(text) * 1.2) + 20
                tmp = Image.new("L", (tw, tw), 0)
                ImageDraw.Draw(tmp).text((tw / 2, tw / 2), text, font=fnt, fill=255, anchor="mm")
                tmp = tmp.rotate(angle, resample=Image.BICUBIC)
                px, py = c.P(x, y)
                d.bitmap((px - tw / 2, py - tw / 2), tmp, fill=255)
        return self.mask(f)

    def blur(self, m, r_units):
        return box_blur(m, self.u(r_units) / 2)

    # painting
    def paint(self, m, color, alpha=1.0, img=None):
        img = self.img if img is None else img
        a = (m * alpha)[..., None]
        col = color if isinstance(color, np.ndarray) and color.ndim == 3 else np.asarray(color, np.float32)
        img *= (1 - a)
        img += a * col
        return img

    def glow(self, m, color, amount=1.0, img=None):
        img = self.img if img is None else img
        img += (m * amount)[..., None] * np.asarray(color, np.float32)
        return img

    def shade(self, m, f, img=None):   # darken by f where m
        img = self.img if img is None else img
        img *= (1 - m * f)[..., None]
        return img

    def bevel(self, m, r_units, base, spec=0.9, light=(-0.55, -0.83), contrast=3.2):
        """A raised, lit surface from a mask: chrome rails, rubber, plastic edges. Returns an RGB array."""
        h = self.blur(m, r_units)
        gy, gx = np.gradient(h)
        g = (-(gx * light[0] + gy * light[1])) * self.u(r_units) * contrast
        shade = np.clip(0.62 + g, 0.05, 2.0)
        col = np.asarray(base, np.float32)[None, None, :] * np.clip(shade, 0, 1.25)[..., None]
        hl = np.clip(shade - 1.0, 0, 1) ** 1.5 * spec
        col += hl[..., None]
        return col

    def out(self, img=None):
        img = self.img if img is None else img
        a = np.clip(img, 0, 1)
        ss = self.ss
        a = a.reshape(self.hpx, ss, self.wpx, ss, 3).mean(axis=(1, 3))
        return a

    def down(self, m):
        ss = self.ss
        return m.reshape(self.hpx, ss, self.wpx, ss).mean(axis=(1, 3))


# ---------------------------------------------------------------- the pieces
def nebula(cv):
    x, y = cv.wx, cv.wy
    t = np.clip(y / 900, 0, 1)[..., None]
    base = C("070a1c") * (1 - t) + C("120a2a") * t
    n1 = fbm(x / 260 + 3, y / 260 + 1)
    n2 = fbm(x / 170 + 11, y / 190 + 7)
    n3 = fbm(x / 90 + 5, y / 90 + 2, 4)
    mag = np.clip((n1 - 0.42) * 2.6, 0, 1) ** 1.6
    teal = np.clip((n2 - 0.47) * 2.8, 0, 1) ** 1.8
    dust = np.clip((n3 - 0.5) * 2, 0, 1)
    img = base + mag[..., None] * C("7a1f8e") * 0.55 + teal[..., None] * C("106a8a") * 0.5
    img += (mag * dust)[..., None] * C("ff4fa8") * 0.18 + (teal * dust)[..., None] * C("4fe0ff") * 0.12
    # a spiral galaxy, softly, behind the pop bumpers
    gx, gy = x - 290, (y - 228) * 1.35
    r = np.sqrt(gx * gx + gy * gy) + 1e-3
    ang = np.arctan2(gy, gx)
    arms = 0.5 + 0.5 * np.cos(2 * ang - np.log(r) * 4.2)
    fall = np.exp(-r / 120)
    img += (arms ** 3 * fall)[..., None] * C("9a7cff") * 0.42 + (np.exp(-r / 26))[..., None] * C("ffe6c0") * 0.5
    cv.img[:] = img
    # stars, fixed to the world
    rng = np.random.default_rng(3)
    n = 1400
    sx = rng.random(n) * 760 - 60
    sy = rng.random(n) * 1250 - 40
    sb = rng.random(n) ** 3
    for i in range(n):
        if not (cv.ox - 10 < sx[i] < cv.ox + cv.wpx / cv.k * cv.ss + 10 and cv.oy - 10 < sy[i] < cv.oy + cv.hpx / cv.k * cv.ss + 10):
            continue
        px, py = cv.P(sx[i], sy[i])
        r = (0.6 + sb[i] * 1.6) * cv.ss / 3 * 1.6
        x0, x1 = int(max(0, px - r * 4)), int(min(cv.W, px + r * 4 + 1))
        y0, y1 = int(max(0, py - r * 4)), int(min(cv.H, py + r * 4 + 1))
        if x1 <= x0 or y1 <= y0:
            continue
        yy, xx = np.mgrid[y0:y1, x0:x1]
        d2 = ((xx - px) ** 2 + (yy - py) ** 2) / (r * r)
        v = np.exp(-d2 * 1.5) * (0.35 + 0.9 * sb[i])
        if sb[i] > 0.55:   # a sparkle
            v += (np.exp(-((xx - px) / r) ** 2 * 0.3 - ((yy - py) / r) ** 2 * 6) + np.exp(-((yy - py) / r) ** 2 * 0.3 - ((xx - px) / r) ** 2 * 6)) * 0.35 * sb[i]
        tint = C("ffffff") if i % 3 else (C("bcd6ff") if i % 2 else C("ffd9b0"))
        cv.img[y0:y1, x0:x1] += v[..., None] * tint


def drop_shadow(cv, m, dx=3.5, dy=5, r=3.5, f=0.55):
    s = np.roll(np.roll(m, int(cv.u(dy)), 0), int(cv.u(dx)), 1)
    cv.shade(cv.blur(s, r), f)


def chrome(cv, m, r=1.6, tint="c8d2e6"):
    drop_shadow(cv, m)
    col = cv.bevel(m, r, C(tint), spec=1.0)
    cv.paint(m, col)


def rubber(cv, m, r=1.2):
    drop_shadow(cv, m, 2, 3, 2.5, 0.45)
    col = cv.bevel(m, r, C("2a2630"), spec=0.35)
    cv.paint(m, col)


class Lamps:
    """Each lamp's lit look: light it adds (glow, additive over the finished art) and a part it replaces
    (the insert's window, a lit cap, a dropped target). The map says which lamp owns each pixel."""
    def __init__(self, cv):
        self.cv = cv
        self.over = []    # (id, add, rep, rep_alpha)
        self.late = []    # paints that sit on top of the lamps too (labels)

    def light(self, ident, add=None, rep=None, rep_a=None):
        H, W = self.cv.img.shape[:2]
        if add is None:
            add = np.zeros((H, W, 3), np.float32)
        if rep_a is None:
            rep_a = np.zeros((H, W), np.float32)
            rep = np.zeros((H, W, 3), np.float32)
        self.over.append((ident, add.astype(np.float32), np.asarray(rep, np.float32), np.clip(rep_a, 0, 1)))

    def insert(self, ident, m, color, glow_r=7, glow_k=0.9, hot=0.6):
        """An insert in the playfield: off, a dim tinted window; on, it blazes and glows."""
        cv = self.cv
        col = np.asarray(color, np.float32)
        cv.paint(m, col * 0.2 + 0.03, 0.92)
        rim = np.clip(cv.blur(m, 0.6) - m, 0, 1) * 2.5
        cv.paint(np.clip(rim, 0, 1), col * 0.45, 0.4)
        core = cv.blur(m, 1.4)
        rep = col[None, None, :] * 0.92 + (np.clip(core - 0.5, 0, 1) * 2 * hot)[..., None]
        g = cv.blur(m, glow_r) * glow_k
        self.light(ident, add=g[..., None] * col * 1.2, rep=rep, rep_a=m)

    def build(self):
        cv = self.cv
        lit = cv.img.copy()
        best = np.zeros(cv.img.shape[:2], np.float32)
        owner = np.zeros(cv.img.shape[:2], np.int32)
        for ident, add, rep, ra in self.over:
            lit = lit * (1 - ra[..., None]) + rep * ra[..., None] + add
            w = np.maximum(ra, add.max(axis=2) * 2)
            take = w > np.maximum(best, 0.04)
            owner[take] = ident
            best = np.maximum(best, w)
        for m, col, a in self.late:
            lit = lit * (1 - (m * a)[..., None]) + (m * a)[..., None] * col
        return lit, owner


def star_pts(x, y, r0, r1, n=5, rot=-90):
    pts = []
    for i in range(n * 2):
        r = r1 if i % 2 == 0 else r0
        a = math.radians(rot + i * 180 / n)
        pts.append((x + r * math.cos(a), y + r * math.sin(a)))
    return pts


def arrow_pts(x, y, w, h, up=True, ang=0):
    pts = [(0, -h / 2), (w / 2, -h / 2 + w * 0.5), (w * 0.28, -h / 2 + w * 0.5), (w * 0.28, h / 2), (-w * 0.28, h / 2),
           (-w * 0.28, -h / 2 + w * 0.5), (-w / 2, -h / 2 + w * 0.5)]
    if not up:
        pts = [(px, -py) for px, py in pts]
    c, s = math.cos(math.radians(ang)), math.sin(math.radians(ang))
    return [(x + px * c - py * s, y + px * s + py * c) for px, py in pts]


def planet(cv, x, y, r, kind, lit):
    """A pop bumper's cap: a little lit planet."""
    m = cv.m_circle(x, y, r)
    dx, dy = (cv.wx - x) / r, (cv.wy - y) / r
    z = np.sqrt(np.clip(1 - dx * dx - dy * dy, 0, 1))
    L = np.array([-0.5, -0.65, 0.58]); L /= np.linalg.norm(L)
    diff = np.clip(dx * L[0] + dy * L[1] + z * L[2], 0, 1)
    if kind == 0:     # a ringed gas giant: amber bands
        band = 0.5 + 0.5 * np.sin((dy * 1.0 + dx * 0.25) * 11 + fbm(cv.wx / 9, cv.wy / 9, 3) * 3)
        col = C("e0a050")[None, None] * (1 - band[..., None]) + C("fff0c8")[None, None] * band[..., None]
    elif kind == 1:   # a red world
        n = fbm(cv.wx / 6 + 3, cv.wy / 6, 4)
        col = C("c0402a")[None, None] * (1 - n[..., None]) + C("ff9a6a")[None, None] * n[..., None]
    else:             # an ocean world
        n = fbm(cv.wx / 7 + 9, cv.wy / 7 + 4, 4)
        land = np.clip((n - 0.52) * 6, 0, 1)
        col = C("1c6cd8")[None, None] * (1 - land[..., None]) + C("5ed06a")[None, None] * land[..., None]
        col += (np.clip(fbm(cv.wx / 4, cv.wy / 4, 3) - 0.6, 0, 1) * 2)[..., None] * 0.6
    k = (0.28 + 0.95 * diff)[..., None] if lit else (0.10 + 0.42 * diff)[..., None]
    rgb = col * k
    rim = np.clip(1 - z, 0, 1) ** 3
    rgb += rim[..., None] * (C("9ad8ff") * (0.6 if lit else 0.2))
    spec = np.clip(dx * L[0] + dy * L[1] + z * L[2], 0, 1) ** 40
    rgb += spec[..., None] * (0.9 if lit else 0.35)
    return m, rgb


def gate_glow(cv, x0, x1, y, d):
    """A soft cool light at a screen's edge, over the way through to the other screen (d: -1 the light rises
    from a lower edge, +1 it falls from an upper one)."""
    e = np.clip(1 - (cv.wy - y) * d / 22.0, 0, 1) * ((cv.wy - y) * d <= 0)
    side = np.clip((cv.wx - x0) / 24, 0, 1) * np.clip((x1 - cv.wx) / 24, 0, 1)
    k = e * e * side * 0.30
    cv.glow(k, C("5ab8ff"))


# ---------------------------------------------------------------- the upper table
def paint_top():
    cv = Canvas(320, 240, geo.TOP_PX)
    nebula(cv)
    lamps = Lamps(cv)
    L = LAMP

    # the shooter lane floor, and the orbit lanes: a darker, cooler path
    lane = cv.m_poly([(560, 196), (596, 196), (596, 450), (560, 450)])
    cv.shade(lane, 0.45)
    for x0, x1, y1 in ((16, 64, geo.ORB_L_END + 8), (516, 560, geo.ORB_R_END + 8)):
        m = cv.m_poly([(x0, 190), (x1, 190), (x1, y1), (x0, y1)])
        cv.shade(m, 0.25)
        cv.paint(m, C("1a3a7a"), 0.18)
    # the black hole: an accretion disk round a dark saucer
    sx, sy = geo.SAUCER
    disk = np.zeros(cv.img.shape[:2], np.float32)
    dx, dy = cv.wx - sx, (cv.wy - sy) * 2.2
    rr = np.sqrt(dx * dx + dy * dy)
    ring = np.exp(-((rr - 34) / 9) ** 2)
    swirl = 0.6 + 0.4 * np.sin(np.arctan2(dy, dx) * 3 + rr * 0.25)
    disk = ring * swirl
    cv.glow(disk * 0.55, C("ff7a2a"))
    cv.glow(cv.blur(disk, 6) * 0.5, C("ff4a8a"))
    hole = cv.m_circle(sx, sy, 15)
    lens = cv.m_ring(sx, sy, 15, 19)
    cv.glow(cv.blur(lens, 1.5) * 0.9, C("ffd38a"))
    cv.paint(cv.blur(hole, 1.2), C("000000"), 1)
    hot = ring * swirl * (1 - hole)
    lamps.light(L["HOLE"], add=hot[..., None] * C("ffb04a") * 1.3 + cv.blur(hot, 8)[..., None] * C("ff5a9a") * 0.8)

    # inserts
    for i, x in enumerate(geo.LANE_X):   # stars in the top lanes
        lamps.insert(L["LANE%d" % i], cv.m_poly(star_pts(x, 121, 4.5, 11)), C("ffd23a"))
    lamps.insert(L["LORB"], cv.m_poly(arrow_pts(40, 252, 22, 34)), C("3ae0ff"))
    lamps.insert(L["RORB"], cv.m_poly(arrow_pts(538, 252, 22, 34)), C("3ae0ff"))
    lamps.insert(L["SPIN"], cv.m_circle(40, 322, 7), C("6aff8a"))
    lamps.insert(L["SHOOT"], cv.m_poly(arrow_pts(578, 300, 18, 30)), C("ffffff"), glow_k=0.6)
    for i, (y0, y1) in enumerate(geo.STANDUPS):
        lamps.insert(L["STAND%d" % i], cv.m_circle(492, (y0 + y1) / 2, 6), C("ffe14a"))
    lamps.insert(L["DROPS"], cv.m_poly(arrow_pts(130, 250, 18, 30, ang=-90)), C("ff8a2a"))
    lamps.insert(L["LOCK"], cv.m_poly(arrow_pts(392, 344, 20, 30, ang=-25)), C("4aff7a"))
    lamps.insert(L["JACKPOT"], cv.m_poly(arrow_pts(448, 344, 20, 30, ang=25)), C("ff3a5a"))
    lamps.insert(L["MYSTERY"], cv.m_circle(420, 252, 9), C("c06aff"))
    XS = [geo.GATE_C + (i - 1.5) * 37 for i in range(4)]   # bonus multipliers, between the slings
    for i, x in enumerate(XS):
        lamps.insert(L["X%d" % (i + 2)], cv.m_circle(x, 374, 12), C("ff9a3a"), glow_r=6)
    lamps.insert(L["EB"], cv.m_poly(star_pts(geo.GATE_C, 318, 6, 14, 6)), C("ff5ad0"))

    # labels under the inserts (painted, always on)
    def label(x, y, t, size, col="d8e4ff", a=0.85, angle=0):
        cv.paint(cv.m_text(x, y, t, size, angle=angle), C(col), a)
    for i in range(4):
        m = cv.m_text(XS[i], 374, "%dX" % (i + 2), 9.5)
        cv.paint(m, C("ffd0a0"), 0.55)
        lamps.late.append((m, C("3a1400"), 0.9))
    label(392, 367, "LOCK", 8.5, "a8ffc0")
    label(448, 367, "JACKPOT", 7.5, "ffb0bc")
    label(420, 236, "MYSTERY", 7.5, "e0c0ff")
    label(geo.GATE_C, 337, "EXTRA BALL", 7, "ffc0ee")
    label(40, 340, "SUPER", 6, "b0ffc8")
    label(40, 278, "ORBIT", 6.5, "a0f0ff")
    label(538, 278, "ORBIT", 6.5, "a0f0ff")
    label(578, 330, "LAUNCH", 6.5, "ffffff", 0.7)
    label(420, 330, "BLACK HOLE", 7.5, "ffc890", 0.9)

    # the aprons under the two diagonals (where no ball goes): dark metal with a lit edge, like the
    # Cardputer's; the logo along the right one
    for pts in ([geo.L_DIAG[0], geo.L_DIAG[1], (0, 460), (0, geo.L_DIAG[0][1])],
                [geo.R_DIAG[0], geo.R_DIAG[1], (geo.R_DIAG[1][0], 460), (560, 460)]):
        m = cv.m_poly(pts)
        drop_shadow(cv, m, 2, 4, 4, 0.5)
        cv.paint(m, cv.bevel(m, 3, C("2a2e44"), spec=0.4))
        cv.glow(np.clip(m - cv.blur(m, 0.8), 0, 1) * 2.0, C("6a8aff"))
    (ax, ay), (bx, by) = geo.R_DIAG
    ang = math.degrees(math.atan2(by - ay, ax - bx))   # (the diagonal rises to the right: turned anticlockwise)
    lx, ly = 474, 418
    lm = cv.m_text(lx, ly, "NEBULA", 27, FONT_LOGO, angle=ang, variation="ExtraBold Italic")
    cv.glow(cv.blur(lm, 5) * 0.7, C("b04aff"))
    grad = (np.clip((cv.wy - (ly - 30)) / 60, 0, 1))[..., None]
    lc = C("7af0ff") * (1 - grad) + C("ff5ad8") * grad
    cv.paint(cv.blur(lm, 0.8), C("0a0418"), 0.9)
    cv.paint(lm, lc, 1)

    # the gate: a soft light along the screen's lower edge where the ball goes across (as in Rollaway)
    gate_glow(cv, geo.GATE_L + 3, geo.GATE_R - 3, geo.TOP_H, -1)

    # slingshot plastics
    for i, (a, b, c) in enumerate(geo.SLINGS):
        inset = [(a[0] + (6 if i == 0 else -6), a[1] + 14), (b[0] + (6 if i == 0 else -6), b[1] - 4), (c[0] + (-12 if i == 0 else 12), c[1] - 6)]
        m = cv.m_poly(inset)
        drop_shadow(cv, m, 4, 6, 4, 0.5)
        col = C("2ad0ff") if i == 0 else C("ff4ad0")
        cv.paint(m, col * 0.35 + 0.02, 0.75)
        edge = np.clip(m - cv.blur(m, 1.2), 0, 1) * 2.5
        cv.glow(np.clip(edge, 0, 1) * 0.7, col)
        rgb = cv.img * 0.3 + col * 0.85 + 0.15
        g = cv.blur(m, 9)
        lamps.light(L["SLING%d" % i], add=(g * (1 - m))[..., None] * col * 0.8, rep=rgb, rep_a=m)
    # flashers in the top corners (outside the playfield): domes that throw light on events
    for i, (x, y, col) in enumerate(((38, 82, C("ff3a3a")), (574, 82, C("3a8aff")))):
        m = cv.m_circle(x, y, 13)
        drop_shadow(cv, m)
        dome = cv.bevel(m, 3, col * 0.45, spec=0.7)
        cv.paint(m, dome)
        g = cv.blur(cv.m_circle(x, y, 30), 40)
        lamps.light(L["FLASH%d" % i], add=(g * (1 - m))[..., None] * col * 1.6, rep=dome * 0.5 + col * 0.9 + 0.25, rep_a=m)

    # rails and guides: chrome
    rails = np.zeros(cv.img.shape[:2], np.float32)
    rubbers = np.zeros(cv.img.shape[:2], np.float32)
    for ax, ay, bx, by, t, mat, ident in geo.segs:
        if mat in (geo.RAIL,):
            rails = np.maximum(rails, cv.m_lines([(ax, ay), (bx, by)], t * 2))
        elif mat == geo.SLING:
            rubbers = np.maximum(rubbers, cv.m_lines([(ax, ay), (bx, by)], t * 2 + 1))
    for x, y, r, mat, ident in geo.circs:
        if mat == geo.POST:
            rubbers = np.maximum(rubbers, cv.m_circle(x, y, r + 1))
    # the outer wall is wider: the cabinet's side rails
    rails = np.maximum(rails, cv.m_lines(geo.OUTER, 9))
    chrome(cv, rails)
    rubber(cv, rubbers)
    # metal posts' caps on the rubbers
    for x, y, r, mat, ident in geo.circs:
        if mat == geo.POST:
            cap = cv.m_circle(x, y, max(1.8, r * 0.45))
            cv.paint(cap, cv.bevel(cap, 0.8, C("e8ecf4")))
    # the one-way gate: a thin wire
    gate = cv.m_lines([(560, 200), (596, 200)], 2)
    cv.paint(gate, C("9aa4b8"), 0.9)
    # the spinner's bracket across the left orbit
    br = cv.m_lines([(18, geo.SPINNER_Y), (62, geo.SPINNER_Y)], 2.2)
    cv.paint(br, C("8890a0"), 0.9)
    for x in (18, 62):
        p = cv.m_circle(x, geo.SPINNER_Y, 3.5)
        cv.paint(p, cv.bevel(p, 1, C("c0c8d8")))

    # the drop target bank: a metal block with three targets
    blk = cv.m_poly([(64, 192), (104, 192), (104, 308), (64, 308)])
    drop_shadow(cv, blk)
    cv.paint(blk, cv.bevel(blk, 2.5, C("3a4260"), spec=0.5))
    for i, (y0, y1) in enumerate(geo.DROPS):
        t = cv.m_poly([(98, y0 + 1), (108, y0 + 1), (108, y1 - 1), (98, y1 - 1)])
        cv.paint(t, cv.bevel(t, 1.2, C("ff7a1a"), spec=0.8))
        st = cv.m_poly([(101, y0 + 4), (105, y0 + 4), (105, y1 - 4), (101, y1 - 4)])
        cv.paint(st, C("fff2d8"), 0.8)
        # down: a dark slot where it was
        slot = cv.m_poly([(97, y0), (109, y0), (109, y1), (97, y1)])
        rgb = cv.img * 0.15 + C("0a0a14") * 0.85
        rgb = np.where(cv.m_poly([(97, y0), (99.5, y0), (99.5, y1), (97, y1)])[..., None] > 0.5, C("ff7a1a") * 0.6, rgb)
        lamps.light(L["DROP%d" % i], rep=rgb, rep_a=slot)
    # standups
    for i, (y0, y1) in enumerate(geo.STANDUPS):
        t = cv.m_poly([(507, y0), (513, y0), (513, y1), (507, y1)])
        cv.paint(t, cv.bevel(t, 1.0, C("ffd84a")))

    # pop bumpers: a chrome skirt and a planet cap
    for i, (x, y) in enumerate(geo.BUMPERS):
        R = geo.BUMPER_R
        sk = cv.m_circle(x, y, R + 1)
        drop_shadow(cv, sk, 4, 6, 5, 0.6)
        cv.paint(sk, cv.bevel(sk, 2.5, C("aeb8d0")))
        rubr = cv.m_ring(x, y, R - 4, R + 1)
        cv.paint(rubr, cv.bevel(rubr, 1.2, C("30283a"), spec=0.3))
        m, rgb = planet(cv, x, y, R - 5, i, False)
        cv.paint(m, rgb)
        if i == 0:   # the gas giant's ring
            ringm = np.clip(cv.mask(lambda d, c: d.ellipse([c.P(x - R - 2, y - 5), c.P(x + R + 2, y + 5)], outline=255, width=max(1, int(c.u(2))))) - cv.m_circle(x, y - 2, R - 5) * (cv.wy < y), 0, 1)
            cv.paint(ringm, C("f0d8a0"), 0.75)
        m2, rgb2 = planet(cv, x, y, R - 5, i, True)
        halo = cv.blur(cv.m_circle(x, y, R + 4), 8)
        rep, ra = rgb2, m2
        if i == 0:
            ra = np.maximum(m2, ringm * 0.9)
            rep = np.where(ringm[..., None] > m2[..., None], C("fff0c0"), rgb2)
        lamps.light(L["BUMP%d" % i], add=(halo * (1 - sk))[..., None] * C("bfa8ff") * 1.0, rep=rep, rep_a=ra)

    # the score display's panel along the top
    dmd = cv.m_poly([(0, 0), (600, 0), (600, geo.DMD_H), (0, geo.DMD_H)])
    cv.paint(dmd, C("050302"), 1)
    bez = cv.m_lines([(0, geo.DMD_H + 1), (600, geo.DMD_H + 1)], 2.5)
    cv.paint(bez, cv.bevel(bez, 1, C("8890a8")))

    lit, owner = lamps.build()
    return cv, lit, owner


# ---------------------------------------------------------------- the lower table
def paint_bottom(ox, oy):
    cv = Canvas(240, 135, geo.BOT_PX, ox, oy)
    nebula(cv)
    lamps = Lamps(cv)
    L = LAMP
    T = lambda p: (p[0] + ox, p[1] + oy)
    # the apron below the flippers: dark metal with a lit edge
    ap_l = [T((0, 92)), T((52, 76)), T((92, 112)), T((92, 160)), T((0, 160))]
    ap_r = [T((275, 92)), T((223, 76)), T((183, 112)), T((183, 160)), T((275, 160))]
    for pts in (ap_l, ap_r):
        m = cv.m_poly(pts)
        drop_shadow(cv, m, 2, 4, 4, 0.5)
        cv.paint(m, cv.bevel(m, 3, C("2a2e44"), spec=0.4))
        cv.glow(np.clip(m - cv.blur(m, 0.8), 0, 1) * 2.0, C("6a8aff"))
    # the drain between: deep space
    drain = cv.m_poly([T((92, 120)), T((183, 120)), T((183, 160)), T((92, 160))])
    cv.shade(cv.blur(drain, 6), 0.55)
    cv.paint(cv.m_text(ox + 26, oy + 132, "NEBULA", 11, FONT_LOGO, variation="ExtraBold Italic"), C("8a9aff"), 0.8)
    cv.paint(cv.m_text(ox + 249, oy + 132, "TINYDECK", 6.5, FONT_B), C("8a9aff"), 0.6)
    lamps.insert(L["B_AGAIN"], cv.m_poly(star_pts(ox + 137.5, oy + 138, 5, 12)), C("ff5ad0"))
    cv.paint(cv.m_text(ox + 137.5, oy + 152, "SHOOT AGAIN", 5.5), C("ffc0ee"), 0.7)
    lamps.insert(L["B_INL"], cv.m_poly(arrow_pts(ox + 20, oy + 22, 12, 18, up=False)), C("3ae0ff"), glow_r=4)
    lamps.insert(L["B_INR"], cv.m_poly(arrow_pts(ox + 255, oy + 22, 12, 18, up=False)), C("3ae0ff"), glow_r=4)
    gate_glow(cv, ox + 7, ox + 268, oy, 1)
    # flipper bases (the flippers themselves are drawn live)
    for f in geo.FLIPPERS:
        m = cv.m_circle(ox + f["px"], oy + f["py"], f["r0"] + 3)
        cv.shade(cv.blur(m, 2), 0.5)
    rails = np.zeros(cv.img.shape[:2], np.float32)
    for ax, ay, bx, by, t, mat, ident in geo.bsegs:
        rails = np.maximum(rails, cv.m_lines([T((ax, ay)), T((bx, by))], t * 2))
    chrome(cv, rails, r=1.2)
    lit, owner = lamps.build()
    return cv, lit, owner


LAMP_NAMES = ["NONE", "LANE0", "LANE1", "LANE2", "BUMP0", "BUMP1", "BUMP2", "DROP0", "DROP1", "DROP2", "DROPS",
              "LOCK", "JACKPOT", "MYSTERY", "HOLE", "LORB", "RORB", "SPIN", "STAND0", "STAND1", "X2", "X3", "X4", "X5",
              "EB", "SLING0", "SLING1", "FLASH0", "FLASH1", "SHOOT", "B_AGAIN", "B_INL", "B_INR"]
LAMP = {n: i for i, n in enumerate(LAMP_NAMES)}
