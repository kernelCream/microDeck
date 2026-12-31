#!/usr/bin/env python3
"""Tandem started from one of microDeck Home's slots (tools/pack.sh), in the emulator, with Home's own partition table and
its shared "storage" never used, holding Deck Link's chats, or holding something else.
    QEMU=... MKLITTLEFS=... trial.py FOLDER"""
import binascii, os, re, struct, subprocess, sys, threading
from emu import *
OFF, SIZE, APP = 0xE10000, 0x1F0000, 0x410000
W = sys.argv[1]; MK = os.environ.get("MKLITTLEFS", "mklittlefs")

def image1():   # Core 1 as Home starts it: from the slot "sd"
    b = HERE + "/../../cardputer/build-qemu"; f = bytearray(b"\xff" * 0x800000)
    put = lambda o, x: f.__setitem__(slice(o, o + len(x)), x)
    put(0, open(b + "/bootloader/bootloader.bin", "rb").read())
    put(0x8000, subprocess.run([sys.executable, os.environ["IDF_PATH"] + "/components/partition_table/gen_esp32part.py", "-q", HERE + "/../../../../home/tinydeck-home/cardputer/partitions.csv", "-"], capture_output=True).stdout)
    app = open(b + "/tandem_core1.bin", "rb").read(); put(0x10000, app); put(0x390000, app)
    seq = struct.pack("<I", 3); put(0xE000, seq + b"\xff" * 20 + struct.pack("<I", 2) + struct.pack("<I", binascii.crc32(seq, 0xFFFFFFFF) & 0xFFFFFFFF))
    return bytes(f)
def boots(p): return len(re.findall("rst:0x", open(p, errors="replace").read()))
def split(name, port, act):   # both cores from Home's slots; then something happens to one of them
    d = f"{W}/{name}"; os.makedirs(d, exist_ok=True)
    open(d + "/flash.bin", "wb").write(image(b"")); open(d + "/flash1.bin", "wb").write(image1())
    e = Emu(d, keep=True, port=port, both=True); r = []
    try:
        e.login(); time.sleep(2); a, b = boots(d + "/console.txt"), boots(d + "/console1.txt"); act(e); t = time.time()
        while time.time() - t < 25 and ((e.q.poll() is None and boots(d + "/console.txt") == a) or (e.c1.poll() is None and boots(d + "/console1.txt") == b)): time.sleep(0.2)
        r.append("Core 2 restarted: %s, Core 1 restarted: %s, after %.0f s" % (boots(d + "/console.txt") > a, boots(d + "/console1.txt") > b, time.time() - t))
    except Exception as x: r.append("!! " + str(x)[-600:])
    finally: e.close()
    for n in ("flash", "flash1"): f = open(f"{d}/{n}.bin", "rb").read(); r.append(n + (" next start: Home" if f[0xE000:0xE004] == b"\xff" * 4 and f[0xF000:0xF004] == b"\xff" * 4 else " next start: NOT Home"))
    print(f"{name}: " + " | ".join(r), flush=True)

def image(storage):
    f = bytearray(b"\xff" * 0x1000000)
    put = lambda o, b: f.__setitem__(slice(o, o + len(b)), b)
    put(0, open(B + "/bootloader/bootloader.bin", "rb").read())
    pt = subprocess.run([sys.executable, os.environ["IDF_PATH"] + "/components/partition_table/gen_esp32part.py", "-q", HERE + "/../../../../home/tinydeck-home/cyd/partitions_s3.csv", "-"], capture_output=True).stdout
    assert len(pt) > 1000, "no partition table"
    put(0x8000, pt)
    app = open(B + "/tandem_core2.bin", "rb").read(); assert len(app) <= 0x200000, "it doesn't fit the slot"
    put(APP, app), put(0x10000, app)   # Home's own slot needs a program in it, or it can't be chosen
    seq = struct.pack("<I", 3)   # the third of the app slots: app0
    put(0xE000, seq + b"\xff" * 20 + struct.pack("<I", 2) + struct.pack("<I", binascii.crc32(seq, 0xFFFFFFFF) & 0xFFFFFFFF))
    put(OFF, storage)
    return bytes(f)

def lfs(img, path): return subprocess.run([W + "/lfsread", img, path], capture_output=True).stdout
def run(name, storage, port, ok):
    d = f"{W}/{name}"; os.makedirs(d, exist_ok=True)
    open(d + "/flash.bin", "wb").write(image(storage)); e = Emu(d, keep=True, port=port); r = []
    try:
        if ok:
            e.login(); r += [e.sh("echo trial > ~/t.txt; cat ~/t.txt")[0], e.sh("df -h / | tail -1")[0]]; e.sh("sync")
        else: time.sleep(8); r.append("it started anyway" if "login" in e.buf else "stopped")
    except Exception as x: r.append("!! " + str(x)[-600:])
    finally: e.close()
    f = open(d + "/flash.bin", "rb").read()
    r.append("next start: Home" if f[0xE000:0xE004] == b"\xff" * 4 and f[0xF000:0xF004] == b"\xff" * 4 else "next start: NOT Home")
    open(d + "/after.lfs", "wb").write(f[OFF:OFF + SIZE])
    if storage and not ok: r.append("storage untouched" if f[OFF:OFF + SIZE] == storage else "STORAGE CHANGED")
    if storage and ok:
        same = all(lfs(d + "/after.lfs", "/dl/" + n) == open(f"{W}/chats/dl/{n}", "rb").read() for n in os.listdir(W + "/chats/dl"))
        r.append("chats untouched" if same else "CHATS CHANGED")
    if ok: r.append("as Deck Link would see it: " + lfs(d + "/after.lfs", "/").decode().strip().replace("\n", " "))
    print(f"{name}: " + " | ".join(r), flush=True)

L = HERE + "/../../cyd/components/littlefs/src/littlefs"
subprocess.run(["gcc", "-O1", "-w", "-DLFS_NAME_MAX=64", "-DLFS_NO_DEBUG", "-DLFS_NO_WARN", "-I" + L, "-o", W + "/lfsread", HERE + "/lfsread.c", L + "/lfs.c", L + "/lfs_util.c"], check=True)
os.makedirs(W + "/chats/dl", exist_ok=True)
for n in ("contacts.bin", "room.bin", "aabbccddeeff.bin"): open(f"{W}/chats/dl/{n}", "wb").write(os.urandom(5000))
subprocess.run([MK, "-c", W + "/chats", "-b", "4096", "-p", "256", "-s", str(SIZE), W + "/chats.lfs"], check=True, capture_output=True)
T = [threading.Thread(target=run, args=a) for a in (("blank", b"", 5570, True), ("chats", open(W + "/chats.lfs", "rb").read(), 5580, True), ("other", os.urandom(SIZE), 5590, False))]
T += [threading.Thread(target=split, args=a) for a in (
    ("reboot typed", 5600, lambda e: e.type("sudo reboot\n")),
    ("Core 1 gone", 5610, lambda e: e.c1.kill()), ("Core 2 gone", 5620, lambda e: e.q.kill()))]
[t.start() for t in T]; [t.join() for t in T]
