# SnakeByte OS - the Python console (REPL) screen.
import time
from pyos import gfx, sfx, prof, ui
from pyos.engine import tokenize, needs_more, describe, BUILTINS, KW, _idc
from pyos.buddy import ERRORS, pick, OOPS
from pyos.theme import T
from pyos.gfx import W, H, SMALL, TINY

COLS = 39
LH = 10
MAXLINES = 160


class Mission:
    """A challenge attached to the console. test(ctx) -> bool."""
    def __init__(self, task, test, hint, on_done, title='Mission', solution=None):
        self.task, self.test, self.hint, self.on_done, self.title = task, test, hint, on_done, title
        self.solution = solution
        self.hints_used = 0
        self.done = False


class Console(ui.Screen):
    title = 'Console'
    typing = True

    def __init__(self, os, mission=None, prefill=''):
        super().__init__(os)
        self.eng = os.engine
        self.lines = []            # (kind, text)
        self.partial = ''
        self.inp = ui.LineInput(prefill, 300)
        self.hist = os.history
        self.hpos = None
        self.block = None
        self.scroll = 0
        self.cands = None
        self.mission = mission
        self.done_at = 0
        self.last_draw = 0
        self.session_xp = 0
        self.running = False
        if mission:
            self.add('sys', 'Type Python below. OPT=hint ESC=leave')
        elif not os.console_seen:
            os.console_seen = True
            self.add('sys', 'SnakeByte Python %s' % self._ver())
            self.add('sys', 'Type help() for the cheat sheet.')

    def _ver(self):
        import sys
        v = sys.implementation.version
        return '(MicroPython %d.%d)' % (v[0], v[1])

    # ------------------------------------------------------------ scrollback
    def add(self, kind, text):
        if kind == 'in':
            first = True
            while True:
                self.lines.append(('in' if first else 'inw', text[:COLS]))
                text = text[COLS:]
                first = False
                if not text:
                    break
        else:
            for ln in text.split('\n'):
                for piece in gfx.wrap(ln, COLS * 6, SMALL) if ln else ['']:
                    self.lines.append((kind, piece))
        if len(self.lines) > MAXLINES:
            del self.lines[:len(self.lines) - MAXLINES]
        self.scroll = 0

    def sink(self, s):
        """Receives live program output while code runs."""
        s = self.partial + s
        parts = s.split('\n')
        self.partial = parts.pop()
        for p in parts:
            self.add('out', p.replace('\r', ''))
        now = time.ticks_ms()
        if time.ticks_diff(now, self.last_draw) > 80:
            self.last_draw = now
            self.draw()
            self.os.disp.show(gfx.buf)

    def clear(self):
        self.lines = []
        self.partial = ''

    # ------------------------------------------------------------- running
    def execute(self, src):
        eng = self.eng
        eng.sink = self.sink
        eng.clear_cb = self.clear
        self.running = True
        self.os.byte.react('think', time.ticks_ms(), 100000)
        val, err, expr, pend = eng.run(src)
        self.running = False
        if self.partial:
            self.add('out', self.partial)
            self.partial = ''
        if err is None and expr and val is not None:
            try:
                r = repr(val)
            except Exception:
                r = '<object>'
            self.add('res', r)
        # feedback + stats (sounds, badges) and the mission check are each guarded,
        # so a failure in one (e.g. low memory for a sound) can never block the other
        try:
            if err is None:
                self.os.byte.react('happy', time.ticks_ms(), 1500)
            else:
                self.report(err, src)
            self._stats(src, err)
        except Exception as e:
            from pyos import log
            log.err(e, 'console feedback')
        if self.mission and not self.mission.done:
            try:
                self._check(src, val, err)
            except Exception as e:
                from pyos import log
                log.err(e, 'mission check')
        for k in pend:
            self.key(k)

    def report(self, err, src):
        name, msg, line = describe(err, src)
        if name == 'KeyboardInterrupt':
            self.add('warn', 'Stopped. (KeyboardInterrupt)')
            prof.badge('brake')
            sfx.play('back')
            return
        where = ' (line %d)' % line if line and '\n' in src else ''
        self.add('err', name + where + ': ' + msg if msg else name + where)
        tip = ERRORS.get(name)
        if tip:
            self.add('tip', 'Byte: ' + tip)
        self.os.byte.react('error', time.ticks_ms(), 2000)
        sfx.play('error')

    def _stats(self, src, err):
        n = prof.stat('cmds')
        if n >= 50:
            prof.badge('cmds_50')
        if n >= 500:
            prof.badge('cmds_500')
        if err is not None and type(err).__name__ != 'KeyboardInterrupt':
            e = prof.stat('errs')
            prof.badge('first_error')
            if e >= 25:
                prof.badge('errs_25')
            return
        if err is None:
            if 'print(' in src:
                prof.badge('first_print')
            if 'for ' in src or 'while ' in src:
                prof.badge('loop')
            if 'def ' in src:
                prof.badge('func')
            if 'class ' in src:
                prof.badge('klass')
            if self.session_xp < 30 and not self.mission:
                self.session_xp += 1
                prof.d['xp'] += 1
            tm = time.localtime()
            if self.os.clock_ok and tm[3] < 4:
                prof.badge('night')

    def _check(self, src, val, err):
        m = self.mission
        out = '\n'.join(t for k, t in self.lines[-40:] if k == 'out')
        ctx = {'ns': self.eng.ns, 'src': src, 'res': val, 'err': type(err).__name__ if err else None,
               'out': self._run_out(), 'allout': out}
        try:
            ok = m.test(ctx)
        except Exception as e:
            print('check error', e)
            ok = False
        if ok:
            m.done = True
            self.add('ok', '*** MISSION COMPLETE ***')
            self.add('tip', 'Byte: ' + pick(('Nailed it!', 'Boom! Exactly right.', 'Clean code!',
                                             'You are on fire!', 'Flawless.')))
            self.os.byte.react('wow', time.ticks_ms(), 3000)
            sfx.play('success')
            self.done_at = time.ticks_ms()

    def _run_out(self):
        # output lines produced by the latest command
        res = []
        for k, t in reversed(self.lines):
            if k in ('in', 'inw'):
                break
            if k in ('out', 'res'):
                res.append(t)
        res.reverse()
        return '\n'.join(res)

    # --------------------------------------------------------------- input
    def prompt(self):
        return '... ' if self.block is not None else '>>> '

    def submit(self):
        line = self.inp.text
        if self.recalled and self.block is None and line == self.recalled.split('\n')[0] + ' ...':
            src = self.recalled
            self.recalled = None
            for i, ln in enumerate(src.split('\n')):
                self.add('in', ('>>> ' if i == 0 else '... ') + ln)
            self.inp.set('')
            self.hpos = None
            self._remember(src)
            self.execute(src + '\n')
            return
        self.recalled = None
        self.add('in', self.prompt() + line)
        self.inp.set('')
        self.hpos = None
        self.cands = None
        if self.block is not None:
            self.block.append(line)
            src = '\n'.join(self.block)
            if line.strip() == '' and not needs_more(src.rstrip() + '\n'):
                self.block = None
                self._remember(src.rstrip())
                self.execute(src.rstrip() + '\n')
            else:
                self._autoindent(line)
            return
        if not line.strip():
            return
        if needs_more(line):
            self.block = [line]
            self._autoindent(line)
            return
        self._remember(line)
        self.execute(line)

    def _remember(self, src):
        if not self.hist or self.hist[-1] != src:
            self.hist.append(src)
            if len(self.hist) > 40:
                self.hist.pop(0)

    def _autoindent(self, line):
        ind = len(line) - len(line.lstrip(' '))
        if line.rstrip().endswith(':'):
            ind += 4
        self.inp.set(' ' * ind)

    def complete(self):
        t = self.inp.text[:self.inp.cur]
        if not t.strip():
            self.inp.key(' '); self.inp.key(' '); self.inp.key(' '); self.inp.key(' ')
            return
        i = len(t)
        while i > 0 and (_idc(t[i - 1]) or t[i - 1] == '.'):
            i -= 1
        word = t[i:]
        if '.' in word:
            base, _, part = word.rpartition('.')
            prev = t[i - 1] if i > 0 else ''
            if not base and prev in '"\'':
                names = dir('')                     # 'text'.<TAB> -> string methods
            elif not base and prev == ']':
                names = dir([])
            elif not base and prev == '}':
                names = dir({})
            elif not base or not all(_idc(c) or c == '.' for c in base):
                return
            else:
                try:
                    obj = eval(base, self.eng.ns)   # plain dotted names only: no side effects
                    names = dir(obj)
                except Exception:
                    return
        else:
            part = word
            names = list(self.eng.ns) + list(BUILTINS) + list(KW)
        c = sorted(set(n for n in names if n.startswith(part) and not n.startswith('_')))
        if not c:
            sfx.play('tick')
            return
        pre = c[0]
        for s in c[1:]:
            while not s.startswith(pre):
                pre = pre[:-1]
        if len(c) == 1:
            pre = c[0]
            self.cands = None
        else:
            self.cands = c
        add = pre[len(part):]
        for ch in add:
            self.inp.key(ch)
        if add or len(c) == 1:
            if prof.stat('tabs') >= 10:
                prof.badge('tab10')

    def key(self, k):
        if self.mission and self.mission.done:
            if k in ('ENTER', 'ESC'):
                self._finish()
            return
        if k == 'ENTER':
            self.submit()
            sfx.play('type')
        elif k == 'TAB':
            self.complete()
        elif k == 'ESC':
            if self.block is not None:
                self.block = None
                self.add('warn', '(block cancelled)')
                self.inp.set('')
            elif self.inp.text:
                self.inp.set('')
            else:
                sfx.play('back')
                self.os.pop()
        elif k == 'C-c':
            self.add('in', self.prompt() + self.inp.text + '^C')
            self.inp.set('')
            self.block = None
        elif k == 'C-l':
            self.clear()
        elif k == 'UP' and self.block is None:
            if self.hist:
                self.hpos = len(self.hist) - 1 if self.hpos is None else max(0, self.hpos - 1)
                self._recall(self.hist[self.hpos])
        elif k == 'DOWN' and self.block is None:
            if self.hpos is not None:
                self.hpos += 1
                if self.hpos >= len(self.hist):
                    self.hpos = None
                    self.inp.set('')
                    self.recalled = None
                else:
                    self._recall(self.hist[self.hpos])
        elif k == 'PGUP':
            self.scroll = min(max(0, len(self.lines) - 4), self.scroll + 6)
        elif k == 'PGDN':
            self.scroll = max(0, self.scroll - 6)
        elif k == 'BS' and self.inp.cur > 0 and not self.inp.text[:self.inp.cur].strip():
            n = (self.inp.cur - 1) % 4 + 1
            for _ in range(n):
                self.inp.key('BS')
        else:
            if self.inp.key(k):
                self.cands = None
                self.scroll = 0

    recalled = None

    def _recall(self, src):
        if '\n' in src:
            # multi-line block: show a summary, ENTER re-runs the whole block
            self.recalled = src
            self.inp.set(src.split('\n')[0] + ' ...')
        else:
            self.recalled = None
            self.inp.set(src)

    def _finish(self):
        m = self.mission
        self.os.pop()
        m.on_done(m)

    _blink = -1

    def tick(self, now):
        if self.mission and self.mission.done and self.done_at and \
                time.ticks_diff(now, self.done_at) > 1600:
            self.done_at = 0
            self._finish()
            return True
        b = (now // 450) % 2            # only redraw when the cursor blinks
        if b != self._blink:
            self._blink = b
            return True
        return False

    def help(self):
        if self.mission:
            m = self.mission
            m.hints_used += 1
            s = 'Your mission: ' + m.task + '\n\nHint: ' + m.hint
            if m.hints_used >= 2 and m.solution:
                s += '\n\nStill stuck? One solution:\n' + m.solution
            return s
        return ("This is a real Python interpreter! Type code and press ENTER. "
                "Lines ending in ':' start a block; finish it with an empty line. "
                "Fn+; recalls history, Tab completes names, ESC stops a running program. "
                "Type help() for my cheat sheet.")

    # ---------------------------------------------------------------- draw
    def draw(self):
        gfx.fill(T.bg)
        m = self.mission
        sub = None
        if m:
            sub = 'MISSION' if not m.done else 'COMPLETE!'
        ui.status_bar('Console', self.os, sub)
        top = 15
        if m:
            lines = gfx.wrap(m.task, W - 26, SMALL)[:2]
            bh = 4 + 10 * len(lines)
            c = T.good if m.done else T.acc2
            gfx.rect(0, 14, W, bh, gfx.mix(c, T.bg, 0.82))
            gfx.rect(0, 14, 2, bh, c)
            gfx.icon('flag' if not m.done else 'check', 5, 14 + (bh - 12) // 2, c)
            for i, ln in enumerate(lines):
                gfx.text(ln, 20, 16 + i * 10, T.fg, SMALL)
            top = 15 + bh + 1
        rows = (H - top) // LH
        # compose visible lines: scrollback + live input
        cur_line = None
        if not self.running and not (m and m.done):
            cur_line = self.prompt() + self.inp.text
        show = self.lines
        extra = 1 if cur_line is not None else 0
        if self.cands:
            extra += 1
        end = len(show) - self.scroll
        start = max(0, end - (rows - extra))
        y = top
        for kind, txt in show[start:end]:
            self._line(kind, txt, y)
            y += LH
        if self.cands and cur_line is not None:
            s = '  '.join(self.cands[:8])
            gfx.rect(0, y, W, LH, T.bg2)
            gfx.text(s[:COLS + 1], 3, y, T.warn, SMALL)
            y += LH
        if cur_line is not None:
            pc = T.acc if self.block is None else T.dim
            gfx.text(self.prompt(), 2, y, pc, SMALL)
            self.inp.draw(26, y, W - 30, T.fg, True, tokenize(self.inp.text))
        if self.scroll:
            gfx.rrect(W - 46, top + 1, 44, 10, 3, T.bg3)
            gfx.text('scroll', W - 42, top + 3, T.warn, TINY)

    def _line(self, kind, txt, y):
        if kind == 'in':
            p = txt[:4]
            gfx.text(p, 2, y, T.dim, SMALL)
            x = 2 + 24
            for s, c in tokenize(txt[4:]):
                x = gfx.text(s, x, y, c, SMALL)
        elif kind == 'inw':
            x = 2
            for s, c in tokenize(txt):
                x = gfx.text(s, x, y, c, SMALL)
        else:
            col = {'out': T.fg, 'res': T.acc, 'err': T.bad, 'tip': T.warn, 'sys': T.dim,
                   'ok': T.good, 'warn': T.warn}.get(kind, T.fg)
            if kind == 'ok':
                gfx.rect(0, y, W, LH, gfx.mix(T.good, T.bg, 0.8))
            gfx.text(txt, 2, y, col, SMALL)
