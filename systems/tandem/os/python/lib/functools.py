def partial(f, *a, **k):
    def p(*b, **l):
        m = dict(k)
        m.update(l)
        return f(*(a + b), **m)

    return p


def update_wrapper(w, f, assigned=None, updated=None):
    return w


def wraps(f, assigned=None, updated=None):
    return lambda w: w


_none = object()


def reduce(f, v, first=_none):
    it = iter(v)
    if first is _none:
        try:
            first = next(it)
        except StopIteration:
            raise TypeError("reduce() of empty iterable with no initial value")
    for x in it:
        first = f(first, x)
    return first


def lru_cache(maxsize=128, typed=False):
    def deco(f, most=maxsize if isinstance(maxsize, int) else None):
        from collections import OrderedDict

        c = OrderedDict()

        def g(*a, **k):
            key = (a, tuple(sorted(k.items()))) if k else a
            try:
                r = c[key]
                if most:
                    del c[key]
                    c[key] = r
                return r
            except KeyError:
                pass
            r = f(*a, **k)
            if most and len(c) >= most:
                del c[next(iter(c))]
            c[key] = r
            return r

        return g

    return deco(maxsize, 128) if callable(maxsize) else deco


def cache(f):
    return lru_cache(None)(f)


def cmp_to_key(f):
    class K:
        def __init__(self, v):
            self.v = v

        def __lt__(self, o):
            return f(self.v, o.v) < 0

        def __gt__(self, o):
            return f(self.v, o.v) > 0

        def __eq__(self, o):
            return f(self.v, o.v) == 0

    return K


def total_ordering(c):
    if hasattr(c, "__lt__"):
        c.__gt__ = lambda a, b: b < a
        c.__le__ = lambda a, b: not b < a
        c.__ge__ = lambda a, b: not a < b
    return c
