#!/usr/bin/env python3
"""tools/levels.txt -> shared/levels.h, checked: sizes, borders, one start, one goal, portals in pairs."""
import os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CH = {'.': 0, '#': 1, 'O': 2, '~': 3, ':': 4, 'B': 5, 'D': 6, 'k': 7, '>': 8, '<': 9, '^': 10, 'v': 11, '*': 12, 'S': 13, 'G': 14, 'P': 15, 'Q': 16}
levels, cur, part = [], None, None
for ln in open(os.path.join(ROOT, 'tools', 'levels.txt')):
    ln = ln.rstrip('\n')
    if ln.startswith('#') and part is None or not ln.strip():
        if not ln.strip(): part = None
        continue
    w = ln.split()
    if w[0] == 'level': cur = {'name': ln[6:].strip(), 'theme': 0, 'par': (30, 50), 'top': [], 'bottom': [], 'moves': []}; levels.append(cur); part = None
    elif w[0] == 'theme': cur['theme'] = int(w[1])
    elif w[0] == 'par': cur['par'] = (int(w[1]), int(w[2]))
    elif w[0] in ('top', 'bottom') and len(w) == 1: part = w[0]
    elif w[0] == 'move': cur['moves'].append((0 if w[1] == 'top' else 1,) + tuple(int(x) for x in w[2:8]) + (float(w[8]),)); part = None
    elif part: cur[part].append(ln)
    else: sys.exit('what is this: %r' % ln)
out = ['// Made by tools/mklevels.py from tools/levels.txt: do not edit.', '#pragma once', '#include <stdint.h>',
       'struct LvMove { uint8_t board, x, y, w, h; int8_t dx, dy; uint16_t period_ms; };',
       'struct Level { const char *name; uint8_t theme, par3, par2, nmoves; const uint8_t *top, *bot; const LvMove *moves; uint8_t ngems; };', '']
for i, L in enumerate(levels):
    for part, W, H in (('top', 20, 14), ('bottom', 15, 8)):
        g = L[part]
        if len(g) != H or any(len(r) != W for r in g): sys.exit('%s: the %s board must be %dx%d (it is %d rows: %s)' % (L['name'], part, W, H, len(g), [len(r) for r in g]))
        for y, r in enumerate(g):
            for x, c in enumerate(r):
                if c not in CH: sys.exit('%s %s: unknown %r at %d,%d' % (L['name'], part, c, x, y))
                if (x in (0, W - 1) or y in (0, H - 1)) and c != '#' and c != 'D': sys.exit('%s %s: the edge is open at %d,%d' % (L['name'], part, x, y))
    allc = ''.join(L['top'] + L['bottom'])
    assert allc.count('S') == 1 and ''.join(L['top']).count('S') == 1, L['name'] + ': one start, on the top board'
    assert allc.count('G') == 1, L['name'] + ': one goal'
    for p in 'PQ':
        if allc.count(p): assert ''.join(L['top']).count(p) == 1 and ''.join(L['bottom']).count(p) == 1, L['name'] + ': portal %s on both boards' % p
    if 'k' in allc: assert 'D' in allc, L['name'] + ': a switch with no gate'
    ngems = allc.count('*')
    assert ngems <= 32
    for part, n in (('top', 'T'), ('bottom', 'B')):
        out.append('static const uint8_t L%d%s[] = {%s};' % (i, n, ','.join(str(CH[c]) for r in L[part] for c in r)))
    out.append('static const LvMove L%dM[] = {%s};' % (i, ','.join('{%d,%d,%d,%d,%d,%d,%d,%d}' % (m[0], m[1], m[2], m[3], m[4], m[5], m[6], int(m[7] * 1000)) for m in L['moves']) or '{0,0,0,0,0,0,0,0}'))
    # can it be won? From the start, over everything but walls and holes, through the portals; gates
    # count as open only if a switch can be reached without them.
    def reach(gates_open):
        seen, todo = set(), []
        for y, r in enumerate(L['top']):
            for x, c in enumerate(r):
                if c == 'S': todo.append((0, x, y))
        while todo:
            b, x, y = todo.pop()
            if (b, x, y) in seen: continue
            g = L['top'] if b == 0 else L['bottom']
            c = g[y][x]
            if c in '#O' or (c == 'D' and not gates_open): continue
            seen.add((b, x, y))
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if 0 <= ny < len(g) and 0 <= nx < len(g[0]): todo.append((b, nx, ny))
            if c in 'PQ':
                o = L['bottom'] if b == 0 else L['top']
                for yy, r in enumerate(o):
                    if c in r: todo.append((1 - b, r.index(c), yy))
        return seen
    closed = reach(False)
    can_open = any((L['top'] if b == 0 else L['bottom'])[y][x] == 'k' for b, x, y in closed)
    got = reach(can_open) if can_open else closed
    for b, part in ((0, 'top'), (1, 'bottom')):
        for y, r in enumerate(L[part]):
            for x, c in enumerate(r):
                if c in '*G' and (b, x, y) not in got: sys.exit('%s: the %s at %s %d,%d cannot be reached' % (L['name'], 'gem' if c == '*' else 'goal', part, x, y))
    print('%2d %-14s theme %d  gems %2d  moves %d' % (i + 1, L['name'], L['theme'], ngems, len(L['moves'])))
out.append('static const Level LEVELS[] = {')
for i, L in enumerate(levels):
    out.append('    {"%s", %d, %d, %d, %d, L%dT, L%dB, L%dM, %d},' % (L['name'], L['theme'], L['par'][0], L['par'][1], len(L['moves']), i, i, i, ''.join(L['top'] + L['bottom']).count('*')))
out += ['};', 'static const int NLEVELS = %d;' % len(levels)]
open(os.path.join(ROOT, 'shared', 'levels.h'), 'w').write('\n'.join(out) + '\n')
