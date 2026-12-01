#!/usr/bin/env python3
"""The document fonts: the 12 Liberation faces (SIL OFL, metric-compatible with Times/Arial/Courier,
so a PDF made with the standard fonts lays out the same), cut down to the Windows-1252 characters
without hinting for the CYD, and their advance widths for the layout (shared/metrics.h).
Needs fontTools (PYTHONPATH=... python3 tools/mkfonts.py)."""
import os, io
from fontTools.ttLib import TTFont
from fontTools import subset

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = '/usr/share/fonts/truetype/liberation'
FAMS = ['Serif', 'Sans', 'Mono']
STYLES = ['Regular', 'Bold', 'Italic', 'BoldItalic']
# Windows-1252 0x80..0x9F
HI = [0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
      0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178]
def uni(b):
    if b < 0x80: return b
    if b < 0xA0: return HI[b - 0x80]
    return b
CODES = [uni(b) for b in range(0x20, 0x100) if b != 0x7F and uni(b)]

out = ['// Made by tools/mkfonts.py from the Liberation fonts: do not edit.',
       '// Advance widths in font units for Windows-1252 0x20..0xFF (unknown: the width of "?").',
       '#pragma once', '#include <stdint.h>', '',
       'struct FaceMetrics { uint16_t upem; int16_t ascent, descent, gap; uint16_t adv[224]; };',
       'static const FaceMetrics FACE_METRICS[12] = {']
total = 0
for fi, fam in enumerate(FAMS):
    for si, st in enumerate(STYLES):
        path = '%s/Liberation%s-%s.ttf' % (SRC, fam, st)
        f = TTFont(path)
        cmap = f.getBestCmap()
        hmtx = f['hmtx']
        upem = f['head'].unitsPerEm
        hh = f['hhea']
        q = hmtx[cmap[ord('?')]][0]
        adv = []
        for b in range(0x20, 0x100):
            u = uni(b)
            adv.append(hmtx[cmap[u]][0] if u and u in cmap and b != 0x7F else q)
        out.append('    {%d, %d, %d, %d, {%s}},   // %s %s' % (upem, hh.ascent, -hh.descent, hh.lineGap, ','.join(map(str, adv)), fam, st))
        # the cut-down font for the CYD
        opt = subset.Options()
        opt.hinting = False
        opt.layout_features = []
        opt.name_IDs = [1, 2]
        opt.notdef_outline = True
        opt.drop_tables += ['GSUB', 'GPOS', 'GDEF', 'kern', 'DSIG', 'FFTM', 'gasp', 'prep', 'fpgm', 'cvt ']
        s = subset.Subsetter(opt)
        s.populate(unicodes=CODES)
        f2 = TTFont(path)
        s.subset(f2)
        dst = os.path.join(ROOT, 'cyd', 'main', 'fonts', '%s%d.ttf' % (fam.lower(), si))
        f2.save(dst)
        total += os.path.getsize(dst)
        print('%-28s %6d bytes' % (os.path.basename(dst), os.path.getsize(dst)))
out.append('};')
open(os.path.join(ROOT, 'shared', 'metrics.h'), 'w').write('\n'.join(out) + '\n')
print('total', total)
