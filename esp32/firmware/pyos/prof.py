# SnakeByte OS - your profile: XP, levels, ranks, badges, stats, settings. Saved to flash.
import json, os, sys

PATH = 'sim/save.json' if sys.platform == 'linux' else '/snakebyte.json'

RANKS = ('Noob', 'Hello Worlder', 'Variable Tamer', 'Loop Rider', 'List Wrangler',
         'Function Smith', 'Bug Squasher', 'Class Architect', 'Bit Twiddler',
         'Cipher Breaker', 'Hash Slinger', 'Packet Whisperer', 'Net Runner',
         'Threat Hunter', 'White Hat', 'Red Teamer', 'Cyber Sage', "Byte's Equal")

# id: (name, description, icon)
BADGES = {
    'first_print': ('Hello, World!', 'Ran your very first print().', 'console'),
    'first_error': ('Bug Magnet', 'Survived your first error. Welcome to coding!', 'bug'),
    'errs_25':     ('Battle Scarred', 'Survived 25 errors. Pros make thousands.', 'bug'),
    'cmds_50':     ('Keyboard Warrior', 'Ran 50 commands in the console.', 'console'),
    'cmds_500':    ('Terminal Junkie', 'Ran 500 commands. You live here now.', 'console'),
    'loop':        ('Loop de Loop', 'Wrote your first loop.', 'bolt'),
    'func':        ('Function Creator', 'Defined your first function.', 'chip'),
    'klass':       ('Architect', 'Defined your first class.', 'chip'),
    'combo5':      ('On Fire', '5 challenges in a row with no hints.', 'bolt'),
    'combo10':     ('Unstoppable', '10 challenges in a row with no hints.', 'trophy'),
    'quiz20':      ('Quiz Whiz', '20 quiz answers right on the first try.', 'star'),
    'oracle10':    ('The Oracle', 'Hit a 10x streak in Output Oracle.', 'star'),
    'vault5':      ('Safe Cracker', 'Cracked 5 Cipher Vaults.', 'key'),
    'vault_all':   ('Ghost in the Shell', 'Cracked every Cipher Vault.', 'key'),
    'brake':       ('Emergency Brake', 'Stopped a runaway program.', 'flag'),
    'tab10':       ('Lazy Genius', 'Used Tab autocomplete 10 times.', 'bolt'),
    'wifi':        ('Connected', 'Joined a Wi-Fi network.', 'wifi'),
    'lvl10':       ('1337', 'Reached level 10.', 'trophy'),
    'night':       ('Night Owl', 'Coded after midnight.', 'star'),
    'scholar':     ('Scholar', 'Finished 25 lessons.', 'learn'),
    'phish15':     ('Unphishable', 'Spotted 15 scams in a row in Phish Hunter.', 'mail'),
    'firewall5':   ('Human Firewall', 'Survived wave 5 in Firewall.', 'shield'),
    'loghunt':     ('Log Detective', 'Caught 25 attacks in Log Hunter.', 'flag'),
    'heist_all':   ('Ethical Hacker', 'Finished every Net Heist pentest.', 'skull'),
}

DEFAULT = {
    'v': 1, 'name': '', 'xp': 0, 'theme': 'Neon', 'sound': True, 'vol': 60, 'bright': 70,
    'chat': 1, 'flip': False, 'bgr': False, 'done': {}, 'steps': {}, 'badges': [],
    'stats': {}, 'hi': {}, 'vault': 0, 'wifi': ['', ''], 'boots': 0, 'combo': 0,
    'combo_best': 0, 'onboard': False, 'tz': 0, 'wifiboot': False,
    'ext': True, 'extrot': 1, 'extbright': 70,
}

d = {}
events = []          # drained by the UI: ('xp', n, why) / ('level', n) / ('badge', id)


def load():
    global d
    d = dict(DEFAULT)
    try:
        with open(PATH) as f:
            d.update(json.load(f))
    except Exception:
        pass
    for k in ('done', 'steps', 'stats', 'hi'):
        d[k] = dict(d[k])
    d.pop('radio', None)        # old setting that started Wi-Fi at every boot
    d.pop('extflip', None)      # old second-screen flip, now 'extrot'


def save():
    try:
        tmp = PATH + '.tmp'
        with open(tmp, 'w') as f:
            json.dump(d, f)
        try:
            os.remove(PATH)
        except OSError:
            pass
        os.rename(tmp, PATH)
    except Exception as e:
        print('save failed', e)


def reset():
    global d
    keep = {k: d[k] for k in ('flip', 'bgr', 'wifi', 'bright', 'vol', 'sound', 'wifiboot', 'ext', 'extrot', 'extbright')}
    d = dict(DEFAULT)
    for k in ('done', 'steps', 'stats', 'hi'):
        d[k] = {}
    d['badges'] = []
    d.update(keep)
    save()


# ------------------------------------------------------------------ levels
def cost(level):
    """XP needed to go from `level` to `level + 1`."""
    return 60 + 40 * (level - 1)


def level_info(xp=None):
    xp = d['xp'] if xp is None else xp
    lv = 1
    while xp >= cost(lv):
        xp -= cost(lv)
        lv += 1
    return lv, xp, cost(lv)        # level, xp into level, xp needed for next


def level():
    return level_info()[0]


def rank(lv=None):
    lv = level() if lv is None else lv
    return RANKS[min(lv, len(RANKS)) - 1]


def add_xp(n, why=''):
    if n <= 0:
        return
    before = level()
    d['xp'] += n
    events.append(('xp', n, why))
    after = level()
    for lv in range(before + 1, after + 1):
        events.append(('level', lv))
    if after >= 10:
        badge('lvl10')


def badge(bid):
    if bid in BADGES and bid not in d['badges']:
        d['badges'].append(bid)
        events.append(('badge', bid))
        add_xp(15, 'badge')
        return True
    return False


def stat(k, n=1):
    s = d['stats']
    s[k] = s.get(k, 0) + n
    return s[k]


def get(k, default=None):
    return d.get(k, default)


def put(k, v):
    d[k] = v


# ---------------------------------------------------------- lesson progress
def lesson_done(key):
    return key in d['done']


def mark_lesson(key, stars=1):
    first = key not in d['done']
    d['done'][key] = max(stars, d['done'].get(key, 0))
    if first:
        add_xp(20, 'lesson')
        if len(d['done']) >= 25:
            badge('scholar')
    save()
    return first


def combo(ok):
    if ok:
        d['combo'] += 1
        d['combo_best'] = max(d['combo_best'], d['combo'])
        if d['combo'] >= 5:
            badge('combo5')
        if d['combo'] >= 10:
            badge('combo10')
    else:
        d['combo'] = 0
    return d['combo']


load()
