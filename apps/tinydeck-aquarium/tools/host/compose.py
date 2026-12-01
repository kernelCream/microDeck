#!/usr/bin/env python3
"""Both screens at the same physical scale, where they sit on the TinyDeck (CYD above, Cardputer below,
20 mm lower and 8 mm left): compose.py N -> out/deck_N.png"""
import sys
from PIL import Image
n = int(sys.argv[1]) if len(sys.argv) > 1 else 0
PXMM = 10.0                                   # pixels per mm in the picture
top = Image.open('out/top_%03d.ppm' % n).resize((int(57.6 * PXMM), int(43.2 * PXMM)), Image.LANCZOS)
bot = Image.open('out/bot_%03d.ppm' % n).resize((int(26.4 * PXMM), int(14.85 * PXMM)), Image.LANCZOS)
W, H = top.width + 40, int((43.2 + 20 + 14.85) * PXMM) + 40
img = Image.new('RGB', (W, H), (22, 22, 26))
img.paste(top, (20, 20))
bx = 20 + int((57.6 / 2 - 8 - 26.4 / 2) * PXMM)
img.paste(bot, (bx, 20 + int((43.2 + 20) * PXMM)))
img.save('out/deck_%03d.png' % n)
print('out/deck_%03d.png' % n)
