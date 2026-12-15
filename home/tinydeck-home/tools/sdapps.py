#!/usr/bin/env python3
"""Packs the TinyDeck's SD-card apps: release/sdcard/tinydeck/apps/<Name>/{cardputer.bin, cyd.bin, cyd-s3.bin, info.txt}
(cyd.bin: the classic CYD's half; cyd-s3.bin: the CYD-S3's, for the apps ported to it).
Since 2026-12-11 Flight, Groove and SnakeByte are SD apps too. SnakeByte's Cardputer image is the one that was in
the flash (release/builtin/); Flight and Groove are built from source again (2026-12-14, for the 5 Mbaud link).
Copy release/sdcard/ onto the card (or send it over USB: tools/push.py release/sdcard)."""
import os, shutil
D = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))   # the microDeck folder
OUT = os.path.join(D, 'home', 'tinydeck-home', 'release', 'sdcard', 'tinydeck', 'apps')
APPS = [
    ('Rally', 'Physics rally racing', D + '/apps/tinydeck-rally/cardputer/build/tinydeck_rally.bin', D + '/apps/tinydeck-rally/cyd/.pio/build/cyd/firmware.bin'),
    ('Code', 'Lua code editor (a small VS Code)', D + '/apps/tinydeck-code/cardputer/build/tdcode.bin', D + '/apps/tinydeck-code/cyd/build/tdcode_cyd.bin'),
    ('Sky', 'Planetarium', D + '/apps/tinydeck-sky/cardputer/build/sky.bin', D + '/apps/tinydeck-sky/cyd/build/sky_cyd.bin'),
    ('Keeper', 'Cozy lighthouse keeper', D + '/apps/tinydeck-keeper/cardputer/build/tinydeck_keeper.bin', D + '/apps/tinydeck-keeper/cyd/.pio/build/cyd/firmware.bin'),
    ('Pinball', 'Nebula: a table across both screens', D + '/apps/tinydeck-pinball/cardputer/build/tinydeck_pinball.bin', ''),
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
    ('MicroAI', 'Ask Claude or your own model; answers on the big screen', D + '/apps/tinydeck-microai/cardputer/build/microai.bin', D + '/apps/tinydeck-microai/cyd/.pio/build/cyd/firmware.bin'),
    ('MicroKnowledge', 'An offline library: encyclopedia, notes, courses, guides, flash cards', D + '/apps/tinydeck-knowledge/cardputer/build/knowledge.bin', D + '/apps/tinydeck-knowledge/cyd/.pio/build/cyd/firmware.bin'),
    ('Curbside', 'Parking, with real physics: twenty lots to master', D + '/apps/tinydeck-curbside/cardputer/build/curbside.bin', D + '/apps/tinydeck-curbside/cyd/build/curbside_cyd.bin'),
    ('Flight', 'Cessna 172 simulator', D + '/apps/tinydeck-flight/cardputer/build/tinydeck_flight.bin', D + '/apps/tinydeck-flight/cyd/.pio/build/cyd/firmware.bin'),
    ('Groove', 'Groovebox + Beat Quest', D + '/apps/tinydeck-groove/cardputer/build/tinydeck_groove.bin', D + '/apps/tinydeck-groove/cyd/.pio/build/cyd/firmware.bin'),
    ('Rollaway', 'A marble that rolls between the screens', D + '/apps/tinydeck-rollaway/cardputer/build/rollaway.bin', ''),
    ('SnakeByte', 'Learn Python', D + '/home/tinydeck-home/release/builtin/snakebyte.bin', D + '/systems/cyd-mirror/.pio/build/cyd-p1/firmware.bin'),
    ('Academy', 'Thousands of free courses, offline', D + '/apps/tinydeck-academy/cardputer/build/academy.bin', D + '/apps/tinydeck-academy/cyd/build/academy_cyd.bin'),
    ('GPS', 'Is the GPS module working: fix, satellites, raw NMEA', D + '/apps/tinydeck-gps/cardputer/build/gps.bin', ''),
]
# the CYD-S3 halves of the apps ported to it
S3 = {'Maps': D + '/apps/tinydeck-maps/cyd/.pio/build/cyd-s3/firmware.bin',
      'Rally': D + '/apps/tinydeck-rally/cyd/.pio/build/cyd-s3/firmware.bin',
      'Flight': D + '/apps/tinydeck-flight/cyd/.pio/build/cyd-s3/firmware.bin',
      'Groove': D + '/apps/tinydeck-groove/cyd/.pio/build/cyd-s3/firmware.bin',
      'Code': D + '/apps/tinydeck-code/cyd/build_s3/tdcode_cyd.bin',
      'Rollaway': D + '/apps/tinydeck-rollaway/cyd/.pio/build/cyd-s3/firmware.bin',
      'Pinball': D + '/apps/tinydeck-pinball/cyd/.pio/build/cyd-s3/firmware.bin',
      'Notes': D + '/apps/tinydeck-notes/cyd/.pio/build/cyd-s3/firmware.bin',
      'Etsy': D + '/apps/tinydeck-etsy/cyd/.pio/build/cyd-s3/firmware.bin',
      'MicroAI': D + '/apps/tinydeck-microai/cyd/.pio/build/cyd-s3/firmware.bin',
      'Keeper': D + '/apps/tinydeck-keeper/cyd/.pio/build/cyd-s3/firmware.bin',
      'Sky': D + '/apps/tinydeck-sky/cyd/.pio/build/cyd-s3/firmware.bin',
      'Suncoast': D + '/apps/tinydeck-suncoast/cyd/build_s3/suncoast_cyd.bin',
      'Academy': D + '/apps/tinydeck-academy/cyd/build_s3/academy_cyd.bin',
      'Umbra': D + '/apps/tinydeck-umbra/cyd/build_s3/umbra_cyd.bin',
      'GPS': D + '/apps/tinydeck-gps/cyd/.pio/build/cyd-s3/firmware.bin'}
shutil.rmtree(OUT, ignore_errors=True)
missing = []
for name, tag, cp, cyd in APPS:
    if not os.path.exists(cp):   # not built on this machine: left out (the card keeps the copy it has)
        missing.append(name)
        continue
    d = os.path.join(OUT, name)
    os.makedirs(d)
    shutil.copy(cp, os.path.join(d, 'cardputer.bin'))
    if cyd and os.path.exists(cyd):
        shutil.copy(cyd, os.path.join(d, 'cyd.bin'))
    if name in S3 and os.path.exists(S3[name]):
        shutil.copy(S3[name], os.path.join(d, 'cyd-s3.bin'))
    open(os.path.join(d, 'info.txt'), 'w').write('name=%s\ntagline=%s\n' % (name, tag) + ('icon=moon\naccent=#FF5A36\n' if name == 'Rollaway' else 'icon=map\n' if name == 'GPS' else ''))
    print('%-6s cardputer %4d KB  cyd %4d KB' % (name, os.path.getsize(cp) // 1024, os.path.getsize(cyd) // 1024 if os.path.exists(cyd) else 0))
if missing:
    print('not built here, left out: ' + ', '.join(missing))
