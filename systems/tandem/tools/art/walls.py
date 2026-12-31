"""The wallpapers, painted with numpy at three times the size and brought down: walls() -> [(name, 320 x 240 x 3 floats 0..1)]."""
import numpy as np
W, H, S = 320, 240, 3
X, Y = np.meshgrid((np.arange(W * S) + .5) / S, (np.arange(H * S) + .5) / S)

def rgb(h): return np.array([(h >> 16 & 255), (h >> 8 & 255), (h & 255)], float) / 255
def lin(c): return np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4)
def srgb(c): c = np.clip(c, 0, 1); return np.where(c <= .0031308, c * 12.92, 1.055 * c ** (1 / 2.4) - .055)
M1 = np.array([[.4122214708, .5363325363, .0514459929], [.2119034982, .6806995451, .1073969566], [.0883024619, .2817188376, .6299787005]])
M2 = np.array([[.2104542553, .7936177850, -.0040720468], [1.9779984951, -2.4285922050, .4505937099], [.0259040371, .7827717662, -.8086757660]])
def lab(h): return M2 @ np.cbrt(M1 @ lin(rgb(h)))
def unlab(c): return np.clip((((c @ np.linalg.inv(M2).T) ** 3) @ np.linalg.inv(M1).T), 0, None)   # linear light
def ramp(t, stops):
    """Colours along t, blended in Oklab: no grey in the middle of blue to orange."""
    at = [s[0] for s in stops]; c = np.array([lab(s[1]) for s in stops])
    return unlab(np.stack([np.interp(t, at, c[:, i]) for i in range(3)], -1))
def mix(a, b, t): return a + (b - a) * np.clip(t, 0, 1)[..., None]
def flat(h): return lin(rgb(h))
def sstep(a, b, x): x = np.clip((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x)
def small(c): return srgb(c.reshape(H, S, W, S, 3).mean((1, 3)))

def noise(seed, x, y):
    r = np.random.default_rng(seed).random((256, 256))
    xi, yi = np.floor(x).astype(int), np.floor(y).astype(int); fx, fy = x - xi, y - yi
    fx, fy = fx ** 3 * (fx * (fx * 6 - 15) + 10), fy ** 3 * (fy * (fy * 6 - 15) + 10)
    g = lambda a, b: r[(yi + b) % 256, (xi + a) % 256]
    return (g(0, 0) * (1 - fx) + g(1, 0) * fx) * (1 - fy) + (g(0, 1) * (1 - fx) + g(1, 1) * fx) * fy
def fbm(seed, x, y, n=5, k=.5):
    v = a = 0; w = 1
    for o in range(n): v = v + w * noise(seed + o, x * 2 ** o + o * 17.3, y * 2 ** o + o * 5.1); a += w; w *= k
    return v / a

def flow():
    """Sheets of silk, one over the other, lit along their edges."""
    c = ramp(Y / H + (X - 160) / 900, [(0, 0x0B1446), (.5, 0x1B2C8C), (1, 0x2A3FB8)])
    L = [(62, 26, .0125, .3, 0x2336B8, 0x4B6BFF, 0x16207A), (98, 30, .0118, 1.7, 0x5A3DF0, 0x9A6BFF, 0x3420A0), (134, 28, .0135, 3.0, 0xD63CC8, 0xFF7AD0, 0x7A1E9E), (170, 24, .0128, 4.5, 0xFF5A6E, 0xFF9A7A, 0xB02078), (206, 20, .0140, 5.8, 0xFF9A3C, 0xFFD27A, 0xE0464E)]
    for i, (base, amp, f, ph, mid, hi, lo) in enumerate(L):
        e = base + amp * np.sin(X * f + ph) + amp * .35 * np.sin(X * f * 2.1 + ph * 1.7) - (X - 160) * .20
        slope = np.gradient(e, axis=1) * S
        d = (Y - e) / np.sqrt(1 + slope ** 2)
        c = c * (1 - .50 * np.exp(-np.clip(-d, 0, None) / 13) * (d < 0))[..., None]            # its shadow on what's behind
        t = np.clip(d / 74, 0, 1)
        own = ramp(t, [(0, hi), (.22, mid), (1, lo)])
        sheen = np.exp(-((d - 16 - 9 * np.sin(X * .021 + ph)) / 9) ** 2) * (.5 + .5 * np.sin(X * .017 + ph * 2)) * .30
        own = own + sheen[..., None] * flat(hi) + (np.exp(-d.clip(0) / 1.3) * .35)[..., None] * flat(0xFFFFFF)
        c = mix(c, own, d * S * .5 + .5)
    return c

def ridge(x, seed, n=7, k=.5): return fbm(seed, x, x * 0 + seed * .37, n, k)
def peaks():
    """Mountains at sunset over a still lake."""
    hor = 158.0
    def scene(Y):
        c = ramp(Y / hor, [(0, 0x1B1A5E), (.28, 0x4B2E9E), (.52, 0xB43FA6), (.74, 0xFF6E7A), (.90, 0xFFB26B), (1, 0xFFE0A0)])
        d = np.hypot(X - 214, Y - 118)
        c = c + (np.exp(-d / 60) * .32)[..., None] * flat(0xFFB070)
        c = mix(c, flat(0xFFF3D0), (17 - d) * S + .5)
        cl = fbm(90, X * .011, Y * .055, 5); m = sstep(.52, .80, cl) * sstep(20, 60, Y) * sstep(150, 100, Y)
        c = mix(c, flat(0xFFB0A0), m * .55)
        for i, (base, amp, f, far, near) in enumerate([(132, 62, .0125, 0xB45AB0, 0xD9789E), (146, 66, .016, 0x6E3A98, 0xA04C9C), (160, 54, .021, 0x35236E, 0x5A2F80)]):
            e = base - amp * (ridge(X * f + 3.1 * i, 11 + i * 5, 6, .44) - .28) * 1.6
            q = np.clip(Y - e, 0, None); lean = X + q * .55 * np.sin(X * .05 + i)                      # spurs that run down from the crest
            lit = sstep(.36, .64, fbm(50 + i, lean * .055, q * .018, 4, .45)) * np.exp(-q / 70)
            k = mix(np.broadcast_to(flat(far), c.shape), flat(near), lit)
            k = mix(k, flat(0xFFA08A), sstep(hor - 34, hor, Y) * (.45 - i * .14))      # haze at its feet
            c = mix(c, k, (Y - e) * S * .6 + .5)
        return c
    up = scene(np.minimum(Y, hor))
    r = hor + (hor - Y) * 1.25 + (fbm(70, X * .02, Y * .35, 3) - .5) * 6 * sstep(hor, H, Y)
    down = scene(np.clip(r, 0, hor))
    down = mix(down * .74, flat(0x241A66), sstep(hor, H + 30, Y) * .62)
    rip = (fbm(77, X * .03, Y * .9, 3) - .5) * sstep(hor, hor + 30, Y)
    c = np.where((Y < hor)[..., None], up, down * (1 + rip[..., None] * .5))
    return c + (np.exp(-np.abs(Y - hor) / .8) * .18)[..., None] * flat(0xFFE0C0)

def coast():
    """The sea from above: deep water, the shallows, foam and sand."""
    n = fbm(3, X * .012, Y * .012, 5); e = 228 - X * .17 + 20 * np.sin(X * .0135 + .6) + (n - .5) * 46
    d = (Y - e)                                                 # + on the beach
    sea = ramp(-d, [(0, 0x9BF3E2), (16, 0x3FDCCB), (48, 0x10AFC4), (100, 0x0B72B4), (170, 0x123F92), (240, 0x122B6E)])
    ca = np.abs(fbm(21, X * .05 + n * 2, Y * .05, 4) - .5)       # light on the bottom
    sea = sea * (1 + (.34 * np.exp(-ca * 26) * sstep(90, 8, -d))[..., None])
    sea = sea * (.92 + .16 * fbm(33, X * .03, Y * .10, 4))[..., None]
    sand = ramp(d, [(0, 0xD9A86C), (14, 0xF2CE96), (60, 0xFFE3B4), (120, 0xFFEBC6)]) * (.95 + .10 * fbm(44, X * .35, Y * .35, 3))[..., None]
    c = mix(sea, sand, d * S * .3 + .5)
    for off, w, a, s in ((-1, 3.4, .95, 5), (-17, 2.0, .60, 8), (-36, 1.5, .34, 12)):   # three lines of foam
        q = d - off + (fbm(s, X * .06, Y * .06, 4) - .5) * 13
        c = mix(c, flat(0xFFFFFF), np.exp(-(q / w) ** 2) * a * sstep(.30, .56, fbm(s + 60, X * .13, Y * .13, 4) + .12))
    return c

def aurora():
    c = ramp(Y / 200, [(0, 0x050B2C), (.6, 0x0A2350), (1, 0x155A78)])
    r = np.random.default_rng(5); st = np.zeros_like(X)
    for _ in range(150):
        x, y, b = r.random() * W, r.random() ** 1.3 * 170, r.random() ** 3; st += np.exp(-((X - x) ** 2 + (Y - y) ** 2) / (.16 + .3 * b)) * (.25 + b)
    c = c + (st * sstep(180, 60, Y))[..., None]
    for ph, base, col, top, amt, sc in ((0., 122, 0x2BFFA0, 0x7A3CFF, 1.0, 62), (2.2, 92, 0x30E8FF, 0xC03CFF, .62, 54), (4.1, 146, 0x6BFF7A, 0x18B0E8, .55, 40)):
        u = X + 26 * np.sin(Y * .012 + ph)
        m = base + 26 * np.sin(u * .0165 + ph) + 13 * np.sin(u * .041 + ph * 2)
        up = m - Y
        a = np.where(up > 0, np.exp(-up / sc), np.exp(up / 3.2)) * (.35 + .9 * fbm(int(ph * 10) + 9, u * .055, u * 0 + .5, 4) ** 1.5) * (.75 + .5 * noise(77, u * .35, u * 0))
        c = c + (a * amt * .95)[..., None] * ramp(up / 90, [(0, col), (.45, col), (1, top)])
    for i, (b, amp, f, k) in enumerate(((190, 50, .016, 0x0B3048), (206, 44, .022, 0x061A2C), (226, 40, .03, 0x030C18))):
        e = b - amp * (ridge(X * f + i * 7, 31 + i * 3) - .42)
        if i == 2: e = e - 7 * np.abs(((X * .11 + noise(8, X * .11 // 1, X * 0) * .4) % 1) * 2 - 1) * (.5 + noise(5, X * .11 // 1, X * 0))   # trees
        c = mix(c, flat(k), (Y - e) * S * .6 + .5)
    return c

def dunes():
    c = ramp(Y / 130, [(0, 0x0F5FAE), (.45, 0x35A6DA), (.85, 0xA8E4E4), (1, 0xFFE9C4)])
    d = np.hypot(X - 42, Y - 104); c = mix(c, flat(0xFFFFFF), (13 - d) * S + .5) + (np.exp(-d / 34) * .16)[..., None] * flat(0xFFF6DC)
    for i, (b, amp, f, ph, hi, lo, sh) in enumerate(((112, 14, .013, .4, 0xFFC98A, 0xF29A5C, 0xC96A4E), (132, 20, .0105, 2.4, 0xFFB45E, 0xEE7A3A, 0xA8443C), (168, 26, .0088, 4.6, 0xFF9E42, 0xDE5A2C, 0x7E2A3A), (212, 22, .010, .9, 0xFF8A34, 0xC8421F, 0x5C1C34))):
        e = b + amp * np.sin(X * f + ph) + amp * .30 * np.sin(X * f * 2.7 + ph * 2)
        q = Y - e
        crest = 160 + 190 * np.sin(ph * 3.3) * .55 + q * (1.5 if i % 2 else -1.3) + 9 * np.sin(q * .06 + ph)     # the ridge that runs down it
        shade = sstep(-1.2, 1.2, (X - crest) * (1 if i % 2 else -1))
        rip = .035 * np.sin((q * 1.15 + 5 * np.sin(X * .035 + ph)) * 1.5) * sstep(4, 30, q)
        own = ramp(np.clip(q / 85, 0, 1), [(0, hi), (1, lo)]) * (1 + rip)[..., None]
        own = mix(own, mix(np.broadcast_to(flat(sh), own.shape), flat(lo), np.clip(q / 160, 0, 1)), shade * .86)
        c = c * (1 - .16 * np.exp(-np.clip(-q, 0, None) / 10) * (q < 0))[..., None]
        c = mix(c, own, q * S * .6 + .5)
    return c

def bloom():
    """Petals of light on blue."""
    c = ramp(np.hypot((X - 160) / 1.25, Y - 150) / 190, [(0, 0x2C6BFF), (.55, 0x1236A8), (1, 0x08154E)])
    cx, cy = 160, 196
    for k in list(range(-6, 0)) + list(range(6, 0, -1)) + [0]:
        a = k * .245 + .02
        u, v = (X - cx) * np.cos(a) + (Y - cy) * np.sin(a), -(X - cx) * np.sin(a) + (Y - cy) * np.cos(a)
        ln, w = 168 - abs(k) * 7, 40 - abs(k) * 1.2
        t = np.clip(-v / ln, 0, 1); half = w * np.sin(np.pi * t ** .72) ** .8 + 1e-3
        ins = half - np.abs(u); s = u / half
        sh = np.exp(-np.clip(-ins, 0, None) / 8) * (v < 4) * (v > -ln - 6)
        c = c * (1 - .34 * sh * (ins < 0))[..., None]
        hue = (k + 6) / 12
        own = ramp(np.clip(t * .85 + .12 * s, 0, 1), [(0, 0x1C2FB8), (.45, 0x3B74FF if hue < .5 else 0x6B5BFF), (.8, 0x5FD0FF if hue < .5 else 0xC07BFF), (1, 0xC8F6FF if hue < .5 else 0xFFC4F2)])
        own = own * (.74 + .40 * (.5 - .5 * s))[..., None] + (np.exp(-np.clip(ins, 0, None) / 1.1) * .26 * t)[..., None]
        c = mix(c, own, np.where((v < 0) & (v > -ln), ins * S * .6 + .5, 0))
    return c

ALL = [("Flow", flow), ("Peaks", peaks), ("Coast", coast), ("Aurora", aurora), ("Dunes", dunes), ("Bloom", bloom)]
def walls(names=None): return [(n, small(f())) for n, f in ALL if not names or n in names]
if __name__ == '__main__':
    import sys
    from concurrent.futures import ProcessPoolExecutor
    from PIL import Image
    with ProcessPoolExecutor(3) as ex: got = list(ex.map(walls, [[n] for n, _ in ALL]))
    sheet = Image.new('RGB', (3 * 648, 2 * 488))
    for i, g in enumerate(got): sheet.paste(Image.fromarray((g[0][1] * 255 + .5).astype('uint8')).resize((640, 480), Image.LANCZOS), (i % 3 * 648, i // 3 * 488))
    sheet.save(sys.argv[1])
