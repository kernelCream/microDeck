#!/usr/bin/env python3
"""Packs the open sky data into shared/sky_data.h for both chips.

Source: d3-celestial by Olaf Frohn (BSD-3-Clause), third_party/d3-celestial:
  stars.6.json (HYG/Hipparcos stars to magnitude 6), starnames.json, constellations.json,
  constellations.lines.json, messier.json, mw.json (the Milky Way's brightness outlines).

Coordinates are J2000 RA/Dec. RA is stored as u16 (a full turn = 65536), Dec as s16 (90 deg = 16384).
The Milky Way becomes a cube map of brightness (6 faces x CUBE x CUBE), smoothed.
"""
import json, math, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, 'third_party', 'd3-celestial')
CUBE = 40

def load(n):
    return json.load(open(os.path.join(SRC, n), encoding='utf-8'))

def ra16(ra):  # degrees (d3 uses -180..180)
    return int(round((ra % 360) / 360 * 65536)) & 0xFFFF

def dec16(dec):
    return max(-16384, min(16384, int(round(dec / 90 * 16384))))

GREEK = 'αβγδεζηθικλμνξοπρστυφχψω'

def cstr(s):
    out = ''
    for ch in s:
        if ch in GREEK:
            out += '\\x%02x" "' % (0x80 + GREEK.index(ch))   # end the literal: a digit after it must not join the escape
        elif ch == '°':
            out += '\\x7f'
        elif 32 <= ord(ch) < 127 and ch not in '"\\':
            out += ch
        elif ch in '"\\':
            out += '\\' + ch
        else:
            out += {' ': ' ', 'é': 'e', 'ä': 'a', 'ö': 'o', 'ü': 'u', 'è': 'e', 'á': 'a', 'í': 'i', 'ó': 'o', "'": "'"}.get(ch, '')
    return '"' + out + '"'

def main():
    stars = load('stars.6.json')['features']
    rows = []
    for f in stars:
        ra, dec = f['geometry']['coordinates']
        mag = f['properties']['mag']
        try:
            bv = float(f['properties'].get('bv') or 0.6)
        except ValueError:
            bv = 0.6
        rows.append((mag, f['id'], ra, dec, bv))
    rows.sort()
    index_of_hip = {}
    out = ['// Made by tools/mkdata.py from d3-celestial (BSD-3-Clause, (c) Olaf Frohn): do not edit.', '#pragma once', '#include <stdint.h>', '']
    out.append('#define SKY_NSTARS %d' % len(rows))
    out.append('struct SkyStar { uint16_t ra; int16_t dec; int8_t mag10; int8_t bv; uint16_t hip; };')
    body = []
    for i, (mag, hip, ra, dec, bv) in enumerate(rows):
        index_of_hip[hip] = i
        body.append('{%d,%d,%d,%d,%d}' % (ra16(ra), dec16(dec), int(round(mag * 10)), max(-127, min(127, int(round(bv * 50)))), hip & 0xFFFF if hip < 65536 else 0))
    out.append('static const SkyStar SKY_STARS[SKY_NSTARS] = {%s};' % ','.join(body))

    # proper names (and Bayer letters) of the brighter stars
    names = load('starnames.json')
    nl = []
    for hip, v in names.items():
        try:
            h = int(hip)
        except ValueError:
            continue
        if h not in index_of_hip:
            continue
        i = index_of_hip[h]
        if not v.get('name') and not v.get('bayer'):
            continue
        if rows[i][0] > 5.2 and not v.get('name'):
            continue
        nl.append((i, v.get('name', ''), v.get('bayer', '') or v.get('flam', ''), v.get('c', '')))
    nl.sort()
    # SKY_LEAN (the CYD, short of flash): only the names it ever draws, proper names to magnitude 4.6
    lean = [x for x in nl if x[1] and rows[x[0]][0] <= 4.6]
    out.append('struct SkyName { uint16_t star; const char *name, *bayer; char con[4]; };')
    out.append('#ifdef SKY_LEAN')
    out.append('#define SKY_NNAMES %d' % len(lean))
    out.append('static const SkyName SKY_NAMES[SKY_NNAMES] = {%s};' % ','.join('{%d,%s,"",%s}' % (i, cstr(n), cstr(c)) for i, n, b, c in lean))
    out.append('#else')
    out.append('#define SKY_NNAMES %d' % len(nl))
    out.append('static const SkyName SKY_NAMES[SKY_NNAMES] = {%s};' % ','.join('{%d,%s,%s,%s}' % (i, cstr(n), cstr(b), cstr(c)) for i, n, b, c in nl))
    out.append('#endif')

    # constellations: names, label places, and the figures
    cons = load('constellations.json')['features']
    lines = {f['id']: f['geometry']['coordinates'] for f in load('constellations.lines.json')['features']}
    pts, cl = [], []
    for f in cons:
        p = f['properties']
        ab = f['id']
        lp = f['geometry']['coordinates']
        first = len(pts)
        polys = []
        for line in lines.get(ab, []):
            polys.append((len(pts) - first, len(line)))
            for ra, dec in line:
                pts.append((ra16(ra), dec16(dec)))
        cl.append((ab, p.get('name') or p.get('en'), p.get('gen', ''), ra16(lp[0]), dec16(lp[1]), int(p.get('rank', 3)), first, polys))
    out.append('#define SKY_NCONS %d' % len(cl))
    out.append('struct SkyPt { uint16_t ra; int16_t dec; };')
    out.append('static const SkyPt SKY_CPTS[%d] = {%s};' % (len(pts), ','.join('{%d,%d}' % q for q in pts)))
    # polylines: (constellation, first point, count)
    pl = []
    for ci, c in enumerate(cl):
        for off, n in c[7]:
            pl.append((ci, c[6] + off, n))
    out.append('#define SKY_NPOLY %d' % len(pl))
    out.append('struct SkyPoly { uint8_t con; uint16_t first; uint8_t n; };')
    out.append('static const SkyPoly SKY_POLY[SKY_NPOLY] = {%s};' % ','.join('{%d,%d,%d}' % q for q in pl))
    out.append('struct SkyCon { char ab[4]; const char *name, *gen; uint16_t ra; int16_t dec; uint8_t rank; };')
    out.append('static const SkyCon SKY_CONS[SKY_NCONS] = {%s};' % ','.join('{%s,%s,%s,%d,%d,%d}' % (cstr(c[0]), cstr(c[1]), cstr(c[2]), c[3], c[4], c[5]) for c in cl))

    # Messier objects
    TYPES = {'gc': 'Globular cluster', 'oc': 'Open cluster', 'pn': 'Planetary nebula', 'en': 'Emission nebula', 'rn': 'Reflection nebula',
             'snr': 'Supernova remnant', 'sg': 'Spiral galaxy', 'eg': 'Elliptical galaxy', 'lg': 'Lenticular galaxy', 'ig': 'Irregular galaxy',
             'bn': 'Nebula', 'g': 'Galaxy', 'ds': 'Double star', 'ast': 'Asterism', 'sfr': 'Star-forming region', 'pg': 'Galaxy', 'gx': 'Galaxy',
             'en+oc': 'Nebula and cluster', 'neb': 'Nebula', 'dn': 'Dark nebula', 'oc+en': 'Cluster and nebula', 'sc': 'Star cloud'}
    ms = load('messier.json')['features']
    mrows = []
    for f in ms:
        p = f['properties']
        ra, dec = f['geometry']['coordinates']
        t = p.get('type', '')
        try:
            mag = float(p.get('mag') or 99)
        except ValueError:
            mag = 99
        dim = p.get('dim', '')
        try:
            size = float(str(dim).split('x')[0])
        except ValueError:
            size = 5
        kind = 0 if t.endswith('g') or t in ('g', 'gx', 'pg') else 1 if t in ('gc',) else 2 if t in ('oc', 'ast', 'sc') else 3
        mrows.append((p['name'], p.get('alt', ''), p.get('desig', ''), TYPES.get(t, 'Deep-sky object'), ra16(ra), dec16(dec), int(min(mag, 25) * 10), int(min(size, 255)), kind))
    out.append('#define SKY_NMESSIER %d' % len(mrows))
    out.append('struct SkyDso { const char *id, *name, *ngc, *type; uint16_t ra; int16_t dec; uint8_t mag10, size_am, kind; };   // kind 0 galaxy, 1 globular, 2 open cluster, 3 nebula')
    out.append('static const SkyDso SKY_DSO[SKY_NMESSIER] = {%s};' % ','.join('{%s,%s,%s,%s,%d,%d,%d,%d,%d}' % (cstr(a), cstr(b), cstr(c), cstr(d), e, g, h, i, j) for a, b, c, d, e, g, h, i, j in mrows))

    # the Milky Way: rasterise its five brightness levels, smooth, sample into a cube map.
    # Rings that run once round the sky are closed through the north pole; all rings of a polygon
    # combine even-odd (XOR), so the area between the band's two edges is what gets filled.
    from PIL import Image, ImageDraw, ImageFilter
    import numpy as np
    W, H = 1440, 720
    acc = np.zeros((H, W), np.float32)
    def ring_mask(ring):
        m = Image.new('L', (W, H), 0)
        d = ImageDraw.Draw(m)
        xy, prev, off = [], None, 0.0
        for ra, dec in ring:
            x = (ra % 360) / 360 * W
            if prev is not None:
                if x + off - prev > W / 2: off -= W
                elif x + off - prev < -W / 2: off += W
            xx = x + off
            prev = xx
            xy.append((xx, (90 - dec) / 180 * H))
        span = xy[-1][0] - xy[0][0]
        if abs(span) > W / 2:   # once round the sky: close it through the north pole
            xy += [(xy[-1][0], -2), (xy[0][0], -2)]
        for shift in (-2 * W, -W, 0, W, 2 * W):
            d.polygon([(x + shift, y) for x, y in xy], fill=255)
        return np.array(m) > 0
    for f in load('mw.json')['features']:
        lev = np.zeros((H, W), bool)
        for poly in f['geometry']['coordinates']:
            pm = np.zeros((H, W), bool)
            for ring in poly:
                pm ^= ring_mask(ring)
            lev |= pm
        acc += lev.astype(np.float32)
    a = acc / max(acc.max(), 1e-6)
    img = Image.fromarray((a * 255).astype(np.uint8), 'L').filter(ImageFilter.GaussianBlur(3))
    eq = np.array(img, dtype=np.float32) / 255.0
    cube = []
    for face in range(6):
        for j in range(CUBE):
            for i in range(CUBE):
                u = (i + 0.5) / CUBE * 2 - 1
                v = (j + 0.5) / CUBE * 2 - 1
                x, y, z = [(1, -v, -u), (-1, -v, u), (u, 1, v), (u, -1, -v), (u, -v, 1), (-u, -v, -1)][face]
                n = math.sqrt(x * x + y * y + z * z)
                x, y, z = x / n, y / n, z / n
                ra = math.degrees(math.atan2(y, x)) % 360
                dec = math.degrees(math.asin(z))
                px = int(ra / 360 * W) % W
                py = min(H - 1, int((90 - dec) / 180 * H))
                cube.append(int(min(255, eq[py, px] * 255)))
    out.append('#define SKY_CUBE %d   // faces: +x -x +y -y +z -z (J2000 equatorial)' % CUBE)
    out.append('static const uint8_t SKY_MW[6 * SKY_CUBE * SKY_CUBE] = {%s};' % ','.join(map(str, cube)))
    open(os.path.join(ROOT, 'shared', 'sky_data.h'), 'w', encoding='utf-8').write('\n'.join(out) + '\n')
    print('%d stars, %d names, %d constellations (%d figure points), %d Messier, Milky Way cube %d bytes' % (
        len(rows), len(nl), len(cl), len(pts), len(mrows), len(cube)))
    Image.fromarray((eq * 255).astype(np.uint8)).save(os.path.join(ROOT, 'docs', 'milkyway.png'))

main()
