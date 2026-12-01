# SnakeByte OS - the Python execution engine shared by the console, lessons and games.
import gc, sys, time, io
from pyos import gfx, sfx, prof
from pyos.theme import T
from pyos.gfx import W, H, SMALL

KW = frozenset(('False', 'None', 'True', 'and', 'as', 'assert', 'async', 'await', 'break',
                'class', 'continue', 'def', 'del', 'elif', 'else', 'except', 'finally', 'for',
                'from', 'global', 'if', 'import', 'in', 'is', 'lambda', 'nonlocal', 'not', 'or',
                'pass', 'raise', 'return', 'try', 'while', 'with', 'yield'))
BUILTINS = ('print', 'len', 'range', 'int', 'str', 'float', 'list', 'dict', 'set', 'tuple',
            'type', 'input', 'abs', 'min', 'max', 'sum', 'sorted', 'enumerate', 'zip', 'map',
            'filter', 'round', 'open', 'isinstance', 'hex', 'bin', 'oct', 'ord', 'chr', 'bool',
            'help', 'dir', 'id', 'repr', 'iter', 'next', 'any', 'all', 'divmod', 'pow',
            'reversed', 'hash', 'bytes', 'bytearray', 'callable', 'getattr', 'hasattr',
            'setattr', 'globals', 'locals', 'super', 'object', 'Exception', 'ValueError',
            'TypeError', 'KeyError', 'IndexError', 'clear', 'beep', 'sleep', 'ls', 'cat',
            'scan', 'wifi', 'joke', 'mem', 'xp', 'scr', 'rgb', 'import')
_BSET = frozenset(BUILTINS)


def _idc(c):
    return c.isalpha() or c.isdigit() or c == '_'


def tokenize(s):
    """Very small Python syntax highlighter -> [(text, colour), ...]."""
    segs = []
    i, n = 0, len(s)
    while i < n:
        c = s[i]
        if c == '#':
            segs.append((s[i:], T.com))
            break
        if c in '"\'':
            j = i + 1
            while j < n and s[j] != c:
                if s[j] == '\\':
                    j += 1
                j += 1
            j = min(n, j + 1)
            segs.append((s[i:j], T.st))
            i = j
            continue
        if c.isdigit():
            j = i
            while j < n and (_idc(s[j]) or s[j] == '.'):
                j += 1
            segs.append((s[i:j], T.num))
            i = j
            continue
        if _idc(c):
            j = i
            while j < n and _idc(s[j]):
                j += 1
            w = s[i:j]
            if j < n and s[j] in '"\'' and w in ('f', 'b', 'r', 'rb', 'br', 'fr', 'rf'):
                segs.append((w, T.st))
                i = j
                continue
            if w in KW:
                col = T.kw
            elif w in _BSET or (j < n and s[j] == '('):
                col = T.fn
            else:
                col = T.fg
            segs.append((w, col))
            i = j
            continue
        j = i
        while j < n and not (_idc(s[j]) or s[j] in '"\'#'):
            j += 1
        segs.append((s[i:j], T.acc2 if s[i:j].strip() else T.fg))
        i = j
    return segs


def needs_more(src):
    """Is this (possibly multi-line) source unfinished, like the real REPL thinks?"""
    depth = 0
    q = None
    i, n = 0, len(src)
    while i < n:
        c = src[i]
        if q:
            if src.startswith(q, i):
                i += len(q)
                q = None
                continue
            if c == '\\':
                i += 1
        elif c == '#':
            while i < n and src[i] != '\n':
                i += 1
            continue
        elif src.startswith('"""', i) or src.startswith("'''", i):
            q = src[i:i + 3]
            i += 3
            continue
        elif c in '"\'':
            q = c
        elif c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
        i += 1
    if (q and len(q) == 3) or depth > 0:
        return True
    last = src.rstrip().split('\n')[-1].split('#')[0].rstrip()
    return last.endswith(':') or last.endswith('\\')


# --------------------------------------------------------------- toolbox
HELP = """SnakeByte console cheat sheet
 Fn+; / Fn+.  history up/down
 Fn+[ / Fn+]  scroll output
 Tab          autocomplete names
 ESC          stop program / exit
 Ctrl+L       clear   Ctrl+C clear line
Toolbox:
 clear()  beep(hz,ms)  sleep(s)
 ls(path) cat(file)    mem()
 scan()   wifi(ssid,pw) joke()
 xp()     scr  (draw! scr.show())
Try: help(str) to explore an object."""

JOKES = ("Why do programmers prefer dark mode? Light attracts bugs.",
         "There are 10 kinds of people: those who know binary and those who don't.",
         "A SQL query walks into a bar, sees two tables and asks: may I JOIN you?",
         "I'd tell you a UDP joke, but you might not get it.",
         "Why was the function sad? It didn't get called.",
         "!false - it's funny because it's true.",
         "My password is 'incorrect', so when I forget it the computer reminds me.",
         "Knock knock. Race condition. Who's there?",
         "A hacker's favourite season? Phishing season. (Don't take the bait!)")


class Screen_:
    """`scr` - lets your code draw on the real display."""
    W, H = W, H

    def __init__(self, os):
        self._os = os

    def rgb(self, r, g, b):
        return gfx.rgb(r, g, b)

    def fill(self, c=0):
        gfx.fill(c)

    def pixel(self, x, y, c=0xFFFF):
        gfx.pixel(x, y, c)

    def line(self, x0, y0, x1, y1, c=0xFFFF):
        gfx.line(x0, y0, x1, y1, c)

    def rect(self, x, y, w, h, c=0xFFFF, fill=True):
        gfx.rect(x, y, w, h, c, fill)

    def circle(self, x, y, r, c=0xFFFF, fill=True):
        gfx.circle(x, y, r, c, fill)

    def text(self, s, x, y, c=0xFFFF, big=False):
        gfx.text(str(s), x, y, c, gfx.BIG if big else gfx.SMALL)

    def show(self, wait=True):
        """Push the drawing to the display and wait for a key (wait=False for animations)."""
        self._os.disp.show(gfx.buf)
        if wait:
            br = self._os.breaker
            br.disarm()              # we read the keyboard ourselves while waiting
            try:
                while True:
                    ks = self._os.kb.poll()
                    if 'ESC' in ks or 'C-c' in ks:
                        raise KeyboardInterrupt
                    if ks:
                        break
                    time.sleep_ms(20)
            finally:
                br.arm()


class Engine:
    def __init__(self, os):
        self.os = os
        self.sink = None              # callable(str) receiving program output
        self.ns = {}
        self.reset()

    def reset(self):
        os = self.os
        ns = self.ns
        ns.clear()
        ns['__name__'] = '__main__'
        ns['help'] = self._help
        ns['input'] = self._input
        ns['beep'] = sfx.beep
        ns['sleep'] = time.sleep
        ns['ls'] = self._ls
        ns['cat'] = self._cat
        ns['mem'] = self._mem
        ns['joke'] = self._joke
        ns['xp'] = self._xp
        ns['scan'] = self._scan
        ns['wifi'] = self._wifi
        ns['scr'] = Screen_(os)
        ns['rgb'] = gfx.rgb
        ns['clear'] = self._clear
        self.clear_cb = None

    # ---- toolbox implementations
    def emit(self, s):
        if self.sink:
            self.sink(s)

    def _clear(self):
        if self.clear_cb:
            self.clear_cb()

    def _help(self, obj=None):
        if obj is None:
            print(HELP)
        else:
            names = [n for n in dir(obj) if not n.startswith('_')]
            print(type(obj).__name__ if not isinstance(obj, type) else obj.__name__, 'has:')
            print(', '.join(names))

    def _ls(self, path=''):
        import os
        for n in sorted(os.listdir(path or '.')):
            print(n)

    def _cat(self, path):
        with open(path) as f:
            print(f.read())

    def _mem(self):
        gc.collect()
        print('free:', gc.mem_free(), 'bytes  used:', gc.mem_alloc())

    def _joke(self):
        import random
        print('Byte:', random.choice(JOKES))

    def _xp(self):
        lv, into, need = prof.level_info()
        print('Level', lv, '-', prof.rank(lv))
        print('XP', into, '/', need, ' total', prof.d['xp'])

    def _scan(self):
        from pyos import hal
        w = hal.wifi()
        res = w.scan()
        res.sort(key=lambda r: -r[3])
        for r in res[:12]:
            print('%4d dBm  ch%-2d %s' % (r[3], r[2], r[0].decode() or '<hidden>'))
        return len(res)

    def _wifi(self, ssid=None, pw=''):
        from pyos import hal
        w = hal.wifi()
        if ssid is None:
            print('connected' if w.isconnected() else 'not connected', w.ifconfig()[0])
            return w.isconnected()
        w.connect(ssid, pw)
        for _ in range(60):
            if w.isconnected():
                break
            time.sleep_ms(200)
        ok = w.isconnected()
        print('connected! IP', w.ifconfig()[0] if ok else 'failed to connect')
        if ok:
            prof.put('wifi', [ssid, pw])
            prof.put('wifiboot', True)         # start Wi-Fi first at every boot from now on
            prof.badge('wifi')
            prof.save()
            try:
                import ntptime
                ntptime.settime()
            except Exception:
                pass
        return ok

    def _input(self, prompt=''):
        """input() replacement: shows an entry bar at the bottom of the screen."""
        from pyos.ui import LineInput
        os = self.os
        prompt = str(prompt)
        print(prompt, end='')
        br = os.breaker
        br.disarm()
        cap = br.capture
        br.capture = None
        li = LineInput('', 120)
        result = None
        try:
            while result is None:
                for k in os.kb.poll():
                    if k == 'ENTER':
                        result = li.text
                        break
                    if k in ('ESC', 'C-c'):
                        raise KeyboardInterrupt
                    li.key(k)
                y = H - 26
                gfx.rect(0, y, W, 26, T.bg3)
                gfx.hline(0, y, W, T.acc)
                gfx.text(('input: ' + prompt)[:39], 3, y + 2, T.acc, SMALL)
                li.draw(3, y + 14, W - 6, T.fg)
                os.disp.show_rows(gfx.buf, y, H)
                time.sleep_ms(30)
        finally:
            br.capture = cap
            br.arm()
        print(result)            # echo what was typed into the program's output
        return result

    # ---- running code
    def run(self, src):
        """Execute source. Returns (value, error, is_expr). Output goes to self.sink."""
        br = self.os.breaker
        pend = []

        def cap(b):
            try:
                s = bytes(b).decode()
            except Exception:
                s = ''.join(chr(c) if c < 128 else '?' for c in bytes(b))
            if self.sink:
                self.sink(s)
        val, err, expr = None, None, False
        gc.collect()
        try:
            try:
                code = compile(src, '<stdin>', 'eval')
                expr = True
            except SyntaxError:
                code = compile(src, '<stdin>', 'exec')
            br.capture = cap
            br.arm()
            if expr:
                val = eval(code, self.ns)
                if val is not None:
                    self.ns['_'] = val
            else:
                exec(code, self.ns)
        except BaseException as e:      # noqa - we really want everything
            err = e
        finally:
            br.disarm()
            br.capture = None
        pend = br.take_pending()
        return val, err, expr, pend


def describe(err, src=''):
    """(type name, message, line number or None)"""
    name = type(err).__name__
    msg = str(err)
    line = None
    try:
        s = io.StringIO()
        sys.print_exception(err, s)
        for ln in s.getvalue().split('\n'):
            if '<stdin>' in ln and 'line' in ln:
                try:
                    line = int(ln.split('line')[1].split(',')[0])
                except Exception:
                    pass
    except Exception:
        pass
    return name, msg, line
