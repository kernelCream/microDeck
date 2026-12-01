#!/usr/bin/env python3
"""Draws levels 3-5 with a few helpers and prints them in levels.txt format (kept for reference;
levels.txt is the source once they are in it)."""

class G:
    def __init__(s, w, h): s.w, s.h, s.g = w, h, [['.'] * w for _ in range(h)]
    def rect(s, x0, y0, x1, y1, ch):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                if 0 <= x < s.w and 0 <= y < s.h: s.g[y][x] = ch
        return s
    def put(s, x, y, ch): s.g[y][x] = ch; return s
    def text(s): return ''.join('|' + ''.join(r) + '|\n' for r in s.g)

def cave(w, h=20, ground=16):
    g = G(w, h)
    g.rect(0, 0, w - 1, 2, '#')
    g.rect(0, ground, w - 1, h - 1, '#')
    return g

def level3():
    H = 20
    a = cave(32)
    a.put(2, 15, '@')
    a.put(10, 3, 'Y'); a.put(10, 12, '/'); a.put(9, 12, '#')          # the block stops it going left
    a.put(24, 12, 'Z'); a.put(24, 13, '_')
    a.rect(29, 3, 29, 12, '#'); a.rect(29, 13, 29, 15, 'G')
    a.put(5, 10, '1'); a.put(17, 10, '2'); a.put(15, 7, '*')
    b = cave(34)
    b.rect(8, 16, 26, 19, '.'); b.rect(8, 19, 26, 19, '^'); b.rect(8, 16, 26, 16, 'S')
    b.rect(7, 3, 7, 15, 'L')
    b.put(4, 15, 't'); b.put(17, 12, 'h'); b.put(1, 12, '3'); b.put(30, 15, 'k'); b.put(21, 9, '*')
    c = cave(32)
    c.put(6, 3, 'Y'); c.put(6, 13, '/'); c.put(5, 13, '#')
    c.rect(22, 3, 22, 10, '#'); c.rect(22, 11, 22, 15, 'x'); c.rect(23, 3, 23, 15, 'L')
    c.put(10, 11, '4'); c.put(27, 15, 'u'); c.put(14, 9, 'o'); c.put(29, 9, '*')
    d = cave(34)
    d.put(4, 15, 'C'); d.put(20, 15, 'P')
    d.rect(25, 12, 27, 12, '#'); d.put(26, 11, 'p')
    d.rect(30, 3, 30, 12, '#'); d.rect(30, 13, 30, 15, 'G')
    d.put(2, 12, '5'); d.put(12, 15, 'b')
    e = cave(20)
    e.put(10, 15, 'E'); e.put(4, 15, '+')
    return [a, b, c, d, e]

def sky(w, h=20, ground=16):
    g = G(w, h)
    g.rect(0, ground, w - 1, h - 1, '#')
    return g

def level4():
    a = sky(36)
    a.put(2, 15, '@'); a.put(4, 12, '1')
    a.rect(9, 13, 9, 15, '#')                  # low walls keep the warden in its yard
    a.rect(32, 13, 32, 15, '#')
    a.put(20, 15, 'W')
    a.rect(14, 8, 26, 8, '%')                  # a banner wall behind
    b = sky(36)
    b.put(1, 15, 'k'); b.put(3, 12, '2')
    b.rect(5, 15, 31, 15, 'v')
    b.put(11, 15, 'u'); b.put(19, 15, 'u'); b.put(27, 15, 'u')
    b.put(34, 15, '+'); b.put(15, 10, '*')
    c = G(40, 20)
    c.rect(0, 13, 2, 19, '#'); c.rect(37, 13, 39, 19, '#')
    c.rect(6, 13, 8, 13, 'L'); c.rect(13, 12, 15, 12, 'S'); c.rect(20, 11, 22, 11, 'L')
    c.rect(27, 12, 29, 12, 'S'); c.rect(33, 13, 34, 13, 'L')
    c.put(1, 10, '3'); c.put(38, 12, 'k'); c.put(21, 7, '*'); c.put(14, 9, '+')
    c.put(28, 9, 'o')
    d = sky(36)
    d.rect(0, 13, 1, 15, '#')
    d.put(12, 15, 'W'); d.put(22, 15, 'W'); d.put(28, 15, 'l')
    d.rect(33, 3, 33, 12, '#'); d.rect(33, 13, 33, 15, 'G')
    d.put(4, 12, '4'); d.put(17, 8, '*')
    e = sky(20)
    e.put(10, 15, 'E'); e.put(5, 10, '*')
    return [a, b, c, d, e]

def level5():
    a = sky(30, 22, 18)
    a.put(2, 17, '@')
    a.rect(10, 15, 13, 15, '#'); a.put(11, 14, 'p')
    a.put(18, 17, 'b'); a.put(24, 17, 'b')
    a.put(27, 17, 't'); a.put(20, 13, 'h')
    a.put(4, 14, '1')
    b = sky(36, 22, 18)
    b.put(1, 17, 'k')
    b.put(3, 17, '>')                          # a lamp along the floor
    b.put(16, 17, '\\')                        # turns it up...
    b.put(16, 8, '/')                          # ...and right, over the wall
    b.rect(20, 10, 20, 17, 'L')                # the light goes over it at row 8
    b.put(30, 8, 'Z'); b.put(30, 9, '_')
    b.rect(34, 4, 34, 14, '#'); b.rect(34, 15, 34, 17, 'G')
    b.put(8, 17, 'C')
    b.put(5, 14, '2'); b.put(25, 17, 'u'); b.put(12, 12, '*')
    c = G(34, 22)
    c.rect(0, 18, 2, 21, '#'); c.rect(31, 18, 33, 21, '#')
    c.rect(6, 16, 8, 16, 'S'); c.rect(12, 14, 14, 14, 'L'); c.rect(18, 13, 20, 13, 'S'); c.rect(24, 15, 26, 15, 'L')
    c.put(13, 10, 'o'); c.put(25, 11, 'o'); c.put(19, 9, '*'); c.put(32, 17, 'k')
    d = sky(36, 22, 18)
    d.put(10, 17, 'W'); d.put(18, 17, 'u'); d.put(24, 17, 'u')
    d.rect(28, 12, 31, 12, '#'); d.put(29, 11, 'j')
    d.rect(26, 15, 27, 15, '_')
    d.rect(33, 4, 33, 14, '#'); d.rect(33, 15, 33, 17, 'G')
    d.put(3, 14, '3'); d.put(15, 12, '*')
    e = sky(24, 22, 18)
    e.put(12, 17, 'E'); e.put(6, 17, '+'); e.put(4, 14, '4')
    return [a, b, c, d, e]

def out(name, sub, theme, par, hints, chunks):
    s = 'LEVEL %s | %s\nTHEME %d\nPAR %d\n' % (name, sub, theme, par)
    for k, v in hints.items(): s += 'HINT %d %s\n' % (k, v)
    for i, c in enumerate(chunks):
        s += ('ROWS\n' if i == 0 else 'CHUNK\n') + c.text()
    return s + 'END\n'

print(out('Hall of Mirrors', 'where light learns to bend', 2, 160, {
    1: 'Shoot a mirror to turn it - or tap it on the big screen',
    2: 'A sun crystal holds its gate open while light falls on it',
    3: 'Hollows cannot be hurt. Break the totem that binds them',
    4: 'Light sets thorns on fire - and fire spreads',
    5: 'A plate holds its gate open while something heavy sits on it',
}, level3()))
print(out('The Iron Keep', 'iron above, hearts below', 3, 180, {
    1: 'Iron Wardens shrug off shots. Their hearts beat in the Shadow',
    2: 'Lurkers hide in Shadow puddles. Shoot them when they rise',
    3: 'Jump, then phase in mid-air to land on the other world',
    4: 'Tap a lever on the big screen to pull it from either world',
}, level4()))
print(out('Eclipse', 'when both worlds hold their breath', 4, 240, {
    1: 'Everything you have learned. The Light and the Shadow are one',
    2: 'Two mirrors carry the light over the wall',
    3: 'The last gate answers a lever in the Shadow',
    4: 'Step into the eclipse',
}, level5()))
