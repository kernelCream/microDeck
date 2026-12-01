"""Stands in for the Cardputer on the CYD's own USB and photographs every screen.
Usage: cydshots.py /dev/ttyUSB0 outdir     (the Cardputer must be unplugged from the CYD)"""
import serial, struct, sys, time, os, random, math
from PIL import Image

port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
out = sys.argv[2] if len(sys.argv) > 2 else "shots"
os.makedirs(out, exist_ok=True)
s = serial.Serial(port, 2000000, timeout=0.05)


def crc(b):
    c = 0xFFFF
    for x in b:
        c ^= x << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def send(t, payload=b""):
    body = bytes([t, len(payload) & 255, len(payload) >> 8]) + payload
    c = crc(body)
    s.write(b"\xA5\x47" + body + bytes([c & 255, c >> 8]))


def glob(bpm=112, pattern=0, playing=1, sel=0, mute=0, solo=0):
    g = [bpm, 20, 9, 0, 0, pattern, pattern, playing, 0, sel, mute, solo, 128, 128, 0, 80, 0, 0, 4, 4, 4] + [0] * 6
    send(0x02, bytes(g))


def pattern(i):
    st = [[(0, 0)] * 16 for _ in range(8)]
    for k in (0, 4, 8, 12): st[0][k] = (1 | (2 if k == 0 else 0), 0)
    for k in (4, 12): st[1][k] = (1, 0)
    st[2][12] = (1, 0); st[2][14] = (1 | 8, 0)
    for k in range(0, 16, 2): st[3][k] = (1 | (2 if k % 4 == 2 else 0), 0)
    for k in (3, 7, 11): st[4][k] = (1, 0)
    for k, n in ((0, 0), (3, 0), (6, 4), (8, 3), (10, 2), (14, 4)): st[5][k] = (1 | (16 if k == 6 else 0), n)
    for k, n in ((2, 7), (5, 9), (9, 8), (13, 11)): st[6][k] = (1, n)
    for k, n in ((0, 0), (8, 5)): st[7][k] = (1, n)
    b = bytes([i])
    for t in range(8):
        for f, n in st[t]: b += bytes([f, n])
    send(0x03, b)


def params():
    lv = (110, 96, 84, 70, 90, 100, 80, 60)
    send(0x04, bytes(sum(([64, 70, 60, 50, 40, 30, 20, v] for v in lv), [])))


def quest(mode, phase=0, lesson=3, views=15, tracks=0xFF, hl=0, progress=0, stars=0, goal="", unlock=""):
    q = struct.pack("<12B4H48s32s", mode, phase, lesson, views, tracks, hl, progress, 1, 3, stars, 2, 7,
                    1450, 120, 1200, 2000, goal.encode()[:47], unlock.encode()[:31])
    send(0x0A, q)


def meters(t):
    lv = bytes([int(120 + 120 * abs(math.sin(t * 3 + i))) for i in range(8)]) + bytes([200])
    bands = bytes([int(60 + 180 * abs(math.sin(t * 2 + b * 0.5)) * (1 - b / 24)) for b in range(16)])
    send(0x07, lv + bands)


def play(step):
    send(0x06, bytes([step, 0, 0xFF if step % 4 == 0 else 0x0A, 0]))


def shot(name):
    s.reset_input_buffer()
    send(0x7E, bytes([1]))
    buf = b""
    t0 = time.time()
    while time.time() - t0 < 5:
        buf += s.read(65536)
        if time.time() - t0 > 1.2 and not s.in_waiting:
            time.sleep(0.2)
            if not s.in_waiting:
                break
    rows = {}
    i = 0
    while True:
        i = buf.find(b"RW", i)
        if i < 0 or i + 4 + 640 > len(buf):
            break
        y = buf[i + 2] | buf[i + 3] << 8
        data = buf[i + 4:i + 4 + 640]
        nxt = buf.find(b"RW", i + 4)
        if y < 240 and (nxt < 0 or nxt >= i + 4 + 640):
            rows[y] = data
            i += 4 + 640
        else:
            i += 2
    if not rows:
        print("no screenshot for", name)
        return
    im = Image.new("RGB", (320, 240))
    data = []
    last = bytes(640)
    for y in range(240):
        px = rows.get(y, last)
        last = px
        for k in range(0, 640, 2):
            v = px[k] << 8 | px[k + 1]
            data.append(((v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3))
    im.putdata(data)
    im.save(os.path.join(out, name + ".png"))
    print("saved", name, "rows", len(rows))


def settle(secs, live=True):
    t0 = time.time()
    k = 0
    while time.time() - t0 < secs:
        if live:
            meters(time.time())
            play(k % 16)
        k += 1
        s.read(4096)
        time.sleep(0.03)


time.sleep(1.5)
s.read(100000)
send(0x01, bytes([1]))
glob(); pattern(0); params()
quest(4)                     # studio
settle(1.0)
send(0x7E, bytes([2, 0])); settle(0.6); shot("1_beat")
glob(sel=5); settle(0.3)
send(0x7E, bytes([2, 1])); settle(0.6); shot("2_note")
send(0x7E, bytes([2, 2])); settle(0.6); shot("3_fx")
send(0x7E, bytes([2, 3])); settle(0.6); shot("4_mix")
send(0x7E, bytes([2, 0])); glob(sel=0, mute=0b100)
send(0x09, b"Pattern B queued")
settle(0.4); shot("5_toast")
quest(0); settle(0.8, False); shot("6_home")
send(0x0C, bytes([3, 3, 2, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]))
quest(1, lesson=6); settle(0.8, False); shot("7_map")
send(0x0B, struct.pack("<8H", 0, 0x1010, 0, 0, 0, 0, 0, 0) + bytes(16))
quest(2, phase=1, lesson=2, views=1, tracks=0b11, hl=2, progress=55, goal="Put a SNARE on beats 2 and 4")
send(0x7E, bytes([2, 0])); settle(0.8); shot("8_lesson")
quest(3, phase=0, lesson=2, stars=2, goal="The Snare: nailed it!", unlock="Clap track")
settle(2.2, False); shot("9_done")
quest(5, phase=2, lesson=1); settle(0.8); shot("10_listen")
quest(4); settle(0.3)
