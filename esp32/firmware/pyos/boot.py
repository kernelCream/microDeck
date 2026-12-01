# SnakeByte OS - startup: hardware, boot animation, then the home screen.
import gc, random, time
gc.collect()
from pyos import gfx                    # allocate the 64KB framebuffer first
from pyos import prof, theme, sfx
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BIG, TINY, BOLD

theme.apply(prof.get('theme', 'Neon'))
prof.d['boots'] = prof.d.get('boots', 0) + 1

from pyos import ui
os = ui.OS()


def boot_anim():
    d = os.disp
    d.backlight(prof.get('bright', 70))
    cols = [random.randint(-20, 0) for _ in range(40)]
    speed = [random.randint(1, 3) for _ in range(40)]
    glyphs = 'abcdef0123456789:()[]{}=+<>#_def import print for in if'
    t0 = time.ticks_ms()
    skip = False
    while time.ticks_diff(time.ticks_ms(), t0) < 900 and not skip:
        gfx.dim(0, 0, W, H, 1)
        for i in range(40):
            cols[i] += speed[i]
            y = cols[i] * 4
            if 0 <= y < H:
                gfx.text(random.choice(glyphs), i * 6, y, T.white, SMALL)
                if y >= 10:
                    gfx.text(random.choice(glyphs), i * 6, y - 10, T.acc, SMALL)
            if y > H + 40:
                cols[i] = random.randint(-10, 0)
        d.show(gfx.buf)
        if os.kb.poll():
            skip = True
        time.sleep_ms(16)
    # logo
    sfx.play('boot')
    steps = ('pyos.buddy', 'pyos.home')
    for i in range(len(steps) + 1):
        gfx.fill(T.bg)
        gfx.vgrad(0, 0, W, 70, T.bg2, T.bg)
        for k in range(0, H, 2):
            gfx.hline(0, k, W, T.bg)
        _logo(60)
        gfx.textc('a pocket Python learning OS', 120, 84, T.dim, SMALL)
        gfx.bar(50, 104, 140, 5, i / len(steps), T.acc, T.bg3)
        gfx.textc(('waking up Byte...', 'teaching Byte jokes...', 'ready!')[i],
                  120, 114, T.dim, TINY)
        d.show(gfx.buf)
        if i < len(steps):
            __import__(steps[i])
            gc.collect()
        time.sleep_ms(60)
    time.sleep_ms(250)


def _logo(y):
    s1, s2 = 'Snake', 'Byte'
    w = gfx.tw(s1 + s2, BIG, 2)
    x = 120 - w // 2
    for dx, dy, c in ((2, 2, T.black), (0, 0, None)):
        xx = gfx.text(s1, x + dx, y - 28 + dy, c or T.good, BIG, 2)
        gfx.text(s2, xx, y - 28 + dy, c or T.acc, BIG, 2)
    gfx.hline(x, y + 4, w, T.acc2)


def start():
    boot_anim()
    os.history = []
    os.console_seen = False
    if prof.d['wifi'][0] and prof.d.get('wifiboot'):
        try:                      # reconnect in the background, sync the clock later
            from pyos import hal
            hal.wifi().connect(*prof.d['wifi'])
            os.ntp_pending = True
        except Exception as e:
            print('wifi:', e)
    from pyos.home import Home, Intro
    home = Home(os)
    os.push(home)
    if not prof.get('onboard'):
        os.push(Intro(os))
    prof.save()
    os.run()
