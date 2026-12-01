#!/usr/bin/env python3
"""Anti-aliased bitmap fonts (4 bits a pixel) from DejaVu Sans (free licence) -> shared/sky_font.h.
Codes: ASCII 32..126, 127 = degree sign, 128..151 = Greek a..w (for Bayer letters)."""
import os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
GREEK = 'αβγδεζηθικλμνξοπρστυφχψω'
CHARS = [chr(c) for c in range(32, 127)] + ['°'] + list(GREEK)
SIZES = [('S', '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 10),
         ('M', '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 13),
         ('L', '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 18)]

out = ['// Made by tools/mkfont.py from DejaVu Sans: do not edit.', '#pragma once', '#include <stdint.h>', '',
       'struct SkyGlyph { uint16_t off; uint8_t w, h; int8_t xo, yo; uint8_t adv; };',
       'struct SkyFont { const SkyGlyph *g; const uint8_t *bits; uint8_t height, ascent; };', '']
for name, path, px in SIZES:
    font = ImageFont.truetype(path, px)
    asc, desc = font.getmetrics()
    glyphs, bits = [], []
    for ch in CHARS:
        bbox = font.getbbox(ch)
        adv = int(round(font.getlength(ch)))
        if bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
            glyphs.append((len(bits), 0, 0, 0, 0, adv))
            continue
        w, h = bbox[2] - bbox[0], bbox[3] - bbox[1]
        img = Image.new('L', (w, h), 0)
        ImageDraw.Draw(img).text((-bbox[0], -bbox[1]), ch, font=font, fill=255)
        px4 = [v >> 4 for v in img.getdata()]
        if len(px4) % 2:
            px4.append(0)
        off = len(bits)
        bits += [(px4[i] << 4) | px4[i + 1] for i in range(0, len(px4), 2)]
        glyphs.append((off, w, h, bbox[0], bbox[1], adv))
    out.append('static const SkyGlyph FONT_%s_G[%d] = {%s};' % (name, len(glyphs), ','.join('{%d,%d,%d,%d,%d,%d}' % g for g in glyphs)))
    out.append('static const uint8_t FONT_%s_B[%d] = {%s};' % (name, len(bits), ','.join(map(str, bits))))
    out.append('static const SkyFont FONT_%s = {FONT_%s_G, FONT_%s_B, %d, %d};' % (name, name, name, asc + desc, asc))
    print('font %s: %d px, %d bytes' % (name, px, len(bits)))
open(os.path.join(ROOT, 'shared', 'sky_font.h'), 'w').write('\n'.join(out) + '\n')
