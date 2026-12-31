#!/usr/bin/env python3
"""Fonts and icons -> os/ui/assets.cpp + assets.h (4-bit alpha masks), and tools/host/out/icons.png to look at.

Text is Ubuntu Sans (Ubuntu Font Licence 1.0: free to embed), and what it lacks DejaVu Sans. The icons are drawn here, on a 24 x 24 grid.
Run it with the system's python3 (its FreeType is what the fonts were made with)."""
import math, os, sys
from PIL import Image, ImageDraw, ImageFont
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)

NOISE = open(os.path.join(HERE, 'art', 'noise64.bin'), 'rb').read()   # art/noise.py makes it
TTF = '/usr/share/fonts/truetype/ubuntu/UbuntuSans[wdth,wght].ttf'
TTF_I = TTF.replace('Sans[', 'Sans-Italic[')
SPARE = '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf'   # arrows and a few signs (Bitstream Vera licence: free to embed)
FONTS = [('F10', 10.5, 420, 100), ('F12', 12.5, 400, 100), ('F12B', 12.5, 640, 100), ('F12I', 12.5, 400, 100), ('F16', 16, 560, 100), ('F20', 20, 520, 100), ('F34', 36, 320, 100), ('F48', 54, 300, 100), ('F72', 74, 420, 100)]
CPS = list(range(0x20, 0x7f)) + list(range(0xa1, 0x100)) + [0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2026, 0x20ac]
# the rest of Latin, Greek and Cyrillic, raised and lowered figures, and the signs people write sums and steps with
MORE = [*range(0x100, 0x180), *range(0x218, 0x21c), *range(0x391, 0x3a2), *range(0x3a3, 0x3aa), *range(0x3b1, 0x3ca), 0x401, *range(0x410, 0x450), 0x451, 0x2032, 0x2033, 0x2070, *range(0x2074, 0x208f),
        0x20ba, 0x2122, *range(0x2190, 0x2195), 0x2202, 0x2206, 0x2211, 0x2212, 0x221a, 0x221e, 0x222b, 0x2248, 0x2260, 0x2264, 0x2265, 0x2605, 0x2713, 0x2717]
BIG = [ord(c) for c in ' 0123456789:.,-+%/°NSEWkmhAPM']

# ---- icons: strokes on a 24 grid. ('l', pts) polyline, ('c', x, y, r) circle, ('C') filled, ('r', x0,y0,x1,y1,rad) box, ('R') filled,
# ('a', x, y, r, from, to) arc in degrees clockwise from east, ('F', pts) filled polygon, ('w', k) stroke factor from here on
def star(cx, cy, r, k=0.42):
    return [(cx + (r if i % 2 == 0 else r * k) * math.sin(i * math.pi / 5), cy - (r if i % 2 == 0 else r * k) * math.cos(i * math.pi / 5)) for i in range(10)]
def spark(x, y, r, k=.56):   # a star of four points with hollow sides
    f = lambda v: math.copysign(abs(v) ** (2 / k), v)
    return [(x + r * f(math.cos(i * math.pi / 24)), y + r * f(math.sin(i * math.pi / 24))) for i in range(48)]
def gear(r0=6.4, r1=9.7, foot=.60, top=.36):   # a solid cog with a hole
    out = []; st = math.pi / 4
    for i in range(8):
        for r, d in ((r0, -foot / 2), (r1, -top / 2), (r1, top / 2), (r0, foot / 2)): out.append((12 + r * math.sin(i * st + d * st), 12 - r * math.cos(i * st + d * st)))
    return [('w', .8), ('F', out), ('X', 12, 12, 3.3)]
WIFI = lambda n: [('C', 12, 18.6, 1.6)] + [('a', 12, 19, r, 225, 315) for r in (5.4, 9.6, 13.8)[:n]]
ICONS = {
 'terminal': [('r', 2.5, 4, 21.5, 20, 2.5), ('l', [(6.5, 9), (10, 12), (6.5, 15)]), ('l', [(12, 15.5), (16.5, 15.5)])],
 'files': [('l', [(3, 18.5), (3, 6), (4, 5), (9, 5), (11.3, 7.6), (20, 7.6), (21, 8.6), (21, 18.5), (20, 19.5), (4, 19.5), (3, 18.5)]), ('l', [(3, 11.3), (21, 11.3)])],
 'editor': [('l', [(12.5, 20.5), (5, 20.5), (4, 19.5), (4, 4.5), (5, 3.5), (14, 3.5), (18, 7.5), (18, 9.5)]), ('l', [(7.5, 9), (12, 9)]), ('l', [(7.5, 13), (11, 13)]), ('l', [(13.5, 19.5), (14.2, 16.6), (19.4, 11.4), (21.6, 13.6), (16.4, 18.8), (13.5, 19.5)])],
 'settings': gear(),
 'monitor': [('l', [(2.5, 13), (6.5, 13), (9.5, 5), (14, 19.5), (17, 11), (18.2, 13), (21.5, 13)])],
 'scan': [('c', 12, 12, 9), ('c', 12, 12, 4.6), ('l', [(12, 12), (18.2, 5.8)]), ('C', 15.6, 14.6, 1.7), ('C', 7.2, 8.6, 1.4)],
 'packets': [('l', [(3, 7), (21, 7)]), ('l', [(3, 12), (12, 12)]), ('l', [(3, 17), (9, 17)]), ('c', 16.2, 15.4, 3.9), ('l', [(19.1, 18.4), (21.8, 21.2)])],
 'gps': [('l', [(12, 21.5), (6.3, 14.2)]), ('l', [(12, 21.5), (17.7, 14.2)]), ('a', 12, 9.7, 7.2, 141, 399), ('c', 12, 9.7, 2.6)],
 'groove': [('R', 3, 3, 9.6, 9.6, 1.8), ('r', 14.2, 3.8, 20.2, 9.8, 1.8), ('r', 3.8, 14.2, 9.8, 20.2, 1.8), ('R', 14.4, 14.4, 21, 21, 1.8)],
 'help': [('c', 12, 12, 9), ('a', 12, 9.6, 2.9, 180, 400), ('l', [(14.2, 11.5), (12.2, 13), (12, 14.2)]), ('C', 12, 17.2, 1.15)],
 'keys': [('r', 2, 5.5, 22, 18.5, 2.2), ('C', 6, 9.7, 1), ('C', 10, 9.7, 1), ('C', 14, 9.7, 1), ('C', 18, 9.7, 1), ('l', [(7.5, 14.6), (16.5, 14.6)])],
 'wifi0': [('C', 12, 18.6, 1.6)], 'wifi1': WIFI(1), 'wifi2': WIFI(2), 'wifi3': WIFI(3),
 'wifi_off': WIFI(3)[:1] + [('a', 12, 19, 9.6, 225, 262), ('a', 12, 19, 13.8, 225, 258), ('a', 12, 19, 9.6, 292, 315), ('a', 12, 19, 13.8, 283, 315), ('l', [(4, 3), (20, 21)])],
 'volume': [('l', [(3, 9.5), (6.5, 9.5), (11, 5.5), (11, 18.5), (6.5, 14.5), (3, 14.5), (3, 9.5)]), ('a', 11, 12, 4.4, 315, 405), ('a', 11, 12, 8.4, 315, 405)],
 'mute': [('l', [(3, 9.5), (6.5, 9.5), (11, 5.5), (11, 18.5), (6.5, 14.5), (3, 14.5), (3, 9.5)]), ('l', [(15.5, 9.5), (20.5, 14.5)]), ('l', [(20.5, 9.5), (15.5, 14.5)])],
 'sun': [('c', 12, 12, 4)] + [('l', [(12 + 7 * math.cos(i * math.pi / 4), 12 + 7 * math.sin(i * math.pi / 4)), (12 + 9.4 * math.cos(i * math.pi / 4), 12 + 9.4 * math.sin(i * math.pi / 4))]) for i in range(8)],
 'moon': [('C', 11.4, 12.6, 8.8), ('X', 16.2, 8.2, 7.4)],
 'bell': [('l', [(4.5, 17), (6.2, 14.5), (6.2, 10)]), ('a', 12, 9.8, 5.8, 180, 360), ('l', [(17.8, 10), (17.8, 14.5), (19.5, 17), (4.5, 17)]), ('a', 12, 18, 2.6, 20, 160)],
 'power': [('a', 12, 13, 7.8, 302, 598), ('l', [(12, 3), (12, 12)])],
 'lock': [('r', 5, 10.5, 19, 20.5, 2.2), ('a', 12, 8.2, 4.3, 180, 360), ('l', [(7.7, 8.2), (7.7, 10.5)]), ('l', [(16.3, 8.2), (16.3, 10.5)])],
 'search': [('c', 10.5, 10.5, 6.5), ('l', [(15.3, 15.3), (20.8, 20.8)])],
 'close': [('l', [(6, 6), (18, 18)]), ('l', [(18, 6), (6, 18)])],
 'check': [('l', [(4.5, 12.5), (9.8, 17.8), (19.8, 6.8)])],
 'left': [('l', [(15, 5), (8, 12), (15, 19)])], 'right': [('l', [(9, 5), (16, 12), (9, 19)])],
 'up': [('l', [(5, 15), (12, 8), (19, 15)])], 'down': [('l', [(5, 9), (12, 16), (19, 9)])],
 'plus': [('l', [(12, 5), (12, 19)]), ('l', [(5, 12), (19, 12)])], 'minus': [('l', [(5, 12), (19, 12)])],
 'trash': [('l', [(4, 6.5), (20, 6.5)]), ('l', [(9, 6.5), (9, 3.8), (15, 3.8), (15, 6.5)]), ('l', [(6, 6.5), (7, 20.2), (17, 20.2), (18, 6.5)]), ('l', [(10, 10.5), (10.2, 16.5)]), ('l', [(14, 10.5), (13.8, 16.5)])],
 'copy': [('r', 8.5, 8.5, 20.5, 20.5, 2), ('l', [(5.5, 15.5), (4.5, 15.5), (3.5, 14.5), (3.5, 4.5), (4.5, 3.5), (14.5, 3.5), (15.5, 4.5), (15.5, 5.5)])],
 'cut': [('c', 6.2, 6.4, 2.8), ('c', 6.2, 17.6, 2.8), ('l', [(8.6, 8), (20.5, 18.4)]), ('l', [(8.6, 16), (20.5, 5.6)])],
 'paste': [('l', [(8, 5), (6, 5), (5, 6), (5, 19.5), (6, 20.5), (18, 20.5), (19, 19.5), (19, 6), (18, 5), (16, 5)]), ('r', 8.5, 3, 15.5, 7, 1.4), ('l', [(9, 12), (15, 12)]), ('l', [(9, 16), (13, 16)])],
 'refresh': [('a', 12, 12, 8, 300, 560), ('l', [(16.2, 1.8), (16.4, 5.4), (12.6, 6)])],
 'play': [('F', [(7, 4.2), (20, 12), (7, 19.8)])], 'stop': [('R', 5.5, 5.5, 18.5, 18.5, 2)], 'record': [('C', 12, 12, 6.8)],
 'pause': [('R', 6, 5, 10, 19, 1.3), ('R', 14, 5, 18, 19, 1.3)],
 'file': [('l', [(6, 20.5), (5, 19.5), (5, 4.5), (6, 3.5), (13.5, 3.5), (19, 9), (19, 19.5), (18, 20.5), (6, 20.5)]), ('l', [(13.5, 3.5), (13.5, 9), (19, 9)])],
 'text': [('l', [(6, 20.5), (5, 19.5), (5, 4.5), (6, 3.5), (13.5, 3.5), (19, 9), (19, 19.5), (18, 20.5), (6, 20.5)]), ('l', [(8.5, 12.3), (15.5, 12.3)]), ('l', [(8.5, 16.2), (13.5, 16.2)])],
 'image': [('r', 3, 4.5, 21, 19.5, 2.2), ('c', 8.3, 9.6, 1.7), ('l', [(4, 17.5), (9.6, 13), (12.4, 15.2), (16.4, 11), (20.5, 15)])],
 'music': [('C', 6.6, 17.6, 2.9), ('C', 17, 15.8, 2.9), ('l', [(9, 17.4), (9, 5.8), (19.4, 3.8), (19.4, 15.6)])],
 'archive': [('r', 3, 4, 21, 8.6, 1.4), ('l', [(4.8, 8.6), (4.8, 20), (19.2, 20), (19.2, 8.6)]), ('l', [(9.8, 12.6), (14.2, 12.6)])],
 'chip': [('r', 6, 6, 18, 18, 2), ('r', 9.8, 9.8, 14.2, 14.2, .8)] + [('l', [p, q]) for v in (9.2, 14.8) for p, q in (((v, 6), (v, 3)), ((v, 18), (v, 21)), ((6, v), (3, v)), ((18, v), (21, v)))],
 'card': [('l', [(5, 19.8), (5, 9), (10.2, 3.5), (18, 3.5), (19, 4.5), (19, 19.8), (18.2, 20.6), (5.8, 20.6), (5, 19.8)]), ('l', [(11.2, 7), (11.2, 10)]), ('l', [(14, 7), (14, 10)]), ('l', [(16.4, 7), (16.4, 10)])],
 'globe': [('c', 12, 12, 9), ('l', [(3, 12), (21, 12)]), ('a', 3.4, 12, 12.4, 313.5, 406.5), ('a', 20.6, 12, 12.4, 133.5, 226.5)],
 'device': [('r', 3.5, 5, 20.5, 16, 1.8), ('l', [(2, 19.5), (22, 19.5)])],
 'phone': [('r', 6.5, 2.5, 17.5, 21.5, 2.4), ('l', [(10.8, 18.4), (13.2, 18.4)])],
 'router': [('r', 3, 13, 21, 19.5, 2), ('C', 7, 16.2, 1), ('l', [(17, 13), (17, 9)]), ('a', 17, 9.4, 4, 215, 325)],
 'shield': [('l', [(12, 3), (19.6, 6), (19.6, 11.6), (18, 15.8), (12, 21), (6, 15.8), (4.4, 11.6), (4.4, 6), (12, 3)])],
 'key': [('c', 8, 15.6, 4.4), ('l', [(11.2, 12.4), (20, 3.6)]), ('l', [(16.4, 7.2), (19.6, 10.4)])],
 'info': [('c', 12, 12, 9), ('l', [(12, 11.2), (12, 16.6)]), ('C', 12, 7.7, 1.2)],
 'warning': [('l', [(12, 3.8), (21.6, 20), (2.4, 20), (12, 3.8)]), ('l', [(12, 10), (12, 14.4)]), ('C', 12, 17.2, 1.1)],
 'clock': [('c', 12, 12, 9), ('l', [(12, 6.6), (12, 12), (15.6, 14.2)])],
 'menu': [('l', [(4, 7), (20, 7)]), ('l', [(4, 12), (20, 12)]), ('l', [(4, 17), (20, 17)])],
 'more': [('C', 5.5, 12, 1.6), ('C', 12, 12, 1.6), ('C', 18.5, 12, 1.6)],
 'max': [('r', 4.5, 4.5, 19.5, 19.5, 2)], 'restore': [('r', 4, 8, 16, 20, 1.8), ('l', [(8.5, 7.5), (8.5, 5), (9.5, 4), (19, 4), (20, 5), (20, 14.5), (19, 15.5), (16.5, 15.5)])],
 'home': [('l', [(3, 11.6), (12, 3.8), (21, 11.6)]), ('l', [(5.6, 9.8), (5.6, 20), (18.4, 20), (18.4, 9.8)]), ('l', [(10, 20), (10, 14.4), (14, 14.4), (14, 20)])],
 'download': [('l', [(12, 3.5), (12, 15)]), ('l', [(7, 10.5), (12, 15.4), (17, 10.5)]), ('l', [(4, 20), (20, 20)])],
 'eye': [('a', 12, 17.6, 11, 207, 333), ('a', 12, 6.4, 11, 27, 153), ('c', 12, 12, 2.8)],
 'filter': [('l', [(3.5, 5), (20.5, 5), (14, 12.6), (14, 18), (10, 20.2), (10, 12.6), (3.5, 5)])],
 'save': [('l', [(4.5, 20), (4, 19.5), (4, 4.5), (4.5, 4), (16, 4), (20, 8), (20, 19.5), (19.5, 20), (4.5, 20)]), ('l', [(8, 20), (8, 14), (16, 14), (16, 20)]), ('l', [(8.5, 4), (8.5, 8), (14, 8)])],
 'star': [('F', star(12, 12.8, 10))], 'dice': [('r', 4, 4, 20, 20, 3), ('C', 8.6, 8.6, 1.4), ('C', 15.4, 8.6, 1.4), ('C', 12, 12, 1.4), ('C', 8.6, 15.4, 1.4), ('C', 15.4, 15.4, 1.4)],
 'user': [('c', 12, 8, 4.2), ('a', 12, 21.5, 7.8, 190, 350)],
 'apps': [('R', 3.6, 3.6, 10, 10, 1.6), ('R', 14, 3.6, 20.4, 10, 1.6), ('R', 3.6, 14, 10, 20.4, 1.6), ('R', 14, 14, 20.4, 20.4, 1.6)],
 'bolt': [('F', [(13.4, 2.5), (5.4, 13.4), (11.2, 13.4), (10.4, 21.5), (18.6, 10.2), (12.6, 10.2)])],
 'sat': [('r', 9.6, 9.6, 14.4, 14.4, .8), ('r', 2.6, 9.4, 7, 14.6, .6), ('r', 17, 9.4, 21.4, 14.6, .6), ('l', [(7, 12), (9.6, 12)]), ('l', [(14.4, 12), (17, 12)]), ('a', 12, 14.4, 4.6, 45, 135)],
 'compass': [('c', 12, 12, 9), ('F', [(16.4, 7.6), (13.4, 13.4), (7.6, 16.4), (10.6, 10.6)])],
 'camera': [('l', [(3, 18.5), (3, 8.5), (4, 7.5), (7.6, 7.5), (9.2, 5), (14.8, 5), (16.4, 7.5), (20, 7.5), (21, 8.5), (21, 18.5), (20, 19.5), (4, 19.5), (3, 18.5)]), ('c', 12, 13, 3.6)],
 'link': [('r', 2.5, 8.2, 12.5, 15.8, 3.8), ('r', 11.5, 8.2, 21.5, 15.8, 3.8)],
 'edit': [('l', [(4, 20), (5.2, 15.4), (16, 4.6), (19.4, 8), (8.6, 18.8), (4, 20)])],
 'flag': [('l', [(5, 21), (5, 4)]), ('l', [(5, 4.6), (19, 4.6), (15.6, 9.3), (19, 14), (5, 14)])],
 'map': [('l', [(3, 6.4), (9, 4), (15, 6.6), (21, 4.4), (21, 17.6), (15, 20), (9, 17.4), (3, 19.6), (3, 6.4)]), ('l', [(9, 4), (9, 17.4)]), ('l', [(15, 6.6), (15, 20)])],
 'locate': [('c', 12, 12, 6), ('C', 12, 12, 2.2)] + [('l', [(12 + 6 * dx, 12 + 6 * dy), (12 + 9.6 * dx, 12 + 9.6 * dy)]) for dx, dy in ((0, 1), (0, -1), (1, 0), (-1, 0))],
 'trail': [('l', [(2.5, 19), (9, 6.6), (13.2, 14.4), (15.8, 10.4), (21.5, 19), (2.5, 19)])],
 'tent': [('l', [(12, 5), (3, 19.5), (21, 19.5), (12, 5)]), ('l', [(9.2, 19.5), (12, 13.4), (14.8, 19.5)])],
 'dock': [('r', 2.5, 4.5, 21.5, 19.5, 2.4), ('R', 5.6, 13.6, 8.8, 16.8, .8), ('R', 10.4, 13.6, 13.6, 16.8, .8), ('R', 15.2, 13.6, 18.4, 16.8, .8)],
 'car': [('l', [(5.2, 10.6), (7.4, 5), (16.6, 5), (18.8, 10.6)]), ('r', 3, 10.6, 21, 17.4, 2.2), ('C', 7.2, 14, 1.3), ('C', 16.8, 14, 1.3), ('l', [(6.2, 17.6), (6.2, 20)]), ('l', [(17.8, 17.6), (17.8, 20)])],
 'medal': [('c', 12, 15.4, 5.6), ('C', 12, 15.4, 1.7), ('l', [(9, 10.6), (5.6, 3.2), (10, 3.2), (12, 7.6), (14, 3.2), (18.4, 3.2), (15, 10.6)])],
 'tree': [('l', [(12, 2.8), (6.8, 10), (17.2, 10), (12, 2.8)]), ('l', [(9, 10), (4.4, 17.4), (19.6, 17.4), (15, 10)]), ('l', [(12, 17.4), (12, 21.4)])],
 'snow': [op for i in range(6) for a in [i * math.pi / 3] for op in (('l', [(12, 12), (12 + 9.4 * math.sin(a), 12 - 9.4 * math.cos(a))]), ('l', [(12 + 8.4 * math.sin(a - .36), 12 - 8.4 * math.cos(a - .36)), (12 + 5.4 * math.sin(a), 12 - 5.4 * math.cos(a)), (12 + 8.4 * math.sin(a + .36), 12 - 8.4 * math.cos(a + .36))]))],
 'level': [('r', 2.2, 7.6, 21.8, 16.4, 3), ('C', 12, 12, 2.3), ('l', [(7.8, 8), (7.8, 16)]), ('l', [(16.2, 8), (16.2, 16)])],
 'academy': [('l', [(12, 4.4), (1.8, 9.4), (12, 14.4), (22.2, 9.4), (12, 4.4)]), ('l', [(6, 11.8), (6, 16.8), (9, 18.8), (12, 19.4), (15, 18.8), (18, 16.8), (18, 11.8)]), ('l', [(21.4, 10), (21.4, 16.4)])],
 'book': [('l', [(12, 6.4), (9.6, 4.9), (6.4, 4.4), (3, 4.8), (3, 18.4), (6.4, 18), (9.6, 18.5), (12, 20), (14.4, 18.5), (17.6, 18), (21, 18.4), (21, 4.8), (17.6, 4.4), (14.4, 4.9), (12, 6.4), (12, 20)])],
 'flask': [('l', [(8.6, 3), (15.4, 3)]), ('l', [(10, 3), (10, 9.4), (4.4, 19), (5.6, 21), (18.4, 21), (19.6, 19), (14, 9.4), (14, 3)]), ('l', [(7.4, 15.2), (16.6, 15.2)])],
 'pillar': [('l', [(12, 3), (3, 8), (21, 8), (12, 3)]), ('l', [(3, 20.6), (21, 20.6)]), ('l', [(6.4, 11), (6.4, 17.6)]), ('l', [(12, 11), (12, 17.6)]), ('l', [(17.6, 11), (17.6, 17.6)])],
 'sigma': [('l', [(18, 7), (18, 4), (6, 4), (13, 12), (6, 20), (18, 20), (18, 17)])],
 'speech': [('l', [(20.6, 5), (3.4, 5), (3.4, 16.6), (7, 16.6), (7, 21), (11.6, 16.6), (20.6, 16.6), (20.6, 5)]), ('l', [(7.4, 9), (16.6, 9)]), ('l', [(7.4, 12.6), (13, 12.6)])],
 'spark': [('F', spark(10, 13.4, 9.6)), ('F', spark(19, 5, 3.8))],
 'send': [('l', [(12, 19.5), (12, 5)]), ('l', [(5.5, 11.2), (12, 4.7), (18.5, 11.2)])],
 # a chip in the corners of a finder
 'xray': [('l', [(3, 7.5), (3, 3), (7.5, 3)]), ('l', [(16.5, 3), (21, 3), (21, 7.5)]), ('l', [(21, 16.5), (21, 21), (16.5, 21)]), ('l', [(7.5, 21), (3, 21), (3, 16.5)]), ('r', 7.4, 7.4, 16.6, 16.6, 1.8), ('C', 12, 12, 1.9)],
}

def draw_icon(ops, px, width):
    S = 8
    im = Image.new('L', (px * S, px * S), 0)
    d = ImageDraw.Draw(im)
    k = px * S / 24.0
    base = width * S
    w = base
    def dot(x, y, r): d.ellipse([x - r, y - r, x + r, y + r], fill=255)
    def stroke(pts, w):
        for a, b in zip(pts, pts[1:]): d.line([a, b], fill=255, width=int(round(w)))
        for x, y in pts: dot(x, y, w / 2)
    for op in ops:
        t = op[0]
        if t == 'w': w = base * op[1]
        elif t == 'l': stroke([(x * k, y * k) for x, y in op[1]], w)
        elif t == 'X':   # a hole
            x, y, r = op[1] * k, op[2] * k, op[3] * k
            d.ellipse([x - r, y - r, x + r, y + r], fill=0)
        elif t in 'cC':
            x, y, r = op[1] * k, op[2] * k, op[3] * k
            if t == 'C': dot(x, y, max(r, w * .62))
            else: stroke([(x + r * math.cos(a / 36 * math.pi), y + r * math.sin(a / 36 * math.pi)) for a in range(73)], w)
        elif t in 'rR':
            x0, y0, x1, y1, r = [v * k for v in op[1:6]]
            if t == 'R': d.rounded_rectangle([x0, y0, x1, y1], r, fill=255)
            else:
                pts = []
                for cx, cy, a0 in ((x1 - r, y0 + r, -90), (x1 - r, y1 - r, 0), (x0 + r, y1 - r, 90), (x0 + r, y0 + r, 180)):
                    pts += [(cx + r * math.cos(math.radians(a0 + i * 15)), cy + r * math.sin(math.radians(a0 + i * 15))) for i in range(7)]
                stroke(pts + pts[:1], w)
        elif t == 'a':
            x, y, r = op[1] * k, op[2] * k, op[3] * k
            n = max(6, int(abs(op[5] - op[4]) / 5))
            stroke([(x + r * math.cos(math.radians(op[4] + (op[5] - op[4]) * i / n)), y + r * math.sin(math.radians(op[4] + (op[5] - op[4]) * i / n))) for i in range(n + 1)], w)
        elif t == 'F':
            pts = [(x * k, y * k) for x, y in op[1]]
            d.polygon(pts, fill=255); stroke(pts + pts[:1], w * .8)
    return im.resize((px, px), Image.BOX)

def pack4(vals):
    vals = list(vals) + [0] * (len(vals) & 1)
    return bytes((vals[i] << 4) | vals[i + 1] for i in range(0, len(vals), 2))

def carray(name, data, typ='uint8_t'):
    s = 'static const %s %s[] = {' % (typ, name)
    return s + ','.join(str(b) for b in data) + '};\n'

def main():
    out = ['// Made by tools/mkassets.py: Ubuntu Sans (Ubuntu Font Licence 1.0), a few signs of DejaVu Sans (Bitstream Vera licence) and our own icons. Do not edit.\n#include "assets.h"\n\n']
    hdr = ['// Made by tools/mkassets.py. Do not edit.\n#pragma once\n#include <stdint.h>\n\n'
           'struct Glyph { uint32_t off; uint8_t w, h; int8_t x, y; uint8_t adv; };   // 4-bit alpha, rows packed end to end\n'
           'struct Font { const uint16_t *cps; const Glyph *g; const uint8_t *bits; uint16_t n; uint8_t h, asc; };   // h: line height\n']
    total = 0
    for name, size, wght, wdth in FONTS:
        f = ImageFont.truetype(TTF_I if name == 'F12I' else TTF, size)
        f.set_variation_by_axes([wdth, wght] if f.get_variation_axes()[0]['name'] in (b'Width', 'Width') else [wght, wdth])
        cps = [ord(c) for c in ' 0123456789:-'] if name == 'F72' else BIG if name in ('F34', 'F48') else CPS if name == 'F20' else CPS + MORE
        def same(a, b): return (a[0].size, a[1], bytes(a[0])) == (b[0].size, b[1], bytes(b[0]))
        def lacks(f, c): return same(f.getmask2(chr(c), mode='L', anchor='ls'), f.getmask2(chr(0xffff), mode='L', anchor='ls'))   # what it draws for a letter it hasn't got
        spare = ImageFont.truetype(SPARE, size * .9)
        face = {c: spare if c in MORE and lacks(f, c) else f for c in cps}
        for c in cps: assert c not in MORE or not lacks(face[c], c), hex(c)
        cps = sorted(cps)
        bits, gl = b'', []
        asc = 0
        for cp in cps:
            m, off = face[cp].getmask2(chr(cp), mode='L', anchor='ls')
            w, h = m.size
            px = [min(15, int((v / 255.0) ** 0.86 * 15 + .5)) for v in m] if w * h else []
            adv = face[cp].getlength(chr(cp))
            gl.append((len(bits), w, h, off[0], off[1], max(3, int(adv + 0.8)) if cp == 32 else int(round(adv))))   # a space never rounds down: words run together
            if px: bits += pack4(px)
            if chr(cp) in 'HAkl0': asc = max(asc, -off[1])
        lh = int(round(size * 1.25))
        total += len(bits) + len(gl) * 12
        out.append(carray(name + '_cps', cps, 'uint16_t'))
        out.append('static const Glyph %s_g[] = {%s};\n' % (name, ','.join('{%d,%d,%d,%d,%d,%d}' % g for g in gl)))
        out.append(carray(name + '_b', bits))
        out.append('const Font %s = {%s_cps, %s_g, %s_b, %d, %d, %d};\n\n' % (name, name, name, name, len(cps), lh, asc))
        hdr.append('extern const Font %s;\n' % name)
    out.append(carray('NOISE_b', list(NOISE)).replace('static const uint8_t NOISE_b[]', 'const uint8_t NOISE[64 * 64]'))
    hdr.append('extern const uint8_t NOISE[64 * 64];   // blue noise, 0..255: gradients are dithered with it (art/noise.py)\n')
    names = list(ICONS)
    hdr.append('\nenum Icon : uint8_t { I_NONE, %s, I_COUNT };\n' % ', '.join('I_' + n.upper() for n in names))
    hdr.append('extern const uint8_t ICON16[I_COUNT][128], ICON24[I_COUNT][288], ICON32[I_COUNT][512];   // 4-bit alpha\nextern const char *const ICON_NAMES[I_COUNT];\n')
    sheet = Image.new('L', (12 * 56, ((len(names) + 11) // 12) * 60), 0)
    for px, wd in ((16, 1.35), (24, 2.0), (32, 2.3)):
        out.append('const uint8_t ICON%d[I_COUNT][%d] = {{0},\n' % (px, px * px // 2))
        for i, n in enumerate(names):
            im = draw_icon(ICONS[n], px, wd)
            out.append('{' + ','.join(str(b) for b in pack4([min(15, (v + 8) // 17) for v in im.getdata()])) + '},\n')
            if px != 24: sheet.paste(im, (i % 12 * 56 + (2 if px == 32 else 37), i // 12 * 60 + (10 if px == 32 else 18)))
        out.append('};\n')
    out.append('const char *const ICON_NAMES[I_COUNT] = {"", %s};\n' % ', '.join('"%s"' % n for n in names))
    open(os.path.join(ROOT, 'os/ui/assets.cpp'), 'w').write(''.join(out))
    open(os.path.join(ROOT, 'os/ui/assets.h'), 'w').write(''.join(hdr))
    os.makedirs(os.path.join(HERE, 'host/out'), exist_ok=True)
    sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(os.path.join(HERE, 'host/out/icons.png'))
    print('fonts %d KB, icons %d KB (%d icons)' % (total // 1024, len(names) * 928 // 1024, len(names)))
main()
