#!/bin/sh
# Builds ONE flashable image: MicroPython v1.29.0 + SnakeByte preinstalled.
#  - flash at 0x0 with esptool / web flasher / M5Burner, OR
#  - copy to the SD card and install with M5 Launcher (it reads the partition table inside).
# Layout: factory app 0x10000 (MicroPython) + "vfs" LittleFS 0x200000, 1MB (SnakeByte files).
set -e
cd "$(dirname "$0")/.."
FW=ESP32_GENERIC_S3-20260824-v1.29.0.bin
MP=tools/micropython/ports/unix/build-sim/micropython-sim
FS_SIZE=0x100000
mkdir -p tools/firmware release
[ -f "tools/firmware/$FW" ] || curl -L -o "tools/firmware/$FW" "https://micropython.org/resources/firmware/$FW"
tools/build.sh
printf '# boot.py - SnakeByte starts from main.py\n' > build/boot.py
"$MP" -X heapsize=24M tools/mkfsimg.py build tools/firmware/fs.img $FS_SIZE
"$MP" -X heapsize=24M tools/mkfsimg.py build tools/firmware/fs.img $FS_SIZE verify
python3 - "$FW" $FS_SIZE <<'PY'
import sys, struct, hashlib
fw = open('tools/firmware/' + sys.argv[1], 'rb').read()
fs_size = int(sys.argv[2], 0)
fs = open('tools/firmware/fs.img', 'rb').read()
assert len(fs) == fs_size
assert len(fw) <= 0x200000, 'firmware too big'
assert fw[0x8000:0x8002] == b'\xaa\x50', 'no partition table at 0x8000'

def table(entries):
    b = b''
    for name, t, st, off, size in entries:
        b += struct.pack('<2sBBII16sI', b'\xaa\x50', t, st, off, size, name.encode().ljust(16, b'\0'), 0)
    b += b'\xeb\xeb' + b'\xff' * 14 + hashlib.md5(b).digest()
    return b + b'\xff' * (0x1000 - len(b))

pt = table([
    ('nvs',      0x01, 0x02, 0x9000,   0x6000),
    ('phy_init', 0x01, 0x01, 0xf000,   0x1000),
    ('factory',  0x00, 0x00, 0x10000,  0x1f0000),
    ('vfs',      0x01, 0x83, 0x200000, fs_size),   # data/littlefs - MicroPython finds it by label
])
img = fw[:0x8000] + pt + fw[0x9000:]
img += b'\xff' * (0x200000 - len(img)) + fs
out = 'release/SnakeByte-CardputerADV-v1.0.bin'
open(out, 'wb').write(img)
print('wrote %s (%.2f MB) - flash at 0x0 or install with M5 Launcher' % (out, len(img) / 1048576))
PY
