#!/usr/bin/env python3
"""UMBRA pixel art: every sprite and the font, drawn as text, packed into shared/art_data.h.

Each sprite is a grid of characters; each character is a colour from the sprite's legend ('.' is
clear). The Shadow-world player is the same drawing with a different legend, which is the point:
she is her own shadow. `art.py preview` writes docs/sprites.png (a contact sheet, 4x).
"""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

def hx(s):
    s = s.lstrip('#')
    return tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))

# ---------------------------------------------------------------- legends
LUMI = dict(K='#2a1630', R='#e0503c', r='#9a2c3c', h='#ff9a62', F='#f8d2aa', f='#dc9a7c', E='#2a1630',
            Y='#fff0a0', y='#d0902c', B='#4a2c3c', W='#ffffff')
UMBRA = dict(K='#000000', R='#22123e', r='#140a28', h='#5a3aa8', F='#0c0618', f='#0c0618', E='#9ffcff',
             Y='#d77bff', y='#7a46c0', B='#0a0614', W='#e0ffff')

# ---------------------------------------------------------------- the player, 10 x 13, facing right
BODY = [
    "....KKK...",
    "...KRRRK..",
    "..KRhRRRK.",
    ".KRhRRRRRK",
    "KRRRKFFFFK",
    "KRRKFFEFEK",
    "KrRKfFFFFK",
    ".KrrKKKKK.",
    ".KRRRRRKyK",
    "KrRRRRRKYK",
    "KrrRRRrKyK",
]
LEGS = {
    'stand': [".KKrrrKK..", "..KB.KB..."],
    'run0':  [".KKrrrKK..", ".KB...KB.."],
    'run1':  [".KKrrrKK..", "..KBKB...."],
    'run2':  [".KKrrrKK..", "...KB.KB.."],
    'run3':  [".KKrrrKK..", "..KBKB...."],
    'jump':  [".KrrrrKK..", "..KBBK...."],
    'fall':  ["KrrrrrrK..", ".KB..KB..."],
}

def player_frames():
    fr = {}
    blink = [r.replace('E', 'F') if i == 5 else r for i, r in enumerate(BODY)]
    fr['idle0'] = BODY + LEGS['stand']
    fr['idle1'] = ["." * 10] + BODY[:-1] + [BODY[-1]] + LEGS['stand'][1:]   # breathe: 1 px down
    fr['blink'] = blink + LEGS['stand']
    for i in range(4):
        b = BODY if i % 2 == 0 else ["." * 10] + BODY[:-1]
        legs = LEGS['run%d' % i]
        rows = b + legs if i % 2 == 0 else b + [legs[1]]
        if len(rows) < 13:
            rows = rows + ["." * 10] * (13 - len(rows))
        fr['run%d' % i] = rows[:13]
    fr['jump'] = BODY + LEGS['jump']
    fall = list(BODY)
    fall[10] = "KrrRRRRrKK"
    fr['fall'] = fall + LEGS['fall']
    hurt = [r.replace('E', 'W') for r in BODY]
    fr['hurt'] = hurt + LEGS['fall']
    # pushing: leaning forward
    push = [r[1:] + '.' for r in BODY[:8]] + BODY[8:]
    fr['push'] = push + LEGS['run0']
    return fr

# ---------------------------------------------------------------- enemies and things
BEETLE_L = dict(K='#14201c', G='#3fb070', g='#1d6a48', W='#c8ffd8', E='#ff6040', D='#0c3424')
BEETLE = [
    "...KKKKK....",
    "..KGWGGGK...",
    ".KGWGGGGgK..",
    "KGGGGGGGgKKK",
    "KgGGGGGggKEK",
    "KDggggggKKKK",
]
BEETLE_LEGS = ["..K.K.K.K...", ".K.K.K.K....", "............"]

SPIT_L = dict(K='#2a1024', P='#c8407c', p='#ff86b4', M='#4a0a28', S='#3f8a3a', L='#66c84e', l='#3a8a34', T='#fff0f0')
SPITTER = [
    "...KKKK...",
    "..KPpPPK..",
    ".KPpPPPPK.",
    "KPPPPPKKKK",
    "KPPPPKMTM.",
    "KPpPPKMMM.",
    "KPPPPPKKKK",
    ".KPPPPPPK.",
    "..KKPPKK..",
    "...KSSK...",
    ".KLKSSKLK.",
    "KLlLKSKlLK",
    ".KKKKKKKK.",
]
SPIT_OPEN = list(SPITTER)
SPIT_OPEN[3] = "KPPPPKKK.."
SPIT_OPEN[4] = "KPPPKMMMM."
SPIT_OPEN[5] = "KPpPKMMMM."
SPIT_OPEN[6] = "KPPPPKKK.."

WARD_L = dict(K='#12141c', M='#8c96aa', m='#4a5268', H='#dfe6f0', V='#ffb440', C='#7a2840', c='#4a1428', R='#c8a050')
WARDEN = [
    "....KKKK....",
    "...KHMMMK...",
    "..KHMMMMmK..",
    "..KMKKKKmK..",
    "..KMVVVVmK..",
    "..KmKKKKmK..",
    ".KKMMRRMMKK.",
    "KHMMmMMmMMHK",
    "KMMKMMMMKmMK",
    "KmKCKMMKCKmK",
    "KK.CKmmKC.KK",
    "..KcMMMMcK..",
    "...KmMMmK...",
]
WARD_LEGS = [
    ["...KM..MK...", "..KMK..KMK..", "..KKK..KKK.."],
    ["...KM.KMK...", "..KMK.KKK...", "..KKK......."],
    ["...KMK.MK...", "...KKK.KMK..", ".......KKK.."],
]

TOTEM_L = dict(K='#1a1420', S='#7c7484', s='#4c4454', H='#b0a8b8', E='#c060ff', e='#6a2aa0')
TOTEM = [
    "..KKKK..",
    ".KHSSSK.",
    "KHSSSSsK",
    "KSKSSKsK",
    "KSESSEsK",
    "KSSKKSsK",
    "KsSSSSsK",
    ".KSKKSK.",
    ".KSSSsK.",
    "KHSSSSsK",
    "KSKSSKsK",
    "KSSeeSsK",
    "KsSSSSsK",
    "KKKKKKKK",
]

CRATE_L = dict(K='#2c1a12', B='#b07842', W='#e0aa6a', D='#6c4426', N='#d0d0c0')
CRATE = [
    "KKKKKKKK",
    "KNWWWWNK",
    "KWDBBDBK",
    "KWBDBBDK",
    "KWBBDBDK",
    "KWBDBDBK",
    "KNDDDDNK",
    "KKKKKKKK",
]

MIRROR_L = dict(K='#1c1c28', G='#e8f4ff', g='#90b0d0', F='#b08840', f='#705020', S='#5c6a80')
MIRROR = [
    "......KK",
    ".....KGK",
    "....KGgK",
    "...KGgK.",
    "..KGgK..",
    ".KGgK...",
    "KFffffFK",
    "KKKKKKKK",
]

EMIT_L = dict(K='#20160c', B='#c89a3c', b='#7c5a20', H='#ffe8a0', L='#ffffff', l='#ffe060')
EMITTER = [   # facing right
    ".KKKKK..",
    "KBHBBbK.",
    "KBbbbbKK",
    "KBbbbKlL",
    "KBbbbKlL",
    "KBbbbbKK",
    "KbBBBbK.",
    ".KKKKK..",
]

RECV_L = dict(K='#141c24', C='#ffe880', c='#c09030', W='#ffffff', S='#606878', s='#3c4250', D='#806838', d='#504020')
RECEIVER_ON = [
    "...KK...",
    "..KWCK..",
    ".KWCCcK.",
    ".KCCccK.",
    "..KCcK..",
    ".KSSSsK.",
    "KSSSSSsK",
    "KKKKKKKK",
]
RECEIVER_OFF = [r.replace('W', 'D').replace('C', 'D').replace('c', 'd') for r in RECEIVER_ON]

LEVER_LL = dict(K='#1c140c', W='#a06c3c', w='#6c4424', M='#9098a8', m='#505868', R='#e04040')
LEVER_OFF = [
    "......KK",
    ".....KRK",
    "....KWK.",
    "...KWK..",
    "..KWK...",
    ".KMMMMK.",
    "KMMmmMmK",
    "KKKKKKKK",
]
LEVER_ON = [r[::-1] for r in LEVER_OFF[:5]] + LEVER_OFF[5:]
LEVER_SL = dict(K='#000000', W='#c8c0e0', w='#7c70a0', M='#3c2a6a', m='#22143e', R='#9ffcff')

PLATE_L = dict(K='#1c1a20', M='#9c9070', m='#605840', H='#e0d8a0')
PLATE_UP = ["..KKKK..", ".KHMMHK.", "KMMMMMmK", "KKKKKKKK"]
PLATE_DOWN = ["........", "..KKKK..", "KMHMMHmK", "KKKKKKKK"]

SHRINE_L = dict(K='#1a1620', S='#8a8494', s='#56505e', H='#c8c2d0', B='#3a3440', G='#ffd860')
SHRINE = [
    "KKKKKKKK",
    "KHSSSSsK",
    ".KBBBBK.",
    "..KSsK..",
    "..KSsK..",
    "..KSsK..",
    "..KSsK..",
    "..KSsK..",
    ".KHSSsK.",
    "KSSSSSsK",
    "KKKKKKKK",
]

HEART_L = dict(K='#3a0a18', R='#ff3c5a', r='#b01838', W='#ffd0d8')
HEART = [
    ".KK.KK.",
    "KRWKRRK",
    "KRRRRrK",
    "KRRRRrK",
    ".KRRrK.",
    "..KrK..",
    "...K...",
]
HEART_EMPTY_L = dict(K='#2a1830', R='#4a3050', r='#3a2440', W='#5a4060')

SEED_L = dict(K='#2a1024', P='#e05c9c', p='#ffb0d0')
SEED = [".KK.", "KpPK", "KPPK", ".KK."]

# ---- the Shadow world's own
WISP_L = dict(K='#05040a', C='#40e0ff', c='#1a6aa0', W='#e8ffff', E='#05040a', B='#0e2a50')
WISP = [
    [
        "...cc...",
        "..cCCc..",
        ".cCWWCc.",
        ".CWWWWC.",
        "cCWEWEWc",
        "cCWWWWCc",
        ".cCWWCc.",
        "..cCCc..",
        "..c..c..",
        "........",
    ],
    [
        "....c...",
        "..ccCc..",
        ".cCWWCc.",
        ".CWWWWC.",
        "cCWEWEWc",
        "cCWWWWCc",
        ".cCWWCc.",
        "..cCCc..",
        "...c.c..",
        "..c.....",
    ],
    [
        "...c....",
        "..cCcc..",
        ".cCWWCc.",
        ".CWWWWC.",
        "cCWEWEWc",
        "cCWWWWCc",
        ".cCWWCc.",
        "..cCCc..",
        ".c...c..",
        ".....c..",
    ],
]

LURK_L = dict(K='#000000', P='#2c0c3c', p='#5c1c74', E='#ff3cf0', T='#f0e0ff', M='#100418')
LURKER_UP = [
    "...KKKKKK...",
    "..KppPPPPK..",
    ".KpPEPPEPPK.",
    ".KPPPPPPPPK.",
    "KPMTMTMTMPPK",
    "KPMMMMMMMPPK",
    "KPPMTMTMPPPK",
    "KKPPPPPPPPKK",
    ".KPP.KPP.PK.",
    "KP...KP...PK",
]
LURKER_DOWN = [
    "...E....E...",
    ".KKKKKKKKKK.",
    "KPPpPPPPpPPK",
]

HOLLOW_L = dict(K='#000000', C='#1a1030', c='#2e1c50', H='#5c3c9c', M='#e8e0f0', m='#9c90b0', E='#ff2860', T='#3a2468')
HOLLOW = [
    [
        ".....KKKK.....",
        "....KcHHcK....",
        "...KcHMMHcK...",
        "...KcMMMMcK...",
        "..KcMEMMEMcK..",
        "..KcMMmmMMcK..",
        "..KcHMMMMHcK..",
        ".KcccMmmMcccK.",
        ".KcCccMMccCcK.",
        "KcCCCccccCCCcK",
        "KcCTCCCCCCTCcK",
        "KCCCCTCCTCCCCK",
        "KCCCCCCCCCCCCK",
        ".KCCTCCCCTCCK.",
        ".KCCCCCCCCCCK.",
        "..KCCCCCCCCK..",
        "..KCK.KCCKCK..",
        "...K..KCK.K...",
        "......KK......",
    ],
    [
        ".....KKKK.....",
        "....KcHHcK....",
        "...KcHMMHcK...",
        "...KcMMMMcK...",
        "..KcMEMMEMcK..",
        "..KcMMmmMMcK..",
        "..KcHMMMMHcK..",
        ".KcccMmmMcccK.",
        "KcCCccMMccCCcK",
        "KcCCCccccCCCcK",
        "KCCTCCCCCCTCCK",
        "KCCCCTCCTCCCCK",
        "KCCCCCCCCCCCCK",
        ".KCCTCCCCTCCK.",
        "..KCCCCCCCCK..",
        "..KCCCCCCCCK..",
        "...KCKCCKCK...",
        "...K.KCK.K....",
        ".....KK.......",
    ],
]

WHEART_L = dict(K='#200010', R='#ff2a6a', r='#a0104a', W='#ffd0e8', V='#ff80b0')
WHEART = [
    ".KK.KK.",
    "KVRKRRK",
    "KRWRRrK",
    "KRRRRrK",
    ".KRRrK.",
    "..KrK..",
    "...K...",
]

SOUL_L = dict(C='#9ffcff', W='#ffffff', c='#3c9cd0')
SOUL = [".cCc.", "cCWCc", "CWWWC", "cCWCc", ".cCc."]

ICON_SOUL_L = dict(C='#9ffcff', W='#ffffff', c='#3c9cd0', K='#000000')
ICON_SOUL = [".KKK.", "KcCcK", "KCWCK", "KcCcK", ".KKK."]

KEYCAP_L = dict(K='#000000', B='#e8e4f0', b='#a8a0b8', T='#201828')

# ---------------------------------------------------------------- the font: proportional, 7 rows + 2 below
FONT = {
 'A': [".##.", "#..#", "#..#", "####", "#..#", "#..#", "#..#"],
 'B': ["###.", "#..#", "#..#", "###.", "#..#", "#..#", "###."],
 'C': [".##.", "#..#", "#...", "#...", "#...", "#..#", ".##."],
 'D': ["###.", "#..#", "#..#", "#..#", "#..#", "#..#", "###."],
 'E': ["####", "#...", "#...", "###.", "#...", "#...", "####"],
 'F': ["####", "#...", "#...", "###.", "#...", "#...", "#..."],
 'G': [".##.", "#..#", "#...", "#.##", "#..#", "#..#", ".###"],
 'H': ["#..#", "#..#", "#..#", "####", "#..#", "#..#", "#..#"],
 'I': ["###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"],
 'J': ["..##", "...#", "...#", "...#", "#..#", "#..#", ".##."],
 'K': ["#..#", "#..#", "#.#.", "##..", "#.#.", "#..#", "#..#"],
 'L': ["#...", "#...", "#...", "#...", "#...", "#...", "####"],
 'M': ["#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"],
 'N': ["#..#", "##.#", "##.#", "#.##", "#.##", "#..#", "#..#"],
 'O': [".##.", "#..#", "#..#", "#..#", "#..#", "#..#", ".##."],
 'P': ["###.", "#..#", "#..#", "###.", "#...", "#...", "#..."],
 'Q': [".##.", "#..#", "#..#", "#..#", "#..#", "#.#.", ".#.#"],
 'R': ["###.", "#..#", "#..#", "###.", "#.#.", "#..#", "#..#"],
 'S': [".###", "#...", "#...", ".##.", "...#", "...#", "###."],
 'T': ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
 'U': ["#..#", "#..#", "#..#", "#..#", "#..#", "#..#", ".##."],
 'V': ["#...#", "#...#", "#...#", "#...#", ".#.#.", ".#.#.", "..#.."],
 'W': ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"],
 'X': ["#..#", "#..#", ".##.", ".##.", ".##.", "#..#", "#..#"],
 'Y': ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
 'Z': ["####", "...#", "..#.", ".#..", "#...", "#...", "####"],
 'a': ["....", "....", ".##.", "...#", ".###", "#..#", ".###"],
 'b': ["#...", "#...", "###.", "#..#", "#..#", "#..#", "###."],
 'c': ["...", "...", ".##", "#..", "#..", "#..", ".##"],
 'd': ["...#", "...#", ".###", "#..#", "#..#", "#..#", ".###"],
 'e': ["....", "....", ".##.", "#..#", "####", "#...", ".###"],
 'f': ["..#", ".#.", "###", ".#.", ".#.", ".#.", ".#."],
 'g': ["....", "....", ".###", "#..#", "#..#", ".###", "...#", "###."],
 'h': ["#...", "#...", "###.", "#..#", "#..#", "#..#", "#..#"],
 'i': ["#", ".", "#", "#", "#", "#", "#"],
 'j': ["..#", "...", "..#", "..#", "..#", "..#", "#.#", ".#."],
 'k': ["#...", "#...", "#..#", "#.#.", "##..", "#.#.", "#..#"],
 'l': ["#.", "#.", "#.", "#.", "#.", "#.", ".#"],
 'm': [".....", ".....", "####.", "#.#.#", "#.#.#", "#.#.#", "#.#.#"],
 'n': ["....", "....", "###.", "#..#", "#..#", "#..#", "#..#"],
 'o': ["....", "....", ".##.", "#..#", "#..#", "#..#", ".##."],
 'p': ["....", "....", "###.", "#..#", "#..#", "###.", "#...", "#..."],
 'q': ["....", "....", ".###", "#..#", "#..#", ".###", "...#", "...#"],
 'r': ["...", "...", "#.#", "##.", "#..", "#..", "#.."],
 's': ["....", "....", ".###", "#...", ".##.", "...#", "###."],
 't': [".#.", ".#.", "###", ".#.", ".#.", ".#.", "..#"],
 'u': ["....", "....", "#..#", "#..#", "#..#", "#..#", ".###"],
 'v': ["...", "...", "#.#", "#.#", "#.#", "#.#", ".#."],
 'w': [".....", ".....", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."],
 'x': ["...", "...", "#.#", "#.#", ".#.", "#.#", "#.#"],
 'y': ["....", "....", "#..#", "#..#", "#..#", ".###", "...#", ".##."],
 'z': ["...", "...", "###", "..#", ".#.", "#..", "###"],
 '0': [".##.", "#..#", "#.##", "#..#", "##.#", "#..#", ".##."],
 '1': [".#", "##", ".#", ".#", ".#", ".#", ".#"],
 '2': [".##.", "#..#", "...#", "..#.", ".#..", "#...", "####"],
 '3': ["###.", "...#", "...#", ".##.", "...#", "...#", "###."],
 '4': ["#..#", "#..#", "#..#", "####", "...#", "...#", "...#"],
 '5': ["####", "#...", "###.", "...#", "...#", "#..#", ".##."],
 '6': [".##.", "#...", "#...", "###.", "#..#", "#..#", ".##."],
 '7': ["####", "...#", "..#.", "..#.", ".#..", ".#..", ".#.."],
 '8': [".##.", "#..#", "#..#", ".##.", "#..#", "#..#", ".##."],
 '9': [".##.", "#..#", "#..#", ".###", "...#", "...#", ".##."],
 ' ': ["..", "..", "..", "..", "..", "..", ".."],
 '.': [".", ".", ".", ".", ".", ".", "#"],
 ',': [".", ".", ".", ".", ".", ".", "#", "#"],
 ':': [".", ".", "#", ".", ".", "#", "."],
 ';': [".", ".", "#", ".", ".", "#", "#"],
 '!': ["#", "#", "#", "#", "#", ".", "#"],
 '?': [".##.", "#..#", "...#", "..#.", ".#..", "....", ".#.."],
 '-': ["...", "...", "...", "###", "...", "...", "..."],
 '+': ["...", "...", ".#.", "###", ".#.", "...", "..."],
 '/': ["...#", "...#", "..#.", ".#..", ".#..", "#...", "#..."],
 "'": ["#", "#", ".", ".", ".", ".", "."],
 '"': ["#.#", "#.#", "...", "...", "...", "...", "..."],
 '(': [".#", "#.", "#.", "#.", "#.", "#.", ".#"],
 ')': ["#.", ".#", ".#", ".#", ".#", ".#", "#."],
 '%': ["#...#", "#..#.", "...#.", "..#..", ".#...", ".#..#", "#...#"],
 '*': ["...", "#.#", ".#.", "#.#", "...", "...", "..."],
 'x': ["...", "...", "#.#", "#.#", ".#.", "#.#", "#.#"],
 '<': ["...", "..#", ".#.", "#..", ".#.", "..#", "..."],
 '>': ["...", "#..", ".#.", "..#", ".#.", "#..", "..."],
 '=': ["...", "...", "###", "...", "###", "...", "..."],
 '#': [".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."],
 '_': ["....", "....", "....", "....", "....", "....", "####"],
 '[': ["##", "#.", "#.", "#.", "#.", "#.", "##"],
 ']': ["##", ".#", ".#", ".#", ".#", ".#", "##"],
 '@': [".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".###."],
 '&': [".#..", "#.#.", "#.#.", ".#..", "#.##", "#..#", ".##."],
 '|': ["#", "#", "#", "#", "#", "#", "#"],
 '$': ["..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."],
 '^': [".#.", "#.#", "...", "...", "...", "...", "..."],
 '~': ["....", "....", ".#.#", "#.#.", "....", "....", "...."],
 # arrows and symbols in the control row (bytes 0x80+)
 '\x80': ["..#..", ".###.", "#.#.#", "..#..", "..#..", "..#..", "..#.."],   # up
 '\x81': ["..#..", "..#..", "..#..", "..#..", "#.#.#", ".###.", "..#.."],   # down
 '\x82': ["...#...", "..#....", ".#.....", "#######", ".#.....", "..#....", "...#..."],   # left
 '\x83': ["...#...", "....#..", ".....#.", "#######", ".....#.", "....#..", "...#..."],   # right
 '\x84': [".#.#.", "#####", "#####", "#####", ".###.", "..#..", "....."],   # heart
 '\x85': ["..#..", ".#.#.", "#...#", "#.#.#", "#...#", ".#.#.", "..#.."],   # soul
 '\x86': [".###.", "#...#", "#.#.#", "#.###", "#...#", "#...#", ".###."],   # clock
 '\x87': ["#####", "#####", "#####", "#####", "#####", "#####", "#####"],   # block
}

def font_tables():
    widths, offs, data = [], [], []
    for c in range(32, 0x88):
        ch = chr(c)
        g = FONT.get(ch) or FONT.get(ch.upper()) or FONT['?']
        w = max(len(r) for r in g)
        rows = g + ['.' * w] * (9 - len(g))
        offs.append(len(data))
        widths.append(w)
        for x in range(w):           # columns, bit 0 = top row
            v = 0
            for y in range(9):
                if x < len(rows[y]) and rows[y][x] == '#':
                    v |= 1 << y
            data.append(v)
    return widths, offs, data

# ---------------------------------------------------------------- packing
class Pal:
    def __init__(self):
        self.cols = [(0, 0, 0)]   # 0 = clear
    def idx(self, rgb):
        if rgb not in self.cols:
            self.cols.append(rgb)
        if len(self.cols) > 255:
            sys.exit('palette full')
        return self.cols.index(rgb)

PAL = Pal()
SPRITES = []   # (name, w, h, bytes)

def add(name, rows, legend, flip=False):
    w = max(len(r) for r in rows)
    h = len(rows)
    px = []
    for r in rows:
        r = r.ljust(w, '.')
        if flip:
            r = r[::-1]
        for ch in r:
            px.append(0 if ch == '.' else PAL.idx(hx(legend[ch])))
    SPRITES.append((name, w, h, px))

def rot90(rows):   # clockwise
    h, w = len(rows), len(rows[0])
    return [''.join(rows[h - 1 - y][x] for y in range(h)) for x in range(w)]

def build():
    pf = player_frames()
    order = ['idle0', 'idle1', 'blink', 'run0', 'run1', 'run2', 'run3', 'jump', 'fall', 'hurt', 'push']
    for n in order:
        add('LUMI_' + n.upper(), pf[n], LUMI)
    for n in order:
        add('UMBRA_' + n.upper(), pf[n], UMBRA)
    for i in range(2):
        add('BEETLE%d' % i, BEETLE + [BEETLE_LEGS[i]], BEETLE_L)
    add('SPITTER', SPITTER, SPIT_L)
    add('SPITTER_OPEN', SPIT_OPEN, SPIT_L)
    for i in range(3):
        add('WARDEN%d' % i, WARDEN + WARD_LEGS[i], WARD_L)
    add('TOTEM', TOTEM, TOTEM_L)
    add('CRATE', CRATE, CRATE_L)
    add('MIRROR', MIRROR, MIRROR_L)
    e = EMITTER
    for d in range(4):
        add('EMITTER%d' % d, e, EMIT_L)
        e = rot90(e)
    add('RECEIVER_OFF', RECEIVER_OFF, RECV_L)
    add('RECEIVER_ON', RECEIVER_ON, RECV_L)
    add('LEVER_L_OFF', LEVER_OFF, LEVER_LL)
    add('LEVER_L_ON', LEVER_ON, LEVER_LL)
    add('LEVER_S_OFF', LEVER_OFF, LEVER_SL)
    add('LEVER_S_ON', LEVER_ON, LEVER_SL)
    add('PLATE_UP', PLATE_UP, PLATE_L)
    add('PLATE_DOWN', PLATE_DOWN, PLATE_L)
    add('SHRINE', SHRINE, SHRINE_L)
    add('HEART', HEART, HEART_L)
    add('HEART_EMPTY', HEART, HEART_EMPTY_L)
    add('SEED', SEED, SEED_L)
    for i in range(3):
        add('WISP%d' % i, WISP[i], WISP_L)
    add('LURKER_UP', LURKER_UP, LURK_L)
    add('LURKER_DOWN', LURKER_DOWN, LURK_L)
    for i in range(2):
        add('HOLLOW%d' % i, HOLLOW[i], HOLLOW_L)
    add('WHEART', WHEART, WHEART_L)
    add('SOUL', SOUL, SOUL_L)
    add('ICON_SOUL', ICON_SOUL, ICON_SOUL_L)

def rgb565(c):
    r, g, b = c
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

def emit():
    build()
    out = ['// Made by tools/art.py: do not edit.', '#pragma once', '#include <stdint.h>', '']
    out.append('enum SprId : uint16_t {')
    for i, (n, *_r) in enumerate(SPRITES):
        out.append('    SP_%s = %d,' % (n, i))
    out.append('    SP_COUNT = %d' % len(SPRITES))
    out.append('};')
    out.append('static const uint16_t SPR_PAL[%d] = {%s};' % (len(PAL.cols), ','.join('0x%04X' % rgb565(c) for c in PAL.cols)))
    out.append('static const uint8_t SPR_PAL_RGB[%d][3] = {%s};' % (len(PAL.cols), ','.join('{%d,%d,%d}' % c for c in PAL.cols)))
    blob, offs = [], []
    for n, w, h, px in SPRITES:
        offs.append(len(blob))
        blob += px
    out.append('struct Spr { uint8_t w, h; uint32_t off; };')
    out.append('static const Spr SPRS[%d] = {%s};' % (len(SPRITES), ','.join('{%d,%d,%d}' % (w, h, o) for (n, w, h, _), o in zip(SPRITES, offs))))
    out.append('static const uint8_t SPR_PX[%d] = {%s};' % (len(blob), ','.join(map(str, blob))))
    widths, foffs, fdata = font_tables()
    out.append('#define FONT_FIRST 32')
    out.append('#define FONT_LAST %d' % (0x87))
    out.append('static const uint8_t FONT_W[%d] = {%s};' % (len(widths), ','.join(map(str, widths))))
    out.append('static const uint16_t FONT_OFF[%d] = {%s};' % (len(foffs), ','.join(map(str, foffs))))
    out.append('static const uint16_t FONT_COL[%d] = {%s};' % (len(fdata), ','.join(map(str, fdata))))
    open(os.path.join(ROOT, 'shared', 'art_data.h'), 'w').write('\n'.join(out) + '\n')
    print('%d sprites, %d colours, %d bytes of pixels, font %d bytes' % (len(SPRITES), len(PAL.cols), len(blob), len(fdata) * 2))

def preview():
    from PIL import Image
    S = 4
    cols = 12
    cellw, cellh = 18, 22
    rows = (len(SPRITES) + cols - 1) // cols
    img = Image.new('RGB', (cols * cellw * S, rows * cellh * S), (40, 44, 60))
    for i, (n, w, h, px) in enumerate(SPRITES):
        cx, cy = (i % cols) * cellw, (i // cols) * cellh
        bg = (90, 160, 220) if not n.startswith(('UMBRA', 'WISP', 'LURK', 'HOLLOW', 'WHEART', 'SOUL', 'LEVER_S')) else (30, 16, 50)
        for y in range(cellh):
            for x in range(cellw):
                for a in range(S):
                    for b in range(S):
                        img.putpixel(((cx + x) * S + a, (cy + y) * S + b), bg)
        for y in range(h):
            for x in range(w):
                v = px[y * w + x]
                if v:
                    c = PAL.cols[v]
                    for a in range(S):
                        for b in range(S):
                            img.putpixel(((cx + 1 + x) * S + a, (cy + 1 + y) * S + b), c)
    p = os.path.join(ROOT, 'docs', 'sprites.png')
    img.save(p)
    print('wrote', p)

emit()
if len(sys.argv) > 1 and sys.argv[1] == 'preview':
    preview()
