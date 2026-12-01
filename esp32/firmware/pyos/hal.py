# SnakeByte OS - hardware abstraction for the M5Stack Cardputer ADV
# Display: ST7789V2 135x240 (used as 240x135 landscape) on SPI
# Keyboard: TCA8418 I2C matrix controller (ADV) - falls back to GPIO matrix (original Cardputer)
# Audio: ES8311 codec over I2S (ADV)
import sys

if sys.platform == 'linux':          # desktop simulator (MicroPython unix port)
    from pyos.hal_sim import *       # noqa
else:
    import time
    from machine import Pin, SPI, I2C, PWM, ADC

    W, H = 240, 135

    # ------------------------------------------------------------------ display
    class Display:
        def __init__(self, flip=False, bgr=False):
            self.spi = SPI(2, baudrate=40_000_000, polarity=0, phase=0,
                           sck=Pin(36), mosi=Pin(35))
            self.dc = Pin(34, Pin.OUT, value=0)
            self.cs = Pin(37, Pin.OUT, value=1)
            self.rst = Pin(33, Pin.OUT, value=1)
            self.bl = PWM(Pin(38), freq=256, duty_u16=0)   # 256Hz like M5GFX; 2kHz leaves it dark
            self._b = bytearray(4)
            self._level = 0
            self.rst(0); time.sleep_ms(20); self.rst(1); time.sleep_ms(120)
            self.cmd(0x01); time.sleep_ms(150)          # SWRESET
            self.cmd(0x11); time.sleep_ms(120)          # SLPOUT
            self.cmd(0x3A, b'\x55')                     # 16 bit colour
            self.cmd(0xB2, b'\x0c\x0c\x00\x33\x33')     # porch
            self.cmd(0xB7, b'\x35')                     # gate
            self.cmd(0xBB, b'\x19')                     # VCOM
            self.cmd(0xC0, b'\x2c')
            self.cmd(0xC2, b'\x01')
            self.cmd(0xC3, b'\x12')
            self.cmd(0xC4, b'\x20')
            self.cmd(0xC6, b'\x0f')                     # 60Hz
            self.cmd(0xD0, b'\xa4\xa1')
            self.cmd(0xE0, b'\xd0\x04\x0d\x11\x13\x2b\x3f\x54\x4c\x18\x0d\x0b\x1f\x23')
            self.cmd(0xE1, b'\xd0\x04\x0c\x11\x13\x2c\x3f\x44\x51\x2f\x1f\x1f\x20\x23')
            self.cmd(0x21)                              # INVON (panel needs inversion)
            self.set_orientation(flip, bgr)
            self.cmd(0x13)                              # NORON
            self.cmd(0x29)                              # DISPON

        def set_orientation(self, flip=False, bgr=False):
            mad = 0xA0 if flip else 0x60
            if bgr:
                mad |= 0x08
            self.xo, self.yo = (40, 52) if flip else (40, 53)
            self.cmd(0x36, bytes([mad]))

        def cmd(self, c, data=None):
            self.cs(0); self.dc(0)
            self._b[0] = c
            self.spi.write(memoryview(self._b)[:1])
            if data:
                self.dc(1); self.spi.write(data)
            self.cs(1)

        def _win(self, x0, y0, x1, y1):
            b = self._b
            x0 += self.xo; x1 += self.xo; y0 += self.yo; y1 += self.yo
            b[0] = x0 >> 8; b[1] = x0 & 255; b[2] = x1 >> 8; b[3] = x1 & 255
            self.cmd(0x2A, b)
            b[0] = y0 >> 8; b[1] = y0 & 255; b[2] = y1 >> 8; b[3] = y1 & 255
            self.cmd(0x2B, b)

        def show(self, buf):
            self.show_rows(buf, 0, H)

        def show_rows(self, buf, y0, y1):
            if y1 <= y0:
                return
            self._win(0, y0, W - 1, y1 - 1)
            self.cs(0); self.dc(0)
            self._b[0] = 0x2C
            self.spi.write(memoryview(self._b)[:1])
            self.dc(1)
            self.spi.write(memoryview(buf)[y0 * W * 2:y1 * W * 2])
            self.cs(1)

        def backlight(self, level):          # 0..100
            # The backlight driver needs 256Hz PWM and goes dark below ~10% duty,
            # so map 1..100 onto 12%..100% (with a gentle curve); 0 = off.
            self._level = level
            if level <= 0:
                self.bl.duty_u16(0)
            else:
                f = min(100, level) / 100
                self.bl.duty_u16(int((0.12 + 0.88 * f * f) * 65535))

    # ----------------------------------------------------------------- keyboard
    # Layout of the 4x14 Cardputer keyboard: (normal, shifted)
    # Layout of the 4x14 Cardputer keyboard. Character keys are 2-char strings
    # (normal, shifted); special keys are tagged tuples so they can't be confused.
    _BS, _TAB, _ENTER, _SPACE = ('k', 'BS'), ('k', 'TAB'), ('k', 'ENTER'), ('k', ' ')
    _FNK, _SHIFT, _CTRL, _OPT, _ALT = ('m', 'FN'), ('m', 'SHIFT'), ('m', 'CTRL'), ('m', 'OPT'), ('m', 'ALT')
    _KEYS = (
        ('`~', '1!', '2@', '3#', '4$', '5%', '6^', '7&', '8*', '9(', '0)', '-_', '=+', _BS),
        (_TAB, 'qQ', 'wW', 'eE', 'rR', 'tT', 'yY', 'uU', 'iI', 'oO', 'pP', '[{', ']}', '\\|'),
        (_FNK, _SHIFT, 'aA', 'sS', 'dD', 'fF', 'gG', 'hH', 'jJ', 'kK', 'lL', ';:', '\'"', _ENTER),
        (_CTRL, _OPT, _ALT, 'zZ', 'xX', 'cC', 'vV', 'bB', 'nN', 'mM', ',<', '.>', '/?', _SPACE),
    )
    # Fn layer: arrows on ; . , /  - ESC on `  - DEL on backspace - paging on [ ] - Home/End on - =
    _FN = {';': 'UP', '.': 'DOWN', ',': 'LEFT', '/': 'RIGHT', '`': 'ESC', 'BS': 'DEL',
           '[': 'PGUP', ']': 'PGDN', '-': 'HOME', '=': 'END'}

    class _KeyLogic:
        """Turns raw (row, col, pressed) into key event strings with auto-repeat."""
        def __init__(self):
            self.mods = set()
            self.rep_key = None
            self.rep_t = 0
            self.out = []
            self._opt_alone = False

        def translate(self, row, col):
            k = _KEYS[row][col]
            fn = 'FN' in self.mods
            if isinstance(k, tuple):            # special key
                name = k[1]
                if fn and name in _FN:
                    return _FN[name]
                if name == ' ':
                    ch = ' '
                else:
                    return name                 # BS, TAB, ENTER
            else:
                if fn and k[0] in _FN:
                    return _FN[k[0]]
                ch = k[1] if 'SHIFT' in self.mods else k[0]
            if 'CTRL' in self.mods:
                return 'C-' + ch.lower()
            if 'ALT' in self.mods:
                return 'A-' + ch.lower()
            return ch

        def event(self, row, col, pressed, now):
            k = _KEYS[row][col]
            if isinstance(k, tuple) and k[0] == 'm':     # modifier
                name = k[1]
                if pressed:
                    self.mods.add(name)
                else:
                    self.mods.discard(name)
                    if name == 'OPT' and self._opt_alone:
                        self.out.append('OPT')   # OPT tapped on its own
                if name == 'OPT':
                    self._opt_alone = pressed
                return
            self._opt_alone = False
            if pressed:
                ev = self.translate(row, col)
                if ev:
                    self.out.append(ev)
                    self.rep_key = (row, col)
                    self.rep_t = time.ticks_add(now, 420)
            elif self.rep_key == (row, col):
                self.rep_key = None

        def repeat(self, now):
            if self.rep_key and time.ticks_diff(now, self.rep_t) >= 0:
                ev = self.translate(*self.rep_key)
                if ev:
                    self.out.append(ev)
                self.rep_t = time.ticks_add(now, 55)

    class Keyboard(_KeyLogic):
        def __init__(self, i2c):
            super().__init__()
            self.i2c = i2c
            self.adv = 0x34 in i2c.scan()
            self._r = bytearray(1)
            self._w = bytearray(1)
            if self.adv:
                for reg, val in ((0x23, 0), (0x24, 0), (0x25, 0),
                                 (0x20, 0xFF), (0x21, 0xFF), (0x22, 0xFF),
                                 (0x26, 0), (0x27, 0), (0x28, 0),
                                 (0x1A, 0xFF), (0x1B, 0xFF), (0x1C, 0xFF),
                                 (0x1D, 0x7F), (0x1E, 0xFF)):
                    self._wr(reg, val)
                while self._rd(0x04):
                    pass
                self._wr(0x02, 3)
                self._wr(0x01, self._rd(0x01) | 0x03)
            else:
                self._mx_out = [Pin(p, Pin.OUT) for p in (8, 9, 11)]
                self._mx_in = [Pin(p, Pin.IN, Pin.PULL_UP) for p in (13, 15, 3, 4, 5, 6, 7)]
                self._mx_state = set()

        def _wr(self, reg, val):
            self._w[0] = val
            self.i2c.writeto_mem(0x34, reg, self._w)

        def _rd(self, reg):
            self.i2c.readfrom_mem_into(0x34, reg, self._r)
            return self._r[0]

        def _scan_matrix(self):
            # Original Cardputer: 74HC138 address lines + 7 inputs (experimental)
            now = set()
            xmap = ((0, 1), (2, 3), (4, 5), (6, 7), (8, 9), (10, 11), (12, 13))
            for i in range(8):
                for b in range(3):
                    self._mx_out[b](i >> b & 1)
                for j, p in enumerate(self._mx_in):
                    if not p():
                        x = xmap[j][0] if i > 3 else xmap[j][1]
                        y = 3 - (i - 4 if i > 3 else i)
                        now.add((y, x))
            return now

        def poll(self):
            t = time.ticks_ms()
            try:
                if self.adv:
                    for _ in range(10):
                        ev = self._rd(0x04)
                        if not ev:
                            break
                        n = (ev & 0x7F) - 1
                        tr, tc = n // 10, n % 10
                        col = tr * 2 + (1 if tc > 3 else 0)
                        row = tc % 4
                        if row < 4 and col < 14:
                            self.event(row, col, bool(ev & 0x80), t)
                    self._wr(0x02, 1)
                else:
                    now = self._scan_matrix()
                    for k in now - self._mx_state:
                        self.event(k[0], k[1], True, t)
                    for k in self._mx_state - now:
                        self.event(k[0], k[1], False, t)
                    self._mx_state = now
            except OSError:
                pass
            self.repeat(t)
            out, self.out = self.out, []
            return out

    # -------------------------------------------------------------------- sound
    class Sound:
        RATE = 16000

        def __init__(self, i2c):
            self.ok = False
            self.vol = 60
            try:
                from machine import I2S
                self.i2s = I2S(1, sck=Pin(41), ws=Pin(43), sd=Pin(42), mode=I2S.TX,
                               bits=16, format=I2S.MONO, rate=self.RATE, ibuf=12000)
                self.i2s.write(bytes(256))
                for reg, val in ((0x00, 0x80), (0x01, 0xB5), (0x02, 0x18), (0x0D, 0x01),
                                 (0x12, 0x00), (0x13, 0x10), (0x32, 0xBF), (0x37, 0x08)):
                    i2c.writeto_mem(0x18, reg, bytes([val]))
                self.ok = True
            except Exception as e:
                print('sound off:', e)

        def write(self, pcm):
            if self.ok:
                try:
                    self.i2s.write(pcm)
                except Exception:
                    pass

    # ------------------------------------------------------------------ misc io
    class Board:
        def __init__(self):
            self.i2c = I2C(0, sda=Pin(8), scl=Pin(9), freq=400_000)
            self.btn = Pin(0, Pin.IN, Pin.PULL_UP)
            try:
                self.adc = ADC(Pin(10), atten=ADC.ATTN_11DB)
            except Exception:
                self.adc = None
            self._bat = None
            self._held = 0
            # TinyDeck Home: hold G0 for 2 s to go back to it (only when it's installed beside us)
            try:
                from machine import Timer
                import esp32
                home = esp32.Partition.find(esp32.Partition.TYPE_APP, label='factory')
                me = esp32.Partition(esp32.Partition.RUNNING)
                if home and home[0].info()[2] != me.info()[2]:
                    self._home = home[0]
                    self._home.set_boot()      # a restart or power cycle lands in TinyDeck Home
                    self._htim = Timer(3)
                    self._htim.init(period=100, mode=Timer.PERIODIC, callback=self._home_poll)
            except Exception:
                pass

        def _home_poll(self, _t):
            if self.btn():
                self._held = 0
                return
            self._held += 100
            if self._held < 2000:
                return
            try:
                from machine import UART, reset
                u = UART(1, baudrate=2_000_000, tx=3, rx=4)
                for _ in range(3):
                    u.write(b'!TDHOME!')     # the CYD goes home too
                    time.sleep_ms(20)
            except Exception:
                pass
            self._home.set_boot()
            from machine import reset
            reset()

        def battery(self):
            """Returns battery percent or None if not measurable."""
            if not self.adc:
                return None
            try:
                v = sum(self.adc.read_uv() for _ in range(4)) / 4 * 2 / 1e6
            except Exception:
                return None
            if v < 2.8 or v > 4.6:
                return None
            self._bat = v if self._bat is None else self._bat * 0.8 + v * 0.2
            return max(0, min(100, int((self._bat - 3.35) / (4.15 - 3.35) * 100)))

        def button(self):
            return not self.btn()

    class ExtLink:
        """Serial link to the CYD second screen on the EXT header: G3 = TX (to the CYD's RXD),
        G4 = RX (from its TXD). 2 Mbaud, the rate the CYD mirror firmware listens at."""
        BAUD = 2_000_000

        def __init__(self):
            from machine import UART
            # A big TX buffer lets write() return at once while the bytes drain in the background.
            self.u = UART(1, baudrate=self.BAUD, tx=3, rx=4, txbuf=8192, rxbuf=512)

        def write(self, b):
            self.u.write(b)

        def read(self):
            return self.u.read() if self.u.any() else None

    def ticks():
        return time.ticks_ms()

    def sleep_ms(ms):
        time.sleep_ms(ms)

    # ------------------------------------------------------ stop running code
    class Breaker:
        """Lets the user stop runaway code (while True...) with ESC / Ctrl+C / G0.

        A soft timer polls the keyboard while user code runs. When a stop key is
        seen, a Ctrl-C byte is pushed through os.dupterm, which makes MicroPython
        raise KeyboardInterrupt inside the running program.
        """
        def __init__(self, kb, board):
            import io, os
            self.kb, self.board, self.os = kb, board, os
            self.pending = []
            self.tim = None
            outer = self

            class _Stream(io.IOBase):
                def write(self, b):
                    cb = outer.capture
                    if cb:
                        cb(b)
                    return len(b)

                def ioctl(self, req, arg):      # poll etc: nothing to report
                    return 0

                def readinto(self, b):
                    if outer._intr:
                        outer._intr = False
                        b[0] = 3
                        return 1
                    return None

            self._intr = False
            self.capture = None
            self.stream = _Stream()
            self.armed = False

        def _tick(self, t):
            try:
                hit = self.board.button()
                for k in self.kb.poll():
                    if k in ('ESC', 'C-c'):
                        hit = True
                    else:
                        self.pending.append(k)
                if hit:
                    self._intr = True
                    self.os.dupterm_notify(None)
            except Exception:
                pass

        def arm(self):
            """Attach the terminal hook + start polling for the stop key (only while user code runs)."""
            from machine import Timer
            if self.armed:
                return
            self.armed = True
            self._intr = False
            self.os.dupterm(self.stream, 0)
            if self.tim is None:
                self.tim = Timer(0)
            self.tim.init(period=80, mode=Timer.PERIODIC, callback=self._tick)

        def disarm(self):
            if not self.armed:
                return
            self.armed = False
            if self.tim:
                self.tim.deinit()
            self.os.dupterm(None, 0)
            self._intr = False

        def take_pending(self):
            p, self.pending = self.pending, []
            return p

    def wifi():
        global wifi_on
        import network, gc
        wifi_on = True
        w = network.WLAN(network.STA_IF)
        if not w.active():
            try:
                w.active(True)
            except OSError:
                gc.collect()            # empty heap areas are handed back to the system
                try:
                    w.active(True)
                except OSError as e:
                    if 'emory' in str(e):
                        raise OSError(WIFI_NOMEM)
                    raise
        return w

    def wifi_off():
        if wifi_on:                     # don't load the driver just to switch it off
            import network
            network.WLAN(network.STA_IF).active(False)

    def reboot():
        import machine
        machine.reset()

    def sys_free():
        """Free system (non-Python) RAM in bytes - what Wi-Fi and the drivers live on."""
        try:
            import esp32
            return sum(h[1] for h in esp32.idf_heap_info(esp32.HEAP_DATA))
        except Exception:
            return None


wifi_on = False                         # has the Wi-Fi driver been started?
WIFI_NOMEM = 'Wi-Fi out of RAM - restart to fix'
