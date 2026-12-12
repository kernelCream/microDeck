#!/usr/bin/env python3
"""Renders MicroKnowledge's fonts into shared/ai_fonts.h as VLW (LovyanGFX's anti-aliased format).

Ubuntu Sans, Ubuntu Sans Italic and Ubuntu Sans Mono (Ubuntu Font Licence 1.0), rendered by FreeType at
each size, 8-bit alpha. ASCII, Latin-1 (accents) and the marks answers use (dashes, quotes, bullets,
arrows, maths); a mark the Ubuntu fonts lack comes from DejaVu Sans (free licence).

    python3 tools/mkfonts.py
"""
import os
import struct
from PIL import Image, ImageDraw, ImageFont

U = "/usr/share/fonts/truetype/ubuntu/"
SANS, ITALIC, MONO = U + "UbuntuSans[wdth,wght].ttf", U + "UbuntuSans-Italic[wdth,wght].ttf", U + "UbuntuSansMono[wght].ttf"
DEJAVU = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "shared", "ai_fonts.h")
CODES = (list(range(0x21, 0x7F)) + [c for c in range(0xA1, 0x100) if c != 0xAD] +
         [0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x2032, 0x2033, 0x20AC, 0x2122,
          0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x21D2, 0x2212, 0x221A, 0x221E, 0x2248, 0x2260, 0x2264, 0x2265,
          0x2713, 0x2717, 0x25CF, 0x25E6, 0x2192, 0x2605, 0x2606, 0x25B8, 0x00B7,
          0x0394, 0x03A3, 0x03A9, 0x03B1, 0x03B2, 0x03B3, 0x03B4, 0x03B8, 0x03BB, 0x03BC, 0x03C0, 0x03C1, 0x03C3, 0x03C4, 0x03C6, 0x03C9,
          0x2070, 0x2074, 0x2075, 0x2076, 0x2077, 0x2078, 0x2079, 0x207B, 0x2080, 0x2081, 0x2082, 0x2083, 0x1D50, 0x207F, 0x207A, 0x2153, 0x2044,
          0x201A, 0x0192, 0x201E, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x017D, 0x02DC, 0x0161, 0x203A, 0x0153, 0x017E, 0x0178])
CODES = sorted(set(CODES))

# name, file, pixel size, weight, what it is for
FONTS = [
    ("small", SANS, 13, 400, "labels, the Cardputer's text"),
    ("small_b", SANS, 13, 620, "small bold"),
    ("small_i", ITALIC, 13, 400, "small italic"),
    ("mono_s", MONO, 12, 400, "code on the Cardputer"),
    ("head_s", SANS, 15, 650, "headings on the Cardputer"),
    ("body", SANS, 16, 400, "the CYD's answer text"),
    ("body_b", SANS, 16, 650, "bold"),
    ("body_i", ITALIC, 16, 400, "italic"),
    ("mono", MONO, 14, 400, "code on the CYD"),
    ("h2", SANS, 18, 650, "## headings, CYD"),
    ("h1", SANS, 22, 700, "# headings and the empty screen, CYD"),
]


def load(path, size, weight):
    f = ImageFont.truetype(path, size)
    try:
        axes = f.get_variation_axes()
        f.set_variation_by_axes([weight if a["name"] in (b"Weight", "Weight") else 100 for a in axes])
    except Exception:
        pass
    return f


def has_glyph(f, ch, notdef):
    m = f.getmask(ch)
    return bytes(m) != notdef[0] or m.size != notdef[1]


def vlw(path, size, weight):
    main = load(path, size, weight)
    fb = ImageFont.truetype(DEJAVU, size)
    nd = main.getmask("")   # a private-use code point: the font's "missing" box
    notdef = (bytes(nd), nd.size)
    glyphs, bitmaps = [], []
    for cp in CODES:
        ch = chr(cp)
        f = main if has_glyph(main, ch, notdef) else fb
        adv = round(f.getlength(ch))
        box = f.getbbox(ch, anchor="ls")
        if box[2] <= box[0] or box[3] <= box[1]:
            glyphs.append((cp, 0, 0, adv, 0, 0))
            bitmaps.append(b"")
            continue
        pad = size
        img = Image.new("L", (box[2] - box[0] + 2 * pad, box[3] - box[1] + 2 * pad), 0)
        ImageDraw.Draw(img).text((pad - box[0], pad - box[1]), ch, font=f, fill=255, anchor="ls")
        bb = img.getbbox()
        a = img.crop(bb)
        w, h = a.size
        dx = bb[0] - pad + box[0]
        dy = -(bb[1] - pad + box[1])   # top of the glyph above the baseline
        glyphs.append((cp, h, w, adv, dy, dx))
        bitmaps.append(bytes(a.getdata()))
    asc = -main.getbbox("d", anchor="ls")[1]
    desc = main.getbbox("p", anchor="ls")[3]
    out = bytearray(struct.pack(">6i", len(glyphs), 11, size, 0, asc, desc))
    for cp, h, w, adv, dy, dx in glyphs:
        out += struct.pack(">7i", cp, h, w, adv, dy, dx, 0)
    for b in bitmaps:
        out += b
    space = round(main.getlength(" "))
    return bytes(out), space, asc, desc


def main():
    lines = ["// MicroKnowledge's fonts, made by tools/mkfonts.py: Ubuntu Sans, Italic and Mono (Ubuntu Font Licence 1.0),",
             "// a few marks from DejaVu Sans. VLW, 8-bit alpha. Do not edit.",
             "#pragma once", "#include <stdint.h>", ""]
    for name, path, size, weight, what in FONTS:
        data, space, asc, desc = vlw(path, size, weight)
        N = name.upper()
        lines.append("// %s: %d px, %s" % (name, size, what))
        lines.append("static const int %s_SPACE = %d, %s_ASCENT = %d, %s_DESCENT = %d;" % (N, space, N, asc, N, desc))
        lines.append("static const uint8_t %s_VLW[%d] = {" % (N, len(data)))
        for i in range(0, len(data), 24):
            lines.append("    " + ", ".join("0x%02x" % b for b in data[i:i + 24]) + ",")
        lines.append("};")
        lines.append("")
        print("%-8s %2d px  %6d bytes" % (name, size, len(data)))
    open(OUT, "w").write("\n".join(lines))
    print("wrote", OUT)


if __name__ == "__main__":
    main()
