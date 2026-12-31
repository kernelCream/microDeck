#!/usr/bin/env python3
"""The apps' icons and the wallpapers -> os/ui/art.cpp (art/icons.py, art/walls.py). Run it with esp32/tools/venv/bin/python.

Icons are 16-bit colour with 4 bits of alpha, wallpapers baseline JPEG (os/ui/jpeg.cpp), dithered on the chip."""
import io, os, sys
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
sys.path[:0] = [HERE, os.path.join(HERE, 'art')]
import icons, walls, noise
SIZES = (40, 32, 24, 18)
TW, TH = 66, 50   # a wallpaper in the settings

def to565(a, x0=0):
    """0..255 floats to 565 with the same grain the chip uses."""
    n = noise.table(); h, w = a.shape[:2]
    y, x = np.mgrid[0:h, 0:w]
    g = lambda dx: (n[y % 64, (x + dx) % 64] + .5) / 256
    q = lambda v, m, dx: np.clip(np.floor(v * m / 255 + g(dx)), 0, m).astype(int)
    return q(a[..., 0], 31, 21) << 11 | q(a[..., 1], 63, 0) << 5 | q(a[..., 2], 31, 43)
def arr(v): return ','.join(map(str, v))

def main():
    out = ['// Made by tools/mkart.py. Do not edit.\n#include "art.h"\n\n']
    names = list(icons.ART)
    total = 0
    for px in SIZES:
        for n in names:
            a = np.asarray(icons.render(n, px)).astype(float)
            al = np.clip(np.round(a[..., 3] / 17), 0, 15).astype(int).ravel()
            out.append('static const uint16_t %s_%d[] = {%s};\n' % (n, px, arr(to565(a[..., :3]).ravel())))
            out.append('static const uint8_t %s_%da[] = {%s};\n' % (n, px, arr(al[0::2] << 4 | al[1::2])))
            total += px * px * 5 // 2
    out.append('const AppArt ART[] = {\n' + ''.join('    {I_%s, {%s}, {%s}},\n' % (n.upper(), ', '.join('%s_%d' % (n, s) for s in SIZES), ', '.join('%s_%da' % (n, s) for s in SIZES)) for n in names) + '};\nconst int ART_N = %d;\n\n' % len(names))
    with ProcessPoolExecutor(3) as ex: got = [g[0] for g in ex.map(walls.walls, [[n] for n, _ in walls.ALL])]
    wt = 0
    for n, a in got:
        im = Image.fromarray((a * 255 + .5).astype('uint8'))
        b = io.BytesIO(); im.save(b, 'JPEG', quality=91, subsampling=0, optimize=True); b = b.getvalue(); wt += len(b)
        th = np.asarray(im.resize((TW, TH), Image.LANCZOS)).astype(float)
        out.append('static const uint8_t %s_jpg[] = {%s};\nstatic const uint16_t %s_th[] = {%s};\n' % (n, arr(b), n, arr(to565(th).ravel())))
        print('%s: %d bytes' % (n, len(b)))
    out.append('const Picture PICTURES[] = {%s};\nconst int PICTURE_N = %d;\n' % (', '.join('{"%s", %s_jpg, sizeof %s_jpg, %s_th}' % (n, n, n, n) for n, _ in got), len(got)))
    open(os.path.join(ROOT, 'os/ui/art.cpp'), 'w').write(''.join(out))
    print('icons %d KB, wallpapers %d KB, small ones %d KB' % (total // 1024, wt // 1024, TW * TH * 2 * len(got) // 1024))
if __name__ == '__main__': main()
