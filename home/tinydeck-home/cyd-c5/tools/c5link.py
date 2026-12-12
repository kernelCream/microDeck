#!/usr/bin/env python3
"""Play the Cardputer for TinyDeck Home on the CYD-C5, over its USB port (no Cardputer needed).

    c5link.py page <page> [sel] [out.png]   put the CYD on a page (fakecp's pages), save a screenshot
    c5link.py tap X Y                       tap the screen; prints the link frames the CYD answers with
    c5link.py info                          memory and link counters
    c5link.py upload FILE.bin               send a CYD half into the "sd" slot, as the Cardputer does

Needs pyserial, and tools/build/fakecp (built by this script with g++).
"""
import os
import struct
import subprocess
import sys
import time
import zlib

import serial

PORT = "/dev/ttyACM0"
HERE = os.path.dirname(os.path.abspath(__file__))
SHARED = os.path.join(HERE, "..", "..", "shared")
FAKECP = os.path.join(HERE, "build", "fakecp")
NAMES = {0x40: "REQ", 0x41: "TOUCH", 0x42: "YSTAT", 0x43: "YAPS", 0x44: "YCHAN", 0x45: "YBT", 0x46: "LAUNCH_OK",
         0x47: "SD_ACK", 0x48: "YSYS", 0x49: "YCHIP"}


def build_fakecp():
    src = os.path.join(HERE, "fakecp.cpp")
    if not os.path.exists(FAKECP) or os.path.getmtime(FAKECP) < os.path.getmtime(src):
        os.makedirs(os.path.dirname(FAKECP), exist_ok=True)
        subprocess.check_call(["g++", "-std=c++17", "-O1", "-I", SHARED, "-o", FAKECP, src])


def frames(page, sel):
    build_fakecp()
    return subprocess.check_output([FAKECP, page, str(sel)])


def parse(buf):
    """link frames in a byte stream (CRC checked): [(type, payload)]"""
    out, i = [], 0
    while True:
        i = buf.find(b"\xa5\x48", i)
        if i < 0 or i + 5 > len(buf):
            return out
        t, n = buf[i + 2], buf[i + 3] | buf[i + 4] << 8
        end = i + 5 + n + 2
        if n > 512 or end > len(buf):
            i += 1
            continue
        body = buf[i + 2:i + 5 + n]
        crc = 0xFFFF
        for b in body:
            crc ^= b << 8
            for _ in range(8):
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
        if buf[end - 2] | buf[end - 1] << 8 == crc:
            out.append((t, buf[i + 5:i + 5 + n]))
            i = end
        else:
            i += 1


def png(path, w, h, rgb):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def shot(s, path):
    s.reset_input_buffer()
    s.write(b"\nshot\n")
    t0, buf = time.time(), b""
    while b"\nEND" not in buf and time.time() - t0 < 20:
        buf += s.read(65536)
    text = buf.decode("latin-1")
    i = text.find("SHOT 320 240")
    if i < 0:
        sys.exit("no picture came back")
    # link frames can land between the rows: keep only whole rows of hex
    rows = [l for l in text[i:].replace("\r", "\n").split("\n") if len(l) == 1280 and all(c in "0123456789abcdef" for c in l)][:240]
    if len(rows) < 240:
        sys.exit("the picture came back broken (%d rows)" % len(rows))
    rgb = bytearray()
    for l in rows:
        d = bytes.fromhex(l[:1280])
        for k in range(0, len(d), 2):
            v = d[k] << 8 | d[k + 1]
            rgb += bytes((((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
    png(path, 320, 240, bytes(rgb))
    print("saved", path)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    s = serial.Serial(PORT, 115200, timeout=0.2, write_timeout=2)   # default DTR/RTS: no reset
    cmd = sys.argv[1]
    if cmd == "page":
        page = sys.argv[2] if len(sys.argv) > 2 else "home"
        sel = int(sys.argv[3]) if len(sys.argv) > 3 else 0
        f = frames(page, sel)
        for _ in range(3):   # a few times over a second, as the Cardputer keeps talking
            s.write(f)
            time.sleep(0.4)
        got = parse(s.read(65536))
        print("CYD said:", ", ".join(sorted({NAMES.get(t, hex(t)) for t, _ in got})) or "nothing")
        for t, p in got:
            if t == 0x42 and len(p) >= 22:   # ChipInfo: cpu[2], heap, heap_min, temp, uptime, fps
                cpu0, cpu1, heap, hmin, temp, up, fps = struct.unpack_from("<BBxxIIhxxIH", p)
                print("CYD status: ui busy %d%%, %d fps, heap %d KB (min %d), %.1f C, up %d s" % (cpu1, fps, heap // 1024, hmin // 1024, temp / 10, up))
            if t == 0x49 and len(p) >= 8:   # CydChip
                kind, cores, psram, slot = struct.unpack_from("<BBHI", p)
                print("CYD chip: %s, %d core(s), %d MB PSRAM, sd slot %d KB" % (["classic ESP32", "ESP32-C5"][kind] if kind < 2 else kind, cores, psram, slot // 1024))
        shot(s, sys.argv[4] if len(sys.argv) > 4 else f"{page}_{sel}.png")
    elif cmd == "tap":
        s.write(frames("home", 0))
        time.sleep(0.3)
        s.reset_input_buffer()
        s.write(f"\ntap {sys.argv[2]} {sys.argv[3]}\n".encode())
        time.sleep(0.8)
        for t, p in parse(s.read(65536)):
            if t == 0x41:
                print("TOUCH page %d action %d index %d" % (p[0], p[1], p[2]))
    elif cmd == "info":
        s.write(b"\ninfo\n")
        time.sleep(0.5)
        print(s.read(4096).decode("latin-1").strip())


if __name__ == "__main__" and not (len(sys.argv) > 1 and sys.argv[1] == "upload"):
    main()


def upload(s, path):
    """send a CYD half into the "sd" slot the way the Cardputer does (L_SD_BEGIN / DATA / END)"""
    import binascii
    data = open(path, "rb").read()
    crc = binascii.crc32(data) & 0xFFFFFFFF
    f = frames("home", 0)
    s.write(f)
    time.sleep(0.3)

    def frame(t, p=b""):
        body = bytes([t, len(p) & 255, len(p) >> 8]) + p
        c = 0xFFFF
        for b in body:
            c ^= b << 8
            for _ in range(8):
                c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
        return b"\xa5\x48" + body + bytes([c & 255, c >> 8])

    def ack(timeout):
        t0, buf = time.time(), b""
        while time.time() - t0 < timeout:
            buf += s.read(4096)
            for t, p in parse(buf):
                if t == 0x47:
                    return p[0], struct.unpack_from("<I", p, 1)[0]
        return None, 0

    st = ["FAIL", "READY", "HAVE", "RESYNC", "DONE"]
    s.reset_input_buffer()
    s.write(frame(0x10, struct.pack("<II", len(data), crc)))
    a, off = ack(15)
    print("BEGIN ->", st[a] if a is not None else "nothing", off)
    if a != 1:
        return
    t0 = time.time()
    off = 0
    while off < len(data):
        end = min((off // 4096 + 1) * 4096, len(data))
        for o in range(off, end, 480):
            s.write(frame(0x11, struct.pack("<I", o) + data[o:min(o + 480, end)]))
        a, noff = ack(3)
        if a is None or a == 0:
            print("DATA at", off, "->", st[a] if a is not None else "nothing")
            return
        off = noff
    s.write(frame(0x12))
    a, off = ack(8)
    print("END ->", st[a] if a is not None else "nothing", "%d B in %.1f s" % (len(data), time.time() - t0))


if __name__ == "__main__" and len(sys.argv) > 2 and sys.argv[1] == "upload":
    upload(serial.Serial(PORT, 115200, timeout=0.05, write_timeout=5), sys.argv[2])
