#!/usr/bin/env python3
"""Packs the TinyDeck's SD-card apps: release/sdcard/tinydeck/apps/<Name>/{cardputer.bin, cyd.bin, info.txt}.
Copy release/sdcard/ onto the card (or send it over USB: tools/push.py release/sdcard)."""
import os, shutil
D = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))   # the microDeck folder
OUT = os.path.join(D, 'home', 'tinydeck-home', 'release', 'sdcard', 'tinydeck', 'apps')
APPS = [
    ('Rally', 'Physics rally racing', D + '/apps/tinydeck-rally/cardputer/build/tinydeck_rally.bin', D + '/apps/tinydeck-rally/cyd/.pio/build/cyd/firmware.bin'),
    ('Code', 'Lua code editor (a small VS Code)', D + '/apps/tinydeck-code/cardputer/build/tdcode.bin', D + '/apps/tinydeck-code/cyd/build/tdcode_cyd.bin'),
    ('Sky', 'Planetarium', D + '/apps/tinydeck-sky/cardputer/build/sky.bin', D + '/apps/tinydeck-sky/cyd/build/sky_cyd.bin'),
    ('Keeper', 'Cozy lighthouse keeper', D + '/apps/tinydeck-keeper/cardputer/build/tinydeck_keeper.bin', D + '/apps/tinydeck-keeper/cyd/.pio/build/cyd/firmware.bin'),
    ('Pinball', 'Nebula: a table across both screens', D + '/apps/tinydeck-pinball/cardputer/build/tinydeck_pinball.bin', D + '/apps/tinydeck-pinball/cyd/.pio/build/cyd/firmware.bin'),
    ('Tilt', 'TILT WORLDS: a marble maze you steer by tilting', D + '/apps/tinydeck-tilt/cardputer/build/tilt.bin', D + '/apps/tinydeck-tilt/cyd/build/tilt_cyd.bin'),
    ('Writer', 'Word processor: .odt .docx, PDF export', D + '/apps/tinydeck-writer/cardputer/build/writer.bin', D + '/apps/tinydeck-writer/cyd/build/writer_cyd.bin'),
    ('Wiki', 'Wikipedia offline: search, browse topics, ask', D + '/apps/tinydeck-wiki/cardputer/build/wiki.bin', D + '/apps/tinydeck-wiki/cyd/build/wiki_cyd.bin'),
    ('Ask', 'Questions answered offline from Wikipedia', D + '/apps/tinydeck-wiki/cardputer/build_ask/wiki.bin', D + '/apps/tinydeck-wiki/cyd/build_ask/wiki_cyd.bin'),
    ('Clump', 'Roll a sticky ball, swallow the world', D + '/apps/tinydeck-clump/cardputer/build/clump.bin', D + '/apps/tinydeck-clump/cyd/build/clump_cyd.bin'),
    ('Umbra', 'Two worlds, one soul', D + '/apps/tinydeck-umbra/cardputer/build/umbra.bin', D + '/apps/tinydeck-umbra/cyd/build/umbra_cyd.bin'),
    ('Etsy', 'Orders, payouts, Instagram', D + '/apps/tinydeck-etsy/cardputer/.pio/build/cardputer-adv/firmware.bin', D + '/apps/tinydeck-etsy/cyd/.pio/build/cyd/firmware.bin'),
    ('dark116', 'Linux-like terminal', D + '/systems/dark116/cardputer/build/dark116.bin', D + '/systems/dark116/cyd/.pio/build/cyd/firmware.bin'),
    ('Suncoast', 'Open city: walk, drive, take any car', D + '/apps/tinydeck-suncoast/cardputer/build/suncoast.bin', D + '/apps/tinydeck-suncoast/cyd/build/suncoast_cyd.bin'),
    ('Maps', 'Offline city maps: search below, the map on top', D + '/apps/tinydeck-maps/cardputer/build/maps.bin', D + '/apps/tinydeck-maps/cyd/.pio/build/cyd/firmware.bin'),
    ('Curbside', 'Parking, with real physics: twenty lots to master', D + '/apps/tinydeck-curbside/cardputer/build/curbside.bin', D + '/apps/tinydeck-curbside/cyd/build/curbside_cyd.bin'),
]
shutil.rmtree(OUT, ignore_errors=True)
for name, tag, cp, cyd in APPS:
    d = os.path.join(OUT, name)
    os.makedirs(d)
    shutil.copy(cp, os.path.join(d, 'cardputer.bin'))
    if cyd and os.path.exists(cyd):
        shutil.copy(cyd, os.path.join(d, 'cyd.bin'))
    open(os.path.join(d, 'info.txt'), 'w').write('name=%s\ntagline=%s\n' % (name, tag))
    print('%-6s cardputer %4d KB  cyd %4d KB' % (name, os.path.getsize(cp) // 1024, os.path.getsize(cyd) // 1024 if os.path.exists(cyd) else 0))

# The CYD halves of the firmwares built into the Cardputer (Flight, Groove, SnakeByte's second screen):
# Home copies them from /tinydeck/cyd/ into the CYD's "sd" slot when one starts.
CYD = os.path.join(os.path.dirname(OUT), 'cyd')
os.makedirs(CYD, exist_ok=True)
for name, path in [('flight', D + '/apps/tinydeck-flight/cyd/.pio/build/cyd/firmware.bin'),
                   ('groove', D + '/apps/tinydeck-groove/cyd/.pio/build/cyd/firmware.bin'),
                   ('mirror', D + '/systems/cyd-mirror/.pio/build/cyd-p1/firmware.bin')]:
    if os.path.exists(path):
        shutil.copy(path, os.path.join(CYD, name + '.bin'))
        print('cyd/%-6s %4d KB' % (name, os.path.getsize(path) // 1024))
    else:
        print('cyd/%-6s not built (%s)' % (name, os.path.relpath(path, D)))
