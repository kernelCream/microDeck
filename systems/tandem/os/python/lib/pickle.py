# Tandem's own format, not CPython's: what's saved here is read here. As with any pickle, only load what you trust.
class PickleError(Exception):
    pass


PicklingError = UnpicklingError = PickleError
HIGHEST_PROTOCOL = DEFAULT_PROTOCOL = 4


def _say(x):
    if x is None or isinstance(x, (bool, int, str, bytes)):
        return repr(x)
    if isinstance(x, float):
        return repr(x) if x == x and abs(x) != float("inf") else "float('%r')" % x
    t = type(x)
    if t is list:
        return "[" + ",".join([_say(v) for v in x]) + "]"
    if t is tuple:
        return "(" + "".join([_say(v) + "," for v in x]) + ")"
    if t is dict:
        return "{" + ",".join([_say(k) + ":" + _say(v) for k, v in x.items()]) + "}"
    if t is set:
        return "set([" + ",".join([_say(v) for v in x]) + "])"
    if t is frozenset:
        return "frozenset([" + ",".join([_say(v) for v in x]) + "])"
    if t is bytearray:
        return "bytearray(" + repr(bytes(x)) + ")"
    if isinstance(x, tuple) and hasattr(x, "_fields"):
        return "_c(%r)(*%s)" % (t.__name__, _say(tuple(x)))
    if hasattr(x, "__dict__"):
        s = x.__getstate__() if hasattr(x, "__getstate__") else x.__dict__
        return "_o(%r,%s)" % (t.__name__, _say(dict(s) if hasattr(s, "items") else s))
    raise PicklingError("Can't pickle %r" % x)


def _c(n):
    import sys

    for m in [sys.modules.get("__main__")] + list(sys.modules.values()):
        if m and hasattr(m, n):
            return getattr(m, n)
    try:
        import __main__

        return getattr(__main__, n)
    except (ImportError, AttributeError):
        raise UnpicklingError("Can't find " + n)


def _o(n, s):
    c = _c(n)
    x = object.__new__(c)
    if hasattr(x, "__setstate__"):
        x.__setstate__(s)
    else:
        for k, v in s.items():
            setattr(x, k, v)
    return x


def dumps(x, protocol=None, **k):
    return ("tandem1\n" + _say(x)).encode()


def loads(b, **k):
    if bytes(b[:8]) != b"tandem1\n":
        raise UnpicklingError("not made here: CPython's pickles can't be read")
    return eval(bytes(b[8:]).decode(), {"_c": _c, "_o": _o})


def dump(x, f, protocol=None, **k):
    f.write(dumps(x))


def load(f, **k):
    return loads(f.read())
