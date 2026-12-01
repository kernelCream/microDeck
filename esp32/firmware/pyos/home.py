# SnakeByte OS - home dashboard + first-boot introduction.
import time, math
from pyos import gfx, sfx, prof, ui
from pyos.buddy import pick, GREET, IDLE
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY

ITEMS = (
    ('learn', 'Learn', "Lessons from print() all the way to ciphers, hashes and networks."),
    ('console', 'Console', "A real Python interpreter. Type anything, I'll explain the errors."),
    ('arcade', 'Arcade', "Cyber games: spot phishing, run a firewall, hunt attacks, pentest."),
    ('profile', 'Profile', "Your rank, XP, badges and stats. Flex responsibly."),
    ('settings', 'Settings', "Themes, sound, brightness, Wi-Fi and your name."),
)


def next_lesson():
    from pyos.lessons.index import CHAPTERS
    for ci, ch in enumerate(CHAPTERS):
        for li in range(ch[3]):
            if not prof.lesson_done('%d.%d' % (ci, li)):
                return ci, li, ch[1]
    return None


class Home(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        items = [{'icon': i, 'label': l, 'desc': d} for i, l, d in ITEMS]
        self.menu = ui.Menu(items, 100, 20, 134, 14)
        self.say_text = ''
        self.say_t = 0
        self.idle_t = time.ticks_ms()
        self.greet()

    def greet(self):
        name = prof.get('name') or 'friend'
        nl = next_lesson()
        if not prof.d['done']:
            s = "Hi %s! Start with Learn > Chapter 1. I'll be right here." % name
        elif nl and prof.d['xp'] and len(prof.d['done']) % 3 == 0:
            s = "Next up: %s, lesson %d. Shall we?" % (nl[2], nl[1] + 1)
        else:
            s = pick(GREET, n=name)
        self.speak(s)

    def speak(self, s, mood=None):
        self.say_text = s
        self.say_t = time.ticks_ms()
        if mood:
            self.os.byte.react(mood, self.say_t, 2500)

    def resume(self):
        import random
        # Back home: forget every screen and game module. They're re-imported on demand, and
        # the Cardputer ADV has no PSRAM, so idle RAM must stay free (Wi-Fi lives there too).
        ui.unload('pyos.arcade', 'pyos.profile', 'pyos.settings', 'pyos.learn', 'pyos.console',
                  *('pyos.games.' + m for m in ('phish', 'firewall', 'loghunt', 'heist_term',
                    'heist_cmds', 'heist', 'heist_data', 'oracle', 'vault', 'common')))
        if random.random() < 0.5:
            self.speak(pick(IDLE), 'wink')
        else:
            self.greet()

    def key(self, k):
        r = self.menu.key(k)
        if r == 'MOVE':
            self.speak(self.menu.items[self.menu.sel]['desc'])
        elif r == 'OK':
            self.open(self.menu.sel)
        elif k in ('1', '2', '3', '4', '5'):
            self.menu.sel = int(k) - 1
            self.open(self.menu.sel)
        elif k in ('l', 'c', 'a', 'p', 's'):
            self.menu.sel = 'lcaps'.index(k)
            self.open(self.menu.sel)
        self.idle_t = time.ticks_ms()

    def open(self, i):
        sfx.play('select')
        name = ITEMS[i][0]
        os = self.os
        if name == 'learn':
            from pyos.learn import Chapters
            os.push(Chapters(os))
        elif name == 'console':
            from pyos.console import Console
            os.push(Console(os))
        elif name == 'arcade':
            from pyos.arcade import Arcade
            os.push(Arcade(os))
        elif name == 'profile':
            from pyos.profile import Profile
            os.push(Profile(os))
        elif name == 'settings':
            from pyos.settings import Settings
            os.push(Settings(os))

    def tick(self, now):
        if time.ticks_diff(now, self.idle_t) > 25000:
            self.idle_t = now
            self.speak(pick(IDLE), 'wink')
        if time.ticks_diff(now, self.idle_t) > 20000 and self.os.byte.mood == 'happy':
            pass
        return True

    def help(self):
        return ("This is home base. Use ; and . (or Fn+arrows) to move, ENTER to open. "
                "Hotkeys: L C A P S. The G0 button always brings you back here. "
                "Press OPT anywhere for help. Pro tip: Learn first, then show off in the Arcade.")

    def draw(self):
        gfx.fill(T.bg)
        gfx.vgrad(0, 14, W, 76, T.bg2, T.bg)
        ui.status_bar('SnakeByte', self.os, prof.rank())
        b = self.os.byte
        b.look_t = 0.9 if (time.ticks_ms() - self.say_t) % 9000 < 6000 else -0.3
        b.draw(48, 50, 1.0, True, 'shades' if prof.level() >= 10 else None)
        self.menu.draw()
        # right-side info for Learn
        nl = None
        if self.menu.sel == 0:
            nl = next_lesson()
        # speech bubble
        x, y, w, h = 4, 92, 232, 40
        gfx.rrect(x, y, w, h, 6, T.bg3)
        for i in range(7):
            gfx.hline(40 - i, y - 7 + i, 1 + i * 2, T.bg3)
        n = time.ticks_diff(time.ticks_ms(), self.say_t) // 28
        b.talking = n < len(self.say_text)
        lines = gfx.wrap(self.say_text, w - 14, SMALL)[:3]
        for ln in lines:
            gfx.text(ln[:max(0, n)], x + 7, y + 5, T.fg, SMALL)
            n -= len(ln)
            y += 11
        if nl and not b.talking:
            gfx.textr('next: ch%d.%d' % (nl[0] + 1, nl[1] + 1), 232, 80, T.dim, TINY)


class Intro(ui.Screen):
    """First boot: Byte introduces itself and asks your name."""
    animated = True
    PAGES = (
        ('wow', "Whoa, a human! Hi! I'm BYTE, the tiny robot living inside this Cardputer."),
        ('happy', "My job: turn you into a Python pro. From your first print() to cracking "
                  "ciphers and talking to networks."),
        ('wink', "Every lesson, challenge and game earns XP. Level up to unlock themes, "
                 "badges and cooler ranks. And I might get sunglasses."),
        ('think', "Keys you need: ; . , / move in menus (Fn + them in the console). "
                  "ENTER picks. ESC is Fn + `. OPT asks me for help. Anywhere."),
        ('happy', "First things first... what should I call you?"),
    )

    def __init__(self, os):
        super().__init__(os)
        self.p = 0
        self.t = time.ticks_ms()
        self.skip = False

    def enter(self):
        self.os.byte.react(self.PAGES[0][0], time.ticks_ms(), 60000)

    def key(self, k):
        n = ui.nav(k)
        txt = self.PAGES[self.p][1]
        if not self.skip and time.ticks_diff(time.ticks_ms(), self.t) // 25 < len(txt):
            self.skip = True
            return
        if n in ('OK', 'RIGHT', 'DOWN'):
            sfx.play('select')
            if self.p == len(self.PAGES) - 1:
                self.os.push(ui.Prompt(self.os, 'Your name?', self.named, prof.get('name', ''),
                                       False, 14, 'Byte will remember it.'))
                return
            self.p += 1
            self.t = time.ticks_ms()
            self.skip = False
            self.os.byte.react(self.PAGES[self.p][0], self.t, 60000)
        elif n in ('LEFT', 'UP') and self.p:
            self.p -= 1
            self.t = time.ticks_ms()
            self.skip = False

    def named(self, name):
        name = name.strip()[:14] or 'friend'
        prof.put('name', name)
        prof.put('onboard', True)
        prof.save()
        self.os.byte.react('wow', time.ticks_ms(), 2500)
        self.os.pop()
        self.os.say("Nice to meet you, %s! Open Learn and start Chapter 1. "
                    "I believe in you. Statistically." % name, 'happy')

    def draw(self):
        gfx.fill(T.bg)
        gfx.vgrad(0, 0, W, H, T.bg2, T.bg)
        b = self.os.byte
        b.look_t = 0.6
        b.draw(46, 64, 1.1)
        txt = self.PAGES[self.p][1]
        n = time.ticks_diff(time.ticks_ms(), self.t) // 25
        if self.skip:
            n = 9999
        b.talking = n < len(txt)
        x, y, w = 96, 14, 138
        lines = gfx.wrap(txt, w - 12, SMALL)
        h = 12 + len(lines) * 10
        gfx.rrect(x, y, w, h, 6, T.fg)
        for i in range(6):
            gfx.vline(x - 6 + i, 40 - i // 2, 1 + i, T.fg)
        for i, ln in enumerate(lines):
            gfx.text(ln[:max(0, n)], x + 6, y + 6 + i * 10, T.bg, SMALL)
            n -= len(ln)
        for i in range(len(self.PAGES)):
            gfx.circle(108 + i * 10, 124, 2, T.acc if i == self.p else T.bg3)
        gfx.textr('ENTER >', 234, 120, T.dim, SMALL)
