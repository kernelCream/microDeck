#!/usr/bin/env python3
"""The Cardputer's interface fonts -> shared/ui_font.h/.cpp (DejaVu, free licence), anti-aliased,
4 bits a pixel. Codes 0x10..0x1F are the symbols below, 0x20..0xFF Windows-1252 (the document's
characters), so file names and special characters show as they are."""
import os
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SYMS = '▸▾●✕↵⚠✓◂▴↑↓←→★○⌫'      # 0x10..
HI = [0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
      0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178]
def uni(b):
    if b < 0x80: return chr(b) if b != 0x7F else '?'
    if b < 0xA0: return chr(HI[b - 0x80]) if HI[b - 0x80] else '?'
    return chr(b)
CHARS = list(SYMS) + [uni(b) for b in range(0x20, 0x100)]
DJ = '/usr/share/fonts/truetype/dejavu/'

def pick(ch, fonts):
    for f in fonts:
        if f.getmask(ch).getbbox() or ch in ' \xa0':
            return f
    return fonts[0]

out = ['// Made by tools/mkuifont.py from the DejaVu fonts: do not edit.', '#pragma once', '#include <stdint.h>', '',
       '// symbols at 0x10..: ' + ' '.join('%X=%s' % (0x10 + i, s) for i, s in enumerate(SYMS)),
       '#define SYM_RIGHT "\\x10"\n#define SYM_DOWN "\\x11"\n#define SYM_DOT "\\x12"\n#define SYM_X "\\x13"\n#define SYM_ENTER "\\x14"\n#define SYM_WARN "\\x15"\n'
       '#define SYM_CHECK "\\x16"\n#define SYM_LEFT "\\x17"\n#define SYM_UPT "\\x18"\n#define SYM_UP "\\x19"\n#define SYM_DN "\\x1A"\n#define SYM_LARR "\\x1B"\n'
       '#define SYM_RARR "\\x1C"\n#define SYM_STAR "\\x1D"\n#define SYM_RING "\\x1E"\n#define SYM_BKSP "\\x1F"', '',
       'struct UGlyph { uint16_t off; uint8_t w, h; int8_t xo, yo; uint8_t adv; };',
       'struct UFont { const UGlyph *g; const uint8_t *bits; uint8_t height, ascent; };',
       'static inline int ufont_index(uint8_t c) { return c >= 0x10 ? c - 0x10 : \'?\' - 0x10; }']
defs = ['// Made by tools/mkuifont.py from the DejaVu fonts: do not edit.', '#include "ui_font.h"', '']
total = 0
for name, path, px in [('S', 'DejaVuSans.ttf', 10), ('B', 'DejaVuSans-Bold.ttf', 10), ('M', 'DejaVuSans.ttf', 12),
                       ('T', 'DejaVuSans.ttf', 9), ('I', 'DejaVuSans-Oblique.ttf', 10), ('R', 'DejaVuSerif.ttf', 10), ('C', 'DejaVuSansCondensed.ttf', 10)]:
    fonts = [ImageFont.truetype(DJ + path, px), ImageFont.truetype(DJ + 'DejaVuSans.ttf', px), ImageFont.truetype(DJ + 'DejaVuSansMono.ttf', px)]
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
    defs.append('static const UGlyph F_%s_G[%d] = {%s};' % (name, len(glyphs), ','.join('{%d,%d,%d,%d,%d,%d}' % g for g in glyphs)))
    defs.append('static const uint8_t F_%s_B[%d] = {%s};' % (name, len(bits), ','.join(map(str, bits))))
    defs.append('const UFont UF_%s = {F_%s_G, F_%s_B, %d, %d};' % (name, name, name, a + dsc, a))
    out.append('extern const UFont UF_%s;' % name)
    total += len(bits) + len(glyphs) * 7
print('ui fonts: %d bytes' % total)
open(os.path.join(ROOT, 'shared', 'ui_font.h'), 'w').write('\n'.join(out) + '\n')
open(os.path.join(ROOT, 'shared', 'ui_font.cpp'), 'w').write('\n'.join(defs) + '\n')
