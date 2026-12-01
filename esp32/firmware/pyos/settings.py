# SnakeByte OS - settings, Wi-Fi setup and system info.
import gc, time
from pyos import gfx, sfx, prof, ui, theme
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, TINY
from pyos.hal import WIFI_NOMEM
from pyos.ext import ROTS


class Settings(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        self.menu = ui.Menu([], 6, 17, 226, 13, 8)
        self.build()

    def build(self):
        p = prof.d
        wifi = p['wifi'][0] or 'not set'
        rows = (
            ('theme', 'Theme', p['theme']),
            ('sound', 'Sound', 'on' if p['sound'] else 'off'),
            ('vol', 'Volume', '%d%%' % p['vol']),
            ('bright', 'Brightness', '%d%%' % p['bright']),
            ('extbright', 'CYD brightness', '%d%%' % p.get('extbright', 70)),
            ('name', 'Your name', p['name'] or '-'),
            ('radio', 'Wi-Fi at boot', 'on' if p.get('wifiboot') else 'off'),
            ('wifi', 'Wi-Fi network', wifi[:14]),
            ('tz', 'Time zone', 'UTC%+d' % p.get('tz', 0)),
            ('ext', 'Second screen', ROTS[p.get('extrot', 1)][0] if p.get('ext', True) else 'off'),
            ('flip', 'Flip screen', 'on' if p['flip'] else 'off'),
            ('bgr', 'Swap red/blue', 'on' if p['bgr'] else 'off'),
            ('about', 'About & memory', ''),
            ('repl', 'Exit to REPL', ''),
            ('reset', 'Reset progress', ''),
        )
        sel = self.menu.sel
        self.menu.items = [{'id': i, 'label': l, 'right': r, 'rc': T.acc} for i, l, r in rows]
        self.menu.sel = sel

    def key(self, k):
        n = ui.nav(k)
        it = self.menu.items[self.menu.sel]['id']
        if n in ('LEFT', 'RIGHT'):
            self.change(it, 1 if n == 'RIGHT' else -1)
        elif n == 'OK':
            self.activate(it)
        elif n == 'BACK':
            sfx.play('back')
            prof.save()
            self.os.pop()
        else:
            self.menu.key(k)

    def change(self, it, d):
        p = prof.d
        if it == 'theme':
            ths = theme.unlocked(prof.level())
            i = ths.index(p['theme']) if p['theme'] in ths else 0
            p['theme'] = ths[(i + d) % len(ths)]
            theme.apply(p['theme'])
        elif it == 'sound':
            p['sound'] = not p['sound']
            sfx.on = p['sound']
        elif it == 'vol':
            p['vol'] = max(10, min(100, p['vol'] + d * 10))
            sfx.vol = p['vol']
        elif it == 'bright':
            p['bright'] = max(10, min(100, p['bright'] + d * 10))
            self.os.disp.backlight(p['bright'])
        elif it == 'extbright':                 # the second screen's own backlight (ext.py sends it)
            p['extbright'] = max(10, min(100, p.get('extbright', 70) + d * 10))
        elif it == 'tz':
            p['tz'] = max(-12, min(14, p.get('tz', 0) + d))
        elif it == 'radio':
            return self.radio(not p.get('wifiboot'))
        elif it == 'ext':                       # each orientation, then off
            modes = [r[0] for r in ROTS] + ['off']
            cur = modes[p.get('extrot', 1)] if p.get('ext', True) else 'off'
            i = (modes.index(cur) + d) % len(modes)
            if i < len(ROTS):
                p['extrot'] = i
                self.os.ext.set_rot(i)
            if (i < len(ROTS)) != p.get('ext', True):
                p['ext'] = i < len(ROTS)
                self.os.ext.enable(p['ext'])
        elif it in ('flip', 'bgr'):
            p[it] = not p[it]
            self.os.disp.set_orientation(p['flip'], p['bgr'])
        else:
            return
        sfx.play('tick')
        self.build()

    def radio(self, on):
        from pyos import hal
        prof.put('wifiboot', on)
        prof.save()
        sfx.play('tick')
        self.build()
        try:
            if on:
                w = hal.wifi()
                if prof.d['wifi'][0]:
                    w.connect(*prof.d['wifi'])
                    self.os.ntp_pending = True
                self.os.toast('Wi-Fi at boot: on', 'Wi-Fi ready, less RAM for games', 'wifi', T.good)
            else:
                hal.wifi_off()
                self.os.toast('Wi-Fi at boot: off', 'More RAM after a restart', 'wifi', T.dim)
        except OSError as e:
            ask_reboot(self.os, e)

    def activate(self, it):
        os = self.os
        if it == 'name':
            os.push(ui.Prompt(os, 'Your name?', self._name, prof.get('name', ''), False, 14))
        elif it == 'wifi':
            os.push(WifiSetup(os))
        elif it == 'about':
            gc.collect()
            from pyos import hal
            sf = hal.sys_free()
            import sys
            v = sys.implementation.version
            os.push(ui.Message(os, 'SnakeByte OS 1.0',
                               'A Python learning OS for the M5Stack Cardputer ADV.\n'
                               'MicroPython %d.%d.%d\nPython RAM: %d KB free, %d KB used\n'
                               'System RAM (Wi-Fi): %s KB free\n'
                               'Lessons done: %d\nMade with care (and bytes).' %
                               (v[0], v[1], v[2], gc.mem_free() // 1024, gc.mem_alloc() // 1024,
                                '?' if sf is None else sf // 1024, len(prof.d['done'])), 'chip'))
        elif it == 'repl':
            os.push(ui.Confirm(os, 'Exit to REPL?', 'SnakeByte will stop and the plain MicroPython '
                               'REPL will run over USB. Press the reset button to come back.',
                               self._exit))
        elif it == 'reset':
            os.push(ui.Confirm(os, 'Reset ALL progress?', 'XP, badges and lessons will be wiped. '
                               'Byte will forget you. This cannot be undone!', self._reset))
        else:
            self.change(it, 1)

    def _name(self, s):
        prof.put('name', s.strip()[:14])
        prof.save()
        self.build()

    def _exit(self):
        prof.save()
        gfx.fill(T.bg)
        gfx.textc('Bye! Reset to return.', 120, 60, T.fg, BOLD)
        self.os.disp.show(gfx.buf)
        raise KeyboardInterrupt

    def _reset(self):
        prof.reset()
        theme.apply('Neon')
        self.build()
        self.os.toast('Progress reset', 'Fresh start!', 'flag', T.warn)

    def help(self):
        return "Use ; . to pick a setting and , / to change it. More themes unlock as you level up! If the screen is upside down, toggle Flip screen."

    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('Settings', self.os)
        self.menu.draw()
        it = self.menu.items[self.menu.sel]['id']
        if it == 'theme':
            nxt = [n for n in theme.ORDER if n not in theme.unlocked(prof.level())]
            msg = ', / to change' + (' - next unlock: %s at Lv%d' % (nxt[0], theme.THEMES[nxt[0]][0]) if nxt else '')
        elif it == 'radio':
            msg = 'on = Wi-Fi ready, off = more game RAM'
        elif it in ('ext', 'extbright'):
            msg = 'CYD on G3/G4: ' + ('connected' if self.os.ext.alive else 'not found')
        else:
            msg = ', / change   ENTER select'
        ui.hint_bar(msg)


class WifiSetup(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        self.nets = None
        self.err = None
        self.menu = ui.Menu([], 6, 30, 226, 13, 7)
        self.scanning = True
        self.t = time.ticks_ms()

    def tick(self, now):
        if self.scanning and time.ticks_diff(now, self.t) > 200:
            self.scanning = False
            try:
                from pyos import hal
                w = hal.wifi()
                res = w.scan()
                res.sort(key=lambda r: -r[3])
                seen = []
                for r in res:
                    s = r[0].decode()
                    if s and s not in [x[0] for x in seen]:
                        seen.append((s, r[3], r[4]))
                self.nets = seen[:20]
                self.menu.items = [{'label': s[:24], 'right': '%d' % rssi,
                                    'rc': T.good if rssi > -60 else (T.warn if rssi > -75 else T.bad)}
                                   for s, rssi, sec in self.nets]
            except Exception as e:
                self.err = str(e)
                if WIFI_NOMEM in self.err:
                    ask_reboot(self.os, e)
        return True

    def key(self, k):
        n = ui.nav(k)
        if n == 'BACK':
            self.os.pop()
        elif self.nets:
            if self.menu.key(k) == 'OK':
                ssid = self.nets[self.menu.sel][0]
                self.os.push(ui.Prompt(self.os, 'Password', lambda pw: self.connect(ssid, pw),
                                       '', True, 63, ssid[:30]))

    def connect(self, ssid, pw):
        self.os.toast('Connecting...', ssid, 'wifi', T.acc)
        self.os.dirty = True
        self.os.frame(time.ticks_ms())
        try:
            ok = self.os.engine.ns['wifi'](ssid, pw)
        except OSError as e:
            return ask_reboot(self.os, e)
        if ok:
            self.os.clock_ok = time.localtime()[0] >= 2025
            self.os.toast('Connected!', ssid, 'wifi', T.good)
            sfx.play('success')
            self.os.pop()
        else:
            self.os.toast('Failed', 'Check the password', 'wifi', T.bad)
            sfx.play('error')

    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('Wi-Fi', self.os)
        if self.scanning or self.nets is None and not self.err:
            gfx.textc('scanning...', 120, 60, T.dim, SMALL)
        elif self.err:
            y = 50
            for ln in gfx.wrap('Wi-Fi error: ' + self.err, 220, SMALL)[:3]:
                gfx.textc(ln, 120, y, T.bad, SMALL)
                y += 11
        else:
            gfx.text('Pick your network (signal dBm)', 6, 17, T.dim, SMALL)
            self.menu.draw()


def ask_reboot(os, err):
    """Wi-Fi could not get RAM: offer a restart that brings the radio up before the UI loads."""
    from pyos import hal
    if WIFI_NOMEM not in str(err):
        os.toast('Wi-Fi error', str(err)[:30], 'wifi', T.bad)
        sfx.play('error')
        return

    def go():
        prof.put('wifiboot', True)
        prof.save()
        gfx.fill(T.bg)
        gfx.textc('Restarting with Wi-Fi...', 120, 60, T.fg, BOLD)
        os.disp.show(gfx.buf)
        hal.reboot()

    os.push(ui.Confirm(os, 'Wi-Fi needs RAM', 'The apps are using the memory Wi-Fi needs. '
                       'Restart now? Wi-Fi will start first and stay ready.', go,
                       'Restart', 'Later'))
