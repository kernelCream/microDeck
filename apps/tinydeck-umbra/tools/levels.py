#!/usr/bin/env python3
"""Builds shared/levels_data.h from tools/levels.txt.

A level is written as ASCII chunks of equal height that are joined left to right. One grid holds
both worlds: see the legend below (it matches enum Tile and EntType in the headers).
"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

TILES = {'.': 0, ' ': 0, '#': 1, 'L': 2, 'S': 3, '=': 4, '-': 5, '_': 6, '~': 7, '^': 8, 'v': 9, 'x': 10,
         'c': 11, 'G': 12, '%': 13, 'y': 14}
# entity chars -> (EntType name, param)
ENTS = {'C': ('E_CRATE', 0), 'b': ('E_BEETLE', 0), 'p': ('E_SPITTER', 0), 'W': ('E_WARDEN', 0),
        't': ('E_TOTEM', 0), '/': ('E_MIRROR', 0), '\\': ('E_MIRROR', 1), '>': ('E_EMITTER', 0),
        'Y': ('E_EMITTER', 1), '<': ('E_EMITTER', 2), 'A': ('E_EMITTER', 3), 'l': ('E_LEVER_L', 0),
        'P': ('E_PLATE', 0), 'Z': ('E_RECEIVER', 0), '+': ('E_HEART', 0), 'o': ('E_WISP', 0),
        'u': ('E_LURKER', 0), 'h': ('E_HOLLOW', 0), '*': ('E_SOUL', 0), 'j': ('E_LEVER_S', 0),
        'k': ('E_CHECK', 0), 'E': ('E_EXIT', 0), '@': ('E_NONE', 255),
        # the same things standing in water
        'w': ('E_CRATE', 0)}
IN_WATER = {'w'}

def parse(path):
    levels, cur, chunk = [], None, None
    for raw in open(path):
        line = raw.rstrip('\n')
        if line.startswith(';;'):
            continue
        m = re.match(r'^LEVEL (.*?)\s*\|\s*(.*)$', line)
        if m:
            cur = dict(name=m.group(1), sub=m.group(2), theme=0, par=120, hints={}, links=[], chunks=[])
            levels.append(cur)
            chunk = None
            continue
        if cur is None:
            continue
        if line.startswith('THEME '):
            cur['theme'] = int(line.split()[1]); continue
        if line.startswith('PAR '):
            cur['par'] = int(line.split()[1]); continue
        if line.startswith('HINT '):
            _, k, text = line.split(' ', 2)
            cur['hints'][k] = text; continue
        if line.startswith('LINKS '):
            cur['links'] = [int(v) for v in line.split()[1:]]; continue
        if line.strip() in ('ROWS', 'CHUNK'):
            chunk = []
            cur['chunks'].append(chunk); continue
        if line.strip() == 'END':
            chunk = None; continue
        if chunk is not None and line.startswith('|'):
            chunk.append(line[1:].rstrip('|'))
    return levels

def build(lv):
    chunks = lv['chunks']
    h = len(chunks[0])
    for i, c in enumerate(chunks):
        if len(c) != h:
            sys.exit('%s: chunk %d has %d rows, not %d' % (lv['name'], i, len(c), h))
        wd = max(len(r) for r in c)
        for j, r in enumerate(c):
            if len(r) != wd:
                sys.exit('%s: chunk %d row %d is %d wide, not %d: "%s"' % (lv['name'], i, j, len(r), wd, r))
    rows = [''.join(c[y] for c in chunks) for y in range(h)]
    w = len(rows[0])
    tiles = [0] * (w * h)
    ents, hints, start = [], [], None
    for y, r in enumerate(rows):
        for x, ch in enumerate(r):
            if ch in TILES:
                tiles[y * w + x] = TILES[ch]
            elif ch in ENTS:
                name, param = ENTS[ch]
                if ch == '@':
                    start = (x, y)
                else:
                    ents.append((name, x, y, param))
                if ch in IN_WATER:
                    tiles[y * w + x] = TILES['~']
            elif ch.isdigit():
                hints.append((x, int(ch)))
                if str(ch) not in lv['hints']:
                    sys.exit('%s: hint %s has no text' % (lv['name'], ch))
            else:
                sys.exit('%s: unknown char %r at %d,%d' % (lv['name'], ch, x, y))
    if start is None:
        sys.exit('%s: no @ start' % lv['name'])
    ents.insert(0, ('E_NONE', start[0], start[1], 255))   # the start comes first
    rle = []
    i = 0
    while i < len(tiles):
        j = i
        while j < len(tiles) and tiles[j] == tiles[i] and j - i < 255:
            j += 1
        rle += [j - i, tiles[i]]
        i = j
    return w, h, rle, ents, sorted(hints)

def c_str(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'

def main():
    levels = parse(os.path.join(HERE, 'levels.txt'))
    out = ['// Made by tools/levels.py from tools/levels.txt: do not edit.', '#pragma once', '']
    defs = []
    for n, lv in enumerate(levels):
        w, h, rle, ents, hints = build(lv)
        out.append('static const uint8_t LV%d_RLE[] = {%s};' % (n, ','.join(map(str, rle))))
        out.append('static const EntDef LV%d_ENTS[] = {%s};' % (n, ','.join('{%s,%d,%d,%d}' % e for e in ents)))
        out.append('static const HintDef LV%d_HINTS[] = {%s};' % (n, ','.join('{%d,%d}' % hh for hh in hints) or '{0,0}'))
        keys = sorted(lv['hints'], key=int)
        texts = [''] * 10
        for k in keys:
            texts[int(k)] = lv['hints'][k]
        out.append('static const char *const LV%d_HTXT[] = {%s};' % (n, ','.join(c_str(t) for t in texts)))
        links = lv['links'] or list(range(16))
        out.append('static const uint8_t LV%d_LINKS[] = {%s};' % (n, ','.join(map(str, links))))
        defs.append('{%s, %s, %d, %d, %d, LV%d_RLE, %d, LV%d_ENTS, %d, LV%d_HINTS, %d, LV%d_HTXT, LV%d_LINKS, %d, %d}' % (
            c_str(lv['name']), c_str(lv['sub']), lv['theme'], w, h, n, len(rle), n, len(ents), n, len(hints), n, n, len(links), lv['par']))
        print('%-22s %3d x %2d tiles, %3d things, %d hints, %5d bytes' % (lv['name'], w, h, len(ents), len(hints), len(rle)))
    out.append('')
    out.append('static const LevelDef LEVELS[] = {\n    %s,\n};' % ',\n    '.join(defs))
    out.append('#define NLEVELS %d' % len(levels))
    open(os.path.join(ROOT, 'shared', 'levels_data.h'), 'w').write('\n'.join(out) + '\n')

main()
