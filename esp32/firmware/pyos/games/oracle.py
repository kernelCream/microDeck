# SnakeByte OS - Output Oracle: predict exactly what a snippet of Python prints.
import gc, math, random, time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY
from pyos.engine import tokenize

WORDS = ('firewall', 'packet', 'kernel', 'cipher', 'payload', 'sandbox', 'router', 'socket',
         'token', 'phantom', 'matrix', 'overflow', 'daemon', 'buffer', 'exploit', 'proxy',
         'binary', 'shell', 'vector', 'quantum', 'neon', 'glitch', 'circuit', 'python')


def run_snippet(os, code):
    """Run code in a throwaway namespace and return what it printed."""
    out = []
    br = os.breaker
    br.capture = lambda b: out.append(bytes(b).decode())
    br.arm()
    try:
        exec(code, {})
    except Exception as e:
        out = ['error']
    finally:
        br.disarm()
        br.capture = None
    return ''.join(out).strip()


# ============================================================ OUTPUT ORACLE
# templates per tier: code with {a} {b} {c} {k} {n} {w} {i} {j} placeholders
TEMPLATES = (
    ("print({a} + {b} * {c})", "x = {a}\nx += {b}\nprint(x * 2)", "print({a} // {c}, {a} % {c})",
     "print('{w}' * 2)", "print({a} - {b} - {c})", "print(len('{w}') + {c})"),
    ("print('{w}'[{i}])", "print('{w}'[{i}:{j}])", "print('{w}'.upper()[{i}])",
     "s = '{w}'\nprint(s[-{c}])", "print({a} > {b} and {c} < 5)", "print('{w}'.count('{ch}'))",
     "print(f'{{{a}}}-{{{b}}}')", "x = {a}\nif x > {b}:\n    x -= {b}\nprint(x)"),
    ("t = 0\nfor i in range({c}):\n    t += i\nprint(t)", "print([x * {k} for x in range({c})])",
     "n = {a}\nwhile n > {b}:\n    n -= {c}\nprint(n)", "print(sorted([{a}, {b}, {c}])[1])",
     "d = {{'a': {a}, 'b': {b}}}\nprint(d.get('c', {c}))", "print(len(set([{c}, {k}, {c}, {i}])))",
     "x = [{a}, {b}]\nx.append({c})\nprint(x[-1] + x[0])"),
    ("def f(x, y={k}):\n    return x * y\nprint(f({c}))", "print((lambda x: x % {k})({a}))",
     "def g(n):\n    return n if n < 2 else g(n - 1) + n\nprint(g({c}))",
     "try:\n    print({a} // ({c} - {c}))\nexcept ZeroDivisionError:\n    print({b})"),
    ("print({a} ^ {b})", "print({a} & {b})", "print({a} >> {k})", "print(1 << {c})",
     "print(chr(ord('{ch}') + {k}))", "print(hex({a}))", "print(int('{bits}', 2))",
     "print({a} ^ {k} ^ {k})"),
)


def gen_params():
    w = random.choice(WORDS)
    i = random.randint(0, len(w) - 2)
    return {'a': random.randint(2, 30), 'b': random.randint(1, 15), 'c': random.randint(2, 6),
            'k': random.randint(2, 4), 'w': w, 'i': i, 'j': random.randint(i + 1, len(w)),
            'ch': random.choice(w), 'n': random.randint(3, 6),
            'bits': ''.join(random.choice('01') for _ in range(5))}


class Oracle(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        done = len(prof.d['done'])
        self.tier = min(4, done // 6)
        self.lives = 3
        self.score = 0
        self.streak = 0
        self.best_streak = 0
        self.qn = 0
        self.over = False
        self.parts = []
        self.flash = None
        self.shake = 0
        self.new_q()

    def new_q(self):
        gc.collect()
        for _ in range(12):
            tier = random.randint(max(0, self.tier - 1), self.tier)
            tpl = random.choice(TEMPLATES[tier])
            p = gen_params()
            code = tpl.format(**p)
            ans = run_snippet(self.os, code)
            if not ans or ans == 'error' or len(ans) > 30 or '\n' in ans:
                continue
            opts = {ans}
            for _ in range(20):
                if len(opts) >= 3:
                    break
                q = dict(p)
                key = random.choice(('a', 'b', 'c', 'k', 'i', 'j', 'ch'))
                if key == 'ch':
                    q['ch'] = random.choice(p['w'])
                elif key in ('i', 'j'):
                    q[key] = max(0, min(len(p['w']) - 1, p[key] + random.choice((-1, 1))))
                else:
                    q[key] = max(1, p[key] + random.choice((-2, -1, 1, 2)))
                alt = run_snippet(self.os, tpl.format(**q))
                if alt and alt != 'error' and '\n' not in alt and len(alt) <= 30:
                    opts.add(alt)
            if len(opts) < 3:
                if ans.lstrip('-').isdigit():
                    v = int(ans)
                    opts.update((str(v + 1), str(v - 1), str(v * 2)))
                else:
                    continue
            opts = list(opts)
            opts.remove(ans)
            opts = opts[:2] + [ans]
            # shuffle (MicroPython has no random.shuffle)
            for i in range(len(opts) - 1, 0, -1):
                j = random.randint(0, i)
                opts[i], opts[j] = opts[j], opts[i]
            self.code, self.ans, self.opts = code, ans, opts
            break
        self.t0 = time.ticks_ms()
        self.limit = max(7000, 16000 - self.streak * 700)
        self.picked = None
        self.qn += 1

    def mult(self):
        return min(5, 1 + self.streak // 3)

    def key(self, k):
        n = ui.nav(k)
        if self.over:
            if n in ('OK', 'BACK') and time.ticks_diff(time.ticks_ms(), self.t_over) > 600:
                self.os.pop()
            return
        if n == 'BACK':
            self.end()
            return
        if self.picked is not None:
            return
        if k in ('1', '2', '3'):
            self.choose(int(k) - 1)

    def choose(self, i):
        self.picked = i
        self.t_pick = time.ticks_ms()
        if i is not None and self.opts[i] == self.ans:
            el = time.ticks_diff(self.t_pick, self.t0)
            bonus = max(0, (self.limit - el) * 10 // self.limit)
            gain = (10 + bonus) * self.mult()
            self.score += gain
            self.streak += 1
            self.best_streak = max(self.best_streak, self.streak)
            if self.streak >= 10:
                prof.badge('oracle10')
            self.flash = ('+%d' % gain, T.good)
            sfx.play('coin')
            self.os.byte.react('happy', self.t_pick)
            for _ in range(18):
                a = random.random() * 6.283
                self.parts.append([60 + 60 * i, 108.0, math.cos(a) * 3, math.sin(a) * 3 - 1.5,
                                   random.choice((T.good, T.warn, T.acc))])
        else:
            self.lives -= 1
            self.streak = 0
            self.shake = 10
            self.flash = ('miss!' if i is not None else 'too slow!', T.bad)
            sfx.play('error')
            self.os.byte.react('sad', self.t_pick)

    def end(self):
        self.over = True
        self.t_over = time.ticks_ms()
        hi = prof.d['hi']
        self.new_best = self.score > hi.get('oracle', 0)
        if self.new_best:
            hi['oracle'] = self.score
        xp = min(60, self.score // 15)
        prof.add_xp(xp, 'oracle')
        prof.save()
        sfx.play('lose' if not self.new_best else 'level')

    def tick(self, now):
        if self.over:
            return True
        if self.picked is None and time.ticks_diff(now, self.t0) > self.limit:
            self.choose(None)
        if self.picked is not None and time.ticks_diff(now, self.t_pick) > 1100:
            if self.lives <= 0:
                self.end()
            else:
                self.new_q()
        return True

    def help(self):
        return "Read the code, predict EXACTLY what it prints, press 1, 2 or 3. Faster = more points. Streaks raise the multiplier!"

    def draw(self):
        gfx.fill(T.bg)
        now = time.ticks_ms()
        if self.over:
            return self.draw_over(now)
        # header
        gfx.rect(0, 0, W, 13, T.bg2)
        gfx.text('ORACLE', 4, 2, T.acc2, SMALL)
        gfx.text('%d' % self.score, 50, 2, T.warn, SMALL)
        x = 100
        if self.mult() > 1:
            gfx.rrect(x, 2, 22, 10, 3, T.acc2)
            gfx.text('x%d' % self.mult(), x + 3, 3, T.bg, SMALL)
        gfx.text('streak %d' % self.streak, 126, 2, T.dim, SMALL)
        for i in range(3):
            gfx.icon('heart', 200 + i * 13, 1, T.bad if i < self.lives else T.bg3)
        # timer
        el = time.ticks_diff(now, self.t0) if self.picked is None else time.ticks_diff(self.t_pick, self.t0)
        frac = max(0.0, 1 - el / self.limit)
        gfx.rect(0, 13, int(W * frac), 2, T.good if frac > 0.4 else (T.warn if frac > 0.2 else T.bad))
        # code
        sx = 0
        if self.shake:
            self.shake -= 1
            sx = 3 if self.shake % 2 else -3
        lines = self.code.split('\n')
        y = 19
        gfx.rrect(4 + sx, y, 232, 8 + len(lines) * 10, 4, T.black)
        for ln in lines:
            xx = 10 + sx
            for s, c in tokenize(ln):
                xx = gfx.text(s, xx, y + 4, c, SMALL)
            y += 10
        gfx.text('what does it print?', 6, 82, T.dim, TINY)
        # options
        for i, o in enumerate(self.opts):
            x = 4 + i * 79
            c = T.bg3
            tc = T.fg
            if self.picked is not None:
                if o == self.ans:
                    c, tc = T.good, T.bg
                elif i == self.picked:
                    c, tc = T.bad, T.bg
            gfx.rrect(x, 92, 74, 30, 5, c)
            gfx.text(str(i + 1), x + 4, 94, T.warn if c == T.bg3 else tc, TINY)
            s = o if len(o) <= 12 else o[:11] + '~'
            gfx.textc(s, x + 37, 104, tc, SMALL)
        for p in self.parts[:]:
            p[0] += p[2]; p[1] += p[3]; p[3] += 0.25
            if p[1] > H:
                self.parts.remove(p)
            else:
                gfx.rect(int(p[0]), int(p[1]), 2, 2, p[4])
        if self.picked is not None and self.flash:
            dt = time.ticks_diff(now, self.t_pick)
            gfx.textc(self.flash[0], 120, 66 - dt // 60, self.flash[1], BOLD)
        gfx.text('1  2  3 to answer', 4, H - 9, T.dim, TINY)

    def draw_over(self, now):
        gfx.vgrad(0, 0, W, H, T.bg2, T.bg)
        gfx.textc('GAME OVER', 120, 12, T.bad, BIG, 2)
        gfx.textc('score %d' % self.score, 120, 50, T.warn, BOLD)
        if self.new_best and (now // 300) % 2:
            gfx.textc('NEW HIGH SCORE!', 120, 66, T.good, SMALL)
        gfx.textc('best streak %d   questions %d' % (self.best_streak, self.qn), 120, 82, T.fg, SMALL)
        self.os.byte.draw(120, 112, 0.4)
        gfx.textr('ENTER', 234, 124, T.dim, TINY)
