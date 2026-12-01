# SnakeByte OS - Phish Hunter: is this message, link or situation LEGIT or a THREAT?
# Teaches the red flags of social engineering: lookalike domains, urgency, odd senders...
import random, time
from pyos import gfx, sfx, prof, ui
from pyos.theme import T
from pyos.gfx import W, H, SMALL, BOLD, TINY
from pyos.games.common import Game, wrap, chunks

BRANDS = ('novabank', 'shoply', 'flixbox', 'cloudly', 'mailhub', 'gamevault', 'payfast', 'picogram')

# (kind, from/where, text, is_threat, why). {b} = brand domain name, {B} = Brand name
CARDS = (
    ('EMAIL', 'security@{b}-alerts.net', "URGENT! Your account will be deleted in 1 hour. Verify now using the link below.",
     1, "Panic + deadline + a domain that is not {b}.com. Textbook phishing."),
    ('EMAIL', 'noreply@{b}.com', "Your monthly statement is ready. Open the {B} app to read it.",
     0, "Real domain, no link, no pressure. Opening the app yourself is the safe move."),
    ('SMS', '+44 7700 900461', "Parcel on hold! Pay a 1.99 redelivery fee: parcel-fix.top/pay",
     1, "Smishing. Fake parcel fees are one of the most common scam texts."),
    ('EMAIL', 'ceo.office.private@gmail.com', "I'm stuck in a meeting. Buy 5 gift cards and send me the codes. Keep it quiet!",
     1, "CEO fraud: secrecy + gift cards + a personal address. Call your boss to check."),
    ('FILE', 'Attachment, unknown sender', "invoice_8812.pdf.exe",
     1, "Double extension! It ends in .exe, so it is a program, not a PDF."),
    ('POPUP', 'Browser pop-up', "VIRUS DETECTED!! Your PC is locked. Call Tech Support now: 0800 555 0199",
     1, "Real antivirus never tells you to phone a number. Tech support scam."),
    ('CALL', 'Phone call', "Hi, IT department here. We're fixing your account, I just need your password.",
     1, "Vishing (voice phishing). Real IT staff never need your password."),
    ('MFA', 'Push alert, 3:12 AM', "Approve sign-in to {B} from a new device? You are asleep in bed.",
     1, "MFA fatigue: someone already has your password. Deny it, then change the password."),
    ('USB', 'Found in the car park', "A USB stick labelled 'Salaries 2026 - CONFIDENTIAL'.",
     1, "Baiting. A USB stick can pretend to be a keyboard and type commands."),
    ('WIFI', 'Airport Wi-Fi', "'Free_Airport_WiFi' asks for your email address AND email password to connect.",
     1, "Credential harvesting. Wi-Fi never needs your email password."),
    ('EMAIL', 'teacher@school.edu', "Reminder: Friday's homework is on the class page as usual.",
     0, "Expected sender, nothing attached, no link to click, nothing asked of you."),
    ('SMS', '{B}', "Your login code is 482913. {B} will NEVER ask you for this code. (You just asked for it.)",
     0, "You requested it, and it warns you to keep it secret. Legit."),
    ('SMS', 'Unknown number', "Hey sorry, I sent my login code to your number by mistake. Can you forward it?",
     1, "Account takeover! That code unlocks YOUR account, not theirs."),
    ('QR', 'Sticker on a parking meter', "Scan to pay for parking - new QR system!",
     1, "Quishing. Stickers over real QR codes lead to fake payment pages."),
    ('UPDATE', 'Settings app', "System update available. Install it from Settings > Update.",
     0, "Updates from the built-in Settings are the real thing. Patch often!"),
    ('DM', 'Your friend (online)', "lol is this you in this video?? vid-share.click/x9",
     1, "Hacked accounts spam links to friends. Ask them some other way first."),
    ('EMAIL', 'hr@yourcompany.com', "The office is closed on Monday for the holiday. Enjoy the long weekend!",
     0, "Internal sender, no link, no request. Just news."),
    ('WEB', 'Browser', "You typed {b}.com yourself. The padlock shows, the address bar says https://{b}.com/cart",
     0, "Typing the address yourself is the safest way to reach a site."),
    ('EMAIL', 'prize@lucky-winner.biz', "Congratulations! You won a phone! Pay 4.99 shipping to claim it.",
     1, "You can't win a contest you never entered. Advance-fee scam."),
    ('WEB', 'Game forum', "FREE COINS GENERATOR! Enter your game login to get 10000 coins.",
     1, "Free currency generators steal accounts. Always."),
    ('SMS', '{B}', "Your card was used for 900 EUR. Not you? Call the number on the back of your card.",
     0, "It sends you to the number on YOUR card, not to a link. That's how banks do it."),
    ('EMAIL', 'it-helpdesk@yourcompany.com', "Your password expires in 7 days. Change it in the usual portal (no link included).",
     0, "No link, no rush, points you to the normal way in. Fine."),
    ('CALL', 'Caller ID: your bank', "We saw fraud! Move all your money to this 'safe account' right now.",
     1, "Caller ID can be faked. Banks never ask you to move money to a 'safe account'."),
)

LEGIT_URLS = (
    ('https://{b}.com/login', "The domain is {b}.com and it uses HTTPS."),
    ('https://accounts.{b}.com/signin', "accounts. is a subdomain of the real {b}.com."),
    ('https://www.{b}.com/help/reset', "Read right to left: .com, then {b}. It's real."),
    ('https://{b}.com/orders?id=8812', "Real domain. The ?id=... part is just data."),
)
PHISH_URLS = (
    ('https://{t}.com/login', "Lookalike! {t} is not {b}. Read every letter."),
    ('https://{b}.com.account-check.xyz/', "The real domain is account-check.xyz. '{b}.com' is just a label."),
    ('http://{b}-security-alert.com', "Brands don't use {b}-security-alert.com. Extra words = fake."),
    ('http://185.62.13.7/{b}/login', "A raw IP address instead of a name. Classic phishing."),
    ('https://{b}.com@login-verify.ru/', "Everything before @ is ignored! The real host is login-verify.ru."),
    ('https://{b}.support-desk.top/pay', "The domain is support-desk.top, not {b}.com."),
)


def typo(b):
    """Make a lookalike of a domain name, like an attacker would register."""
    for _ in range(10):
        i = random.randint(0, len(b) - 1)
        c = b[i]
        r = random.randint(0, 3)
        if r == 0 and c in 'oli':
            t = b[:i] + {'o': '0', 'l': '1', 'i': 'l'}[c] + b[i + 1:]
        elif r == 1 and c == 'm':
            t = b[:i] + 'rn' + b[i + 1:]
        elif r == 2 and i < len(b) - 1:
            t = b[:i] + b[i + 1] + b[i] + b[i + 2:]
        else:
            t = b[:i] + c + b[i:]
        if t != b:
            return t
    return b + 's'


def make_card():
    b = random.choice(BRANDS)
    B = b[0].upper() + b[1:]
    if random.random() < 0.45:
        threat = random.random() < 0.5
        url, why = random.choice(PHISH_URLS if threat else LEGIT_URLS)
        t = typo(b)
        f = lambda s: s.replace('{b}', b).replace('{t}', t)
        return ('LINK', 'Link in an email from ' + B, f(url), threat, f(why))
    k, frm, txt, threat, why = random.choice(CARDS)
    f = lambda s: s.replace('{b}', b).replace('{B}', B)
    return (k, f(frm), f(txt), threat, f(why))


class Phish(Game):
    NAME = 'PHISH'
    HI = 'phish'

    def __init__(self, os):
        super().__init__(os)
        self.n = 0
        self.recent = []
        self.next_card()

    def next_card(self):
        for _ in range(8):
            c = make_card()
            if c[2] not in self.recent:
                break
        self.recent = (self.recent + [c[2]])[-6:]
        self.card = c
        self.lines = chunks(c[2], 37) if c[0] == 'LINK' else wrap(c[2], 37)
        self.picked = None
        self.t0 = time.ticks_ms()
        self.limit = max(6000, 14000 - self.streak * 500)
        self.n += 1

    def play_key(self, k, n):
        if self.picked is not None:
            if n == 'OK' and time.ticks_diff(time.ticks_ms(), self.t_pick) > 300:
                self.advance()
            return
        if k in ('1', 'l') or n == 'LEFT':
            self.choose(False)
        elif k in ('2', 't') or n == 'RIGHT':
            self.choose(True)

    def choose(self, threat):
        self.picked = threat
        self.t_pick = time.ticks_ms()
        c = self.card
        right = threat is not None and threat == bool(c[3])
        self.right = right
        if right:
            el = time.ticks_diff(self.t_pick, self.t0)
            gain = self.hit(10 + max(0, (self.limit - el) * 10 // self.limit))
            self.say('+%d  %s' % (gain, 'THREAT spotted!' if c[3] else 'correct, it is legit'), T.good)
            sfx.play('coin')
            self.os.byte.react('happy', self.t_pick)
            self.burst(60 if not threat else 180, 112)
            if self.streak >= 15:
                prof.badge('phish15')
            if c[3]:
                prof.stat('phish_caught')
        else:
            self.say('too slow!' if threat is None else ('that was a THREAT' if c[3] else 'that was LEGIT'), T.bad)
            self.miss()

    def advance(self):
        if not self.over:
            self.next_card()

    def tick(self, now):
        if self.over:
            return True
        if self.picked is None and time.ticks_diff(now, self.t0) > self.limit:
            self.choose(None)
        elif self.picked is not None and time.ticks_diff(now, self.t_pick) > (2000 if self.right else 4500):
            self.advance()
        return True

    def help(self):
        return ("Is it LEGIT or a THREAT? Press 1 (or ,) for legit, 2 (or /) for threat. "
                "Red flags: urgency, odd sender domains, lookalike letters, asking for passwords "
                "or codes, gift cards, raw IP links, and anything after an @ in a link.")

    def summary(self):
        return 'cards %d   best streak %d' % (self.n, self.best_streak)

    def draw_game(self, now):
        gfx.fill(T.bg)
        self.hud('#%d' % self.n)
        el = time.ticks_diff(now, self.t0) if self.picked is None else time.ticks_diff(self.t_pick, self.t0)
        frac = max(0.0, 1 - el / self.limit)
        gfx.rect(0, 13, int(W * frac), 2, T.good if frac > 0.4 else (T.warn if frac > 0.2 else T.bad))
        c = self.card
        dx = self.shake_dx()
        # the message card
        x, y = 6 + dx, 19
        rows = min(5, len(self.lines))
        h = 28 + rows * 10
        gfx.rrect(x, y, 228, h, 5, T.bg2)
        ic = {'EMAIL': 'mail', 'DM': 'mail', 'SMS': 'mail', 'LINK': 'wifi', 'WIFI': 'wifi',
              'USB': 'chip', 'FILE': 'chip', 'CALL': 'bolt', 'MFA': 'key', 'UPDATE': 'settings'}.get(c[0], 'bug')
        gfx.icon(ic, x + 5, y + 4, T.acc)
        gfx.rrect(x + 21, y + 4, gfx.tw(c[0], TINY) + 6, 10, 3, T.acc2)
        gfx.text(c[0], x + 24, y + 6, T.bg, TINY)
        gfx.text(c[1][:30], x + gfx.tw(c[0], TINY) + 32, y + 5, T.dim, SMALL)
        gfx.hline(x + 4, y + 18, 220, T.bg3)
        yy = y + 22
        for ln in self.lines[:rows]:
            gfx.text(ln, x + 6, yy, T.st if c[0] == 'LINK' else T.fg, SMALL)
            yy += 10
        if self.picked is not None and not self.right:
            # explain why - this is the lesson
            ws = wrap(c[4], 36)[:3]
            by = 120 - len(ws) * 10 - 6
            gfx.rrect(4, by, 232, len(ws) * 10 + 6, 4, gfx.mix(T.bad, T.bg, 0.75))
            for i, ln in enumerate(ws):
                gfx.text(ln, 9, by + 3 + i * 10, T.fg, SMALL)
        elif self.picked is not None:
            ws = wrap(c[4], 36)[:2]
            by = 120 - len(ws) * 10 - 6
            gfx.rrect(4, by, 232, len(ws) * 10 + 6, 4, gfx.mix(T.good, T.bg, 0.8))
            for i, ln in enumerate(ws):
                gfx.text(ln, 9, by + 3 + i * 10, T.fg, SMALL)
        else:
            # buttons
            for i, (lbl, col) in enumerate((('1  LEGIT', T.good), ('2  THREAT', T.bad))):
                bx = 8 + i * 116
                gfx.rrect(bx, 98, 108, 20, 5, gfx.mix(col, T.bg, 0.7))
                gfx.rrect(bx, 98, 108, 20, 5, col, False)
                gfx.textc(lbl, bx + 54, 103, T.fg, SMALL)
        if self.picked is not None:
            self.draw_msg()
            gfx.textr('ENTER', 236, H - 10, T.dim, SMALL)
        else:
            gfx.rect(0, H - 11, W, 11, T.bg2)
            gfx.text('spot the scam before time runs out', 3, H - 10, T.dim, SMALL)
