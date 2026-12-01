# SnakeByte OS - desktop simulator HAL (MicroPython unix port). Not deployed to the device.
# Driven by a script file (env SIM_SCRIPT) so screens can be tested and screenshotted.
import os, time, sys

W, H = 240, 135
OUT = os.getenv('SIM_OUT') or 'sim/out'
_last = [None]
_ext = [None]


class Display:
    def __init__(self, flip=False, bgr=False):
        self.frames = 0

    def set_orientation(self, flip=False, bgr=False):
        pass

    def show(self, buf):
        _last[0] = buf
        self.frames += 1

    def show_rows(self, buf, y0, y1):
        _last[0] = buf
        self.frames += 1

    def backlight(self, level):
        pass


def shot(name):
    if _last[0] is not None:
        with open(OUT + '/' + name + '.raw', 'wb') as f:
            f.write(_last[0])
    if _ext[0] is not None and _ext[0].fb is not None:
        with open(OUT + '/' + name + '_ext.raw', 'wb') as f:
            f.write(_ext[0].fb)
        print('[sim] shot', name)


class Keyboard:
    adv = True

    def __init__(self, i2c=None):
        self.mods = set()
        self.queue = []
        self.wait_until = 0
        self.lines = []
        p = os.getenv('SIM_SCRIPT')
        if p:
            with open(p) as f:
                self.lines = [l.rstrip('\n') for l in f]
        self.i = 0

    def poll(self):
        now = time.ticks_ms()
        if self.queue:
            return [self.queue.pop(0)]
        if time.ticks_diff(now, self.wait_until) < 0:
            return []
        while self.i < len(self.lines):
            line = self.lines[self.i]
            self.i += 1
            if not line.strip() or line.startswith('#'):
                continue
            cmd, _, arg = line.partition(' ')
            if cmd == 'type':
                self.queue.extend(list(arg))
            elif cmd == 'key':
                self.queue.extend(arg.split())
            elif cmd == 'wait':
                self.wait_until = time.ticks_add(now, int(arg))
                break
            elif cmd == 'shot':
                shot(arg)
            elif cmd == 'mem':
                import gc
                gc.collect()
                print('[sim] mem free', gc.mem_free(), 'alloc', gc.mem_alloc())
            elif cmd == 'quit':
                print('[sim] quit')
                sys.exit(0)
            if self.queue:
                break
        if self.i >= len(self.lines) and not self.queue and self.lines and \
                time.ticks_diff(now, self.wait_until) >= 0:
            print('[sim] script end')
            sys.exit(0)
        return [self.queue.pop(0)] if self.queue else []


class ExtLink:
    """Stands in for the CYD: parses the bytes exactly like its mirror firmware (sync, CRC16,
    RLE rows), keeps the picture so shot() can save it, and answers K (good) or R (resend)."""
    def __init__(self):
        if not os.getenv('SIM_EXT'):
            raise OSError('no CYD in the simulator (set SIM_EXT=1)')
        _ext[0] = self
        self.fb = None
        self.w = self.h = 0
        self.rx = b''
        self.reply = bytearray(b'R')      # a freshly booted CYD asks for a picture
        self.bad = False
        self.bright = None
        self.stats = [0, 0, 0]            # packets, bad packets, bytes

    def read(self):
        if not self.reply:
            return None
        r, self.reply = bytes(self.reply), bytearray()
        return r

    @staticmethod
    def crc(b):
        c = 0xFFFF
        for x in b:
            c ^= x << 8
            for _ in range(8):
                c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
        return c

    def write(self, b):
        self.stats[2] += len(b)
        r = self.rx + bytes(b)
        o = 0
        while True:
            i = r.find(b'\xa5\x5a', o)
            if i < 0:
                o = max(o, len(r) - 1)
                break
            if len(r) < i + 5:
                o = i
                break
            n = r[i + 3] | r[i + 4] << 8
            if len(r) < i + 7 + n:
                o = i
                break
            body = bytes(r[i + 2:i + 5 + n])
            got = r[i + 5 + n] | r[i + 6 + n] << 8
            o = i + 7 + n
            self.stats[0] += 1
            if got != self.crc(body) or n > 646:
                self.stats[1] += 1
                self.bad = True
                self.reply.extend(b'R')
                print('[sim] ext: bad packet')
                continue
            self.packet(body[0], body[3:])
        self.rx = r[o:]

    def packet(self, t, p):
        if t == 1:
            w, h, full = p[0] | p[1] << 8, p[2] | p[3] << 8, p[4]
            self.bad = False
            if (w, h) != (self.w, self.h) or self.fb is None:
                self.w, self.h = w, h
                self.fb = bytearray(w * h * 2)
                if not full:
                    self.bad = True
        elif t == 2:
            y = p[0] | p[1] << 8
            row = bytearray()
            i = 2
            while i < len(p):
                tag = p[i]
                i += 1
                n = (tag & 0x7F) + 1
                if tag & 0x80:
                    row.extend(p[i:i + 2] * n)
                    i += 2
                else:
                    row.extend(p[i:i + 2 * n])
                    i += 2 * n
            if self.fb is None or y >= self.h or len(row) != self.w * 2:
                self.bad = True
                print('[sim] ext: bad row', y, len(row))
                return
            self.fb[y * self.w * 2:(y + 1) * self.w * 2] = row
        elif t == 3:
            self.reply.extend(b'R' if self.bad else b'K')
        elif t == 4:
            self.bright = p[0]
            print('[sim] ext: brightness', p[0])


class Sound:
    RATE = 16000

    def __init__(self, i2c=None):
        self.ok = False
        self.vol = 60

    def write(self, pcm):
        pass


class Board:
    def __init__(self):
        self.i2c = None

    def battery(self):
        return 76

    def button(self):
        return False


def ticks():
    return time.ticks_ms()


def sleep_ms(ms):
    time.sleep_ms(ms)


class Breaker:
    def __init__(self, kb, board):
        import io
        self.kb = kb
        self.pending = []
        self.capture = None
        outer = self

        class _Stream(io.IOBase):
            def write(self, b):
                cb = outer.capture
                if cb:
                    cb(b)
                return len(b)

            def ioctl(self, req, arg):
                return 0

            def readinto(self, b):
                return None

        self.stream = _Stream()
        self.armed = False

    def arm(self):
        if not self.armed:
            self.armed = True
            os.dupterm(self.stream, 0)

    def disarm(self):
        if self.armed:
            self.armed = False
            os.dupterm(None, 0)

    def take_pending(self):
        return []


def wifi():
    raise OSError('no wifi in simulator')


def wifi_off():
    pass


def reboot():
    raise SystemExit


def sys_free():
    return None
