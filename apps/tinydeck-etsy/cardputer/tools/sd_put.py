"""Copy a file onto the Cardputer's SD card over USB (while the Etsy firmware runs).

Usage:
    python tools/sd_put.py                       # newest dist/EtsyCardputer-*.bin -> SD root
    python tools/sd_put.py some.bin /apps/some.bin

M5Launcher installs apps from .bin files on the SD card, so this is how a new
build gets there without taking the card out.

Needs: pyserial (pip install pyserial)
"""
import struct
import sys
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from etsy_setup import command, find_port, open_device, wait_for_device  # noqa: E402

CHUNK = 1024  # must match the firmware's buffer


def main():
    project = Path(__file__).resolve().parent.parent
    if len(sys.argv) > 1:
        src = Path(sys.argv[1])
    else:
        builds = sorted((project / "dist").glob("EtsyCardputer-*.bin"), key=lambda p: p.stat().st_mtime)
        if not builds:
            sys.exit("No dist/EtsyCardputer-*.bin yet. Build first: python -m platformio run")
        src = builds[-1]
    dest = sys.argv[2] if len(sys.argv) > 2 else "/" + src.name
    data = src.read_bytes()

    port = find_port(None)
    dev = open_device(port)
    print(f"Cardputer on {port}: {wait_for_device(dev)}")
    resp = command(dev, f"SDPUT {dest} {len(data)}", "READY", timeout=10)
    if resp != "READY":
        sys.exit(f"Device refused: {resp}")

    start = time.time()
    resent = 0
    for off in range(0, len(data), CHUNK):
        want = f"ACK {min(off + CHUNK, len(data))}"
        chunk = data[off:off + CHUNK]
        frame = b"SD" + struct.pack("<HII", len(chunk), off, zlib.crc32(chunk)) + chunk
        dev.write(frame)
        end = time.time() + 10
        while True:
            line = dev.readline().decode(errors="replace").strip()
            if line == want:
                break
            if line == f"NAK {off}":  # the chunk got lost on the way: send it again
                resent += 1
                dev.write(frame)
                end = time.time() + 10
                continue
            if line.startswith("ERR") or time.time() > end:
                sys.exit(f"\nTransfer failed: {line or 'no answer'}")
        if off // CHUNK % 64 == 0:
            print(f"\r  {off * 100 // len(data):3d}%", end="", flush=True)
    end = time.time() + 15
    line = ""
    while time.time() < end and not line.startswith(("OK", "ERR")):
        line = dev.readline().decode(errors="replace").strip()
    expected = f"OK {zlib.crc32(data):08x}"
    if line != expected:
        sys.exit(f"\nThe file didn't arrive intact ({line or 'no answer'}, expected {expected}).")
    print(f"\r  100% - {len(data) / 1024:.0f} KB in {time.time() - start:.1f} s, checksum OK"
          + (f", {resent} lost chunks resent" if resent else ""))
    print(f"Saved on the SD card as {dest}")


if __name__ == "__main__":
    main()
