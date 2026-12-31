import ujson as _j
from io import StringIO as _S


class JSONDecodeError(ValueError):
    def __init__(self, msg, doc="", pos=0):
        super().__init__(msg)
        self.msg, self.doc, self.pos = msg, doc, pos


def loads(s, **k):
    try:
        r = _j.loads(s)
    except ValueError:
        raise JSONDecodeError("not valid JSON" if s.strip() else "Expecting value: line 1 column 1 (char 0)", s)
    h = k.get("object_hook")
    return _hook(r, h) if h else r


def _hook(x, h):
    if isinstance(x, list):
        return [_hook(v, h) for v in x]
    if isinstance(x, dict):
        return h({a: _hook(v, h) for a, v in x.items()})
    return x


def load(f, **k):
    return loads(f.read(), **k)


def _str(s, ascii):
    if not ascii or s.isascii():
        return _j.dumps(s)
    o = []
    for c in s:
        n = ord(c)
        if n < 128:
            o.append(_j.dumps(c)[1:-1])
        elif n < 65536:
            o.append("\\u%04x" % n)
        else:
            n -= 65536
            o.append("\\u%04x\\u%04x" % (0xD800 + (n >> 10), 0xDC00 + (n & 1023)))
    return '"' + "".join(o) + '"'


def _put(w, x, nl, step, item, colon, sort, ascii, default):
    if x is None:
        w("null")
    elif x is True or x is False:
        w("true" if x else "false")
    elif isinstance(x, str):
        w(_str(x, ascii))
    elif isinstance(x, float):
        w("NaN" if x != x else "Infinity" if x == float("inf") else "-Infinity" if x == -float("inf") else repr(x))
    elif isinstance(x, int):
        w(str(x))
    elif isinstance(x, (list, tuple, dict)):
        d = isinstance(x, dict)
        if not x:
            w("{}" if d else "[]")
            return
        w("{" if d else "[")
        inner = nl + step if nl else nl
        first = True
        for v in (sorted(x.items()) if sort else x.items()) if d else x:
            w((inner if first else item + inner) if nl else "" if first else item)
            first = False
            if d:
                k, v = v
                if not isinstance(k, str):
                    k = "true" if k is True else "false" if k is False else "null" if k is None else str(k) if isinstance(k, (int, float)) else _bad(k)
                w(_str(k, ascii))
                w(colon)
            _put(w, v, inner, step, item, colon, sort, ascii, default)
        w(nl)
        w("}" if d else "]")
    elif default:
        _put(w, default(x), nl, step, item, colon, sort, ascii, default)
    elif hasattr(x, "_json"):
        _put(w, x._json(), nl, step, item, colon, sort, ascii, default)
    else:
        raise TypeError("Object of type %s is not JSON serializable" % type(x).__name__)


def _bad(k):
    raise TypeError("keys must be str, int, float, bool or None, not " + type(k).__name__)


def dumps(x, *, indent=None, separators=None, sort_keys=False, ensure_ascii=True, default=None, skipkeys=False, allow_nan=True, cls=None):
    if cls:
        default = cls().default
    item, colon = separators or ("," if indent is not None else ", ", ": ")
    o = []
    _put(o.append, x, "" if indent is None else "\n", indent if isinstance(indent, str) else " " * (indent or 0), item, colon, sort_keys, ensure_ascii, default)
    return "".join(o)


def dump(x, f, **k):
    f.write(dumps(x, **k))


class JSONEncoder:
    def default(self, x):
        raise TypeError("Object of type %s is not JSON serializable" % type(x).__name__)

    def encode(self, x):
        return dumps(x, default=self.default)
