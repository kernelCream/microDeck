# SnakeByte OS - Cipher Vault: a mini Capture The Flag. Decode the password in the console.
import gc, math, random, time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, BIG, TINY

WORDS = ('firewall', 'packet', 'kernel', 'cipher', 'payload', 'sandbox', 'router', 'socket',
         'token', 'phantom', 'matrix', 'overflow', 'daemon', 'buffer', 'exploit', 'proxy',
         'binary', 'shell', 'vector', 'quantum', 'neon', 'glitch', 'circuit', 'python')


# ============================================================ CIPHER VAULT
def _caesar(s, k):
    return ''.join(chr((ord(c) - 97 + k) % 26 + 97) if 'a' <= c <= 'z' else c for c in s)


def _b64(s):
    import binascii
    return binascii.b2a_base64(s.encode()).decode().strip()


def _sha(s):
    import hashlib, binascii
    return binascii.hexlify(hashlib.sha256(s.encode()).digest()).decode()


# (title, briefing, hint, encoder(secret) -> vault value)
VAULTS = (
    ("Mirror Lock", "The password was stored backwards. Amateur hour.",
     "''.join(reversed(vault))", lambda s: ''.join(reversed(s))),
    ("Caesar's Safe", "Every letter was shifted forward by 3.",
     "chr((ord(c) - 97 - 3) % 26 + 97) for each letter", lambda s: _caesar(s, 3)),
    ("Hex Door", "The password is hidden as a hex string.",
     "import binascii; binascii.unhexlify(vault)", lambda s: ''.join('%02x' % ord(c) for c in s)),
    ("Base64 Box", "Looks like gibberish... with an = at the end?",
     "import binascii; binascii.a2b_base64(vault)", _b64),
    ("ASCII Array", "A list of numbers. Each is a character code.",
     "''.join(chr(n) for n in vault)", lambda s: [ord(c) for c in s]),
    ("Binary Bunker", "Eight bits per letter, separated by spaces.",
     "''.join(chr(int(b, 2)) for b in vault.split())", lambda s: ' '.join('{:08b}'.format(ord(c)) for c in s)),
    ("ROT13 Relay", "Shifted by 13. Do it twice and you're back to start.",
     "same as Caesar with 13", lambda s: _caesar(s, 13)),
    ("Unknown Shift", "Caesar again - but the shift is secret. Brute force it!",
     "for k in range(26): print(k, shifted text) and spot the real word", None),
    ("XOR Gate", "Each byte was XORed with the key 0x2A (42).",
     "bytes([b ^ 42 for b in vault])", lambda s: bytes([ord(c) ^ 42 for c in s])),
    ("XOR Unknown", "XORed with a secret single-byte key. 256 options...",
     "try every key 0-255, look for all-lowercase results", None),
    ("Hash Hunter", "Only the SHA-256 hash survived. `words` holds a leaked wordlist.",
     "hash each word in words and compare with vault", _sha),
    ("Onion", "Layers! Base64 on the outside, Caesar +5 inside.",
     "decode base64 first, then shift back by 5", lambda s: _b64(_caesar(s, 5))),
)


class VaultList(ui.Screen):
    animated = True

    def __init__(self, os):
        super().__init__(os)
        n = prof.d['vault']
        items = []
        for i, v in enumerate(VAULTS):
            items.append({'label': '%2d %s' % (i + 1, v[0]) if i <= n else '%2d ????????' % (i + 1),
                          'locked': i > n, 'right': 'CRACKED' if i < n else ('' if i > n else 'NEW'),
                          'rc': T.good if i < n else T.warn})
        self.menu = ui.Menu(items, 6, 30, 222, 13, 7)
        self.menu.sel = min(n, len(VAULTS) - 1)
        self.menu.top = max(0, self.menu.sel - 6)

    def resume(self):
        self.__init__(self.os)

    def key(self, k):
        r = self.menu.key(k)
        if r == 'OK':
            if self.menu.sel <= prof.d['vault']:
                sfx.play('select')
                self.os.push(Vault(self.os, self.menu.sel))
            else:
                sfx.play('error')
        elif ui.nav(k) == 'BACK':
            self.os.pop()

    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('Cipher Vault', self.os)
        gfx.icon('key', 6, 16, T.warn)
        gfx.text('Crack the vault, steal the password.', 22, 17, T.dim, SMALL)
        self.menu.draw()


class Vault(ui.Screen):
    animated = True

    def __init__(self, os, lv):
        super().__init__(os)
        self.lv = lv
        self.title, self.brief, self.hint, enc = VAULTS[lv]
        self.secret = random.choice(WORDS)
        s = self.secret
        if lv == 7:
            k = random.randint(4, 22)
            self.value = _caesar(s, k)
        elif lv == 9:
            k = random.randint(1, 255)
            self.value = bytes([ord(c) ^ k for c in s])
        else:
            self.value = enc(s)
        ns = os.engine.ns
        ns['vault'] = self.value
        if lv == 10:
            ns['words'] = list(WORDS)
        self.state = 'locked'
        self.t = time.ticks_ms()
        self.shake = 0
        self.hints = 0
        os.byte.react('think', self.t, 3000)

    def key(self, k):
        n = ui.nav(k)
        if self.state == 'open':
            if n in ('OK', 'BACK'):
                self.os.pop()
            return
        if n == 'BACK':
            self.os.pop()
        elif n == 'TAB':
            from pyos.console import Console
            c = Console(self.os)
            c.add('sys', 'Vault %d loaded into variable: vault' % (self.lv + 1))
            if self.lv == 10:
                c.add('sys', 'Wordlist loaded into: words')
            c.add('sys', 'ESC to go back and enter the password.')
            self.os.push(c)
        elif n == 'OK':
            self.os.push(ui.Prompt(self.os, 'Vault password', self.attempt, '', False, 24,
                                   'Type the decoded password'))

    def attempt(self, s):
        if s.strip().lower() == self.secret:
            self.state = 'open'
            self.t = time.ticks_ms()
            sfx.play('success')
            self.os.byte.react('wow', self.t, 4000)
            first = self.lv == prof.d['vault']
            if first:
                prof.d['vault'] += 1
                prof.add_xp(30 + self.lv * 5, 'vault')
                if prof.d['vault'] >= 5:
                    prof.badge('vault5')
                if prof.d['vault'] >= len(VAULTS):
                    prof.badge('vault_all')
                prof.save()
        else:
            self.shake = 12
            sfx.play('error')
            self.os.byte.react('error', time.ticks_ms())

    def help(self):
        self.hints += 1
        return "%s\n\nPress TAB to open the console - the encoded password is in the variable `vault`. Hint: %s" % (self.brief, self.hint)

    def draw(self):
        gfx.fill(T.bg)
        ui.status_bar('Vault %d: %s' % (self.lv + 1, self.title), self.os)
        t = time.ticks_diff(time.ticks_ms(), self.t)
        # door
        cx, cy, r = 44, 62, 30
        dx = 0
        if self.shake:
            self.shake -= 1
            dx = 3 if self.shake % 2 else -3
        cx += dx
        opened = self.state == 'open'
        ang = (min(1.0, t / 900) * 3.1416 * 2) if opened else 0
        gfx.circle(cx, cy, r + 3, T.bg3)
        gfx.circle(cx, cy, r, T.bg2)
        gfx.circle(cx, cy, r, T.dim, False)
        for i in range(6):
            a = ang + i * 1.047
            gfx.line(cx, cy, cx + int(math.cos(a) * (r - 6)), cy + int(math.sin(a) * (r - 6)), T.dim)
        gfx.circle(cx, cy, 8, T.good if opened else T.bad)
        for i in range(8):
            a = i * 0.785
            gfx.circle(cx + int(math.cos(a) * (r - 3)), cy + int(math.sin(a) * (r - 3)), 1, T.fg)
        gfx.text('ACCESS GRANTED' if opened else 'LOCKED', 6, 100, T.good if opened else T.bad, SMALL)
        # brief + ciphertext
        x = 84
        y = 18
        for ln in gfx.wrap(self.brief, 152, SMALL)[:3]:
            gfx.text(ln, x, y, T.fg, SMALL)
            y += 10
        y += 3
        gfx.text('vault =', x, y, T.dim, SMALL)
        y += 11
        v = repr(self.value)
        gfx.rrect(x - 2, y - 2, 154, 4 + min(4, (len(v) + 24) // 25) * 10, 3, T.black)
        for i in range(0, min(len(v), 100), 25):
            gfx.text(v[i:i + 25], x + 1, y, T.st, SMALL)
            y += 10
        if opened:
            gfx.textc('password: ' + self.secret, 160, 106, T.good, SMALL)
            gfx.textc('ENTER continue', 160, 120, T.dim, TINY)
        else:
            x = ui.keycap('TAB console', 4, H - 11, T.acc)
            x = ui.keycap('ENTER password', x, H - 11, T.good)
            ui.keycap('OPT hint', x, H - 11, T.dim)
