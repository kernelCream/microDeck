# SnakeByte OS - the second screen: a CYD (ESP32-2432S028, 320x240) wired to the EXT header.
#
# The CYD runs the cyd-mirror firmware (~/Documents/cyd-mirror), which reads packets at 2 Mbaud:
#   A5 5A | type | len LE16 | payload | CRC16-CCITT LE16 over type, len and payload
#   1 BEGIN  w, h (LE16) + full flag     2 ROW  y (LE16) + RLE pixels (big-endian RGB565)
#   3 END    draw the rows               4 BRIGHT  backlight 0..255
# and answers K (frame drawn) or R (send everything again: it just booted, or a packet broke).
#
# There's no PSRAM for a 150 KB frame, so a view is recorded as a display list (Canvas) and
# replayed into a 16-row band (10 KB). Each row is hashed and only rows that changed are sent,
# a few bands per main-loop pass, so the Cardputer never stalls.
import time, array, framebuf, micropython
from pyos import gfx, hal, prof
from pyos.gfx import SMALL

EW, EH, BH = 320, 240, 16
# Second-screen orientation (Settings -> Second screen): name, rows bottom-up, pixels right-to-left.
# On the user's CYD with the cyd-mirror firmware the right way up is '180' (checked on the hardware).
ROTS = (('normal', 0, 0), ('180', 1, 1), ('mirror', 0, 1), ('v-flip', 1, 0))
MAXP = 646                 # the CYD's largest payload: 2 + 2 * 320 + 320 / 128 + 2


@micropython.viper
def _rle(px: ptr16, raw: ptr8, base: int, out: ptr8, o: int, flip: int) -> int:
    # 320 pixels from px[base:] -> runs: 0x80|n-1 + one pixel (3+ equal) or n-1 + n pixels.
    # flip reads the row right to left (the picture is sent rotated 180 degrees).
    d = 1
    if flip:
        base += 319
        d = -1
    i = 0
    while i < 320:
        v = px[base + i * d]
        j = i + 1
        while j < 320 and j - i < 128 and px[base + j * d] == v:
            j += 1
        if j - i >= 3:
            out[o] = 0x80 | (j - i - 1)
            out[o + 1] = raw[(base + i * d) * 2]
            out[o + 2] = raw[(base + i * d) * 2 + 1]
            o += 3
            i = j
        else:
            k = i + 1
            while k < 320 and k - i < 128:
                a = px[base + k * d]
                if k + 2 < 320 and a == px[base + (k + 1) * d] and a == px[base + (k + 2) * d]:
                    break
                k += 1
            out[o] = k - i - 1
            o += 1
            while i < k:
                s = (base + i * d) * 2
                out[o] = raw[s]
                out[o + 1] = raw[s + 1]
                o += 2
                i += 1
    return o


@micropython.viper
def _crc(b: ptr8, start: int, n: int) -> int:
    c = 0xFFFF
    i = start
    end = start + n
    while i < end:
        c ^= int(b[i]) << 8
        k = 0
        while k < 8:
            if c & 0x8000:
                c = ((c << 1) ^ 0x1021) & 0xFFFF
            else:
                c = (c << 1) & 0xFFFF
            k += 1
        i += 1
    return c


@micropython.viper
def _chk(px: ptr16, base: int, hs: ptr32, y: int) -> int:
    # Hash one row; 1 (and remember the hash) if it differs from what the CYD has. Hashes are
    # odd, so 0 means "unknown, send it".
    h = 5381
    i = 0
    while i < 320:
        h = (h * 33) ^ int(px[base + i])
        i += 1
    h = (h & 0x3FFFFFFF) | 1        # same 30-bit value on the 64-bit sim and the ESP32
    if int(hs[y]) == h:
        return 0
    hs[y] = h
    return 1


class Canvas:
    """Records gfx calls in 320x240 coordinates so they can be replayed band by band.
    Each op is (top, bottom, function, args, index of the y argument)."""

    def __init__(self, bg=0):
        self.ops = []
        self.bg = bg

    def call(self, f, args, yi, h):
        y = args[yi]
        self.ops.append((y, y + h, f, args, yi))

    def rect(self, x, y, w, h, c, f=True):
        self.call(gfx.rect, (x, y, w, h, c, f), 1, h)

    def rrect(self, x, y, w, h, r, c, f=True):
        self.call(gfx.rrect, (x, y, w, h, r, c, f), 1, h)

    def hline(self, x, y, w, c):
        self.call(gfx.hline, (x, y, w, c), 1, 1)

    def vline(self, x, y, h, c):
        self.call(gfx.vline, (x, y, h, c), 1, h)

    def vgrad(self, x, y, w, h, c1, c2):
        self.call(gfx.vgrad, (x, y, w, h, c1, c2), 1, h)

    def bar(self, x, y, w, h, frac, c, bg):
        self.call(gfx.bar, (x, y, w, h, frac, c, bg), 1, h)

    def circle(self, x, y, r, c, f=True):
        self.ops.append((y - r, y + r + 1, gfx.circle, (x, y, r, c, f), 1))

    def icon(self, name, x, y, c, scale=1):
        self.call(gfx.icon, (name, x, y, c, scale), 2, 12 * scale)

    def text(self, s, x, y, c, font=SMALL, scale=1):
        if s:
            self.call(gfx.text, (s, x, y, c, font, scale), 2, font.h * scale)
        return x + len(s) * font.w * scale

    def textc(self, s, cx, y, c, font=SMALL, scale=1):
        return self.text(s, cx - gfx.tw(s, font, scale) // 2, y, c, font, scale)

    def textr(self, s, rx, y, c, font=SMALL, scale=1):
        return self.text(s, rx - gfx.tw(s, font, scale), y, c, font, scale)


class Ext:
    def __init__(self, os):
        self.os = os
        self.link = None
        self.on = False
        self.alive = False        # the CYD has answered at least once
        self.band = -1            # next band to send, -1 = the CYD is up to date
        self.key = None
        self.cv = None
        self.bb = None            # band buffer, allocated once the CYD answers
        self.hs = array.array('i', [0] * EH)
        self.pkt = bytearray(5 + MAXP + 2)
        self.full = True
        self.bright = -1
        self.probe_t = self.check_t = time.ticks_ms() - 5000
        self.errors = 0
        self.again = False        # the CYD asked for everything again
        self.rot = prof.get('extrot', 1)       # how the picture is sent, see ROTS (this CYD needs 180)
        self.reset_t = time.ticks_ms() - 10000
        self.enable(prof.get('ext', True))

    def enable(self, on):
        if on and self.link is None:
            try:
                self.link = hal.ExtLink()
            except Exception as e:
                print('ext:', e)
                on = False
        self.on = on
        self.alive = False
        if not on:
            self.bb = self.bfb = self.cv = None
            self.key = None

    def reset(self):
        """Forget what the CYD shows: the next pass sends every row."""
        for i in range(EH):
            self.hs[i] = 0
        self.full = True
        self.band = 0
        self.bright = -1

    # ------------------------------------------------------------ packets
    def _send(self, t, n):
        p = self.pkt
        p[0] = 0xA5; p[1] = 0x5A; p[2] = t; p[3] = n & 255; p[4] = n >> 8
        c = _crc(p, 2, 3 + n)
        p[5 + n] = c & 255
        p[6 + n] = c >> 8
        self.link.write(memoryview(p)[:7 + n])
        return 7 + n

    def _begin(self):
        p = self.pkt
        p[5] = EW & 255; p[6] = EW >> 8; p[7] = EH & 255; p[8] = EH >> 8
        p[9] = 1 if self.full else 0
        self._send(1, 5)
        self.full = False

    def _row(self, r, y):
        p = self.pkt
        _, vf, hf = ROTS[self.rot]
        if vf:
            y = EH - 1 - y
        p[5] = y & 255
        p[6] = y >> 8
        return self._send(2, _rle(self.bb, self.bb, r * EW, p, 7, hf) - 5)

    def set_rot(self, rot):
        self.rot = rot
        if self.alive:
            self.again = True
            self.reset_t = time.ticks_ms() - 10000    # resend everything right away

    # -------------------------------------------------------------- loop
    def tick(self, now, drew):
        """Called every main-loop pass; drew = the Cardputer screen was redrawn."""
        if not self.on:
            return
        try:
            self._tick(now, drew)
            self.errors = 0
        except Exception as e:
            gfx.target()
            self.band = -1
            self.errors += 1
            from pyos import log
            log.err(e, 'second screen')
            if self.errors >= 3:          # a view keeps failing: stop rather than spam errors
                self.on = False

    def _tick(self, now, drew):
        r = self.link.read()
        if r:
            if not self.alive:
                self.alive = True
                self.again = True
            elif b'R' in r:
                self.again = True
        # At most one full resend every 3 s, so a CYD that keeps failing (e.g. old firmware that
        # can't hold a 320x240 picture) isn't flooded.
        if self.again and time.ticks_diff(now, self.reset_t) > 3000:
            self.again = False
            self.reset_t = now
            self.reset()
        if not self.alive:
            # A CYD that already shows a picture never asks for one, so knock: an empty frame
            # makes it answer K.
            if time.ticks_diff(now, self.probe_t) > 2000:
                self.probe_t = now
                self.full = True
                self._begin()
                self._send(3, 0)
            return
        # Its own brightness (Settings -> CYD brightness); it dims with the Cardputer when idle.
        lv = prof.get('extbright', 70)
        if self.os.dimmed:
            lv = min(lv, 8)
        if lv != self.bright:
            self.bright = lv
            self.pkt[5] = min(255, lv * 255 // 100)
            self._send(4, 1)
        if drew or time.ticks_diff(now, self.check_t) > 1000:
            self.check_t = now
            from pyos import extviews
            k = extviews.key(self.os)
            if k != self.key:
                cv = Canvas()
                extviews.draw(self.os, cv)
                self.key, self.cv = k, cv
                self.band = 0
        if self.band >= 0 and self.cv:
            self._pump()

    def _pump(self):
        t0 = time.ticks_ms()
        if self.bb is None:
            self.bb = bytearray(EW * BH * 2)
            self.bfb = framebuf.FrameBuffer(self.bb, EW, BH, framebuf.RGB565)
        cv, bb, fb, hs = self.cv, self.bb, self.bfb, self.hs
        sent = 0
        begun = False
        gfx.target(bb, fb, EW, BH)
        try:
            while self.band >= 0 and sent < 5000 and time.ticks_diff(time.ticks_ms(), t0) < 20:
                y0 = self.band * BH
                y1 = y0 + BH
                fb.fill(cv.bg)
                for op in cv.ops:
                    if op[1] > y0 and op[0] < y1:
                        a = list(op[3])
                        a[op[4]] -= y0
                        op[2](*a)
                for r in range(BH):
                    if _chk(bb, r * EW, hs, y0 + r):
                        if not begun:
                            self._begin()
                            begun = True
                        sent += self._row(r, y0 + r)
                self.band = -1 if y1 >= EH else self.band + 1
        finally:
            gfx.target()
        if begun:
            self._send(3, 0)
