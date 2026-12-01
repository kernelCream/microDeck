# SnakeByte OS - Net Heist terminal screen: output queue, input, history, completion, scoring.
import time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, TINY
from pyos.games.common import wrap
from pyos.games.heist import progress
from pyos.games.heist_data import MISSIONS, CMDS, _sha
from pyos.games.heist_cmds import Cmds


class Heist(Cmds, ui.Screen):
    animated = True
    typing = True

    def __init__(self, os, i):
        super().__init__(os)
        self.i = i
        self.m = m = MISSIONS[i]
        if i == 2:
            m['web']['10.0.2.7/debug/hashes.txt'] = 'admin:%s\nzoe:%s' % (
                _sha(m['ssh']['10.0.2.8']['admin']), _sha('dragon'))
        self.lines = []           # (color, text)
        self.q = []               # queued output: [delay_ms, color, text]
        self.q_t = time.ticks_ms()
        self.inp = ui.LineInput('', 60)
        self.ctx = None           # None = your machine, ('ftp', ip) or ('sh', ip, user)
        self.ask = None           # (label, secret, callback) while asking for login / password
        self.loot = {}
        self.hist = []
        self.hpos = None
        self.scroll = 0
        self.oos = 0
        self.hints = 0
        self.fails = 0
        self.won = False
        self.out('good', 'Net Heist - contract #%d: %s' % (i + 1, m['name']))
        self.out('dim', 'Simulated network. Type help to start.')
        self.out('warn', 'Scope: ' + ' '.join(m['scope']))

    # ------------------------------------------------------------ output
    def out(self, c, s, delay=0):
        for ln in wrap(str(s), 39):
            if delay or self.q:
                self.q.append([delay, c, ln])
            else:
                self._add(c, ln)

    def _add(self, c, ln):
        self.lines.append((c, ln))
        if len(self.lines) > 150:
            self.lines = self.lines[-120:]
        if 'FLAG{' in ln and not self.won:
            self.capture()

    def prompt(self):
        if self.ask:
            return self.ask[0]
        if self.ctx is None:
            return 'you@kali:~$ '
        if self.ctx[0] == 'ftp':
            return 'ftp> '
        u = self.ctx[2]
        return '%s@%s:%s ' % (u, self.m['hosts'][self.ctx[1]][0], '#' if u == 'root' else '$')

    # ------------------------------------------------------------ input
    def key(self, k):
        if self.won:
            if k in ('ENTER', 'ESC') and not self.q:
                self.os.pop()
            return
        if self.q and k in ('ENTER', 'TAB', 'UP', 'DOWN'):
            return                # still printing: keep typing, but run nothing yet
        if k == 'ENTER':
            s = self.inp.text
            self.inp.set('')
            self.scroll = 0
            sfx.play('type')
            if self.ask:
                lbl, secret, cb = self.ask
                self.ask = None
                self.inp.secret = False
                self._add('in', lbl + ('*' * len(s) if secret else s))
                cb(s)
            else:
                self._add('in', self.prompt() + s)
                if s.strip():
                    self.hist.append(s)
                    self.hpos = None
                    self.run(s.strip())
        elif k == 'ESC':
            if self.ask:
                self.ask = None
                self.inp.secret = False
                self.inp.set('')
                self.out('dim', '(cancelled)')
            elif self.inp.text:
                self.inp.set('')
            else:
                sfx.play('back')
                self.os.pop()
        elif k == 'TAB':
            self.complete()
        elif k == 'UP' and self.hist and not self.ask:
            self.hpos = len(self.hist) - 1 if self.hpos is None else max(0, self.hpos - 1)
            self.inp.set(self.hist[self.hpos])
        elif k == 'DOWN' and self.hpos is not None:
            self.hpos += 1
            if self.hpos >= len(self.hist):
                self.hpos = None
                self.inp.set('')
            else:
                self.inp.set(self.hist[self.hpos])
        elif k == 'PGUP':
            self.scroll = min(max(0, len(self.lines) - 4), self.scroll + 5)
        elif k == 'PGDN':
            self.scroll = max(0, self.scroll - 5)
        elif k == 'C-l':
            self.lines = []
        else:
            self.inp.key(k)

    def complete(self):
        t = self.inp.text
        head, _, word = t.rpartition(' ')
        pre = ''
        if '@' in word:
            pre, word = word.split('@', 1)
            pre += '@'
        m = self.m
        names = list(CMDS) + list(m['hosts']) + [m['net']] + list(self.loot)
        for key in m['web']:
            names.append(key)
        if self.ctx:
            if self.ctx[0] == 'ftp':
                names += list(m['ftp'][self.ctx[1]])
            else:
                for p in m['files'].get(self.ctx[1], {}):
                    names.append(p)
                    names.append(p.split('/')[-1])
        c = sorted(set(n for n in names if n.startswith(word) and n != word))
        if not c:
            sfx.play('tick')
            return
        best = c[0]
        for s in c[1:]:
            while not s.startswith(best):
                best = best[:-1]
        if len(best) > len(word):
            self.inp.set((head + ' ' if head else '') + pre + best)
        else:
            self.out('dim', '  '.join(c[:8]))

    # ------------------------------------------------------------ results
    def next_hint(self):
        hs = self.m['hints']
        h = hs[min(self.hints, len(hs) - 1)]
        self.hints += 1
        return 'HINT %d/%d: %s' % (min(self.hints, len(hs)), len(hs), h.replace('`', ''))

    def stars(self):
        return max(1, 3 - min(2, self.oos) - (1 if self.hints >= 3 else 0))

    def capture(self):
        self.won = True
        st = self.stars()
        pr = progress()
        key = str(self.i)
        old = pr.get(key, 0)
        first = key not in pr
        pr[key] = max(old, st)
        xp = (40 + self.i * 15) * st // 3 if first else (10 if st > old else 0)
        prof.add_xp(xp, 'heist')
        if len(pr) >= len(MISSIONS):
            prof.badge('heist_all')
        prof.save()
        sfx.play('level')
        self.os.byte.react('wow', time.ticks_ms(), 4000)
        self.out('good', '=======================================', 600)
        self.out('good', 'FLAG CAPTURED!  rating: ' + '*' * st + '-' * (3 - st), 200)
        if self.oos:
            self.out('bad', 'Scope violations: %d' % self.oos, 200)
        self.out('acc', 'YOUR REPORT FOR THE CLIENT:', 400)
        self.out('fg', self.m['fix'], 300)
        self.out('dim', 'ENTER to finish', 300)

    def tick(self, now):
        while self.q and time.ticks_diff(now, self.q_t) >= self.q[0][0]:
            d, c, ln = self.q.pop(0)
            self.q_t = now
            self.lines.append((c, ln))
            self.scroll = 0
            if 'FLAG{' in ln and not self.won:
                self.capture()
            if d:
                break
        if not self.q:
            self.q_t = now
        return True

    def help(self):
        return self.next_hint().replace('HINT', 'Hint') + "\n\n(3+ hints costs a star. Type help for the commands.)"

    def draw(self):
        gfx.fill(T.black)
        ui.status_bar('Net Heist', self.os, self.m['name'] if not self.won else 'PWNED!')
        cols = {'in': T.acc, 'fg': T.fg, 'dim': T.dim, 'good': T.good, 'bad': T.bad,
                'warn': T.warn, 'acc': T.acc2}
        rows = 10
        end = len(self.lines) - self.scroll
        y = 15
        for c, ln in self.lines[max(0, end - rows):end]:
            gfx.text(ln, 2, y, cols.get(c, T.fg), SMALL)
            y += 10
        gfx.rect(0, H - 12, W, 12, T.bg2)
        if self.q:
            gfx.text('working' + '.' * ((time.ticks_ms() // 250) % 4), 3, H - 10, T.dim, SMALL)
        elif self.won:
            gfx.text('ENTER finish', 3, H - 10, T.good, SMALL)
        else:
            p = self.prompt()
            x = gfx.text(p, 3, H - 10, T.good if not self.ask else T.warn, SMALL)
            self.inp.draw(x, H - 10, W - x - 3, T.fg)
        if self.scroll:
            gfx.textr('scrolled', 236, 16, T.warn, TINY)
