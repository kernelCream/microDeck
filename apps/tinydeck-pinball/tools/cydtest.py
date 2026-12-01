"""Plays the Cardputer's part over the CYD's own USB (2 Mbaud): a ball flying round the upper table,
lamps cycling, the score display changing. Prints the CYD's frame rate. Usage: cydtest.py /dev/ttyUSB0 [secs]"""
import serial, struct, sys, time, math
port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 20
s = serial.Serial(port, 2000000, timeout=0)
NL = 33

def crc(b):
    c = 0xFFFF
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c

def frame(t, payload):
    body = bytes([t, len(payload) & 255, len(payload) >> 8]) + payload
    c = crc(body)
    return b"\xA5\x50" + body + bytes([c & 255, c >> 8])

def balls(bl, plunger=0, spin=0):
    p = struct.pack("<IBBHHH", int(time.time() * 1e6) & 0xFFFFFFFF, len(bl), 0, plunger, spin, 0)
    for i in range(4):
        x, y, vx, vy = bl[i] if i < len(bl) else (0, 0, 0, 0)
        p += struct.pack("<hhhh", int(x * 8), int(y * 8), int(vx), int(vy))
    return frame(0x02, p)

def dmd(score, ball, mode, text, sub, fr):
    p = struct.pack("<IBBBB", score, ball, 3, mode, fr) + text.encode()[:27].ljust(28, b"\0") + sub.encode()[:27].ljust(28, b"\0")
    return frame(0x04, p)

t0 = time.time(); x, y, vx, vy = 300.0, 200.0, 900.0, -600.0
buf = b""; fr = 0; last_dmd = 0; score = 0; lastl = 0
while time.time() - t0 < secs:
    t = time.time() - t0
    dt = 0.002
    vy += 1350 * dt; x += vx * dt; y += vy * dt
    if x < 90 or x > 500: vx = -vx; x = min(max(x, 90), 500)
    if y < 80: vy = abs(vy)
    if y > 430: vy = -1500 - 600 * math.sin(t); y = 430
    out = balls([(x, y, vx, vy)], int(500 + 500 * math.sin(t)), int(t * 30000) & 0xFFFF)
    if t - lastl > 0.016:
        lastl = t
        lv = bytes([int(7.5 + 7.5 * math.sin(t * 4 - i * 0.6)) for i in range(NL)]) + bytes([15])
        out += frame(0x03, lv)
    if t - last_dmd > 1.5:
        last_dmd = t; fr = (fr + 1) & 255; score += 12340
        msgs = [(0, "", ""), (2, "JACKPOT", "75,000"), (1, "LOCK IS LIT", "SHOOT THE BLACK HOLE"), (4, "NEBULA", "")]
        m = msgs[fr % 4]
        out += dmd(score, 2, m[0], m[1], m[2], fr)
        out += frame(0x05, struct.pack("<hhiB3x", int(x), int(y) - 20, 2500, fr % 4))
    s.write(out)
    rx = s.read(256)
    buf += rx
    while b"\xA5\x50\x43" in buf:
        i = buf.index(b"\xA5\x50\x43")
        if len(buf) < i + 12: break
        fps, nr, us = buf[i + 5], struct.unpack("<H", buf[i + 6:i + 8])[0], struct.unpack("<H", buf[i + 8:i + 10])[0]
        print("CYD: %d fps, %d rects a frame, %d us a frame" % (fps, nr, us))
        buf = buf[i + 12:]
    time.sleep(0.002)
