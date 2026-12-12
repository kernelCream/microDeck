#!/usr/bin/env python3
"""Talk to Rally C5's test console over USB (no finger needed).

    c5.py shot out.png            save what the screen shows
    c5.py stat                    fps, physics time, the car, the touch panel
    c5.py tap X Y | hold X Y MS | swipe X0 Y0 X1 Y1 MS | skipcal | boot
    c5.py log SECONDS             print the log for a while

Screen coordinates are the landscape screen, 320 x 240. Needs pyserial.
"""
import struct
import sys
import time
import zlib

import serial

PORT = "/dev/ttyACM0"


def png(path, w, h, rgb):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def open_port():
    # pyserial's defaults keep DTR and RTS both up: clearing them one at a time resets the C5
    return serial.Serial(PORT, 115200, timeout=0.2, write_timeout=2)


def shot(s, path):
    s.reset_input_buffer()
    s.write(b"shot\n")
    t0 = time.time()
    buf = b""
    while b"END" not in buf and time.time() - t0 < 20:
        buf += s.read(65536)
    text = buf.decode("ascii", "replace")
    i = text.find("SHOT ")
    if i < 0:
        sys.exit("no picture came back")
    lines = text[i:].replace("\r", "").split("\n")
    w, h = map(int, lines[0].split()[1:3])
    rows = [l for l in lines[1:1 + h]]
    rgb = bytearray()
    for l in rows:
        d = bytes.fromhex(l[:w * 4])
        for k in range(0, len(d), 2):
            v = d[k] << 8 | d[k + 1]
            r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
            rgb += bytes(((r * 255) // 31, (g * 255) // 63, (b * 255) // 31))
    png(path, w, h, bytes(rgb))
    print("saved", path)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    s = open_port()
    cmd = sys.argv[1]
    if cmd == "shot":
        shot(s, sys.argv[2] if len(sys.argv) > 2 else "shot.png")
    elif cmd == "log":
        t0 = time.time()
        while time.time() - t0 < float(sys.argv[2]):
            sys.stdout.write(s.read(4096).decode("utf8", "replace"))
    else:
        s.reset_input_buffer()
        s.write((" ".join(sys.argv[1:]) + "\n").encode())
        t0 = time.time()
        out = b""
        while time.time() - t0 < 3:
            out += s.read(4096)
            if b"\n" in out and (b"ok" in out or b"stat" in out or b"?" in out):
                break
        sys.stdout.write(out.decode("utf8", "replace"))


if __name__ == "__main__":
    main()
