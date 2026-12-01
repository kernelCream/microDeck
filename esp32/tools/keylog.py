# Key logger for verifying the Cardputer ADV keyboard map: mpremote run tools/keylog.py
# Prints raw TCA8418 code -> (row, col) -> key label -> event, and shows it on screen. G0 exits.
import time
from pyos import hal, gfx
from pyos.gfx import rgb
d = hal.Display(); d.backlight(80)
b = hal.Board(); kb = hal.Keyboard(b.i2c)
n = 0
log = []
def screen():
    gfx.fill(rgb(10, 14, 26))
    gfx.text('KEY TEST  (%d presses)  G0=quit' % n, 3, 2, rgb(0, 229, 255))
    y = 16
    for ln in log[-11:]:
        gfx.text(ln, 3, y, rgb(230, 230, 230)); y += 11
    d.show(gfx.buf)
screen()
t_end = time.ticks_add(time.ticks_ms(), 240000)
while not b.button() and time.ticks_diff(t_end, time.ticks_ms()) > 0:
    ev = kb._rd(0x04)
    if ev:
        nn = (ev & 0x7F) - 1
        tr, tc = nn // 10, nn % 10
        col = tr * 2 + (1 if tc > 3 else 0); row = tc % 4
        pressed = bool(ev & 0x80)
        lab = hal._KEYS[row][col] if row < 4 and col < 14 else '??'
        lab = lab[1] if isinstance(lab, tuple) else lab
        kb.event(row, col, pressed, time.ticks_ms())
        out = kb.out; kb.out = []
        if pressed:
            n += 1
            s = '%2d raw=%3d r%d c%-2d %-5s -> %s' % (n, ev & 0x7F, row, col, lab, ' '.join(repr(o) for o in out))
            print(s); log.append(s); screen()
        continue
    kb._wr(0x02, 1)
    time.sleep_ms(10)
print('END')
