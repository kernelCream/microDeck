# SnakeByte OS - tiny synthesizer for UI sounds (ES8311 speaker on the ADV).
import micropython, array

_snd = None
on = True
vol = 60
_P = array.array('i', [0] * 8)

SOUNDS = {
    'tick':    ((1900, 6),),
    'move':    ((1300, 10),),
    'select':  ((880, 25), (1320, 40)),
    'back':    ((990, 25), (660, 40)),
    'ok':      ((880, 45), (1320, 90)),
    'error':   ((196, 90), (147, 140)),
    'success': ((660, 55), (880, 55), (1320, 140)),
    'level':   ((523, 80), (659, 80), (784, 80), (1047, 90), (0, 30), (1047, 200)),
    'badge':   ((988, 70), (1319, 70), (1760, 160)),
    'boot':    ((392, 70), (523, 70), (659, 70), (784, 170)),
    'type':    ((2400, 3),),
    'coin':    ((1319, 50), (1976, 120)),
    'lose':    ((440, 90), (370, 90), (311, 200)),
}


def init(snd):
    global _snd
    _snd = snd


_BUF = bytearray(2048)          # one small reusable buffer: no big allocation per sound
_MV = memoryview(_BUF)
_N = len(_BUF) // 2


@micropython.viper
def _gen(out: ptr16, p: ptr32):
    """Render p[1] samples of a note into out[p[0]:], starting p[5] samples into a note that is
    p[6] samples long. p[7] carries the oscillator phase between chunks."""
    start = p[0]
    n = p[1]
    step = p[2]
    amp = p[3]
    wave = p[4]
    i = p[5]
    nn = p[6]
    ph = p[7]
    att = 40
    j = 0
    while j < n:
        ph = (ph + step) & 0xFFFF
        a = amp * (nn - i) // nn
        if i < att:
            a = a * i // att
        if step == 0:
            v = 0
        elif wave == 0:
            v = a if ph < 0x8000 else 0 - a
        else:
            t = ph if ph < 0x8000 else 0xFFFF - ph
            v = (t - 0x4000) * a // 0x4000
        out[start + j] = v & 0xFFFF
        i += 1
        j += 1
    p[7] = ph


def tone_seq(notes, wave=1):
    if not (on and _snd and _snd.ok):
        return
    rate = _snd.RATE
    amp = vol * 140
    p = _P
    fill = 0
    for f, ms in notes:
        nn = ms * rate // 1000
        done = 0
        p[2] = f * 65536 // rate; p[3] = amp; p[4] = wave; p[6] = nn; p[7] = 0
        while done < nn:
            k = min(nn - done, _N - fill)
            p[0] = fill; p[1] = k; p[5] = done
            _gen(_BUF, p)
            fill += k
            done += k
            if fill == _N:
                _snd.write(_BUF)
                fill = 0
    if fill:
        _snd.write(_MV[:fill * 2])


def play(name):
    s = SOUNDS.get(name)
    if s:
        tone_seq(s, 0 if name in ('error', 'lose') else 1)


def beep(freq=880, ms=120):
    tone_seq(((max(40, min(8000, int(freq))), max(5, min(800, int(ms)))),), 1)
