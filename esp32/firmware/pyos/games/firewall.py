# SnakeByte OS - Firewall: packets race toward your server. Block what the rules forbid,
# let the good traffic through. Teaches ports, services and allow-list firewall rules.
import random, time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY
from pyos.games.common import Game

# port: (name, what it is - shown when the packet is handled)
PORTS = {
    80: ('HTTP', 'HTTP 80: plain web traffic. Allowed on a web server.'),
    443: ('HTTPS', 'HTTPS 443: encrypted web traffic. The good stuff.'),
    53: ('DNS', 'DNS 53: turns names into IP addresses.'),
    22: ('SSH', 'SSH 22: remote admin shell. Keep it inside the LAN.'),
    23: ('TELNET', 'TELNET 23: remote login in PLAIN TEXT. Never expose.'),
    445: ('SMB', 'SMB 445: file sharing. WannaCry spread through it.'),
    3389: ('RDP', 'RDP 3389: remote desktop. A top ransomware door.'),
    21: ('FTP', 'FTP 21: old file transfer, passwords sent in clear.'),
    3306: ('MYSQL', 'MySQL 3306: a database must never face the internet.'),
    6667: ('IRC', 'IRC 6667: old chat, a classic botnet control channel.'),
}
BOT = '6.6.6.6'

# per wave: (rule bar, banner, allowed ports, ssh only from LAN?, block botnet?, bad ports in the mix)
WAVES = (
    ('ALLOW 80 443, block everything else', 'Web server: only web traffic!',
     (80, 443), False, False, (23, 445, 3389)),
    ('ALLOW 80 443 53, block the rest', 'DNS server added: allow port 53',
     (80, 443, 53), False, False, (23, 445, 3389, 21, 3306)),
    ('ALLOW 80 443 53 22(lan), block rest', 'Admins need SSH, from LAN only',
     (80, 443, 53, 22), True, False, (23, 445, 21, 3306, 6667)),
    ('ALLOW 80 443 53 22(lan) DENY 6.6.6.6', 'Botnet attack! Block 6.6.6.6 too',
     (80, 443, 53, 22), True, True, (23, 445, 3389, 21, 3306, 6667)),
)

LANES = 4
LY = 32           # top of the lanes
LH = 22           # lane height
FX = 30           # firewall x
PW = 70           # packet width


class Firewall(Game):
    NAME = 'FIREWALL'
    HI = 'firewall'

    def __init__(self, os):
        super().__init__(os)
        self.lane = 1
        self.packets = []         # [lane, x, port, src, lan, bad]
        self.wave = 0
        self.zaps = []            # [lane, x_end, t0, color]
        self.blocked = 0
        self.start_wave(0)
        self.last = time.ticks_ms()

    def rules(self):
        return WAVES[min(self.wave, len(WAVES) - 1)]

    def start_wave(self, w):
        self.wave = w
        self.to_spawn = 10 + w * 2
        self.banner_t = time.ticks_ms()
        self.next_spawn = time.ticks_add(self.banner_t, 2200)
        if w == 5:
            prof.badge('firewall5')
        if w:
            sfx.play('level')

    def speed(self):
        return 0.028 + self.wave * 0.006            # px per ms

    def spawn(self):
        r = self.rules()
        lanes_busy = [p[0] for p in self.packets if p[1] > W - PW - 10]
        free = [l for l in range(LANES) if l not in lanes_busy]
        if not free:
            return False
        lane = random.choice(free)
        lan = False
        src = '81.%d.%d.%d' % (random.randint(2, 250), random.randint(0, 255), random.randint(1, 254))
        roll = random.random()
        if r[4] and roll < 0.18:
            port, src = random.choice(r[2]), BOT
        elif roll < 0.55:
            port = random.choice(r[2])
        else:
            port = random.choice(r[5])
        if port == 22:
            lan = random.random() < 0.5
        elif r[3] and port in (80, 443) and random.random() < 0.3:
            lan = True
        if lan:
            src = '10.0.0.%d' % random.randint(2, 99)
        self.packets.append([lane, float(W), port, src, lan, self.is_bad(port, src, lan)])
        return True

    def is_bad(self, port, src, lan):
        r = self.rules()
        if r[4] and src == BOT:
            return True
        if port not in r[2]:
            return True
        return port == 22 and r[3] and not lan

    def play_key(self, k, n):
        if n == 'UP':
            self.lane = (self.lane - 1) % LANES
            sfx.play('move')
        elif n == 'DOWN':
            self.lane = (self.lane + 1) % LANES
            sfx.play('move')
        elif k in ('1', '2', '3', '4'):
            self.lane = int(k) - 1
            self.fire()
        elif n == 'OK' or k in ('b', 'x'):
            self.fire()

    def fire(self):
        ps = [p for p in self.packets if p[0] == self.lane]
        now = time.ticks_ms()
        if not ps:
            self.zaps.append([self.lane, W, now, T.dim])
            sfx.play('tick')
            return
        p = min(ps, key=lambda q: q[1])
        self.packets.remove(p)
        name, fact = PORTS[p[2]]
        y = LY + p[0] * LH + LH // 2
        if p[5]:
            gain = self.hit(10)
            self.blocked += 1
            self.zaps.append([p[0], int(p[1]), now, T.good])
            self.burst(p[1] + PW // 2, y, 16, (T.good, T.warn, T.bad))
            sfx.play('coin')
            self.say('+%d ' % gain + (fact if p[3] != BOT else 'botnet IP 6.6.6.6 blocked!'), T.good)
        else:
            self.zaps.append([p[0], int(p[1]), now, T.bad])
            self.say('Oops! %s %d is allowed traffic' % (name, p[2]), T.bad)
            self.miss()

    def tick(self, now):
        if self.over:
            return True
        dt = min(80, time.ticks_diff(now, self.last))
        self.last = now
        if time.ticks_diff(now, self.banner_t) < 2200:
            return True
        v = self.speed() * dt
        for p in self.packets[:]:
            p[1] -= v
            if p[1] <= FX:
                self.packets.remove(p)
                name, fact = PORTS[p[2]]
                if p[5]:
                    why = 'botnet 6.6.6.6 got in!' if p[3] == BOT else (name + ' %d got in! ' % p[2])
                    self.say('BREACH: ' + why, T.bad)
                    self.miss()
                    if self.over:
                        return True
                else:
                    self.score += 2
                    self.say(fact, T.dim)
        if self.to_spawn and time.ticks_diff(now, self.next_spawn) >= 0:
            if self.spawn():
                self.to_spawn -= 1
            gap = max(550, 1500 - self.wave * 180)
            self.next_spawn = time.ticks_add(now, random.randint(gap * 2 // 3, gap * 4 // 3))
        if not self.to_spawn and not self.packets:
            self.start_wave(self.wave + 1)
        return True

    def help(self):
        return ("Packets fly at your server. The rule at the top says what's ALLOWED; block "
                "everything else. ; . pick a lane, ENTER (or 1-4) blocks the front packet in it. "
                "Blocking allowed traffic or letting bad traffic in costs a life.")

    def summary(self):
        return 'wave %d   blocked %d   best streak %d' % (self.wave + 1, self.blocked, self.best_streak)

    def draw_game(self, now):
        gfx.fill(T.bg)
        self.hud('wave %d' % (self.wave + 1))
        r = self.rules()
        dx = self.shake_dx()
        # rule panel
        gfx.rect(0, 14, W, 16, gfx.mix(T.acc, T.bg, 0.85))
        gfx.icon('shield', 3, 16, T.acc)
        gfx.text(r[0][:36], 18, 17, T.fg, SMALL)
        # server rack
        for i in range(LANES):
            y = LY + i * LH
            gfx.rect(dx + 2, y + 2, 20, LH - 4, T.bg3)
            gfx.rect(dx + 5, y + 6, 3, 3, T.good if (now // (300 + i * 70)) % 2 else T.bg2)
            gfx.hline(dx + 10, y + 8, 9, T.dim)
            gfx.hline(dx + 10, y + 12, 9, T.dim)
            # lane
            on = i == self.lane
            gfx.hline(FX, y + LH - 1, W - FX, T.bg2)
            if on:
                gfx.rect(FX, y + 1, W - FX, LH - 2, gfx.mix(T.acc, T.bg, 0.9))
        # firewall wall
        for yy in range(LY, LY + LANES * LH, 4):
            gfx.vline(FX - 3, yy, 2, T.acc2)
        cy = LY + self.lane * LH
        gfx.rect(FX - 5, cy + 2, 4, LH - 4, T.acc)
        # zaps
        for z in self.zaps[:]:
            age = time.ticks_diff(now, z[2])
            if age > 160:
                self.zaps.remove(z)
                continue
            y = LY + z[0] * LH + LH // 2
            gfx.rect(FX, y - 1, z[1] - FX, 3, z[3])
        # packets
        for p in self.packets:
            x = int(p[1])
            y = LY + p[0] * LH + 2
            name = PORTS[p[2]][0]
            gfx.rrect(x, y, PW, LH - 4, 4, T.bg3)
            gfx.rrect(x, y, PW, LH - 4, 4, T.dim, False)
            gfx.text('%d %s' % (p[2], name), x + 4, y + 1, T.fg, SMALL)
            gfx.text(('lan ' if p[4] else 'net ') + p[3], x + 4, y + 11, T.warn if p[3] == BOT else T.dim, TINY)
        # wave banner
        bt = time.ticks_diff(now, self.banner_t)
        if bt < 2200:
            gfx.rrect(20, 52, 200, 44, 6, T.bg2)
            gfx.rrect(20, 52, 200, 44, 6, T.acc2, False)
            gfx.textc('WAVE %d' % (self.wave + 1), 120, 56, T.acc2, BOLD)
            gfx.textc(r[1] if self.wave < len(WAVES) else 'Same rules. Faster packets!', 120, 74, T.fg, SMALL)
            gfx.textc('get ready...', 120, 85, T.dim, TINY)
        self.draw_msg()
