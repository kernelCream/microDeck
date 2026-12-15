#!/usr/bin/env python3
"""PC preview of Sky's Cardputer screen (240x135), drawn with the same fonts (shared/sky_font.h) the way
cardputer/main/gfx.cpp draws them, so the layout can be checked without the device.
   tools/host/cardputer_preview.py out.png [page]      page: info, tonight, keys, here
The pages' text is sample text; the positions are main.cpp's draw()."""
import os, re, sys
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
W, H = 240, 135


def load_fonts():
    src = open(os.path.join(ROOT, 'shared', 'sky_font.h'), encoding='utf-8').read()
    fonts = {}
    for name in 'SML':
        g = re.search(r'FONT_%s_G\[\d+\] = \{(.*?)\};' % name, src).group(1)
        glyphs = [tuple(int(v) for v in m.split(',')) for m in re.findall(r'\{([-\d,]+)\}', g)]
        bits = [int(v) for v in re.search(r'FONT_%s_B\[\d+\] = \{(.*?)\};' % name, src).group(1).split(',')]
        hdr = re.search(r'SkyFont FONT_%s = \{FONT_%s_G, FONT_%s_B, (\d+), (\d+)\}' % (name, name, name), src)
        fonts[name] = (glyphs, bits, int(hdr.group(1)), int(hdr.group(2)))
    return [fonts['S'], fonts['M'], fonts['L']]


FONTS = load_fonts()


def rgb(c):
    return ((c >> 11) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31)


class Screen:
    def __init__(self, baseline):
        self.img = Image.new('RGB', (W, H))
        self.px = self.img.load()
        self.baseline = baseline   # True: y is the baseline (as the layout means it)

    def rect(self, x, y, w, h, c):
        for j in range(max(0, y), min(H, y + h)):
            for i in range(max(0, x), min(W, x + w)):
                self.px[i, j] = rgb(c)

    def text_w(self, s, font=1):
        g = FONTS[font][0]
        return sum(g[gi(ch)][5] for ch in s)

    def text(self, x, y, s, c, font=1):
        glyphs, bits, height, ascent = FONTS[font]
        fg = rgb(c)
        top = y - ascent if self.baseline else y
        for ch in s:
            off, w, h, xo, yo, adv = glyphs[gi(ch)]
            for j in range(h):
                yy = top + yo + j
                if not 0 <= yy < H:
                    continue
                for i in range(w):
                    k = j * w + i
                    a = (bits[off + (k >> 1)] >> (0 if k & 1 else 4)) & 15
                    xx = x + xo + i
                    if a and 0 <= xx < W:
                        bg = self.px[xx, yy]
                        self.px[xx, yy] = tuple(bg[n] + (fg[n] - bg[n]) * a // 15 for n in range(3))
            x += adv
        return x

    def text_right(self, xr, y, s, c, font=1):
        return self.text(xr - self.text_w(s, font), y, s, c, font)


def gi(ch):
    c = ord(ch)
    return c - 32 if 32 <= c <= 127 else 96 + (c - 128) if 128 <= c < 152 else ord('?') - 32


BG, INK, DIM, ACC, BLU = 0x0843, 0xEF7D, 0x9CF3, 0xFDA0, 0x5D7F


def draw(page, baseline):
    s = Screen(baseline)
    s.rect(0, 0, W, H, BG)
    s.rect(0, 0, W, 17, 0x10A6)
    x = s.text(4, 13, '18:42', INK, 1)
    s.text(x + 6, 12, 'Sat 12 Dec 2026', DIM, 0)
    s.text_right(W - 4, 12, 'GPS  7 sats', BLU, 0)
    if page == 'here':
        y = 34
        s.text(5, y, '40.7128 N   74.0060 W', 0xFFFF, 1)
        y += 14; s.text(5, y, '3D fix, 11 of 23 satellites, very good (~3 m)', DIM, 0)
        y += 12; s.text(5, y, '12 m above sea level   (a place picked: G)', DIM, 0)
        y += 16; s.text(5, y, 'Straight up: Cassiopeia', INK, 0)
        y += 12; s.text(5, y, 'Sun -19\x7f: astronomical twilight', DIM, 0)
        y += 12; s.text(5, y, 'Moon 23\x7f up in the SE, 12% lit', DIM, 0)
        y += 12; s.text(5, y, 'UTC 23:42:10  sidereal 01:23  clock: GPS', DIM, 0)
        s.text(5, 131, 'L back   P places   G use the GPS   I tonight', 0x6B4D, 0)
        return s.img
    if page == 'keys':
        L = ['; . , /  look round (Fn faster)   - = zoom', 'Enter centre+follow  Tab planets  S search', 'Space pause  [ ] time speed  R now',
             'H J  -/+ hour     D F  -/+ day     P place', 'C lines V con.names N star names M Milky Way', 'G grid E ecliptic A air B ground O deep sky',
             'Z red  Fn[ ] bright  I info  T clock  L here']
        for i, l in enumerate(L):
            s.text(4, 31 + i * 14, l, DIM if i % 2 else INK, 0)
        s.text(4, 131, 'CYD 24 fps  (9 ms prepare, 31 ms draw)', 0x6B4D, 0)
        return s.img
    if page == 'tonight':
        title, sub = 'Tonight', 'Sunset 16:29   dark 18:06   sunrise 07:10'
        lines = ['Moon: Waning crescent, 12% (rise 04:51, set 14:40)', 'Up after dark: Jupiter Saturn Uranus', 'S search  Tab planets  tap the sky']
    else:
        title, sub = 'Jupiter', 'Planet, magnitude -2.7, in Gemini'
        lines = ['Alt +34.5\x7f   Az 112.3\x7f (SE)', 'Rise 17:02   High 00:41   Set 08:12', '4.21 AU away (light: 35 min)', 'Disc 46.8"   99% lit']
    s.text(5, 38, title, BLU if page == 'tonight' else 0xFFFF, 2)
    s.text(5, 52, sub, ACC, 0)
    for i, l in enumerate(lines):
        s.text(5, 67 + i * 12, l, INK if i == 0 and page != 'tonight' else DIM, 0)
    s.rect(0, H - 13, W, 13, 0x10A6)
    s.text(4, H - 3, 'looking SE 135\x7f  up 30\x7f  field 100\x7f  following', DIM, 0)
    return s.img


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 else 'cardputer.png'
    page = sys.argv[2] if len(sys.argv) > 2 else 'info'
    img = draw(page, True)   # y is the baseline, as gfx.cpp draws it (draw(page, False): as it drew before 2026-12-12)
    img.resize((W * 3, H * 3), Image.NEAREST).save(out)
    print(out)
