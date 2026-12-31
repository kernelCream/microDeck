"""This deck: its speaker, battery, motion sensor, radio and desktop."""
import _tandem as _t


def beep(hz=880, ms=120, volume=50):
    _t.beep(hz, ms, volume)


def play(notes, ms=150, volume=50):
    """play("C5 E5 G5 - C6")"""
    for n in notes.split() if isinstance(notes, str) else notes:
        if n != "-":
            if isinstance(n, str):
                k = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}[n[0].upper()] + n.count("#") - n[1:].count("b")
                n = int(440 * 2 ** ((k + 12 * int(n[-1]) - 57) / 12) + 0.5)
            _t.beep(n, ms, volume)
        _t.sleep_ms(ms + 20)


def picture(pixels=None, w=240, h=135):
    """Shows a picture over the terminal's text: RGB565, two bytes a dot, as framebuf draws them. None: the text again."""
    if pixels is None:
        _t.picture()
    else:
        _t.picture(pixels, w, h)


_KEYS = {"\r": "ENTER", "\n": "ENTER", "\x1b": "ESC", "\t": "TAB", "\x7f": "DEL", "\b": "DEL", "\x1b[A": "UP", "\x1b[B": "DOWN", "\x1b[C": "RIGHT", "\x1b[D": "LEFT"}


def key(timeout=None):
    """The next key: the letter, or UP DOWN LEFT RIGHT ENTER ESC TAB DEL. None if there's none within timeout seconds; key(0) only looks."""
    k = _t.key(-1 if timeout is None else int(timeout * 1000))
    return _KEYS.get(k, k)


def battery():
    """Percent, None if it isn't known."""
    p = _t.deck(0)
    return p if p >= 0 else None


def volts():
    return _t.deck(1) / 1000


def temperature():
    """The chip's, in Celsius."""
    t = _t.deck(2)
    return t / 100 if t > -90000 else None


def memory():
    """Free, in bytes."""
    return _t.deck(3)


def tilt():
    """(x left, y towards you, z up), in g. Lying flat: (0, 0, 1)."""
    return _t.tilt()[:3]


def turn():
    """How fast it's being turned, in degrees a second."""
    return _t.tilt()[3:]


def i2c():
    return _t.i2c()


def wifi():
    """The networks around: a list of (name, dBm, channel, security, address), the strongest first."""
    v = [l.split("\t") for l in _t.wifi().split("\n") if l]
    return sorted([(n, int(r), int(c), s, m) for n, r, c, s, m in v], key=lambda x: -x[1])


def ping(host, timeout=1000, seq=1):
    """Milliseconds there and back, None if nobody answers."""
    r = _t.ping(host, timeout, seq)
    return r[0] if r else None


def notify(title, text=""):
    from shlex import quote

    _t.run("notify-send " + quote(title) + " " + quote(text), None, 2, 2, 0)


def open(what):
    """An app by its name, or a file with the app for it."""
    from shlex import quote

    return _t.run("open " + quote(what), None, 0, 0, 0)[0] == 0
