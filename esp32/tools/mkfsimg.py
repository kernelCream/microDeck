# Builds a LittleFS image of the SnakeByte files, in exactly the format MicroPython's
# ESP32 port mounts at boot. Runs under the MicroPython unix port (same LittleFS code
# as the device):  micropython -X heapsize=24M tools/mkfsimg.py <srcdir> <out.img> <size> [verify]
import os, sys, vfs

SRC, OUT = sys.argv[1], sys.argv[2]
SIZE = int(sys.argv[3], 0)     # partition size in bytes, e.g. 0x100000
VERIFY = len(sys.argv) > 4
BS = 4096
NBLK = SIZE // BS


class RamBD:
    def __init__(self, data=None):
        self.data = data if data is not None else bytearray(b'\xff' * (NBLK * BS))

    def readblocks(self, blk, buf, off=0):
        a = blk * BS + off
        buf[:] = self.data[a:a + len(buf)]

    def writeblocks(self, blk, buf, off=None):
        if off is None:
            self.ioctl(6, blk)
            off = 0
        a = blk * BS + off
        self.data[a:a + len(buf)] = buf

    def ioctl(self, op, arg):
        if op == 4:
            return NBLK
        if op == 5:
            return BS
        if op == 6:
            a = arg * BS
            self.data[a:a + BS] = b'\xff' * BS
            return 0
        return 0


def walk(src, dst=''):
    for name in sorted(os.listdir(src)):
        p = src + '/' + name
        q = dst + '/' + name
        if os.stat(p)[0] & 0x4000:
            yield q, None
            yield from walk(p, q)
        else:
            yield q, p


if not VERIFY:
    bd = RamBD()
    vfs.VfsLfs2.mkfs(bd)
    fs = vfs.VfsLfs2(bd)
    vfs.mount(fs, '/img')
    n = 0
    for dst, src in walk(SRC):
        if src is None:
            os.mkdir('/img' + dst)
        else:
            with open(src, 'rb') as f:
                d = f.read()
            with open('/img' + dst, 'wb') as f:
                f.write(d)
            n += 1
    vfs.umount('/img')
    data = bd.data
    used = sum(1 for b in range(NBLK) if data[b * BS:(b + 1) * BS] != b'\xff' * BS)
    with open(OUT, 'wb') as f:
        f.write(data)
    print('fs image: %d files, %d of %d blocks used' % (n, used, NBLK))
    if data[:16] in (b'\xff' * 16, b'\x00' * 16):
        print('WARNING: first 16 bytes blank - M5 Launcher would skip this partition')
else:
    with open(OUT, 'rb') as f:
        img = f.read()
    data = bytearray(b'\xff' * (NBLK * BS))
    data[:len(img)] = img
    vfs.mount(vfs.VfsLfs2(RamBD(data)), '/img')
    bad = 0
    cnt = 0
    for dst, src in walk(SRC):
        if src:
            cnt += 1
            with open(src, 'rb') as a, open('/img' + dst, 'rb') as b:
                if a.read() != b.read():
                    print('MISMATCH', dst)
                    bad += 1
    print('verify: %d files checked, %d mismatches' % (cnt, bad))
    print('root:', os.listdir('/img'))
