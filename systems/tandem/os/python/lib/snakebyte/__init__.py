"""SnakeByte's toolbox: what its console had ready. from snakebyte import *"""
import _tandem as _t
import deck as _deck
from time import sleep

__all__ = ("scr", "rgb", "beep", "sleep", "ls", "cat", "mem", "scan", "wifi", "joke", "clear")


def rgb(r, g, b):
    return (r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3


class _Font:
    def __init__(self, d):
        from framebuf import FrameBuffer, MONO_HLSB

        self.w, self.h, self.first, self.n, bpr = d[1:6]
        m, k = memoryview(bytearray(d)), self.h * bpr
        self.g = [FrameBuffer(m[6 + i * k : 6 + i * k + k], self.w, self.h, MONO_HLSB, bpr * 8) for i in range(self.n)]


class _Screen:
    """scr: 240 x 135 dots over the terminal. Draw, then scr.show()."""

    W, H = 240, 135
    _fb = None
    rgb = staticmethod(rgb)

    def _f(self):
        if not self._fb:
            import framebuf

            self.buf = bytearray(self.W * self.H * 2)
            self._fb = framebuf.FrameBuffer(self.buf, self.W, self.H, framebuf.RGB565)
            self._ink = framebuf.FrameBuffer(bytearray(4), 2, 1, framebuf.RGB565)
            self._fonts = {}
        return self._fb

    def fill(self, c=0):
        self._f().fill(c)

    def pixel(self, x, y, c=0xFFFF):
        self._f().pixel(int(x), int(y), c)

    def line(self, x0, y0, x1, y1, c=0xFFFF):
        self._f().line(int(x0), int(y0), int(x1), int(y1), c)

    def rect(self, x, y, w, h, c=0xFFFF, fill=True):
        self._f().rect(int(x), int(y), int(w), int(h), c, fill)

    def circle(self, x, y, r, c=0xFFFF, fill=True):
        self._f().ellipse(int(x), int(y), int(r), int(r), c, fill)

    def text(self, s, x, y, c=0xFFFF, big=False):
        fb = self._f()
        if big not in self._fonts:
            from . import fonts

            self._fonts[big] = _Font(fonts.BIG if big else fonts.SMALL)
        f = self._fonts[big]
        self._ink.pixel(1, 0, c)
        self._ink.pixel(0, 0, 0 if c else 1)   # not drawn, so it has to be another colour
        x, y, key = int(x), int(y), 0 if c else 1
        for ch in str(s):
            i = ord(ch) - f.first
            if i:
                fb.blit(f.g[i if 0 <= i < f.n else 31], x, y, key, self._ink)
            x += f.w

    def show(self, wait=True):
        """Puts it on the screen and waits for a key (wait=False: goes on at once, for things that move)."""
        self._f()
        _deck.picture(self.buf, self.W, self.H)
        if wait:
            k = _deck.key()
            _deck.picture()
            if k in ("ESC", "\x03"):
                raise KeyboardInterrupt


scr = _Screen()


def beep(freq=880, ms=120):
    _deck.beep(freq, ms)


def clear():
    print("\x1b[H\x1b[2J", end="")


def ls(path="."):
    import os

    for n in sorted(os.listdir(path)):
        print(n)


def cat(path):
    with open(path) as f:
        print(f.read())


def mem():
    import gc

    gc.collect()
    print("free:", _deck.memory(), "bytes  used:", gc.mem_alloc())


def scan():
    """The networks around, the strongest first; how many."""
    v = _deck.wifi()
    for name, dbm, ch, _, _ in v[:12]:
        print("%4d dBm  ch%-2d %s" % (dbm, ch, name or "<hidden>"))
    return len(v)


def wifi(ssid=None, pw=""):
    """wifi(): is it connected? wifi(name, password) joins one."""
    from network import WLAN

    w = WLAN()
    if ssid is not None:
        w.connect(ssid, pw)
    ok = w.isconnected()
    print("connected, " + w.ifconfig()[0] if ok else "not connected")
    return ok


def joke():
    from random import choice

    print(choice(_JOKES))


_JOKES = ("Why do programmers prefer dark mode? Light attracts bugs.",
         "There are 10 kinds of people: those who know binary and those who don't.",
         "A SQL query walks into a bar, sees two tables and asks: may I JOIN you?",
         "I'd tell you a UDP joke, but you might not get it.",
         "Why was the function sad? It didn't get called.",
         "!false - it's funny because it's true.",
         "My password is 'incorrect', so when I forget it the computer reminds me.",
         "Knock knock. Race condition. Who's there?",
         "A hacker's favourite season? Phishing season. (Don't take the bait!)")
