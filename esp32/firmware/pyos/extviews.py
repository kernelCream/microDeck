# SnakeByte OS - what the CYD second screen (320x240) shows for each screen. See ext.py.
# key(os) is a cheap fingerprint of everything a view depends on; the view is only re-recorded
# (and the changed rows re-sent) when it changes. draw(os, c) records the view onto a Canvas.
import time
from pyos import gfx, prof, ui
from pyos.theme import T
from pyos.gfx import SMALL, BOLD, BIG, TINY

EW, EH = 320, 240
TOP, BOT = 27, EH - 19          # body area between the header and the footer
TXT = 300                       # text width in the body


def _base(os):
    """(screen the view is about, dialog on top of it or None)."""
    st = os.stack
    if not st:
        return None, None
    i = len(st) - 1
    while i > 0 and isinstance(st[i], ui.Dialog):
        i -= 1
    return st[i], (st[-1] if i < len(st) - 1 else None)


def _clock(os):
    if not os.clock_ok:
        return None
    tm = time.localtime(time.time() + prof.d.get('tz', 0) * 3600)
    return '%02d:%02d' % (tm[3], tm[4])


def key(os):
    scr, dlg = _base(os)
    k = (id(scr), id(dlg), T.name, prof.d['xp'], len(prof.d['badges']), os.batt, _clock(os),
         os.byte.mood)
    f = _KEYS.get(type(scr).__name__)
    if f:
        k += f(scr)
    if dlg is not None:
        k += (getattr(dlg, 'page', 0), getattr(dlg, 'scroll', 0))
    return k


def draw(os, c):
    scr, dlg = _base(os)
    c.bg = T.bg
    name = type(scr).__name__
    _header(os, c, getattr(scr, 'title', '') or _TITLES.get(name, name))
    _VIEWS.get(name, _default)(os, scr, c)
    if dlg is not None:
        _dialog(dlg, c)
    _footer(c)


# ------------------------------------------------------------------ chrome
def _header(os, c, title):
    c.rect(0, 0, EW, 22, T.bg2)
    c.hline(0, 22, EW, gfx.mix(T.acc, T.bg, 0.5))
    x = c.text('Snake', 8, 5, T.good, BOLD)
    x = c.text('Byte', x, 5, T.acc, BOLD)
    if title:
        c.text(title[:24], x + 12, 6, T.fg, SMALL)
    rx = EW - 8
    bat = os.batt
    if bat is not None:
        rx -= 22
        c.rect(rx, 6, 19, 10, T.dim, False)
        c.rect(rx + 19, 9, 2, 4, T.dim)
        col = T.good if bat > 40 else (T.warn if bat > 15 else T.bad)
        c.rect(rx + 2, 8, max(1, 15 * bat // 100), 6, col)
        rx -= 6
    clk = _clock(os)
    if clk:
        c.textr(clk, rx, 5, T.fg, BOLD)


def _footer(c):
    lv, into, need = prof.level_info()
    y = BOT + 1
    c.rect(0, y, EW, EH - y, T.bg2)
    c.hline(0, y, EW, gfx.mix(T.acc, T.bg, 0.6))
    x = c.text('Lv%d' % lv, 8, y + 5, T.acc, SMALL)
    c.text(prof.rank(lv), x + 8, y + 5, T.acc2, SMALL)
    c.bar(184, y + 7, 70, 6, into / need, T.acc, T.bg3)
    c.textr('%d/%d XP' % (into, need), EW - 6, y + 6, T.dim, TINY)


def _byte_static(os, cx, cy, s, gear):
    """Byte without the time-based wobble and blinking, so every band sees the same pose."""
    b = os.byte
    saved = b.t, b.look, b.blink_at, b.talking
    b.t, b.look, b.blink_at, b.talking = 0, 0.0, -100000, False
    try:
        b.draw(cx, cy, s, False, gear)
    finally:
        b.t, b.look, b.blink_at, b.talking = saved


def _byte(os, c, cx, cy, s=1.0):
    h = int(46 * s)
    gear = 'shades' if prof.level() >= 10 else None
    c.ops.append((cy - h // 2 - int(14 * s), cy + h // 2 + 2, _byte_static,
                  (os, cx, cy, s, gear), 2))


def _para(c, s, x, y, w, col, maxy=BOT - 4, lh=11, font=SMALL, rich=False):
    """Word-wrapped text; returns the y below it."""
    for ln in gfx.wrap(s, w, font):
        if y + lh > maxy:
            c.text('...', x, y - 2, T.dim, SMALL)
            break
        if rich:
            from pyos.learn import draw_rich
            c.call(draw_rich, (ln, x, y, col), 2, lh)
        else:
            c.text(ln, x, y, col, font)
        y += lh
    return y


def _card(c, x, y, w, h, title=None, col=None):
    col = col or T.acc
    c.rrect(x, y, w, h, 6, T.bg2)
    c.rrect(x, y, w, h, 6, gfx.mix(col, T.bg2, 0.45), False)
    if title:
        c.rect(x + 10, y - 1, gfx.tw(title, SMALL) + 8, 3, T.bg2)
        c.text(title, x + 14, y - 4, col, SMALL)


def _safe_help(scr):
    # help() of a lesson, a mission or the vault counts as a used hint, so never call those
    if type(scr).__name__ in ('Player', 'Console', 'Vault'):
        return None
    try:
        return scr.help()
    except Exception:
        return None


# ------------------------------------------------------------------- views
def _stats(c, y):
    s = prof.d['stats']
    from pyos.lessons.index import CHAPTERS
    total = sum(ch[3] for ch in CHAPTERS)
    items = (('lessons', '%d/%d' % (len(prof.d['done']), total)),
             ('badges', '%d/%d' % (len(prof.d['badges']), len(prof.BADGES))),
             ('best combo', str(prof.d.get('combo_best', 0))),
             ('minutes', str(s.get('time', 0) // 60)))
    w = (EW - 16) // len(items)
    for i, (k, v) in enumerate(items):
        x = 8 + i * w
        c.rrect(x, y, w - 6, 30, 5, T.bg2)
        c.textc(v, x + (w - 6) // 2, y + 3, T.warn, BOLD)
        c.textc(k, x + (w - 6) // 2, y + 20, T.dim, TINY)
    return y + 34


def _default(os, scr, c):
    """Byte, what Byte has to say about this screen, and your stats."""
    c.vgrad(0, 23, EW, 70, T.bg2, T.bg)
    _byte(os, c, 50, 64, 1.0)
    say = getattr(scr, 'say_text', None) or _safe_help(scr) or ''
    if type(scr).__name__ == 'Home' and not prof.d['done']:
        say = say or 'Start with Learn > Chapter 1!'
    _card(c, 96, 32, EW - 104, 112, 'Byte says', T.acc2)
    _para(c, say, 104, 40, EW - 120, T.fg, 32 + 108)
    y = _stats(c, 152)
    try:
        from pyos.home import next_lesson
        nl = next_lesson()
    except Exception:
        nl = None
    if nl and y + 12 < BOT:
        c.text('Next lesson: ch%d.%d %s' % (nl[0] + 1, nl[1] + 1, nl[2]), 8, y + 1, T.dim, SMALL)


def _k_home(scr):
    return (scr.say_text,)


def _k_player(scr):
    return (scr.i, scr.ran, scr.qsel, scr.qans, scr.finished)


def _player(os, p, c):
    """The whole lesson step at once: no scrolling needed on the big screen."""
    from pyos.learn import code_box
    c.text('%d.%d' % (p.ci + 1, p.li + 1), 8, TOP + 2, T.acc2, BOLD)
    c.text(p.title[:30], 40, TOP + 2, T.fg, BOLD)
    n = len(p.steps)
    c.textr('step %d/%d' % (min(p.i + 1, n), n), EW - 8, TOP + 4, T.dim, SMALL)
    seg = (EW - 16) // n
    for j in range(n):
        c.rect(8 + j * seg, TOP + 18, seg - 2, 3,
               T.acc if j < p.i or p.finished else (T.acc2 if j == p.i else T.bg3))
    y = TOP + 28
    if p.finished:
        c.textc('LESSON COMPLETE', EW // 2, y + 8, T.good, BIG)
        for s in range(3):
            c.icon('star', EW // 2 - 54 + s * 38, y + 34, T.warn if s < p.stars else T.bg3, 3)
        _byte(os, c, EW // 2, y + 120, 0.9)
        return
    st = p.step()
    kind = st[0]
    if kind == 't':
        _byte(os, c, 34, y + 30, 0.6)
        _card(c, 70, y, EW - 78, BOT - y - 4)
        _para(c, st[1], 78, y + 6, EW - 94, T.fg, BOT - 8, rich=True)
    elif kind == 'ex':
        c.text('EXAMPLE', 8, y, T.acc2, BOLD)
        y += 16
        lines = st[1].split('\n')[:9]
        h = 6 + len(lines) * 10
        c.call(code_box, (st[1], 8, y, EW - 16, 9), 2, h)
        y += h + 6
        if p.out:
            c.text('output', 8, y, T.dim, TINY)
            y += 8
            for ln in p.out:
                if y + 10 > BOT - 2:
                    break
                c.text(ln[:50], 8, y, T.acc, SMALL)
                y += 10
        else:
            _para(c, st[2], 8, y, TXT, T.fg, BOT - 2, rich=True)
    elif kind == 'do':
        _card(c, 8, y + 4, EW - 16, BOT - y - 10, 'CHALLENGE  +25 XP', T.acc2)
        y = _para(c, st[1], 18, y + 14, EW - 36, T.fg, BOT - 40, rich=True)
        c.text('ENTER on the Cardputer opens the console.', 18, BOT - 26, T.dim, SMALL)
        _byte(os, c, EW - 40, BOT - 34, 0.4)
    elif kind == 'q':
        c.text('QUIZ', 8, y, T.warn, BOLD)
        y = _para(c, st[1], 8, y + 16, TXT, T.fg, y + 16 + 44, rich=True) + 4
        for i, o in enumerate(st[2]):
            bg, tc = T.bg3, T.fg
            if p.qans is not None:
                if i == st[3]:
                    bg, tc = T.good, T.bg
                elif i == p.qans:
                    bg, tc = T.bad, T.bg
            elif i == p.qsel:
                bg = gfx.mix(T.acc, T.bg, 0.6)
            c.rrect(8, y, EW - 16, 17, 4, bg)
            c.text('%d' % (i + 1), 15, y + 4, T.warn if bg == T.bg3 else tc, SMALL)
            c.text(o[:46], 30, y + 4, tc, SMALL)
            y += 20
        if p.qans is not None:
            ok = p.qans == st[3]
            _para(c, ('Correct! ' if ok else 'Answer: %d. ' % (st[3] + 1)) + st[4], 8, y + 2,
                  TXT, T.good if ok else T.warn, BOT - 2)


def _k_console(scr):
    ln = scr.lines
    m = scr.mission
    return (len(ln), id(ln[-1]) if ln else 0, scr.inp.text, scr.scroll, scr.running,
            scr.block is None, m.done if m else None, bool(scr.cands))


def _cline(kind, txt, x, y):
    from pyos.engine import tokenize
    if kind in ('in', 'inw'):
        if kind == 'in':
            gfx.text(txt[:4], x, y, T.dim, SMALL)
            txt = txt[4:]
            x += 24
        for s, col in tokenize(txt):
            x = gfx.text(s, x, y, col, SMALL)
    else:
        col = {'out': T.fg, 'res': T.acc, 'err': T.bad, 'tip': T.warn, 'sys': T.dim,
               'ok': T.good, 'warn': T.warn}.get(kind, T.fg)
        if kind == 'ok':
            gfx.rect(0, y - 1, EW, 11, gfx.mix(T.good, T.bg, 0.8))
        gfx.text(txt, x, y, col, SMALL)


def _console(os, scr, c):
    """Twice the scrollback of the Cardputer, plus the whole mission text."""
    from pyos.engine import tokenize
    y = TOP
    m = scr.mission
    if m:
        col = T.good if m.done else T.acc2
        lines = gfx.wrap(m.task, EW - 30, SMALL)[:5]
        h = 18 + 10 * len(lines)
        c.rect(0, y - 4, EW, h, gfx.mix(col, T.bg, 0.82))
        c.rect(0, y - 4, 3, h, col)
        c.icon('flag' if not m.done else 'check', 8, y, col)
        c.text('MISSION' if not m.done else 'MISSION COMPLETE!', 26, y + 1, col, BOLD)
        for i, ln in enumerate(lines):
            c.text(ln, 26, y + 15 + i * 10, T.fg, SMALL)
        y += h
    rows = (BOT - 2 - y) // 10
    cur = None
    if not scr.running and not (m and m.done):
        cur = scr.prompt() + scr.inp.text
    show = scr.lines
    end = len(show) - scr.scroll
    start = max(0, end - (rows - (1 if cur is not None else 0)))
    for kind, txt in show[start:end]:
        c.call(_cline, (kind, txt, 4, y), 3, 10)
        y += 10
    if cur is not None:
        x = c.text(scr.prompt(), 4, y, T.acc if scr.block is None else T.dim, SMALL)
        cols = (EW - x - 10) // 6
        t = scr.inp.text
        if len(t) > cols:
            t = t[len(t) - cols:]
        for s, col in tokenize(t):
            x = c.text(s, x, y, col, SMALL)
        c.rect(x + 1, y - 1, 6, 11, T.acc)
    if scr.running:
        c.textr('running...  ESC stops it', EW - 6, BOT - 12, T.warn, SMALL)
    if scr.scroll:
        c.rrect(EW - 60, TOP, 54, 13, 4, T.bg3)
        c.text('scroll', EW - 52, TOP + 3, T.warn, SMALL)


def _vault(os, scr, c):
    _byte(os, c, 40, 60, 0.7)
    _card(c, 84, 32, EW - 92, 150, 'The vault', T.warn)
    _para(c, getattr(scr, 'brief', ''), 92, 40, EW - 108, T.fg, 32 + 146)
    c.text('OPT on the Cardputer gives a hint (it costs a star).', 8, BOT - 14, T.dim, SMALL)


def _dialog(dlg, c):
    name = type(dlg).__name__
    title = getattr(dlg, 'title', None)
    if name == 'Bubble':
        title = 'Byte says'
    lines = getattr(dlg, 'lines', None)
    body = ' '.join(lines) if lines else ''
    y, h = 60, BOT - 64
    c.rrect(14, y + 3, EW - 24, h, 8, T.black)
    _card(c, 10, y, EW - 24, h, title and str(title)[:40], T.acc2 if name == 'Bubble' else T.acc)
    _para(c, body, 22, y + 12, EW - 48, T.fg, y + h - 6)


_KEYS = {'Home': _k_home, 'Player': _k_player, 'Console': _k_console}
_VIEWS = {'Player': _player, 'Console': _console, 'Vault': _vault}
_TITLES = {'Home': 'home', 'Player': 'lesson', 'Chapters': 'Learn', 'Lessons': 'Learn'}
