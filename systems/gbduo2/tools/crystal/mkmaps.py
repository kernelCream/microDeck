#!/usr/bin/env python3
"""Pokemon Crystal's maps, drawn from your own ROM, one picture per map for GBDuo 2's MAPS page.

    python3 mkmaps.py ROM SYMFILE MAPS_ASM OUTDIR [--png]

ROM       your Pokemon Crystal (international English, 1.0 or 1.1)
SYMFILE   pokecrystal.sym or pokecrystal11.sym (pret/pokecrystal, "symbols" branch), matching the ROM
MAPS_ASM  data/maps/maps.asm from pret/pokecrystal (only the map names and their order are taken)
OUTDIR    gets "GGNN Name.jpg": GG = map group, NN = map number (what wMapGroup / wMapNumber hold),
          so the MAPS page can pick the picture for where you are (map = DCB5 DCB6 in the .watch file)

Everything drawn comes from the ROM: map blocks, metatiles, the LZ-compressed tileset graphics, the
palette maps, the per-town roofs and roof colours, the daytime palettes. JPG, because the Cardputer
decodes it in ~3 KB (PNG needs a 32 KB window, more than is free while the CYD is linked).
"""
import re
import sys
from PIL import Image

ROOF_TILES, ROOF_FIRST = 9, 0x0A
QUALITY = 85
DAY = 1            # wTimeOfDayPal: MORN 0, DAY 1, NITE 2, DARK 3
PAL_ROOF = 6
TOWN, ROUTE = 1, 2
TILESET_JOHTO, TILESET_JOHTO_MODERN, TILESET_BATTLE_TOWER_OUTSIDE = 1, 2, 4


def load_syms(path):
    s = {}
    for line in open(path):
        m = re.match(r'([0-9a-fA-F]{2}):([0-9a-fA-F]{4}) (\S+)', line)
        if m:
            s[m.group(3)] = (int(m.group(1), 16), int(m.group(2), 16))
    return s


class Rom:
    def __init__(self, data):
        self.d = data

    def off(self, bank, addr):
        return addr if addr < 0x4000 else bank * 0x4000 + (addr - 0x4000)

    def b(self, bank, addr, n=1):
        o = self.off(bank, addr)
        return self.d[o:o + n]

    def u8(self, bank, addr):
        return self.d[self.off(bank, addr)]

    def u16(self, bank, addr):
        o = self.off(bank, addr)
        return self.d[o] | self.d[o + 1] << 8

    def lz(self, bank, addr):
        """Gen 2's LZ3 (home/decompress.asm)."""
        src = self.off(bank, addr)
        d = self.d
        out = bytearray()
        while True:
            c = d[src]
            if c == 0xFF:
                return bytes(out)
            cmd = c >> 5
            if cmd == 7:   # long: 111xxxyy yyyyyyyy
                cmd = (c >> 2) & 7
                n = ((c & 3) << 8 | d[src + 1]) + 1
                src += 2
            else:
                n = (c & 0x1F) + 1
                src += 1
            if cmd == 0:
                out += d[src:src + n]; src += n
            elif cmd == 1:
                out += bytes([d[src]]) * n; src += 1
            elif cmd == 2:
                a, b2 = d[src], d[src + 1]; src += 2
                out += bytes(a if i % 2 == 0 else b2 for i in range(n))
            elif cmd == 3:
                out += bytes(n)
            else:
                o = d[src]
                if o & 0x80:   # back from here, 7 bits
                    start = len(out) - (o & 0x7F) - 1; src += 1
                else:          # from the start, 15 bits
                    start = (o << 8 | d[src + 1]); src += 2
                if cmd == 4:
                    for i in range(n): out.append(out[start + i])
                elif cmd == 5:
                    for i in range(n): out.append(int('{:08b}'.format(out[start + i])[::-1], 2))
                elif cmd == 6:
                    for i in range(n): out.append(out[start - i])
                else:
                    raise ValueError('bad LZ command %d' % cmd)


def rgb(lo, hi):
    v = lo | hi << 8
    return tuple(((v >> s) & 31) * 255 // 31 for s in (0, 5, 10))


def map_names(asm):
    """[[name, ...] per group] in order, from data/maps/maps.asm."""
    groups, cur = [], None
    for line in open(asm):
        if re.match(r'\s*MapGroup_\w+:', line):
            cur = []
            groups.append(cur)
        m = re.match(r'\s*map (\w+),', line)
        if m and cur is not None:
            cur.append(m.group(1))
    return groups


def pretty(name):
    s = re.sub(r'(?<=[a-z])(?=[A-Z0-9])|(?<=[0-9])(?=[A-Z])|(?<=[A-Z])(?=[A-Z][a-z])', ' ', name)
    return s.replace('Pokecenter', 'Pokemon Center').replace(' 1 F', ' 1F')


def decode_tile(t16):
    px = []
    for y in range(8):
        lo, hi = t16[2 * y], t16[2 * y + 1]
        px.append([((lo >> (7 - x)) & 1) | (((hi >> (7 - x)) & 1) << 1) for x in range(8)])
    return px


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    rom = Rom(open(sys.argv[1], 'rb').read())
    sym = load_syms(sys.argv[2])
    names = map_names(sys.argv[3])
    out = sys.argv[4]
    ext = 'png' if '--png' in sys.argv else 'jpg'
    import os
    os.makedirs(out, exist_ok=True)

    title = rom.d[0x134:0x13F].rstrip(b'\0').decode('ascii', 'replace')
    if not title.startswith('PM_CRYSTAL'):
        sys.exit('not Pokemon Crystal: %r' % title)

    gp_bank, gp = sym['MapGroupPointers']
    ts_bank, ts = sym['Tilesets']
    pm_bank = sym['_LoadOverworldAttrmapPals'][0]       # the palette maps sit in this bank
    pal_bank, pal = sym['TilesetBGPalette']
    env_bank, env = sym['EnvironmentColorsPointers']
    roof_bank, roofs = sym['Roofs']
    mgr_bank, mgr = sym['MapGroupRoofs']
    rp_bank, rp = sym['RoofPals']

    tileset_cache = {}
    made = 0
    for g, group in enumerate(names):
        gptr = rom.u16(gp_bank, gp + 2 * g)
        for m, name in enumerate(group):
            h = rom.b(gp_bank, gptr + 9 * m, 9)
            attr_bank, tileset, environment = h[0], h[1], h[2]
            attr = h[3] | h[4] << 8
            tod = h[7] & 0x0F
            a = rom.b(attr_bank, attr, 12)
            height, width = a[1], a[2]
            blocks = rom.b(a[3], a[4] | a[5] << 8, width * height)

            if tileset not in tileset_cache:
                t = rom.b(ts_bank, ts + 15 * tileset, 15)
                gfx = rom.lz(t[0], t[1] | t[2] << 8)
                meta = (t[3], t[4] | t[5] << 8)
                palmap = rom.b(pm_bank, t[13] | t[14] << 8, 128)
                tileset_cache[tileset] = (gfx, meta, palmap)
            gfx, meta, palmap = tileset_cache[tileset]
            gfx = bytearray(gfx) + bytes(max(0, 0xC0 * 16 - len(gfx)))

            # the town's own roof tiles
            if tileset in (TILESET_JOHTO, TILESET_JOHTO_MODERN, TILESET_BATTLE_TOWER_OUTSIDE):
                r = rom.u8(mgr_bank, mgr + g + 1)
                if r != 0xFF:
                    gfx[ROOF_FIRST * 16:(ROOF_FIRST + ROOF_TILES) * 16] = rom.b(roof_bank, roofs + r * ROOF_TILES * 16, ROOF_TILES * 16)

            # the eight background palettes for this environment by day (or the map's fixed time;
            # dark caves are drawn as if Flash were used: pitch black is no use as a map)
            time = {1: 1, 2: 2, 3: 0, 4: DAY}.get(tod, DAY)
            table = rom.u16(env_bank, env + 2 * (environment & 7))
            idx = rom.b(env_bank, table + 8 * time, 8)
            pals = []
            for i in idx:
                raw = rom.b(pal_bank, pal + 8 * i, 8)
                pals.append([rgb(raw[2 * k], raw[2 * k + 1]) for k in range(4)])
            if environment in (TOWN, ROUTE):
                raw = rom.b(rp_bank, rp + 8 * (g + 1) + (4 if time >= 2 else 0), 4)
                pals[PAL_ROOF][1] = rgb(raw[0], raw[1])
                pals[PAL_ROOF][2] = rgb(raw[2], raw[3])

            tiles = {}

            def tile_px(tid):
                if tid in tiles:
                    return tiles[tid]
                nyb = palmap[tid >> 1]
                nyb = (nyb >> 4) if tid & 1 else (nyb & 15)
                bank, p = (nyb >> 3) & 1, nyb & 7
                i = tid & 0x7F
                if i >= 0x60:
                    px = [[0] * 8 for _ in range(8)]   # text tiles: not part of the map
                else:
                    n = i + (0x60 if bank else 0)
                    px = decode_tile(gfx[n * 16:n * 16 + 16])
                img = Image.new('RGB', (8, 8))
                img.putdata([pals[p][c] for row in px for c in row])
                tiles[tid] = img
                return img

            im = Image.new('RGB', (width * 32, height * 32))
            for by in range(height):
                for bx in range(width):
                    blk = blocks[by * width + bx]
                    mt = rom.b(meta[0], meta[1] + blk * 16, 16)
                    for k in range(16):
                        im.paste(tile_px(mt[k]), (bx * 32 + (k & 3) * 8, by * 32 + (k >> 2) * 8))
            fn = '%02x%02x %s.%s' % (g + 1, m + 1, pretty(name), ext)
            path = os.path.join(out, fn)
            if width == 0 or height == 0:
                continue
            if ext == 'jpg':
                try:
                    im.save(path, quality=QUALITY, subsampling=0, optimize=True)
                except OSError:   # Pillow's optimizer fails on some sizes: plain Huffman tables then
                    im.save(path, quality=QUALITY, subsampling=0)
            else:
                im.save(path)
            made += 1
    print('%d maps -> %s' % (made, out))


if __name__ == '__main__':
    main()
