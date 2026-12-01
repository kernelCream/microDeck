#!/usr/bin/env python3
"""Composes the TinyDeck's two complete flash images from the builds of every project.

  tools/compose.py            -> release/TinyDeck-Cardputer-full.bin (8 MB), release/TinyDeck-CYD-full.bin (4 MB)

The NVS area (settings, best times, touch calibration) is left erased in the files; tools/flash.sh
writes everything *except* it, so what's on a device survives.
"""
import csv, os, sys

D = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))   # the microDeck folder
HOME = D + '/home/tinydeck-home'

def parts(csvfile):
    out = {}
    for row in csv.reader(l for l in open(csvfile) if l.strip() and not l.startswith('#')):
        name, typ, sub, off, size = [c.strip() for c in row[:5]]
        out[name] = (int(off, 16), int(size, 16), typ)
    return out

def compose(name, size, pieces, table):
    img = bytearray(b'\xff' * size)
    for label, path in pieces:
        data = open(path, 'rb').read()
        if isinstance(label, int):
            off, cap = label, 0x8000
        else:
            off, cap, _ = table[label]
        if len(data) > cap:
            sys.exit('%s: %s is %d bytes, its slot holds %d' % (name, path, len(data), cap))
        img[off:off + len(data)] = data
        print('  %-10s @ 0x%06x  %7d / %7d bytes  %s' % (label if isinstance(label, str) else 'boot', off, len(data), cap, os.path.relpath(path, D)))
    out = HOME + '/release/' + name
    open(out, 'wb').write(img)
    print('wrote', os.path.relpath(out, D))

# ---- the Cardputer
cp = parts(HOME + '/cardputer/partitions.csv')
print('Cardputer (8 MB):')
compose('TinyDeck-Cardputer-full.bin', 0x800000, [
    (0x0, HOME + '/cardputer/build/bootloader/bootloader.bin'),
    (0x8000, HOME + '/cardputer/build/partition_table/partition-table.bin'),
    ('factory', HOME + '/cardputer/build/tinydeck_home.bin'),
    ('snakebyte', D + '/esp32/tools/micropython/ports/esp32/build-CARDPUTER_ADV/micropython.bin'),
    ('groove', D + '/apps/tinydeck-groove/cardputer/build/tinydeck_groove.bin'),
    ('flight', D + '/apps/tinydeck-flight/cardputer/build/tinydeck_flight.bin'),
    ('vfs', sys.argv[1] if len(sys.argv) > 1 else HOME + '/release/snakebyte-vfs-512k.img'),
], cp)

# ---- the CYD
cy = parts(HOME + '/cyd/partitions.csv')
print('CYD (4 MB):')
compose('TinyDeck-CYD-full.bin', 0x400000, [
    (0x1000, HOME + '/cyd/.pio/build/cyd/bootloader.bin'),
    (0x8000, HOME + '/cyd/.pio/build/cyd/partitions.bin'),
    ('factory', HOME + '/cyd/.pio/build/cyd/firmware.bin'),
], cy)
# The CYD's "sd" slot is filled by Home when an app starts; the rest of its flash is GBDuo 2's
# cartridge store. The CYD halves of Flight, Groove and SnakeByte come from the card
# (/tinydeck/cyd/*.bin, made by tools/sdapps.py).
