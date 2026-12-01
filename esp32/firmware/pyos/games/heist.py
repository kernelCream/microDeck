# SnakeByte OS - Net Heist: a pretend penetration test in a fake terminal.
# Every mission is a signed contract with a SCOPE. You do recon (nmap), poke at services
# (curl, ftp, ssh, telnet), find a weakness, grab the flag and learn how to fix it.
# Touching anything outside the scope costs a star - in real life it's a crime.
# Nothing here touches a real network: every host is simulated.
import time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, TINY
from pyos.games.common import wrap
from pyos.games.heist_data import MISSIONS


def is_ip(s):
    p = s.split('.')
    return len(p) == 4 and all(x.isdigit() for x in p)


def progress():
    return prof.d.setdefault('heist', {})


class HeistList(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        pr = progress()
        n = len(pr)
        items = []
        for i, m in enumerate(MISSIONS):
            st = pr.get(str(i), 0)
            items.append({'icon': 'skull', 'label': m['name'] if i <= n else '?????',
                          'locked': i > n, 'right': ('*' * st) if st else ('NEW' if i <= n else ''),
                          'rc': T.warn})
        self.menu = ui.Menu(items, 6, 44, 226, 15)
        self.menu.sel = min(n, len(MISSIONS) - 1)

    def resume(self):
        sel = self.menu.sel
        self.__init__(self.os)
        self.menu.sel = sel

    def key(self, k):
        r = self.menu.key(k)
        if r == 'OK':
            if self.menu.sel <= len(progress()):
                sfx.play('select')
                self.os.push(Brief(self.os, self.menu.sel))
            else:
                sfx.play('error')
        elif ui.nav(k) == 'BACK':
            sfx.play('back')
            self.os.pop()

    def help(self):
        return ("You're a penetration tester: companies pay you to break in BEFORE criminals do. "
                "Each job has a contract and a scope. Stay inside it! Every host here is "
                "simulated, so hack away.")

    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('Net Heist', self.os)
        gfx.icon('skull', 6, 17, T.acc2)
        gfx.text('Ethical hacking jobs. Get the flag,', 22, 17, T.fg, SMALL)
        gfx.text('stay in scope, write the fix.', 22, 28, T.dim, SMALL)
        self.menu.draw()


class Brief(ui.Screen):
    """The contract: client, scope and goal."""
    animated = True

    def __init__(self, os, i):
        super().__init__(os)
        self.i = i
        m = MISSIONS[i]
        self.lines = wrap(m['brief'], 38)

    def key(self, k):
        n = ui.nav(k)
        if n == 'OK':
            sfx.play('select')
            from pyos.games.heist_term import Heist
            self.os.replace(Heist(self.os, self.i))
        elif n == 'BACK':
            self.os.pop()

    def draw(self):
        m = MISSIONS[self.i]
        gfx.fill(T.bg)
        ui.status_bar('Contract #%d' % (self.i + 1), self.os)
        gfx.text('CLIENT: ' + m['client'], 4, 17, T.warn, SMALL)
        y = 29
        for ln in self.lines[:4]:
            gfx.text(ln, 4, y, T.fg, SMALL)
            y += 10
        y += 3
        oos = wrap(m['oos'], 38)[:2]
        gfx.rrect(2, y, 236, 24 + 10 * len(oos), 4, gfx.mix(T.good, T.bg, 0.85))
        gfx.text('IN SCOPE: ' + ' '.join(m['scope']), 6, y + 2, T.good, SMALL)
        gfx.text('network ' + m['net'] + ' (scan only)', 6, y + 12, T.dim, SMALL)
        for j, ln in enumerate(oos):
            gfx.text(ln, 6, y + 22 + j * 10, T.bad, SMALL)
        ui.hint_bar('ENTER accept job   OPT help   ` back')

    def help(self):
        return ("Real pentesters ALWAYS get written permission and a scope first. Hacking anything "
                "outside it is illegal, even by accident. Scanning the network to find hosts is "
                "allowed here; attacking only the IN SCOPE ones.")
