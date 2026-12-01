# SnakeByte OS - Learn: chapter map, lesson list and the interactive lesson player.
import gc, sys, time
from pyos import gfx, sfx, prof, ui
from pyos.buddy import pick, WIN, FAIL
from pyos.engine import tokenize
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY
from pyos.lessons.index import CHAPTERS


def load_chapter(ci):
    name = 'pyos.lessons.' + CHAPTERS[ci][0]
    gc.collect()
    mod = __import__(name, None, None, ('LESSONS',))
    lessons = mod.LESSONS
    ui.unload(name)             # keep RAM free: chapters are re-imported on demand
    return lessons


def ch_progress(ci):
    n = CHAPTERS[ci][3]
    d = sum(1 for li in range(n) if prof.lesson_done('%d.%d' % (ci, li)))
    return d, n


def unlocked(ci):
    if ci == 0:
        return True
    d, n = ch_progress(ci - 1)
    return d >= n or prof.level() >= CHAPTERS[ci][4]


# ---------------------------------------------------------------- checking
class _Ctx:
    """Helpers available inside lesson check expressions."""


def run_check(expr, ctx):
    ns = ctx['ns']
    env = dict(ctx)
    env['has'] = lambda n: n in ns
    env['v'] = lambda n, d=None: ns.get(n, d)
    env['fn'] = lambda n: callable(ns.get(n))
    env['ok'] = ctx['err'] is None

    def call(n, *a):
        try:
            return ns[n](*a)
        except Exception as e:
            return e
    env['call'] = call
    env['uses'] = lambda *w: all(x in ctx['src'] for x in w)
    env['said'] = lambda *w: all(x.lower() in ctx['out'].lower() for x in w)
    env['isa'] = lambda n, t: isinstance(ns.get(n), t)
    try:
        return bool(eval(expr, env))
    except Exception as e:
        print('check failed:', expr, e)
        return False


# ----------------------------------------------------------- inline text
def draw_rich(line, x, y, col, code_col=None):
    """Draws text where `backticked` parts are shown as code."""
    code_col = code_col or T.fn
    on = False
    for i, part in enumerate(line.split('`')):
        if part:
            if on:
                x0 = x
                x = gfx.text(part, x, y, code_col, SMALL)
                gfx.hline(x0, y + 10, x - x0, gfx.mix(code_col, T.bg, 0.7))
            else:
                x = gfx.text(part, x, y, col, SMALL)
        on = not on
    return x


def code_box(code, x, y, w, maxl=6):
    lines = code.split('\n')[:maxl]
    h = 6 + len(lines) * 10
    gfx.rrect(x, y, w, h, 4, T.black)
    gfx.rect(x, y + 3, 2, h - 6, T.acc2)
    cols = (w - 10) // 6
    for i, ln in enumerate(lines):
        xx = x + 6
        for s, c in tokenize(ln[:cols]):
            xx = gfx.text(s, xx, y + 3 + i * 10, c, SMALL)
    return h


# ---------------------------------------------------------------- screens
class Chapters(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        items = []
        for ci, ch in enumerate(CHAPTERS):
            items.append({'ci': ci, 'label': ch[1]})
        self.menu = ui.Menu(items, 4, 16, 228, 24, 4)
        # jump to the first unfinished chapter
        for ci in range(len(CHAPTERS)):
            d, n = ch_progress(ci)
            if d < n and unlocked(ci):
                self.menu.sel = ci
                self.menu.top = max(0, ci - 1)
                break

    def key(self, k):
        r = self.menu.key(k)
        if r == 'OK':
            ci = self.menu.sel
            if unlocked(ci):
                sfx.play('select')
                self.os.push(Lessons(self.os, ci))
            else:
                sfx.play('error')
                self.os.byte.react('sad', time.ticks_ms())
                self.os.toast('Locked', 'Finish chapter %d or reach Lv%d' % (ci, CHAPTERS[ci][4]),
                              'lock', T.bad)
        elif ui.nav(k) == 'BACK':
            sfx.play('back')
            self.os.pop()

    def help(self):
        return ("Chapters unlock in order, starting with the basics and ending with real "
                "cyber-security skills. Finish a chapter (or level up) to unlock the next.")

    def _item(self, it, x, y, w, on):
        ci = it['ci']
        ch = CHAPTERS[ci]
        d, n = ch_progress(ci)
        ok = unlocked(ci)
        done = d >= n
        c = T.good if done else (T.acc if ok else T.dim)
        gfx.circle(x + 13, y + 11, 9, c if on or done else T.bg3)
        if not ok:
            gfx.icon('lock', x + 7, y + 5, T.dim)
        elif done:
            gfx.icon('check', x + 7, y + 5, T.bg)
        else:
            gfx.textc(str(ci + 1), x + 13, y + 6, T.bg if on else T.fg, SMALL)
        gfx.text(ch[1], x + 28, y + 1, T.fg if ok else T.dim, BOLD if on else SMALL)
        gfx.text(ch[2][:27], x + 28, y + 13, gfx.mix(T.dim, T.bg, 0.25) if not on else T.dim, SMALL)
        gfx.bar(x + w - 38, y + 5, 32, 4, d / n, T.good if done else T.acc, T.bg3)
        gfx.textr('%d/%d' % (d, n), x + w - 6, y + 13, T.good if done else T.dim, TINY)

    def draw(self):
        gfx.fill(T.bg)
        tot = sum(ch_progress(i)[0] for i in range(len(CHAPTERS)))
        all_ = sum(c[3] for c in CHAPTERS)
        ui.status_bar('Learn', self.os, '%d/%d' % (tot, all_))
        self.menu.draw(self._item)


class Lessons(ui.Screen):
    animated = True

    def __init__(self, os, ci):
        super().__init__(os)
        self.ci = ci
        self.lessons = load_chapter(ci)
        items = [{'label': l[0], 'li': i} for i, l in enumerate(self.lessons)]
        self.menu = ui.Menu(items, 4, 40, 228, 14, 6)
        for i in range(len(items)):
            if not prof.lesson_done(self.key_of(i)):
                self.menu.sel = i
                self.menu.top = max(0, i - 5)
                break

    def key_of(self, li):
        return '%d.%d' % (self.ci, li)

    def key(self, k):
        r = self.menu.key(k)
        if r == 'OK':
            sfx.play('select')
            self.os.push(Player(self.os, self.ci, self.menu.sel, self.lessons))
        elif ui.nav(k) == 'BACK':
            sfx.play('back')
            self.os.pop()

    def _item(self, it, x, y, w, on):
        li = it['li']
        key = self.key_of(li)
        st = prof.d['done'].get(key, 0)
        if st:
            for s in range(3):
                gfx.icon('star', x + w - 44 + s * 13, y + 1, T.warn if s < st else T.bg3)
        elif prof.d['steps'].get(key):
            gfx.textr('in progress', x + w - 6, y + 2, T.acc2, TINY)
        gfx.text('%d' % (li + 1), x + 6, y + 2, T.dim, SMALL)
        gfx.text(it['label'], x + 22, y + 2, T.fg if on else (T.good if st else T.dim), SMALL)

    def draw(self):
        gfx.fill(T.bg)
        ch = CHAPTERS[self.ci]
        ui.status_bar('Chapter %d' % (self.ci + 1), self.os)
        gfx.text(ch[1], 6, 17, T.acc, BOLD)
        gfx.text(ch[2], 6, 29, T.dim, SMALL)
        self.menu.draw(self._item)


class Player(ui.Screen):
    """Runs one lesson: explanations, examples, missions and quizzes."""
    animated = True

    def __init__(self, os, ci, li, lessons):
        super().__init__(os)
        self.ci, self.li, self.lessons = ci, li, lessons
        self.key_ = '%d.%d' % (ci, li)
        self.title, self.steps = lessons[li]
        self.i = min(prof.d['steps'].get(self.key_, 0), len(self.steps) - 1)
        if prof.lesson_done(self.key_):
            self.i = 0
        self.hints = 0
        self.wrong = 0
        self.xp = 0
        self.finished = False
        self.reset_step()

    def reset_step(self):
        self.t = time.ticks_ms()
        self.scroll = 0
        self.out = None          # example output lines
        self.ran = False
        self.qsel = 0
        self.qans = None
        self.shake = 0
        st = self.steps[self.i] if self.i < len(self.steps) else None
        self.lines = []
        if st:
            k = st[0]
            body = st[1] if k in ('t', 'do', 'q') else st[2]
            w = 178 if k == 't' else 228
            self.lines = gfx.wrap(body, w, SMALL)
        mood = {'t': 'happy', 'ex': 'think', 'do': 'wink', 'q': 'think'}.get(st[0] if st else '', 'happy')
        self.os.byte.react(mood, self.t, 3000)

    def step(self):
        return self.steps[self.i]

    def advance(self):
        self.i += 1
        if self.i >= len(self.steps):
            self.complete()
        else:
            prof.d['steps'][self.key_] = max(self.i, prof.d['steps'].get(self.key_, 0))
            sfx.play('move')
            self.reset_step()

    def complete(self):
        stars = 3 - min(2, self.hints + self.wrong)
        first = prof.mark_lesson(self.key_, stars)
        prof.d['steps'].pop(self.key_, None)
        prof.save()
        self.finished = True
        self.stars = stars
        self.first = first
        self.t = time.ticks_ms()
        sfx.play('success')
        self.os.byte.react('wow', self.t, 4000)
        d, n = ch_progress(self.ci)
        if d >= n and first:
            prof.add_xp(100, 'chapter')
            self.os.toast('Chapter complete!', CHAPTERS[self.ci][1], 'trophy', T.warn)

    # --------------------------------------------------------------- keys
    def key(self, k):
        n = ui.nav(k)
        if self.finished:
            if n == 'OK':
                self.os.pop()
                if self.li + 1 < len(self.lessons):
                    self.os.push(Player(self.os, self.ci, self.li + 1, self.lessons))
            elif n == 'BACK':
                self.os.pop()
            return
        if n == 'BACK' and k != 'BS':
            prof.save()
            sfx.play('back')
            self.os.pop()
            return
        st = self.step()
        kind = st[0]
        if kind == 't':
            if n in ('DOWN',) and self.scroll < len(self.lines) - 9:
                self.scroll += 1
            elif n == 'UP' and self.scroll:
                self.scroll -= 1
            elif n in ('OK', 'RIGHT'):
                self.advance()
            elif n == 'LEFT' and self.i:
                self.i -= 1
                self.reset_step()
        elif kind == 'ex':
            if n == 'OK':
                if not self.ran:
                    self.run_example(st[1])
                else:
                    self.advance()
            elif n == 'RIGHT':
                self.advance()
            elif n == 'LEFT' and self.i:
                self.i -= 1
                self.reset_step()
            elif n == 'TAB':
                self.try_console(st[1])
        elif kind == 'do':
            if n == 'OK':
                self.start_mission(st)
            elif n == 'LEFT' and self.i:
                self.i -= 1
                self.reset_step()
        elif kind == 'q':
            opts = st[2]
            if self.qans is not None:
                if n in ('OK', 'RIGHT'):
                    self.advance()
                return
            if n in ('UP', 'LEFT'):
                self.qsel = (self.qsel - 1) % len(opts)
                sfx.play('move')
            elif n in ('DOWN', 'RIGHT', 'TAB'):
                self.qsel = (self.qsel + 1) % len(opts)
                sfx.play('move')
            elif k in ('1', '2', '3', '4', 'a', 'b', 'c', 'd'):
                i = '1234abcd'.index(k) % 4
                if i < len(opts):
                    self.qsel = i
                    self.answer()
            elif n == 'OK':
                self.answer()

    def answer(self):
        st = self.step()
        self.qans = self.qsel
        self.t = time.ticks_ms()
        if self.qsel == st[3]:
            sfx.play('ok')
            self.os.byte.react('happy', self.t)
            if not prof.lesson_done(self.key_) and self.wrong == 0:
                prof.add_xp(10, 'quiz')
                if prof.stat('quiz') >= 20:
                    prof.badge('quiz20')
            prof.combo(True)
        else:
            sfx.play('error')
            self.wrong += 1
            self.shake = 8
            self.os.byte.react('sad', self.t)
            prof.combo(False)

    def run_example(self, code):
        out = []
        eng = self.os.engine
        buf = ['']

        def sink(s):
            s = buf[0] + s
            parts = s.split('\n')
            buf[0] = parts.pop()
            out.extend(parts)
        eng.sink = sink
        val, err, expr, _ = eng.run(code)
        if buf[0]:
            out.append(buf[0])
        if err is None and expr and val is not None:
            out.append(repr(val))
        if err is not None:
            from pyos.engine import describe
            nm, msg, ln = describe(err)
            out.append(nm + ': ' + msg)
        lines = []
        for o in out:
            lines.extend(gfx.wrap(o, 222, SMALL) if o else [''])
        self.out = lines or ['(no output)']
        self.ran = True
        if not prof.lesson_done(self.key_):
            prof.add_xp(5, 'example')
        sfx.play('ok' if err is None else 'error')
        self.os.byte.react('wow' if err is None else 'sad', time.ticks_ms())

    def try_console(self, code):
        from pyos.console import Console
        if '\n' in code:
            self.os.history.append(code.rstrip())
            c = Console(self.os)
            c.add('sys', 'Example loaded! Press Fn+; then ENTER to run it.')
        else:
            c = Console(self.os, None, code)
        self.os.push(c)

    def start_mission(self, st):
        from pyos.console import Console, Mission
        task, check, hint = st[1], st[2], st[3]

        def test(ctx):
            return run_check(check, ctx)

        def done(m):
            self.hints += m.hints_used
            xp = 25 if m.hints_used == 0 else 12
            if not prof.lesson_done(self.key_):
                prof.add_xp(xp, 'challenge')
            prof.combo(m.hints_used == 0)
            self.os.byte.react('wow', time.ticks_ms(), 2500)
            self.advance()
        sol = st[4] if len(st) > 4 and not st[4].startswith('#') else None
        self.os.push(Console(self.os, Mission(task, test, hint, done, 'Mission', sol)))

    def help(self):
        st = self.step() if not self.finished else None
        if st and st[0] == 'do':
            self.hints += 1
            return 'Hint: ' + st[3]
        if st and st[0] == 'ex':
            return "ENTER runs this example right here. TAB opens it in the console so you can change it and experiment."
        if st and st[0] == 'q':
            return "Pick an answer with 1-%d (or arrows + ENTER). Think about what Python would actually do!" % len(st[2])
        return "Read along, ENTER to continue, , to go back. I'm explaining as fast as my 240 MHz brain allows."

    # --------------------------------------------------------------- draw
    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('%d.%d %s' % (self.ci + 1, self.li + 1, self.title[:22]), self.os)
        if self.finished:
            return self.draw_done()
        # progress dots
        n = len(self.steps)
        seg = (W - 8) // n
        for j in range(n):
            gfx.rect(4 + j * seg, 15, seg - 2, 2, T.acc if j < self.i else (T.acc2 if j == self.i else T.bg3))
        st = self.step()
        kind = st[0]
        if kind == 't':
            self.draw_talk()
        elif kind == 'ex':
            self.draw_example(st)
        elif kind == 'do':
            self.draw_mission(st)
        elif kind == 'q':
            self.draw_quiz(st)

    def footer(self, *caps):
        x = 4
        for label, c in caps:
            x = ui.keycap(label, x, H - 11, c)

    def draw_talk(self):
        b = self.os.byte
        b.draw(24, 46, 0.55)
        x, y, w = 50, 21, 186
        vis = self.lines[self.scroll:self.scroll + 9]
        h = 8 + len(vis) * 10
        gfx.rrect(x, y, w, max(h, 24), 5, T.bg2)
        for i in range(5):
            gfx.vline(x - 5 + i, 40 - i // 2, 1 + i, T.bg2)
        n = time.ticks_diff(time.ticks_ms(), self.t) // 12 if self.scroll == 0 else 9999
        b.talking = n < sum(len(l) for l in vis)
        for i, ln in enumerate(vis):
            draw_rich(ln[:max(0, n)], x + 5, y + 4 + i * 10, T.fg)
            n -= len(ln)
        if len(self.lines) > 9:
            gfx.textr('more v' if self.scroll < len(self.lines) - 9 else '', 234, H - 10, T.dim, TINY)
        self.footer(('ENTER next', T.good), (', back', T.dim), ('OPT help', T.dim))

    def draw_example(self, st):
        gfx.text('EXAMPLE', 6, 20, T.acc2, BOLD)
        gfx.text('try it!', 64, 23, T.dim, SMALL)
        y = 34
        h = code_box(st[1], 4, y, 232, 5 if not self.out else 3)
        y += h + 3
        if self.out:
            gfx.text('output', 6, y, T.dim, TINY)
            y += 7
            for ln in self.out[:max(1, (H - 14 - y) // 10)]:
                gfx.text(ln, 6, y, T.acc, SMALL)
                y += 10
        else:
            for ln in self.lines[:max(1, (H - 14 - y) // 10)]:
                draw_rich(ln, 6, y, T.fg)
                y += 10
        if not self.ran:
            self.footer(('ENTER run', T.good), ('TAB console', T.acc), ('/ skip', T.dim))
        else:
            self.footer(('ENTER next', T.good), ('TAB play with it', T.acc))

    def draw_mission(self, st):
        t = time.ticks_diff(time.ticks_ms(), self.t)
        pulse = gfx.mix(T.acc2, T.bg2, 0.5 + 0.5 * ((t // 400) % 2))
        gfx.rrect(4, 21, 232, 98, 6, T.bg2)
        gfx.rrect(4, 21, 232, 98, 6, pulse, False)
        gfx.icon('flag', 10, 27, T.acc2)
        gfx.text('CHALLENGE', 26, 27, T.acc2, BOLD)
        gfx.icon('bolt', 176, 27, T.warn)
        gfx.text('+25XP', 192, 29, T.warn, SMALL)
        y = 44
        for ln in self.lines[:6]:
            draw_rich(ln, 10, y, T.fg)
            y += 10
        self.os.byte.draw(212, 100, 0.33, True)
        self.footer(('ENTER go to console', T.good), ('OPT hint', T.dim))

    def draw_quiz(self, st):
        gfx.text('QUIZ', 6, 20, T.warn, BOLD)
        y = 34
        for ln in self.lines[:3]:
            draw_rich(ln, 6, y, T.fg)
            y += 10
        y += 3
        dx = 0
        if self.shake:
            self.shake -= 1
            dx = (2 if self.shake % 2 else -2)
        for i, o in enumerate(st[2]):
            on = i == self.qsel
            c = T.bg3
            tc = T.fg
            if self.qans is not None:
                if i == st[3]:
                    c, tc = T.good, T.bg
                elif i == self.qans:
                    c, tc = T.bad, T.bg
            elif on:
                c = gfx.mix(T.acc, T.bg, 0.6)
            ox = dx if (self.qans is not None and i == self.qans and i != st[3]) else 0
            gfx.rrect(6 + ox, y, 228, 13, 4, c)
            gfx.text('%d' % (i + 1), 11 + ox, y + 2, T.warn if c == T.bg3 else tc, SMALL)
            gfx.text(o[:34], 22 + ox, y + 2, tc, SMALL)
            y += 15
        if self.qans is not None:
            ok = self.qans == st[3]
            msg = (pick(WIN) if ok else 'Answer: %d. ' % (st[3] + 1)) + ' ' + st[4]
            ls = gfx.wrap(msg, 228, SMALL)
            yy = max(y, H - 13 - len(ls[:2]) * 10)
            for ln in ls[:2]:
                gfx.text(ln, 6, yy, T.good if ok else T.warn, SMALL)
                yy += 10
        else:
            self.footer(('1-%d answer' % len(st[2]), T.good), ('OPT help', T.dim))

    def draw_done(self):
        t = time.ticks_diff(time.ticks_ms(), self.t)
        gfx.vgrad(0, 14, W, H - 14, T.bg2, T.bg)
        gfx.textc('LESSON COMPLETE', 120, 22, T.good, BOLD)
        for s in range(3):
            on = s < self.stars and t > 300 + s * 250
            sc = 2
            x = 120 - 42 + s * 30
            gfx.icon('star', x, 40, T.warn if on else T.bg3, sc)
        self.os.byte.draw(36, 104, 0.5)
        msg = ('Perfect run!' if self.stars == 3 else 'Nice work!' if self.stars == 2 else 'Done! Retry for 3 stars.')
        gfx.textc(msg, 132, 76, T.fg, SMALL)
        gfx.textc('Lv%d  %s' % (prof.level(), prof.rank()), 132, 90, T.acc, SMALL)
        lv, into, need = prof.level_info()
        gfx.bar(80, 103, 104, 5, into / need, T.acc, T.bg3)
        nxt = self.li + 1 < len(self.lessons)
        self.footer(('ENTER ' + ('next lesson' if nxt else 'finish'), T.good), ('ESC list', T.dim))
