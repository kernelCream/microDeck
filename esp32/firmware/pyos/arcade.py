# SnakeByte OS - Arcade menu. Every game lives in pyos/games/ and is loaded only while you
# play it, then unloaded again: the Cardputer ADV has no PSRAM, so RAM is precious.
import gc, math, time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY

MODS = tuple('pyos.games.' + m for m in ('phish', 'firewall', 'loghunt', 'heist_term', 'heist_cmds',
                                         'heist', 'heist_data', 'oracle', 'vault', 'common'))

GAMES = (
    # (icon, title, high-score key / None, blurb, module, class)
    ('mail', 'Phish Hunter', 'phish', 'Legit or scam? Spot phishing fast', 'phish', 'Phish'),
    ('shield', 'Firewall', 'firewall', 'Block bad packets, let good ones in', 'firewall', 'Firewall'),
    ('flag', 'Log Hunter', 'loghunt', 'Catch attacks in live server logs', 'loghunt', 'LogHunt'),
    ('skull', 'Net Heist', None, 'Ethical hacking jobs in a fake terminal', 'heist', 'HeistList'),
    ('key', 'Cipher Vault', None, 'Crack encoded passwords in Python', 'vault', 'VaultList'),
    ('star', 'Output Oracle', 'oracle', 'Predict what the code prints', 'oracle', 'Oracle'),
)


class Arcade(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        hi = prof.d['hi']
        items = []
        for ic, name, hk, blurb, mod, cls in GAMES:
            if hk:
                r = 'best %d' % hi.get(hk, 0)
            elif cls == 'VaultList':
                r = '%d/12' % prof.d['vault']
            else:
                r = '%d/4 jobs' % len(prof.d.get('heist', {}))
            items.append({'icon': ic, 'label': name, 'right': r})
        sel = getattr(self, 'menu', None)
        self.menu = ui.Menu(items, 6, 33, 226, 15)
        if sel:
            self.menu.sel = sel.sel

    def resume(self):
        ui.unload(*MODS)
        self.__init__(self.os)

    def key(self, k):
        r = self.menu.key(k)
        if r == 'OK':
            sfx.play('select')
            g = GAMES[self.menu.sel]
            ui.unload(*MODS)
            mod = __import__('pyos.games.' + g[4], None, None, (g[5],))
            self.os.push(getattr(mod, g[5])(self.os))
        elif ui.nav(k) == 'BACK':
            sfx.play('back')
            self.os.pop()

    def help(self):
        return ("Phish Hunter: legit or scam? Firewall: block packets the rules forbid. "
                "Log Hunter: flag attacks in server logs. Net Heist: pentest jobs in a fake "
                "terminal. Cipher Vault: crack codes in Python. Oracle: predict output.")

    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('Arcade', self.os)
        t = time.ticks_ms()
        for i in range(3):
            gfx.hline(0, 16 + i * 5, W, gfx.mix(T.acc2, T.bg, 0.65 + i * 0.1))
        gfx.textc('CYBER ARCADE', 121, 16, T.black, BIG)
        gfx.textc('CYBER ARCADE', 120, 15 + int(math.sin(t / 300) * 1.5), T.acc2, BIG)
        self.menu.draw()
        ui.hint_bar(GAMES[self.menu.sel][3])
