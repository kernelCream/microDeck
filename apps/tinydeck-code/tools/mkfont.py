#!/usr/bin/env python3
"""Fonts for TinyDeck Code -> shared/code_font.h (DejaVu fonts, free licence).

MONO: DejaVu Sans Mono 10 px in fixed 6x12 cells, 4 bits a pixel, for code.
S, M, B: DejaVu Sans 10 / 12 and Bold 10, anti-aliased, for the interface.
Codes 32..126 are ASCII; 128.. are the symbols below."""
import os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SYMS = '▸▾●✕…↵⚠⊗→←↑↓·│✓▶■'      # 128..
CHARS = [chr(c) for c in range(32, 127)] + [' '] + list(SYMS)   # 127: nothing, so the symbols start at 128
DJ = '/usr/share/fonts/truetype/dejavu/'
CW, CH = 6, 12

def pick(ch, fonts):
    for f in fonts:
        if f.getmask(ch).getbbox() or ch == ' ':
            return f
    return fonts[0]

out = ['// Made by tools/mkfont.py from the DejaVu fonts: do not edit.', '#pragma once', '#include <stdint.h>', '',
       '#define CF_SYM(i) ((char)(128 + (i)))   // ' + ' '.join('%d=%s' % (i, s) for i, s in enumerate(SYMS)), '']
# ---- the code font: fixed cells
mono = [ImageFont.truetype(DJ + 'DejaVuSansMono.ttf', 10), ImageFont.truetype(DJ + 'DejaVuSans.ttf', 9)]
asc = mono[0].getmetrics()[0]
cells = []
defs = ['// Made by tools/mkfont.py from the DejaVu fonts: do not edit.', '#include "code_font.h"', '']
for ch in CHARS:
    f = pick(ch, mono)
    img = Image.new('L', (CW, CH), 0)
    d = ImageDraw.Draw(img)
    w = f.getlength(ch)
    d.text(((CW - w) / 2 if f is not mono[0] else 0, asc - f.getmetrics()[0] - 1), ch, font=f, fill=255)
    px = [v >> 4 for v in img.getdata()]
    cells += [(px[i] << 4) | px[i + 1] for i in range(0, len(px), 2)]
out.append('#define MONO_W %d\n#define MONO_H %d\n#define MONO_N %d' % (CW, CH, len(CHARS)))
out.append('extern const uint8_t MONO[%d];' % len(cells))
defs.append('const uint8_t MONO[%d] = {%s};' % (len(cells), ','.join(map(str, cells))))
out.append('static inline const uint8_t *mono_cell(int c) { c = (uint8_t)c; int i = c >= 32 && c < 32 + MONO_N ? c - 32 : 0; return MONO + i * (MONO_W * MONO_H / 2); }')
out.append('')
# ---- the interface fonts
out += ['struct CGlyph { uint16_t off; uint8_t w, h; int8_t xo, yo; uint8_t adv; };',
        'struct CFont { const CGlyph *g; const uint8_t *bits; uint8_t height, ascent; };']
for name, path, px in [('S', 'DejaVuSans.ttf', 10), ('M', 'DejaVuSans.ttf', 12), ('B', 'DejaVuSans-Bold.ttf', 10)]:
    fonts = [ImageFont.truetype(DJ + path, px), ImageFont.truetype(DJ + 'DejaVuSansMono.ttf', px)]
    a, dsc = fonts[0].getmetrics()
    glyphs, bits = [], []
    for ch in CHARS:
        font = pick(ch, fonts)
        bbox = font.getbbox(ch)
        adv = int(round(font.getlength(ch)))
        if bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
            glyphs.append((len(bits), 0, 0, 0, 0, adv)); continue
        w, h = bbox[2] - bbox[0], bbox[3] - bbox[1]
        img = Image.new('L', (w, h), 0)
        ImageDraw.Draw(img).text((-bbox[0], -bbox[1]), ch, font=font, fill=255)
        p4 = [v >> 4 for v in img.getdata()]
        if len(p4) % 2: p4.append(0)
        glyphs.append((len(bits), w, h, bbox[0], bbox[1], adv))
        bits += [(p4[i] << 4) | p4[i + 1] for i in range(0, len(p4), 2)]
    defs.append('static const CGlyph FONT_%s_G[%d] = {%s};' % (name, len(glyphs), ','.join('{%d,%d,%d,%d,%d,%d}' % g for g in glyphs)))
    defs.append('static const uint8_t FONT_%s_B[%d] = {%s};' % (name, len(bits), ','.join(map(str, bits))))
    defs.append('const CFont FONT_%s = {FONT_%s_G, FONT_%s_B, %d, %d};' % (name, name, name, a + dsc, a))
    out.append('extern const CFont FONT_%s;' % name)
    print('font %s: %d bytes' % (name, len(bits)))
open(os.path.join(ROOT, 'shared', 'code_font.h'), 'w').write('\n'.join(out) + '\n')
open(os.path.join(ROOT, 'shared', 'code_font.cpp'), 'w').write('\n'.join(defs) + '\n')
print('mono: %d glyphs, %d bytes' % (len(CHARS), len(cells)))
# a preview
img = Image.new('RGB', (CW * 32 * 3, CH * 4 * 3), (31, 31, 31))
for i, ch in enumerate(CHARS):
    o = (i % 32) * CW, (i // 32) * CH
    cell = cells[i * CW * CH // 2:(i + 1) * CW * CH // 2]
    for k in range(CW * CH):
        v = (cell[k >> 1] >> (0 if k & 1 else 4)) & 15
        for dy in range(3):
            for dx in range(3):
                img.putpixel(((o[0] + k % CW) * 3 + dx, (o[1] + k // CW) * 3 + dy), (v * 17, v * 17, v * 17))
img.save(os.path.join(ROOT, 'docs', 'mono.png'))
