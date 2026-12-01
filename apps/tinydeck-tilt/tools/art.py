#!/usr/bin/env python3
"""The worlds' textures (16x16 RGB565) -> shared/art.h, and a preview in docs/art.png.
Per world: 4 floors, wall top, sand, ice; and the colours the runtime drawing uses."""
import os
import numpy as np
from PIL import Image
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
rng = np.random.default_rng(7)
N = 16

def noise(scale, seed, n=N):
    r = np.random.default_rng(seed)
    g = r.random((n // scale + 2, n // scale + 2))
    ys, xs = np.mgrid[0:n, 0:n] / scale
    x0, y0 = xs.astype(int), ys.astype(int)
    fx, fy = xs - x0, ys - y0
    fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
    a, b, c, d = g[y0, x0], g[y0, x0 + 1], g[y0 + 1, x0], g[y0 + 1, x0 + 1]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

def fbm(seed, oct=((8, .5), (4, .3), (2, .2))):
    return sum(w * noise(s, seed + i) for i, (s, w) in enumerate(oct))

def tint(base, v, amt):  # base rgb, v in 0..1 around 0.5
    return np.clip(np.array(base)[None, None, :] * (1 + (v[..., None] - 0.5) * amt), 0, 255)

def wood(seed, base):
    yy = np.mgrid[0:N, 0:N][0]
    grain = np.sin((yy + fbm(seed) * 6) * 1.1) * 0.5 + 0.5
    v = 0.5 + 0.25 * (grain - 0.5) + 0.25 * (fbm(seed + 9) - 0.5)
    img = tint(base, v, 0.5)
    img[0, :] *= 0.80    # the joint between planks
    return img

def stone(seed, base, amt=0.45):
    return tint(base, fbm(seed), amt)

themes = []
# 0 Woodland: honey planks, walnut walls
t = {'floor': [wood(s, (205, 160, 105)) for s in (1, 2, 3, 4)], 'wall': wood(11, (110, 70, 40)), 'sand': stone(21, (215, 190, 130), 0.6)}
t['ice'] = stone(31, (190, 225, 240), 0.2)
t['col'] = dict(side=(70, 44, 26), side2=(52, 32, 18), shadow=(120, 80, 45), pit=(20, 12, 6), rim=(235, 205, 160), gem=(235, 40, 70), glow=(255, 220, 140), accent=(255, 200, 90), bump=(200, 60, 40))
themes.append(t)
# 1 Frost: snow, packed ice, snow-capped walls
fl = []
for s in (1, 2, 3, 4):
    v = stone(40 + s, (225, 236, 248), 0.18)
    sp = rng.random((N, N)) > 0.96
    v[sp] = (255, 255, 255)
    fl.append(v)
fw = stone(50, (120, 150, 190), 0.35)
fw[0:3, :] = (245, 250, 255)   # a snow cap
fw[3, :] = (200, 215, 235)
t = {'floor': fl, 'wall': fw, 'sand': stone(51, (200, 205, 215), 0.5)}
ice = stone(52, (140, 205, 240), 0.35)
for i in range(N):   # streaks of shine
    j = (i * 3 + 5) % N
    ice[i, j] = np.minimum(255, ice[i, j] + 60)
t['ice'] = ice
t['col'] = dict(side=(110, 140, 180), side2=(80, 105, 145), shadow=(170, 190, 215), pit=(8, 20, 50), rim=(200, 235, 255), gem=(60, 200, 255), glow=(200, 245, 255), accent=(120, 220, 255), bump=(90, 150, 255))
themes.append(t)
# 2 Ember: basalt with warm cracks, iron walls
fl = []
for s in (1, 2, 3, 4):
    v = stone(60 + s, (58, 52, 50), 0.5)
    crack = np.abs(fbm(70 + s, ((8, .7), (4, .3))) - 0.5) < 0.018
    v[crack] = (170, 70, 25)
    fl.append(v)
iron = stone(80, (95, 92, 98), 0.35)
for (x, y) in ((2, 2), (13, 2), (2, 13), (13, 13)):
    iron[y, x] = (170, 165, 175)
t = {'floor': fl, 'wall': iron, 'sand': stone(81, (90, 70, 55), 0.6), 'ice': stone(82, (120, 120, 130), 0.2)}
t['col'] = dict(side=(52, 48, 54), side2=(36, 33, 38), shadow=(30, 26, 25), pit=(255, 110, 20), rim=(255, 200, 80), gem=(255, 190, 40), glow=(255, 150, 60), accent=(255, 140, 40), bump=(255, 90, 40))
themes.append(t)
# 3 Neon: midnight grid, glowing walls
fl = []
for s in (1, 2, 3, 4):
    v = stone(90 + s, (16, 18, 40), 0.4)
    v[0, :] = (40, 50, 110)
    v[:, 0] = (40, 50, 110)
    fl.append(v)
wall = np.zeros((N, N, 3)) + (24, 20, 44)
for i in range(N):   # a faint diagonal sheen; the glowing edges are drawn where walls meet the floor
    wall[i, (i * 2) % N] = (34, 30, 60)
t = {'floor': fl, 'wall': wall, 'sand': stone(95, (60, 40, 80), 0.5), 'ice': stone(96, (40, 90, 160), 0.3)}
t['col'] = dict(side=(70, 30, 130), side2=(45, 18, 90), shadow=(8, 8, 20), pit=(0, 0, 0), rim=(255, 60, 220), gem=(255, 60, 220), glow=(120, 255, 255), accent=(60, 230, 255), bump=(255, 60, 220))
themes.append(t)

def rgb565(a):
    a = np.clip(a, 0, 255).astype(int)
    return ((a[..., 0] >> 3) << 11) | ((a[..., 1] >> 2) << 5) | (a[..., 2] >> 3)

out = ['// Made by tools/art.py: do not edit.', '#pragma once', '#include <stdint.h>',
       'struct ThemeCol { uint32_t side, side2, shadow, pit, rim, gem, glow, accent, bump; };',
       'struct Theme { const uint16_t *floor[4], *wall, *sand, *ice; ThemeCol c; const char *name; };', '']
NAMES = ['Woodland', 'Frost', 'Ember', 'Neon']
for i, t in enumerate(themes):
    texs = t['floor'] + [t['wall'], t['sand'], t['ice']]
    for k, tx in enumerate(texs):
        out.append('static const uint16_t TH%d_%d[256] = {%s};' % (i, k, ','.join(str(v) for v in rgb565(tx).flatten())))
out.append('static const Theme THEMES[4] = {')
for i, t in enumerate(themes):
    c = t['col']
    col = ','.join('0x%06X' % (v[0] << 16 | v[1] << 8 | v[2]) for v in (c['side'], c['side2'], c['shadow'], c['pit'], c['rim'], c['gem'], c['glow'], c['accent'], c['bump']))
    out.append('    {{TH%d_0, TH%d_1, TH%d_2, TH%d_3}, TH%d_4, TH%d_5, TH%d_6, {%s}, "%s"},' % (i, i, i, i, i, i, i, col, NAMES[i]))
out.append('};')
open(os.path.join(ROOT, 'shared', 'art.h'), 'w').write('\n'.join(out) + '\n')
# a preview, 4x
img = Image.new('RGB', (7 * N * 4, 4 * N * 4))
for i, t in enumerate(themes):
    for k, tx in enumerate(t['floor'] + [t['wall'], t['sand'], t['ice']]):
        im = Image.fromarray(np.clip(tx, 0, 255).astype('uint8')).resize((N * 4, N * 4), Image.NEAREST)
        img.paste(im, (k * N * 4, i * N * 4))
img.save(os.path.join(ROOT, 'docs', 'art.png'))
print('art.h written')
