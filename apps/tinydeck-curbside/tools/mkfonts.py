#!/usr/bin/env python3
"""Renders Curbside's type into shared/font_data.h: Ubuntu Sans (Ubuntu Font Licence 1.0), 4-bit alpha, ASCII.

    python3 tools/mkfonts.py   (needs Pillow)
"""
import os
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/ubuntu/UbuntuSans[wdth,wght].ttf"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "shared", "font_data.h")
CODES = list(range(0x20, 0x7F))

# name, pixel size, weight, width, what it is for
FONTS = [
    ("S", 11, 500, 100, "small print: hints, keys, labels"),
    ("SB", 12, 700, 100, "small headings, in capitals"),
    ("M", 15, 650, 100, "names, lists"),
    ("L", 22, 700, 100, "titles, numbers"),
    ("XL", 36, 750, 95, "the big word: Parked, Crashed"),
]


def render(size, weight, width):
    f = ImageFont.truetype(FONT, size)
    f.set_variation_by_axes([width, weight])
    asc = -f.getbbox("H", anchor="ls")[1]
    glyphs, bits = [], bytearray()
    for cp in CODES:
        ch = chr(cp)
        adv = round(f.getlength(ch))
        box = f.getbbox(ch, anchor="ls")
        if box[2] <= box[0] or box[3] <= box[1] or cp == 0x20:
            glyphs.append((len(bits), 0, 0, 0, 0, adv))
            continue
        pad = size
        img = Image.new("L", (box[2] - box[0] + 2 * pad, box[3] - box[1] + 2 * pad), 0)
        ImageDraw.Draw(img).text((pad - box[0], pad - box[1]), ch, font=f, fill=255, anchor="ls")
        bb = img.getbbox()
        if not bb:
            glyphs.append((len(bits), 0, 0, 0, 0, adv))
            continue
        a = img.crop(bb)
        w, h = a.size
        dx = bb[0] - pad + box[0]
        dy = bb[1] - pad + box[1]
        px = [(v * 15 + 127) // 255 for v in a.getdata()]
        if len(px) % 2:
            px.append(0)
        off = len(bits)
        for i in range(0, len(px), 2):
            bits.append(px[i] | px[i + 1] << 4)
        glyphs.append((off, w, h, dx, dy, adv))
    return glyphs, bytes(bits), asc


with open(OUT, "w") as o:
    o.write("// Made by tools/mkfonts.py: Ubuntu Sans (Ubuntu Font Licence 1.0), 4-bit alpha, ASCII. Do not edit.\n")
    o.write("#pragma once\n#include <stdint.h>\n\nnamespace fontdata {\n")
    o.write("struct Glyph { uint32_t off; uint8_t w, h; int8_t dx, dy; uint8_t adv; };\n")
    total = 0
    for name, size, weight, width, what in FONTS:
        g, b, asc = render(size, weight, width)
        total += len(b) + 9 * len(g)
        o.write(f"// {what}: {size} px, weight {weight}\n")
        o.write(f"static const int {name}_ASC = {asc}, {name}_SIZE = {size};\n")
        o.write(f"static const Glyph {name}_G[{len(g)}] = {{")
        o.write(",".join("{%d,%d,%d,%d,%d,%d}" % t for t in g))
        o.write("};\n")
        o.write(f"static const uint8_t {name}_B[{len(b)}] = {{\n")
        for i in range(0, len(b), 40):
            o.write(",".join(str(v) for v in b[i:i + 40]) + ",\n")
        o.write("};\n")
    o.write("}  // namespace fontdata\n")
print(OUT, total, "bytes")
