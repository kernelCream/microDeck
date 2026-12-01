#!/usr/bin/env python3
"""Convert X11 PCF bitmap fonts into PyOS .fnt files.

Format: b'F', w, h, first, count, bpr, then count*h*bpr bytes (MSB = leftmost pixel).
"""
import gzip, os, sys
from PIL import PcfFontFile

SRC = '/usr/share/fonts/X11/misc/'
OUT = os.path.join(os.path.dirname(__file__), '..', 'firmware', 'pyos', 'fonts')
FONTS = {'tiny': '4x6', 'small': '6x10', 'bold': '7x13B', 'big': '9x15B'}
FIRST, COUNT = 32, 95

def convert(name, pcf):
    f = PcfFontFile.PcfFontFile(gzip.open(SRC + pcf + '.pcf.gz', 'rb'))
    glyphs = [f.glyph[c] for c in range(FIRST, FIRST + COUNT)]
    w = max(g[0][0] for g in glyphs if g)
    asc = max(-g[1][1] for g in glyphs if g)
    desc = max(g[1][3] for g in glyphs if g)
    h = asc + desc
    bpr = (w + 7) // 8
    out = bytearray([ord('F'), w, h, FIRST, COUNT, bpr])
    for g in glyphs:
        cell = [[0] * w for _ in range(h)]
        if g and g[3]:
            (x0, y0, x1, y1), img = g[1], g[3].convert('1')
            for yy in range(img.size[1]):
                for xx in range(img.size[0]):
                    if img.getpixel((xx, yy)):
                        cx, cy = x0 + xx, asc + y0 + yy
                        if 0 <= cx < w and 0 <= cy < h:
                            cell[cy][cx] = 1
        for row in cell:
            v = 0
            for i, b in enumerate(row):
                if b: v |= 1 << (bpr * 8 - 1 - i)
            out += v.to_bytes(bpr, 'big')
    path = os.path.join(OUT, name + '.fnt')
    open(path, 'wb').write(out)
    print(f'{name:6s} {pcf:6s} -> {w}x{h} ({len(out)} bytes)')

for k, v in FONTS.items():
    convert(k, v)
