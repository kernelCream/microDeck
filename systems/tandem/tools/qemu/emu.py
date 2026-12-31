#!/usr/bin/env python3
"""Starts Core 2's firmware in Espressif's emulator with the PC's Core 1 on its link, for scripts:
    e = Emu(folder); e.wait("text", secs); e.type("ls\\n"); e.sh("uname -a"); e.shot("a.png"); e.key(20); e.low("b.png")
QEMU is $QEMU, or qemu-system-xtensa from ESP-IDF's tools. No network: the emulator gets none."""
import os, re, socket, struct, subprocess, sys, threading, time, zlib
HERE = os.path.dirname(os.path.abspath(__file__))
B = os.path.join(HERE, "../../cyd/build-qemu")

def png(path, px, w, h):
    raw = b"".join(b"\0" + b"".join(bytes(((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31)) for c in px[y * w:(y + 1) * w]) for y in range(h))
    ch = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw)) + ch(b"IEND", b""))

class Emu:
    def __init__(self, d, keep=False, port=5570, both=False):   # both: Core 1's firmware too, emulated
        os.makedirs(d + "/sd", exist_ok=True)
        if not keep or not os.path.exists(d + "/flash.bin"):
            open(d + "/flash.bin", "wb").write(open(B + "/flash.bin", "rb").read())
        ef = bytearray(1024); ef[38] = 0x0C   # chip revision 0.3
        open(d + "/efuse.bin", "wb").write(ef)
        self.q = subprocess.Popen([os.environ.get("QEMU", "qemu-system-xtensa"), "-M", "esp32s3", "-accel", "tcg,thread=single", "-m", "8M",   # with two threads it corrupts its own memory now and then
            "-drive", f"file={d}/flash.bin,if=mtd,format=raw", "-drive", f"file={d}/efuse.bin,if=none,format=raw,id=efuse",
            "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse", "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
            *os.environ.get("QEMU_MORE", "").split(), "-nic", "none", "-display", "none", "-monitor", "none",
            "-serial", f"tcp:127.0.0.1:{port},server=on,wait=off,nodelay=on", "-serial", f"tcp:127.0.0.1:{port + 1},server=on,wait=on,nodelay=on"], stdin=subprocess.DEVNULL, stderr=open(d + "/qemu.log", "w"))
        if both:
            time.sleep(0.3)
            if not keep or not os.path.exists(d + "/flash1.bin"):
                open(d + "/flash1.bin", "wb").write(open(HERE + "/../../cardputer/build-qemu/flash.bin", "rb").read())
            open(d + "/efuse1.bin", "wb").write(ef)
            self.c1 = subprocess.Popen([os.environ.get("QEMU", "qemu-system-xtensa"), "-M", "esp32s3", "-accel", "tcg,thread=single", "-drive", f"file={d}/flash1.bin,if=mtd,format=raw", "-drive", f"file={d}/efuse1.bin,if=none,format=raw,id=efuse",
                "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse", "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true", "-nic", "none", "-display", "none", "-monitor", "none",
                "-serial", f"file:{d}/console1.txt", "-serial", f"tcp:127.0.0.1:{port + 1},server=off,nodelay=on"], stdin=subprocess.DEVNULL, stderr=open(d + "/qemu1.log", "w"))
        else: self.c1 = subprocess.Popen([B + "/core1d", str(port + 1), d + "/sd"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.buf, self.at, self.lk = "", 0, threading.Lock()
        for _ in range(100):
            try: self.s = socket.create_connection(("127.0.0.1", port), 1); break
            except OSError: time.sleep(0.05)
        self.s.settimeout(None)
        self.log = open(d + "/console.txt", "w")
        threading.Thread(target=self._read, daemon=True).start()
    def _read(self):
        while True:
            b = self.s.recv(65536)
            if not b: return
            t = b.decode("utf-8", "replace")
            with self.lk: self.buf += t
            self.log.write(t); self.log.flush()
    def wait(self, pat, secs=10):
        t0 = time.time()
        while time.time() - t0 < secs:
            with self.lk: m = re.compile(pat).search(self.buf, self.at)
            if m: r = self.buf[self.at:m.end()]; self.at = m.end(); return r
            if re.search(r"Guru Meditation|abort\(\) was called|CORRUPT HEAP|stack overflow|assert failed", self.buf[self.at:]): time.sleep(1.5); raise RuntimeError("it crashed:\n" + self.buf[self.at:][-3500:])
            time.sleep(0.02)
        raise TimeoutError(f"no {pat!r}; got:\n" + self.buf[self.at:][-1500:])
    def type(self, t): self.s.sendall(t.encode())
    def sh(self, cmd, secs=15):
        self.n = getattr(self, "n", 0) + 1
        self.type(f"{cmd}; echo \"@$?@{self.n}\"\n")
        r = self.wait(rf"\n?@(\d+)@{self.n}\r?\n", secs)
        r = re.sub(r"\x1b\[[0-9;?]*[a-zA-Z]", "", r).replace("\r", "")
        i = r.find(f"@{self.n}\"\n")
        return (r[i + len(f"@{self.n}\"\n"):] if i >= 0 else r).rsplit("@", 2)[0].rstrip("\n"), int(re.search(rf"@(\d+)@{self.n}\n?$", r).group(1))
    def login(self, secs=40):
        t0 = time.time()
        while True:   # Enter, until somebody is there
            self.type("\n")
            try: self.wait("login: ", 1.5); break
            except TimeoutError:
                if time.time() - t0 > secs: raise
        self.type("deck\n"); self.wait(r"\$ ", 20)
        return time.time() - t0
    def shot(self, path):
        self.s.sendall(b"\x1d")
        self.wait(r"@@PICTURE \d+\r?\n", 5)
        self.wait(r"(?:[0-9a-f]{1280}\r?\n){240}", 30)
        hexs = "".join(re.findall(r"[0-9a-f]{1280}", self.buf[self.buf.rfind("@@PICTURE", 0, self.at):self.at]))
        png(path, [int(hexs[i:i + 4], 16) for i in range(0, 320 * 240 * 4, 4)], 320, 240)
    def touch(self, d, x, y): self.s.sendall(f"\x1c{int(d)} {x} {y}\n".encode())
    def tap(self, x, y): self.touch(1, x, y); time.sleep(0.12); self.touch(0, x, y); time.sleep(0.4)
    def one(self, l): self.c1.stdin.write(l + "\n"); self.c1.stdin.flush(); self.c1.stdout.readline()
    def key(self, *ks):
        for k in ks: self.one(f"down {k}"); time.sleep(0.05)
        for k in ks[::-1]: self.one(f"up {k}"); time.sleep(0.05)
    def low(self, path): self.one("low " + path)
    def close(self):
        for p in (self.q, self.c1): p.kill(); p.wait()
