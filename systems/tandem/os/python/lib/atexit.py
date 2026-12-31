import _tandem

_all = []


def _run():
    while _all:
        f, a, k = _all.pop()
        f(*a, **k)


def register(f, *a, **k):
    _all.append((f, a, k))
    _tandem.atexit(_run)
    return f


def unregister(f):
    _all[:] = [x for x in _all if x[0] != f]
