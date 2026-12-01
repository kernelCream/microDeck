# SnakeByte OS - UI framework: screen stack, main loop, transitions, widgets, overlays.
import gc, math, random, time
from pyos import gfx, hal, sfx, prof
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY

_NAV = {'UP': 'UP', ';': 'UP', 'DOWN': 'DOWN', '.': 'DOWN', 'LEFT': 'LEFT', ',': 'LEFT',
        'RIGHT': 'RIGHT', '/': 'RIGHT', 'ESC': 'BACK', '`': 'BACK', 'BS': 'BACK',
        'ENTER': 'OK', ' ': 'OK', 'PGUP': 'PGUP', 'PGDN': 'PGDN', 'TAB': 'TAB'}


def nav(k):
    """Menu-style key mapping: plain ; . , / work as arrows, ` / BS as back."""
    return _NAV.get(k, k)


def unload(*names):
    """Really forget modules so their RAM can be reused. MicroPython also keeps a submodule as an
    attribute of its package, so dropping it from sys.modules alone frees nothing."""
    import sys
    for n in names:
        if sys.modules.pop(n, None) is not None:
            pkg, _, attr = n.rpartition('.')
            p = sys.modules.get(pkg)
            if p is not None:
                try:
                    delattr(p, attr)
                except (AttributeError, TypeError):
                    pass
    gc.collect()


def ease(cur, target, k=0.35):
    d = target - cur
    if -0.5 < d < 0.5:
        return target
    return cur + d * k


class Screen:
    title = ''
    animated = False          # redraw every frame?

    def __init__(self, os):
        self.os = os

    def enter(self):
        pass

    def resume(self):
        pass

    def leave(self):
        pass

    def key(self, k):
        pass

    def tick(self, now):
        return self.animated

    def draw(self):
        pass

    def help(self):
        return None


# ------------------------------------------------------------------ chrome
def status_bar(title, os=None, sub=None):
    gfx.rect(0, 0, W, 13, T.bg2)
    gfx.hline(0, 13, W, gfx.mix(T.acc, T.bg, 0.6))
    # right side first: battery, clock, level + xp bar
    rx = W - 3
    bat = os.batt if os else None
    if bat is not None:
        rx -= 16
        gfx.rect(rx, 3, 14, 8, T.dim, False)
        gfx.rect(rx + 14, 5, 2, 4, T.dim)
        c = T.good if bat > 40 else (T.warn if bat > 15 else T.bad)
        gfx.rect(rx + 2, 5, max(1, 10 * bat // 100), 4, c)
        rx -= 4
    if os and os.clock_ok:
        tm = time.localtime(time.time() + prof.d.get('tz', 0) * 3600)
        s = '%02d:%02d' % (tm[3], tm[4])
        gfx.textr(s, rx, 2, T.dim, SMALL)
        rx -= len(s) * 6 + 5
    lv, into, need = prof.level_info()
    gfx.bar(rx - 26, 5, 26, 4, into / need, T.acc, T.bg3, 2)
    rx -= 30
    lvs = 'Lv%d' % lv
    gfx.textr(lvs, rx, 2, T.acc, SMALL)
    rx -= len(lvs) * 6 + 6
    # left side: logo dot + title (+ optional subtitle), clipped to what's left
    gfx.circle(7, 6, 3, T.acc)
    gfx.circle(7, 6, 1, T.bg2)
    room = (rx - 14) // 6
    if len(title) > room:
        title = title[:max(1, room - 1)] + '~'
    x = gfx.text(title, 14, 2, T.fg, SMALL)
    if sub and (rx - x - 6) // 6 >= 3:
        gfx.text(sub[:(rx - x - 6) // 6], x + 6, 2, T.dim, SMALL)


def hint_bar(text):
    gfx.rect(0, H - 11, W, 11, T.bg2)
    gfx.text(text, 3, H - 10, T.dim, SMALL)


def keycap(label, x, y, color=None):
    w = len(label) * 4 + 5
    gfx.rrect(x, y, w, 9, 2, T.bg3)
    gfx.text(label, x + 3, y + 2, color or T.fg, TINY)
    return x + w + 2


def panel(x, y, w, h, title=None, c=None):
    gfx.rrect(x, y, w, h, 5, T.bg2)
    gfx.rrect(x, y, w, h, 5, c or gfx.mix(T.acc, T.bg2, 0.55), False)
    if title:
        tw = gfx.tw(title, SMALL) + 8
        gfx.rect(x + 8, y - 1, tw, 3, T.bg2)
        gfx.text(title, x + 12, y - 4, c or T.acc, SMALL)


# ------------------------------------------------------------------- widgets
class Menu:
    """Vertical list with an animated selection highlight."""
    def __init__(self, items, x, y, w, row=14, visible=None):
        self.items = items          # list of dicts: label, sub, icon, locked, badge...
        self.x, self.y, self.w, self.row = x, y, w, row
        self.sel = 0
        self.top = 0
        self.visible = visible or len(items)
        self.hy = 0.0

    def key(self, k):
        n = nav(k)
        if not self.items:
            return None
        if n == 'UP':
            self.sel = (self.sel - 1) % len(self.items)
            sfx.play('move')
        elif n == 'DOWN':
            self.sel = (self.sel + 1) % len(self.items)
            sfx.play('move')
        elif n == 'OK':
            return 'OK'
        else:
            return None
        if self.sel < self.top:
            self.top = self.sel
        if self.sel >= self.top + self.visible:
            self.top = self.sel - self.visible + 1
        return 'MOVE'

    def animating(self):
        return abs(self.hy - (self.sel - self.top) * self.row) > 0.5

    def draw(self, draw_item=None):
        target = (self.sel - self.top) * self.row
        self.hy = ease(self.hy, target, 0.45)
        hy = int(self.y + self.hy)
        gfx.rrect(self.x, hy, self.w, self.row - 1, 4, gfx.mix(T.acc, T.bg, 0.78))
        gfx.rect(self.x, hy + 2, 2, self.row - 5, T.acc)
        for i in range(self.top, min(len(self.items), self.top + self.visible)):
            it = self.items[i]
            yy = self.y + (i - self.top) * self.row
            on = i == self.sel
            if draw_item:
                draw_item(it, self.x, yy, self.w, on)
                continue
            col = T.fg if on else T.dim
            if it.get('locked'):
                col = gfx.mix(T.dim, T.bg, 0.4)
            tx = self.x + 6
            if it.get('icon'):
                gfx.icon(it['icon'], tx, yy + (self.row - 12) // 2, T.acc if on else T.dim)
                tx += 16
            gfx.text(it['label'], tx, yy + (self.row - 10) // 2, col, SMALL)
            if it.get('right'):
                gfx.textr(it['right'], self.x + self.w - 5, yy + (self.row - 10) // 2,
                          it.get('rc', T.dim), SMALL)
        if len(self.items) > self.visible:
            sh = self.visible * self.row
            th = max(6, sh * self.visible // len(self.items))
            ty = self.y + (sh - th) * self.top // max(1, len(self.items) - self.visible)
            gfx.rect(self.x + self.w + 2, self.y, 2, sh, T.bg2)
            gfx.rect(self.x + self.w + 2, ty, 2, th, T.dim)


class LineInput:
    """Single-line text editor with cursor + horizontal scroll."""
    def __init__(self, text='', maxlen=200):
        self.text = text
        self.cur = len(text)
        self.maxlen = maxlen
        self.off = 0
        self.secret = False

    def set(self, s):
        self.text = s
        self.cur = len(s)

    def key(self, k):
        t, c = self.text, self.cur
        if len(k) == 1:
            if len(t) < self.maxlen:
                self.text = t[:c] + k + t[c:]
                self.cur += 1
        elif k == 'BS':
            if c > 0:
                self.text = t[:c - 1] + t[c:]
                self.cur -= 1
        elif k == 'DEL':
            self.text = t[:c] + t[c + 1:]
        elif k == 'LEFT':
            self.cur = max(0, c - 1)
        elif k == 'RIGHT':
            self.cur = min(len(t), c + 1)
        elif k in ('HOME', 'C-a'):
            self.cur = 0
        elif k in ('END', 'C-e'):
            self.cur = len(t)
        elif k == 'C-u':
            self.text = t[c:]
            self.cur = 0
        elif k == 'C-k':
            self.text = t[:c]
        elif k == 'C-w':
            i = c
            while i > 0 and t[i - 1] == ' ':
                i -= 1
            while i > 0 and t[i - 1] not in ' .([{,=':
                i -= 1
            self.text = t[:i] + t[c:]
            self.cur = i
        else:
            return False
        return True

    def draw(self, x, y, w, color, cursor=True, segs=None, font=SMALL):
        cols = max(1, w // font.w)
        if self.cur < self.off:
            self.off = self.cur
        if self.cur > self.off + cols - 1:
            self.off = self.cur - cols + 1
        vis = self.text[self.off:self.off + cols]
        if self.secret:
            vis = '*' * len(vis)
        if segs is not None:
            px = x
            pos = 0
            for s, c in segs:
                a, b = pos, pos + len(s)
                pos = b
                lo, hi = max(a, self.off), min(b, self.off + cols)
                if lo < hi:
                    gfx.text(s[lo - a:hi - a], x + (lo - self.off) * font.w, y, c, font)
        else:
            gfx.text(vis, x, y, color, font)
        if cursor and (time.ticks_ms() // 450) % 2 == 0:
            cx = x + (self.cur - self.off) * font.w
            gfx.rect(cx, y - 1, 2, font.h + 1, T.acc)


# ------------------------------------------------------------------ dialogs
class Dialog(Screen):
    """Base for modal dialogs drawn over the screen underneath."""
    animated = True

    def __init__(self, os):
        super().__init__(os)
        self.under = os.top()
        self.t0 = time.ticks_ms()

    def backdrop(self):
        if self.under:
            self.under.draw()
        gfx.dim(0, 0, W, H, 3)

    def pop_in(self):
        p = min(1.0, time.ticks_diff(time.ticks_ms(), self.t0) / 160)
        return 1 - (1 - p) ** 3


class Message(Dialog):
    def __init__(self, os, title, body, icon='chip', color=None, on_close=None, buttons='OK'):
        super().__init__(os)
        self.title, self.icon, self.color = title, icon, color or T.acc
        self.lines = gfx.wrap(body, 196, SMALL)
        self.scroll = 0
        self.on_close = on_close
        self.buttons = buttons

    def key(self, k):
        n = nav(k)
        if n in ('OK', 'BACK'):
            sfx.play('select' if n == 'OK' else 'back')
            self.os.pop()
            if self.on_close:
                self.on_close()
        elif n == 'DOWN' and self.scroll < len(self.lines) - 7:
            self.scroll += 1
        elif n == 'UP' and self.scroll > 0:
            self.scroll -= 1

    def draw(self):
        self.backdrop()
        p = self.pop_in()
        nl = min(7, len(self.lines))
        bh = 34 + nl * 10
        bw = 216
        y = (H - bh) // 2 + int((1 - p) * 20)
        x = (W - bw) // 2
        gfx.rrect(x + 2, y + 3, bw, bh, 7, T.black)
        gfx.rrect(x, y, bw, bh, 7, T.bg2)
        gfx.rrect(x, y, bw, bh, 7, self.color, False)
        gfx.icon(self.icon, x + 8, y + 6, self.color)
        gfx.text(self.title, x + 24, y + 6, self.color, BOLD)
        for i in range(nl):
            ln = self.lines[self.scroll + i] if self.scroll + i < len(self.lines) else ''
            gfx.text(ln, x + 10, y + 23 + i * 10, T.fg, SMALL)
        if len(self.lines) > 7:
            gfx.textr('%d/%d' % (self.scroll + 7, len(self.lines)), x + bw - 6, y + bh - 9, T.dim, TINY)
        keycap(self.buttons, x + bw // 2 - 8, y + bh - 11, self.color)


class Confirm(Dialog):
    def __init__(self, os, title, body, on_yes, yes='Yes', no='No'):
        super().__init__(os)
        self.title, self.on_yes = title, on_yes
        self.lines = gfx.wrap(body, 190, SMALL)[:4]
        self.sel = 1
        self.opts = (yes, no)

    def key(self, k):
        n = nav(k)
        if n in ('LEFT', 'RIGHT', 'UP', 'DOWN', 'TAB'):
            self.sel ^= 1
            sfx.play('move')
        elif n == 'BACK':
            self.os.pop()
        elif n == 'OK' or k in ('y', 'n'):
            yes = (k == 'y') or (n == 'OK' and self.sel == 0)
            self.os.pop()
            if yes:
                sfx.play('select')
                self.on_yes()

    def draw(self):
        self.backdrop()
        p = self.pop_in()
        bh = 52 + len(self.lines) * 10
        x, y = 22, (H - bh) // 2 + int((1 - p) * 20)
        gfx.rrect(x, y, 196, bh, 7, T.bg2)
        gfx.rrect(x, y, 196, bh, 7, T.warn, False)
        gfx.text(self.title, x + 10, y + 6, T.warn, BOLD)
        for i, ln in enumerate(self.lines):
            gfx.text(ln, x + 10, y + 23 + i * 10, T.fg, SMALL)
        by = y + bh - 20
        for i, o in enumerate(self.opts):
            bx = x + 30 + i * 80
            on = i == self.sel
            gfx.rrect(bx, by, 56, 14, 4, (T.warn if i == 0 else T.acc) if on else T.bg3)
            gfx.textc(o, bx + 28, by + 2, T.bg if on else T.fg, SMALL)


class Prompt(Dialog):
    """Ask for a line of text."""
    typing = True
    def __init__(self, os, title, on_done, text='', secret=False, maxlen=40, sub=None):
        super().__init__(os)
        self.title, self.on_done, self.sub = title, on_done, sub
        self.inp = LineInput(text, maxlen)
        self.inp.secret = secret
        self.can_show = secret

    def key(self, k):
        if k == 'ENTER':
            self.os.pop()
            sfx.play('select')
            self.on_done(self.inp.text)
        elif k == 'ESC':
            self.os.pop()
            sfx.play('back')
        elif k == 'TAB' and self.can_show:
            self.inp.secret = not self.inp.secret
        else:
            self.inp.key(k)

    def draw(self):
        self.backdrop()
        p = self.pop_in()
        x, y = 14, 34 + int((1 - p) * 20)
        gfx.rrect(x, y, 212, 64, 7, T.bg2)
        gfx.rrect(x, y, 212, 64, 7, T.acc, False)
        gfx.text(self.title, x + 10, y + 6, T.acc, BOLD)
        if self.sub:
            gfx.text(self.sub, x + 10, y + 20, T.dim, SMALL)
        gfx.rrect(x + 8, y + 33, 196, 15, 3, T.bg)
        self.inp.draw(x + 12, y + 36, 188, T.fg)
        bx = keycap('ENTER', x + 10, y + 52, T.good)
        bx = keycap('ESC', bx + 2, y + 52, T.dim)
        if self.can_show:
            keycap('TAB show', bx + 2, y + 52, T.dim)


class Bubble(Dialog):
    """Byte pops up and says something (used for OPT help)."""
    def __init__(self, os, text, mood='happy'):
        super().__init__(os)
        self.lines = gfx.wrap(text, 150, SMALL)
        self.page = 0
        self.mood = mood
        os.byte.react(mood, time.ticks_ms(), 60000)
        self.chars = 0

    def key(self, k):
        n = nav(k)
        total = sum(len(l) for l in self.lines[self.page * 8:self.page * 8 + 8])
        if self.chars < total:
            self.chars = 9999
            return
        if n in ('OK', 'DOWN', 'RIGHT') and (self.page + 1) * 8 < len(self.lines):
            self.page += 1
            self.chars = 0
            sfx.play('move')
        elif n in ('OK', 'BACK'):
            self.os.byte.react('happy', time.ticks_ms(), 1)
            self.os.byte.talking = False
            self.os.pop()

    def draw(self):
        if self.under:
            self.under.draw()
        gfx.dim(0, 0, W, H, 2)
        p = self.pop_in()
        b = self.os.byte
        b.draw(int(W + 40 - p * 76), 92, 0.85)
        lines = self.lines[self.page * 8:self.page * 8 + 8]
        bh = 14 + len(lines) * 10
        x, y = 6, max(4, 84 - bh // 2)
        gfx.rrect(x + 2, y + 3, 162, bh, 6, T.black)
        gfx.rrect(x, y, 162, bh, 6, T.fg)
        ty = min(y + bh - 12, 86)
        for i in range(6):
            gfx.vline(x + 162 + i, ty + i // 2, 8 - i, T.fg)
        n = self.chars
        self.chars += 3
        b.talking = n < sum(len(l) for l in lines)
        for i, ln in enumerate(lines):
            gfx.text(ln[:max(0, n)], x + 6, y + 6 + i * 10, T.bg, SMALL)
            n -= len(ln)
        if (self.page + 1) * 8 < len(self.lines):
            gfx.textr('more >', x + 156, y + bh - 9, T.dim, TINY)


class LevelUp(Screen):
    animated = True

    def __init__(self, os, lv):
        super().__init__(os)
        self.lv = lv
        self.t0 = time.ticks_ms()
        self.parts = []
        for i in range(46):
            a = random.random() * 6.283
            v = 1.5 + random.random() * 3.5
            self.parts.append([120.0, 60.0, math.cos(a) * v, math.sin(a) * v - 1,
                               random.choice((T.acc, T.acc2, T.warn, T.good))])
        from pyos.theme import THEMES, ORDER
        self.unlock = [n for n in ORDER if THEMES[n][0] == lv]
        sfx.play('level')
        os.byte.react('wow', self.t0, 4000)

    def key(self, k):
        if time.ticks_diff(time.ticks_ms(), self.t0) > 700:
            self.os.pop()

    def draw(self):
        t = time.ticks_diff(time.ticks_ms(), self.t0)
        gfx.fill(T.bg)
        # rays
        for i in range(12):
            a = i * 0.5236 + t / 1500
            gfx.line(120, 60, 120 + int(math.cos(a) * 200), 60 + int(math.sin(a) * 200), T.bg2)
        for p in self.parts:
            p[0] += p[2]; p[1] += p[3]; p[3] += 0.12; p[2] *= 0.985
            if 0 <= p[0] < W and 0 <= p[1] < H:
                gfx.rect(int(p[0]), int(p[1]), 2, 2, p[4])
        s = 'LEVEL UP!'
        bounce = int(abs(math.sin(t / 160)) * 4) if t < 1200 else 0
        gfx.textc(s, 122, 18 - bounce + 2, T.black, BIG, 2)
        gfx.textc(s, 120, 18 - bounce, T.acc, BIG, 2)
        gfx.textc(str(self.lv), 120, 54, T.warn, BIG, 2)
        gfx.textc(prof.rank(self.lv), 120, 90, T.fg, BOLD)
        if self.unlock:
            gfx.textc('New theme: ' + self.unlock[0], 120, 106, T.good, SMALL)
        elif self.lv == 10:
            gfx.textc('Byte unlocked: cool shades', 120, 106, T.good, SMALL)
        if t > 700:
            gfx.textc('press any key', 120, 122, T.dim, TINY)


# --------------------------------------------------------------- main loop
class OS:
    def __init__(self):
        p = prof.d
        self.disp = hal.Display(p.get('flip'), p.get('bgr'))
        self.board = hal.Board()
        self.kb = hal.Keyboard(self.board.i2c)
        self.snd = hal.Sound(self.board.i2c)
        sfx.init(self.snd)
        sfx.on = p.get('sound', True)
        sfx.vol = p.get('vol', 60)
        self.breaker = hal.Breaker(self.kb, self.board)
        from pyos.buddy import Byte
        self.byte = Byte()
        self.stack = []
        self.toasts = []          # [title, sub, icon, color, t0]
        self.floats = []          # [text, x, y, color, t0]
        self.dirty = True
        self.batt = None
        self.batt_t = -99999
        self.clock_ok = time.localtime()[0] >= 2025
        self.last_key = time.ticks_ms()
        self.dimmed = False
        self.t_start = time.ticks_ms()
        self.btn_was = False
        self.fx = True
        self.pending_levels = []
        from pyos.ext import Ext
        self.ext = Ext(self)          # the CYD second screen, if one is wired up

    ntp_pending = False
    history = ()
    console_seen = False
    _engine = None

    @property
    def engine(self):
        """The Python runner. Created on first use so it doesn't cost RAM at boot."""
        if self._engine is None:
            from pyos.engine import Engine
            self._engine = Engine(self)
        return self._engine

    @engine.setter
    def engine(self, e):
        self._engine = e

    def _ntp(self):
        try:
            w = hal.wifi()
            if w.isconnected():
                import ntptime
                ntptime.settime()
                self.ntp_pending = False
                self.clock_ok = True
        except Exception:
            pass

    # stack management
    def top(self):
        return self.stack[-1] if self.stack else None

    def push(self, scr, fx=True):
        if self.stack:
            self.stack[-1].leave()
        self.stack.append(scr)
        scr.enter()
        self.dirty = True
        self.fx = fx and not isinstance(scr, Dialog)

    def pop(self, fx=True):
        if len(self.stack) > 1:
            s = self.stack.pop()
            s.leave()
            self.stack[-1].resume()
            self.fx = fx and not isinstance(s, Dialog)
        self.dirty = True
        gc.collect()

    def replace(self, scr):
        if self.stack:
            self.stack.pop().leave()
        self.stack.append(scr)
        scr.enter()
        self.dirty = True
        self.fx = True

    def home(self):
        while len(self.stack) > 1:
            self.stack.pop().leave()
        self.stack[0].resume()
        self.dirty = True
        self.fx = True
        gc.collect()

    # overlays
    def toast(self, title, sub='', icon='star', color=None):
        self.toasts.append([title, sub, icon, color or T.acc, None])
        self.dirty = True

    def float(self, text, color=None, x=200, y=110):
        self.floats.append([text, x, y, color or T.good, time.ticks_ms()])

    def say(self, text, mood='happy'):
        self.push(Bubble(self, text, mood))

    def _events(self):
        while prof.events:
            e = prof.events.pop(0)
            if e[0] == 'xp':
                self.float('+%d XP' % e[1], T.warn)
            elif e[0] == 'level':
                prof.save()
                if getattr(self.top(), 'typing', False):
                    # don't steal keystrokes mid-typing: celebrate when they leave
                    self.pending_levels.append(e[1])
                    self.toast('LEVEL UP!  Lv%d' % e[1], prof.rank(e[1]), 'trophy', T.good)
                    sfx.play('level')
                else:
                    self.push(LevelUp(self, e[1]), fx=False)
            elif e[0] == 'badge':
                b = prof.BADGES[e[1]]
                self.toast('Badge: ' + b[0], b[1], b[2], T.warn)
                sfx.play('badge')
                prof.save()

    def _draw_overlays(self, now):
        busy = False
        if self.toasts:
            tst = self.toasts[0]
            if tst[4] is None:
                tst[4] = now
            dt = time.ticks_diff(now, tst[4])
            if dt > 2300:
                self.toasts.pop(0)
            else:
                k = min(1.0, dt / 200, (2300 - dt) / 200)
                y = int(-30 + k * 33)
                x = 12
                gfx.rrect(x + 2, y + 2, 216, 27, 6, T.black)
                gfx.rrect(x, y, 216, 27, 6, T.bg3)
                gfx.rrect(x, y, 216, 27, 6, tst[3], False)
                gfx.icon(tst[2], x + 6, y + 7, tst[3])
                gfx.text(tst[0][:30], x + 24, y + 3, tst[3], SMALL)
                gfx.text(tst[1][:31], x + 24, y + 14, T.fg, SMALL)
            busy = True
        for f in self.floats[:]:
            dt = time.ticks_diff(now, f[4])
            if dt > 1100:
                self.floats.remove(f)
                continue
            y = f[2] - dt // 40
            gfx.rrect(f[1] - 4, y - 2, len(f[0]) * 7 + 8, 16, 4, T.black)
            gfx.text(f[0], f[1], y, f[3], BOLD)
            busy = True
        return busy

    def reveal(self):
        """Wipe the new frame on screen top-to-bottom with a glowing edge."""
        d = self.disp
        step = 15
        for y in range(0, H, step):
            d.show_rows(gfx.buf, y, min(H, y + step))
            hal.sleep_ms(4)

    def frame(self, now):
        scr = self.top()
        scr.draw()
        busy = self._draw_overlays(now)
        if self.fx:
            self.fx = False
            self.reveal()
        else:
            self.disp.show(gfx.buf)
        return busy

    def handle_key(self, k):
        self.last_key = time.ticks_ms()
        if self.dimmed:
            self.dimmed = False
            self.disp.backlight(prof.get('bright', 70))
            return
        scr = self.top()
        if k == 'OPT' and not isinstance(scr, Bubble):
            h = scr.help() if scr else None
            self.say(h or "Press OPT on any screen and I'll explain it. "
                     "Fn + ; . , / are arrows, Fn + ` is ESC.", 'happy')
            return
        scr.key(k)
        self.dirty = True

    def run(self):
        self.disp.backlight(prof.get('bright', 70))
        frame_ms = 33
        while True:
            now = time.ticks_ms()
            try:
                for k in self.kb.poll():
                    self.handle_key(k)
                b = self.board.button()
                if b and not self.btn_was:
                    self.last_key = now
                    self.home()
                self.btn_was = b
                self._events()
                scr = self.top()
                if self.pending_levels and not getattr(scr, 'typing', False) and not isinstance(scr, Dialog):
                    self.push(LevelUp(self, self.pending_levels.pop()), fx=False)
                    self.pending_levels = []
                    scr = self.top()
                self.byte.tick(now)
                if scr.tick(now) or self.toasts or self.floats:
                    self.dirty = True
                drew = self.dirty
                if self.dirty:
                    self.dirty = False
                    if self.frame(now):
                        self.dirty = True
                self.ext.tick(now, drew)
                if time.ticks_diff(now, self.batt_t) > 20000:
                    self.batt_t = now
                    self.batt = self.board.battery()
                    self.clock_ok = time.localtime()[0] >= 2025
                    prof.stat('time', 20)
                    if self.ntp_pending:
                        self._ntp()
                idle = time.ticks_diff(now, self.last_key)
                if idle > 90000 and not self.dimmed:
                    self.dimmed = True
                    self.disp.backlight(8)
            except MemoryError as e:
                gc.collect()
                from pyos import log
                log.err(e, 'main loop (memory)')
                self.toast('Low memory', 'Freed some RAM', 'chip', T.bad)
            except Exception as e:     # never die silently: log it, tell the user, keep going
                from pyos import log
                log.err(e, 'main loop')
                self.toast('Oops: ' + type(e).__name__, str(e)[:30], 'bug', T.bad)
                self.dirty = True
            el = time.ticks_diff(time.ticks_ms(), now)
            if el < frame_ms:
                hal.sleep_ms(frame_ms - el)
