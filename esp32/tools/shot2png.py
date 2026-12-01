#!/usr/bin/env python3
"""Convert simulator .raw framebuffer dumps (byte-swapped RGB565) to scaled PNGs (*_ext.raw: the 320x240 CYD screen)."""
import sys, glob, os
from PIL import Image
W, H, S = 240, 135, 3
d = sys.argv[1] if len(sys.argv) > 1 else 'sim/out'
for p in sorted(glob.glob(os.path.join(d, '*.raw'))):
    b = open(p, 'rb').read()
    W, H, S = (320, 240, 2) if p.endswith('_ext.raw') else (240, 135, 3)   # CYD second screen
    img = Image.new('RGB', (W, H))
    px = img.load()
    for i in range(W * H):
        v = (b[2 * i] << 8) | b[2 * i + 1]
        px[i % W, i // W] = (((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31)
    img.resize((W * S, H * S), Image.NEAREST).save(p[:-4] + '.png')
    os.remove(p)
