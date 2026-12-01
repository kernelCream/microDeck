# Hardware check for the Cardputer ADV. Run after deploying:  mpremote run tools/hwtest.py
# Shows colour bars + orientation marker, beeps, and echoes every key you press. G0 exits.
import time
from pyos import hal, gfx
from pyos.gfx import W, H, rgb

d = hal.Display()
d.backlight(80)
b = hal.Board()
kb = hal.Keyboard(b.i2c)
snd = hal.Sound(b.i2c)
print('keyboard:', 'TCA8418 (ADV)' if kb.adv else 'GPIO matrix (original Cardputer)')
print('sound ok:', snd.ok, ' battery %:', b.battery())


def screen(last):
    gfx.fill(0)
    for i, (c, n) in enumerate(((rgb(255, 0, 0), 'RED'), (rgb(0, 255, 0), 'GREEN'), (rgb(0, 0, 255), 'BLUE'))):
        gfx.rect(i * 80, 40, 80, 30, c)
        gfx.textc(n, i * 80 + 40, 50, rgb(0, 0, 0) if n == 'GREEN' else rgb(255, 255, 255))
    gfx.text('TOP-LEFT', 2, 2, rgb(255, 255, 0), gfx.BOLD)
    gfx.textr('bottom-right', W - 2, H - 11, rgb(255, 255, 0))
    gfx.rect(0, 0, W, H, rgb(255, 255, 255), False)
    gfx.textc('key: ' + last, 120, 90, rgb(0, 229, 255), gfx.BOLD)
    gfx.textc('press keys, G0 to quit', 120, 112, rgb(150, 150, 150))
    d.show(gfx.buf)


from pyos import sfx
sfx.init(snd)
sfx.play('boot')
screen('-')
while not b.button():
    ks = kb.poll()
    for k in ks:
        print('key', repr(k))
        screen(k)
        sfx.play('tick')
    time.sleep_ms(20)
print('bye')
