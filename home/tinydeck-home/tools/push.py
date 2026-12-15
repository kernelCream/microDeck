#!/usr/bin/env python3
"""Sends files onto the Cardputer's SD card over USB, while TinyDeck Home is running.
   tools/push.py FOLDER [port]     FOLDER's contents go to the card's root (release/sdcard -> /tinydeck/...)"""
import os, sys, time, serial

def crc16(b, c=0xFFFF):
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c

def frame(cmd, payload):
    body = bytes([cmd, len(payload) & 0xFF, len(payload) >> 8]) + payload
    c = crc16(body)
    return b'\xA5\x55' + body + bytes([c & 0xFF, c >> 8])

class Link:
    """The USB port opened raw: pyserial's open can tip the ESP32-S3 into its download mode, so the
    control lines are cleared by hand (RTS first, then DTR) before anything is sent."""
    def __init__(self, port):
        self.buf = b''
        if os.name == 'nt':   # Windows (COMn): pyserial, with DTR and RTS low before the port opens
            self.s = serial.Serial()
            self.s.port, self.s.baudrate, self.s.timeout = port, 115200, 0.05
            self.s.write_timeout = 3   # an app that isn't Home doesn't read the USB port: say so, don't hang
            self.s.dtr = self.s.rts = False
            self.s.open()
            return
        import termios, fcntl, struct
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        TIOCMBIC, TIOCM_RTS, TIOCM_DTR = 0x5417, 0x004, 0x002
        fcntl.ioctl(self.fd, TIOCMBIC, struct.pack('I', TIOCM_RTS))
        fcntl.ioctl(self.fd, TIOCMBIC, struct.pack('I', TIOCM_DTR))
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = 0; attrs[1] = 0; attrs[3] = 0          # raw: no echo, no line editing
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        self.buf = b''
        class S:
            pass
        self.s = S()
        self.s.write = lambda b: self._write(b)
        self.s.read = lambda n: self._read(n)
    def _write(self, b):
        while b:
            try:
                k = os.write(self.fd, b)
                b = b[k:]
            except BlockingIOError:
                time.sleep(0.001)
    def _read(self, n):
        import select
        r, _, _ = select.select([self.fd], [], [], 0.05)
        if not r: return b''
        try: return os.read(self.fd, n)
        except BlockingIOError: return b''
    def call(self, cmd, payload, wait=5.0):
        for attempt in range(4):
            try:
                self.s.write(frame(cmd, payload))
            except serial.SerialTimeoutException:
                raise SystemExit('the Cardputer is not reading USB: go back to TinyDeck Home (hold G0 2 s), then try again')
            t0 = time.time()
            while time.time() - t0 < wait:
                self.buf += self.s.read(256)
                i = self.buf.find(b'\xA5\x56')
                if i >= 0 and len(self.buf) >= i + 7:
                    st, v = self.buf[i + 2], int.from_bytes(self.buf[i + 3:i + 7], 'little')
                    self.buf = self.buf[i + 7:]
                    return st, v
            print('  (no answer, again)')
        raise SystemExit('the Cardputer is not answering: is TinyDeck Home running (on its home screen)?')

def main():
    src = sys.argv[1]
    port = sys.argv[2] if len(sys.argv) > 2 else '/dev/ttyACM0'
    L = Link(port)
    files = []
    for root, _, names in os.walk(src):
        for n in sorted(names):
            p = os.path.join(root, n)
            files.append((p, os.path.relpath(p, src).replace(os.sep, '/')))
    total = sum(os.path.getsize(p) for p, _ in files)
    sent, t0 = 0, time.time()
    for p, rel in files:
        st, _ = L.call(1, rel.encode())
        if st != 1: raise SystemExit('could not create %s on the card (is the card in?)' % rel)
        data = open(p, 'rb').read()
        for i in range(0, len(data), 4096):
            st, n = L.call(2, data[i:i + 4096])
            if st != 1: raise SystemExit('write failed in %s' % rel)
            sent += len(data[i:i + 4096])
            print('\r  %-40s %3d%%  (%d KB/s)' % (rel, sent * 100 // total, sent / 1024 / max(0.01, time.time() - t0)), end='', flush=True)
        st, n = L.call(3, b'')
        if st != 1 or n != len(data): raise SystemExit('\n%s: only %d of %d bytes arrived' % (rel, n, len(data)))
    print('\ndone: %d files, %d KB in %.1f s' % (len(files), total // 1024, time.time() - t0))

main()
