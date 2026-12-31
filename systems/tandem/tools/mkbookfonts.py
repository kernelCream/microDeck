#!/usr/bin/env python3
"""The Academy's book fonts -> os/apps/academy_fonts.cpp + os/apps/academy/fonts.h (4-bit alpha, one glyph a byte of Windows-1252).

Text is Noto Serif (SIL Open Font Licence 1.1), code DejaVu Sans Mono (the Bitstream Vera licence): both free to embed.
At 12.5 pixels an x is 6.5 high, which is what the packs' formulas were drawn for.
Run it with the system's python3, like mkassets.py."""
import os
from PIL import ImageFont
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = '/usr/share/fonts/truetype/'
R, B, I, M = T + 'noto/NotoSerif-Regular.ttf', T + 'noto/NotoSerif-Bold.ttf', T + 'noto/NotoSerif-Italic.ttf', T + 'dejavu/DejaVuSansMono.ttf'
# name, file, size, line height
FACES = [('TINY', R, 9.5, 12)] + [(n + s, f, z, lh) for s, z, lh in (('11', 11, 16), ('13', 12.5, 18), ('15', 15, 22)) for n, f in (('R', R), ('B', B), ('I', I))] + \
        [('B19', B, 19, 25), ('M10', M, 10, 14), ('M12', M, 12, 17)]

def main():
    out = ['// Made by tools/mkbookfonts.py: Noto Serif (SIL OFL 1.1), DejaVu Sans Mono (Bitstream Vera licence). Do not edit.\n#include "academy/fonts.h"\n\nnamespace book {\n']
    total = 0
    for name, path, size, lh in FACES:
        f = ImageFont.truetype(path, size)
        bits, gl, seen, asc = b'', [], {}, 0
        for b in range(0x20, 0x100):
            try: ch = bytes([b]).decode('cp1252')
            except UnicodeDecodeError: ch = '?'
            if b == 0x7F: ch = '?'
            if b == 0xA0: ch = ' '
            if b == 0xAD: ch = '-'
            if ch in seen: gl.append(seen[ch]); continue
            m, off = f.getmask2(ch, mode='L', anchor='ls')
            w, h = m.size
            px = [min(15, int((v / 255.0) ** 0.86 * 15 + .5)) for v in m] if w * h else []
            adv = f.getlength(ch)
            g = (len(bits), w, h, off[0], off[1], max(3, int(adv + .8)) if ch == ' ' else int(round(adv)))
            if px:
                px += [0] * (len(px) & 1)
                bits += bytes(px[i] << 4 | px[i + 1] for i in range(0, len(px), 2))
            if ch in 'Hdl': asc = max(asc, -off[1])
            seen[ch] = g; gl.append(g)
        assert len(bits) < 65536
        total += len(bits) + len(gl) * 8
        out.append('static const Letter %s_g[224] = {%s};\n' % (name, ','.join('{%d,%d,%d,%d,%d,%d}' % g for g in gl)))
        out.append('static const uint8_t %s_b[] = {%s};\n' % (name, ','.join(map(str, bits))))
        out.append('const Face %s = {%s_g, %s_b, %d, %d};\n\n' % (name, name, name, lh, asc))
    out.append('}  // namespace book\n')
    open(os.path.join(ROOT, 'os/apps/academy_fonts.cpp'), 'w').write(''.join(out))
    open(os.path.join(ROOT, 'os/apps/academy/fonts.h'), 'w').write(
        '// Made by tools/mkbookfonts.py. Do not edit.\n#pragma once\n#include <stdint.h>\n\nnamespace book {\n'
        'struct Letter { uint16_t off; uint8_t w, h; int8_t x, y; uint8_t adv; };   // 4-bit alpha, rows end to end\n'
        'struct Face {   // the glyphs by their byte of Windows-1252, from 0x20 on\n    const Letter *g;\n    const uint8_t *bits;\n    uint8_t h, asc;      // a line, and a capital\n'
        '    const Letter &at(uint8_t c) const { return g[c < 0x20 ? 0 : c - 0x20]; }\n};\n'
        'extern const Face %s;\n}  // namespace book\n' % ', '.join(f[0] for f in FACES))
    print('%d faces, %d KB' % (len(FACES), total // 1024))
main()
