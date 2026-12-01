# SnakeByte OS - profile: rank, XP, stats and the badge cabinet.
import time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY

ORDER = list(prof.BADGES)


class Profile(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        self.sel = 0
        self.t = time.ticks_ms()
        os.byte.react('happy', self.t, 2000)

    def key(self, k):
        n = ui.nav(k)
        cols = 12
        if n == 'RIGHT':
            self.sel = (self.sel + 1) % len(ORDER)
        elif n == 'LEFT':
            self.sel = (self.sel - 1) % len(ORDER)
        elif n == 'DOWN':
            self.sel = (self.sel + cols) % len(ORDER)
        elif n == 'UP':
            self.sel = (self.sel - cols) % len(ORDER)
        elif n == 'BACK':
            sfx.play('back')
            self.os.pop()
            return
        sfx.play('move')

    def help(self):
        return "Your hacker resume! Move with the arrows to read each badge. Grey ones are still locked - try to collect them all."

    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('Profile', self.os)
        lv, into, need = prof.level_info()
        b = self.os.byte
        b.draw(22, 34, 0.38, True, 'shades' if lv >= 10 else None)
        gfx.text(prof.get('name') or 'Anonymous', 44, 17, T.fg, BOLD)
        gfx.text(prof.rank(lv), 44, 30, T.acc2, SMALL)
        # level badge
        gfx.circle(214, 30, 14, T.acc)
        gfx.circle(214, 30, 11, T.bg)
        gfx.textc(str(lv), 215, 24, T.acc, BOLD)
        # xp bar with sweep animation
        t = time.ticks_diff(time.ticks_ms(), self.t)
        frac = min(1.0, t / 700) * into / need
        gfx.bar(44, 41, 150, 6, frac, T.acc, T.bg3)
        gfx.textr('%d/%d XP' % (into, need), 194, 49, T.dim, TINY)
        # stats
        s = prof.d['stats']
        stats = (('commands', s.get('cmds', 0)), ('errors', s.get('errs', 0)),
                 ('lessons', len(prof.d['done'])), ('best combo', prof.d.get('combo_best', 0)),
                 ('vaults', prof.d.get('vault', 0)), ('minutes', s.get('time', 0) // 60))
        for i, (k, v) in enumerate(stats):
            x = 4 + (i % 3) * 79
            y = 57 + (i // 3) * 12
            gfx.text(str(v), x, y, T.warn, SMALL)
            gfx.text(k, x + 6 * len(str(v)) + 4, y + 2, T.dim, TINY)
        # badges
        have = prof.d['badges']
        gfx.text('BADGES %d/%d' % (len(have), len(ORDER)), 4, 82, T.fg, TINY)
        for i, bid in enumerate(ORDER):
            x = 7 + (i % 12) * 19
            y = 90 + (i // 12) * 16
            got = bid in have
            if i == self.sel:
                gfx.rrect(x - 3, y - 2, 18, 16, 3, gfx.mix(T.acc, T.bg, 0.6))
            gfx.icon(prof.BADGES[bid][2] if got else 'lock', x, y, T.warn if got else T.bg3)
        bd = prof.BADGES[ORDER[self.sel]]
        got = ORDER[self.sel] in have
        gfx.rect(0, H - 11, W, 11, T.bg2)
        gfx.text((bd[0] + ': ' + bd[1]) if got else (bd[0] + ': ???  (' + bd[1] + ')'), 3, H - 10,
                 T.warn if got else T.dim, SMALL)
