# SnakeByte OS - colour themes. Themes unlock as you level up.
from pyos.gfx import hexc

# name: (unlock level, palette)
THEMES = {
    'Neon':      (1, dict(bg=0x0A0E1A, bg2=0x121A2E, bg3=0x1C2742, fg=0xE8EEF7, dim=0x6A7BA0,
                          acc=0x00E5FF, acc2=0xFF3DCB, good=0x3DFF8C, bad=0xFF4D6D, warn=0xFFC34D,
                          kw=0xFF6AD5, st=0x9BFF6A, num=0xFFB35C, com=0x5C6B8A, fn=0x5CD6FF)),
    'Matrix':    (3, dict(bg=0x020A04, bg2=0x07170B, bg3=0x0D2614, fg=0xC8FFD4, dim=0x3D8A52,
                          acc=0x33FF66, acc2=0xA6FF4D, good=0x66FF99, bad=0xFF5050, warn=0xE6FF4D,
                          kw=0x7DFFA0, st=0xD9FF8C, num=0xA6FFCC, com=0x2E6B3E, fn=0x4DFFB8)),
    'Amber':     (5, dict(bg=0x120A00, bg2=0x1F1302, bg3=0x2E1D05, fg=0xFFE2B0, dim=0x9C7432,
                          acc=0xFFB000, acc2=0xFF7A1A, good=0xD6FF5C, bad=0xFF5A36, warn=0xFFE066,
                          kw=0xFF9A3D, st=0xFFD580, num=0xFFF0A8, com=0x7A5A26, fn=0xFFC966)),
    'Synthwave': (8, dict(bg=0x14061F, bg2=0x220B33, bg3=0x34124D, fg=0xF7E6FF, dim=0x8F6AAD,
                          acc=0xFF4FD8, acc2=0x41E2FF, good=0x6CFFB5, bad=0xFF5E7A, warn=0xFFD166,
                          kw=0xFF7AE0, st=0xFFE070, num=0x7DF9FF, com=0x6B4D85, fn=0xB18CFF)),
    'Ice':       (12, dict(bg=0x061220, bg2=0x0C2033, bg3=0x14304A, fg=0xEAF6FF, dim=0x6F92B3,
                           acc=0x7FD8FF, acc2=0xC4A6FF, good=0x7DFFD4, bad=0xFF7A90, warn=0xFFE599,
                           kw=0xA6C8FF, st=0xB8FFE6, num=0xFFD6A6, com=0x557595, fn=0x80F0FF)),
    'Red Team':  (16, dict(bg=0x120406, bg2=0x200A0E, bg3=0x331217, fg=0xFFE6E8, dim=0xA0606A,
                           acc=0xFF3348, acc2=0xFFB020, good=0x5CFF9D, bad=0xFF2E4D, warn=0xFFD24D,
                           kw=0xFF6680, st=0xFFC266, num=0xFF9EAE, com=0x7A3D47, fn=0xFF8A5C)),
}


class _T:
    name = 'Neon'


T = _T()


def apply(name):
    if name not in THEMES:
        name = 'Neon'
    T.name = name
    for k, v in THEMES[name][1].items():
        setattr(T, k, hexc(v))
    T.black = hexc(0x000000)
    T.white = hexc(0xFFFFFF)


ORDER = ('Neon', 'Matrix', 'Amber', 'Synthwave', 'Ice', 'Red Team')


def unlocked(level):
    return [n for n in ORDER if level >= THEMES[n][0]]


apply('Neon')
