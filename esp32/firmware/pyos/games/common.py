# SnakeByte OS - shared arcade bits: score HUD, sparks, game-over card.
import math, random, time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY


class Game(ui.Screen):
    """Base for score-attack games: 3 lives, streak multiplier, high score, XP at the end."""
    animated = True
    NAME = 'GAME'
    HI = 'game'

    def __init__(self, os):
        super().__init__(os)
        self.score = 0
        self.lives = 3
        self.streak = 0
        self.best_streak = 0
        self.over = False
        self.parts = []
        self.shake = 0
        self.msg = None           # (text, color, t0) - one-line lesson at the bottom

    def mult(self):
        return min(5, 1 + self.streak // 3)

    def hit(self, pts):
        """Correct move: add points with the multiplier, grow the streak. Returns the gain."""
        gain = pts * self.mult()
        self.score += gain
        self.streak += 1
        self.best_streak = max(self.best_streak, self.streak)
        return gain

    def miss(self):
        self.lives -= 1
        self.streak = 0
        self.shake = 10
        sfx.play('error')
        self.os.byte.react('sad', time.ticks_ms())
        if self.lives <= 0:
            self.end()

    def say(self, text, color=None):
        self.msg = (text, color or T.fg, time.ticks_ms())

    def burst(self, x, y, n=14, cols=None):
        cols = cols or (T.good, T.warn, T.acc)
        for _ in range(n):
            a = random.random() * 6.283
            v = 1 + random.random() * 2.5
            self.parts.append([float(x), float(y), math.cos(a) * v, math.sin(a) * v - 1,
                               random.choice(cols)])

    def key(self, k):
        n = ui.nav(k)
        if self.over:
            if n in ('OK', 'BACK') and time.ticks_diff(time.ticks_ms(), self.t_over) > 700:
                self.os.pop()
            return
        if n == 'BACK':
            self.end()
            return
        self.play_key(k, n)

    def play_key(self, k, n):
        pass

    def end(self):
        if self.over:
            return
        self.over = True
        self.t_over = time.ticks_ms()
        hi = prof.d['hi']
        self.new_best = self.score > hi.get(self.HI, 0)
        if self.new_best:
            hi[self.HI] = self.score
        prof.add_xp(min(60, self.score // 15), self.HI)
        self.finish()
        prof.save()
        sfx.play('level' if self.new_best and self.score else 'lose')

    def finish(self):
        """Hook for badges/stats when the run ends."""

    def summary(self):
        return 'best streak %d' % self.best_streak

    def hud(self, extra=''):
        gfx.rect(0, 0, W, 13, T.bg2)
        gfx.text(self.NAME, 4, 2, T.acc2, SMALL)
        x = gfx.text('%d' % self.score, 10 + gfx.tw(self.NAME, SMALL), 2, T.warn, SMALL) + 5
        if self.mult() > 1:
            gfx.rrect(x, 2, 22, 10, 3, T.acc2)
            gfx.text('x%d' % self.mult(), x + 3, 3, T.bg, SMALL)
        if extra:
            gfx.textr(extra, 194, 2, T.dim, SMALL)
        for i in range(3):
            gfx.icon('heart', 200 + i * 13, 1, T.bad if i < self.lives else T.bg3)

    def draw_msg(self):
        gfx.rect(0, H - 11, W, 11, T.bg2)
        if self.msg:
            gfx.text(self.msg[0][:40], 3, H - 10, self.msg[1], SMALL)

    def draw_parts(self):
        for p in self.parts[:]:
            p[0] += p[2]; p[1] += p[3]; p[3] += 0.22
            if p[1] > H or p[0] < 0 or p[0] > W:
                self.parts.remove(p)
            else:
                gfx.rect(int(p[0]), int(p[1]), 2, 2, p[4])

    def shake_dx(self):
        if not self.shake:
            return 0
        self.shake -= 1
        return 3 if self.shake % 2 else -3

    def draw(self):
        now = time.ticks_ms()
        if self.over:
            gfx.fill(T.bg)
            gfx.vgrad(0, 0, W, H, T.bg2, T.bg)
            gfx.textc('GAME OVER', 120, 10, T.bad, BIG, 2)
            gfx.textc('score %d' % self.score, 120, 46, T.warn, BOLD)
            if self.new_best and self.score and (now // 300) % 2:
                gfx.textc('NEW HIGH SCORE!', 120, 62, T.good, SMALL)
            gfx.textc(self.summary(), 120, 76, T.fg, SMALL)
            self.os.byte.draw(120, 108, 0.4)
            gfx.textr('ENTER', 234, 124, T.dim, TINY)
            return
        self.draw_game(now)
        self.draw_parts()


def chunks(s, n):
    """Hard-wrap text with no spaces (URLs, hashes) every n characters."""
    return [s[i:i + n] for i in range(0, len(s), n)] or ['']


def wrap(s, n=38):
    """Wrap on spaces, hard-split long words. Keeps explicit newlines."""
    out = []
    for para in s.split('\n'):
        if len(para) <= n:
            out.append(para)
            continue
        line = ''
        for w in para.split(' '):
            while len(w) > n:
                if line:
                    out.append(line)
                    line = ''
                out.append(w[:n])
                w = w[n:]
            if not line:
                line = w
            elif len(line) + 1 + len(w) <= n:
                line += ' ' + w
            else:
                out.append(line)
                line = w
        out.append(line)
    return out
