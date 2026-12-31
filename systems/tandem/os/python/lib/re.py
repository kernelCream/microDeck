import _tandem as _t

A = ASCII = 256
I = IGNORECASE = 2
M = MULTILINE = 8
S = DOTALL = 16
X = VERBOSE = 64
U = UNICODE = 32
error = PatternError = _t.regex_error


class Match:
    def __init__(self, p, s, at):
        self.re, self.string, self._a, self.pos, self.endpos = p, s, at, 0, len(s)

    def _n(self, g):
        if isinstance(g, str):
            g = self.re.groupindex.get(g, -1)
        if not 0 <= g <= self.re.groups:
            raise IndexError("no such group")
        return g

    def _g(self, g, d=None):
        g = self._n(g)
        return _t.cut(self.string, self._a[2 * g], self._a[2 * g + 1]) if self._a[2 * g] >= 0 and self._a[2 * g + 1] >= 0 else d

    def group(self, *g):
        return self._g(g[0] if g else 0) if len(g) < 2 else tuple([self._g(x) for x in g])

    __getitem__ = _g

    def groups(self, default=None):
        return tuple([self._g(i, default) for i in range(1, self.re.groups + 1)])

    def groupdict(self, default=None):
        return {k: self._g(k, default) for k in self.re.groupindex}

    def start(self, g=0):
        return _t.chars(self.string, self._a[2 * self._n(g)])

    def end(self, g=0):
        return _t.chars(self.string, self._a[2 * self._n(g) + 1])

    def span(self, g=0):
        return self.start(g), self.end(g)

    @property
    def lastindex(self):
        return self._a[-1] if self._a[-1] > 0 else None

    @property
    def lastgroup(self):
        for k, v in self.re.groupindex.items():
            if v == self.lastindex:
                return k

    def expand(self, t):
        return self.string[:0].join([x if isinstance(x, (str, bytes)) else self._g(x, self.string[:0]) for x in _template(t, self.re)])

    def __repr__(self):
        return "<re.Match object; span=%r, match=%r>" % (self.span(), self._g(0))


_ESC = {"n": "\n", "t": "\t", "r": "\r", "\\": "\\", "a": "\a", "b": "\b", "f": "\f", "v": "\v"}


def _template(t, p):   # its texts, and between them the numbers of groups
    if isinstance(t, bytes):
        return [x.encode() if isinstance(x, str) else x for x in _template(t.decode(), p)]
    if "\\" not in t:
        return [t]
    out, w, i = [], "", 0
    while i < len(t):
        c = t[i]
        i += 1
        if c != "\\":
            w += c
            continue
        if i == len(t):
            raise error("bad escape (end of pattern)")
        c = t[i]
        i += 1
        if c == "g" and t[i : i + 1] == "<":
            e = t.find(">", i)
            g = t[i + 1 : e]
            i = e + 1
            g = int(g) if g.isdigit() else p.groupindex.get(g, -1)
        elif c == "0":
            w += "\0"
            continue
        elif c.isdigit():
            g = int(c)
            if t[i : i + 1].isdigit() and int(c + t[i]) <= p.groups:
                g = int(c + t[i])
                i += 1
        elif c in _ESC:
            w += _ESC[c]
            continue
        elif c.isalpha():
            raise error("bad escape \\" + c)
        else:
            w += "\\" + c
            continue
        if not 0 <= g <= p.groups:
            raise error("invalid group reference")
        out += [w, g]
        w = ""
    return out + [w]


class Pattern:
    def __init__(self, p, flags):
        self._r = _t.regex(p, flags)
        self.pattern, self.groups, self.flags = p, self._r.groups(), self._r.flags()
        self.groupindex = self._r.names()

    def _m(self, s, how, pos, end):
        if end is not None:
            s = s[:end]
        a = self._r.exec(s, _t.bytes(s, pos) if pos else 0, how)
        return Match(self, s, a) if a else None

    def match(self, s, pos=0, endpos=None):
        return self._m(s, 0, pos, endpos)

    def search(self, s, pos=0, endpos=None):
        return self._m(s, 1, pos, endpos)

    def fullmatch(self, s, pos=0, endpos=None):
        return self._m(s, 2, pos, endpos)

    def _all(self, s, i=0):
        ex, how = self._r.exec, 1
        while True:
            a = ex(s, i, how)
            if not a:
                return
            yield a
            i = a[1]
            how = 3 if i == a[0] else 1   # after nothing, something

    def finditer(self, s, pos=0, endpos=None):
        for a in self._all(s if endpos is None else s[:endpos], _t.bytes(s, pos) if pos else 0):
            yield Match(self, s, a)

    def findall(self, s, pos=0, endpos=None):
        if endpos is not None:
            s = s[:endpos]
        cut, g, none = _t.cut, self.groups, s[:0]
        v = self._all(s, _t.bytes(s, pos) if pos else 0)
        if g < 2:
            return [cut(s, a[2 * g], a[2 * g + 1]) if a[2 * g] >= 0 else none for a in v]
        return [tuple([cut(s, a[k], a[k + 1]) if a[k] >= 0 else none for k in range(2, 2 * g + 2, 2)]) for a in v]

    def subn(self, r, s, count=0):
        cut, out, at, n = _t.cut, [], 0, 0
        if not callable(r):
            t = _template(r, self)
        for a in self._all(s):
            out.append(cut(s, at, a[0]))
            if callable(r):
                out.append(r(Match(self, s, a)))
            else:
                for x in t:
                    if not isinstance(x, int):
                        out.append(x)
                    elif a[2 * x] >= 0:
                        out.append(cut(s, a[2 * x], a[2 * x + 1]))
            at = a[1]
            n += 1
            if n == count:
                break
        if not n:
            return s, 0
        out.append(cut(s, at, _t.bytes(s, len(s))))
        return s[:0].join(out), n

    def sub(self, r, s, count=0):
        return self.subn(r, s, count)[0]

    def split(self, s, maxsplit=0):
        out, at, n = [], 0, 0
        for a in self._all(s):
            out.append(_t.cut(s, at, a[0]))
            for g in range(1, self.groups + 1):
                out.append(_t.cut(s, a[2 * g], a[2 * g + 1]) if a[2 * g] >= 0 else None)
            at = a[1]
            n += 1
            if n == maxsplit:
                break
        out.append(_t.cut(s, at, _t.bytes(s, len(s))))
        return out

    def __repr__(self):
        return "re.compile(%r)" % self.pattern


_c = {}


def compile(p, flags=0):
    if isinstance(p, Pattern):
        return p
    k = (p, flags)
    r = _c.get(k)
    if r is None:
        if len(_c) >= 40:
            _c.clear()
        r = _c[k] = Pattern(p, flags)
    return r


def purge():
    _c.clear()


def match(p, s, flags=0):
    return compile(p, flags).match(s)


def search(p, s, flags=0):
    return compile(p, flags).search(s)


def fullmatch(p, s, flags=0):
    return compile(p, flags).fullmatch(s)


def findall(p, s, flags=0):
    return compile(p, flags).findall(s)


def finditer(p, s, flags=0):
    return compile(p, flags).finditer(s)


def sub(p, r, s, count=0, flags=0):
    return compile(p, flags).sub(r, s, count)


def subn(p, r, s, count=0, flags=0):
    return compile(p, flags).subn(r, s, count)


def split(p, s, maxsplit=0, flags=0):
    return compile(p, flags).split(s, maxsplit)


def escape(s):
    if isinstance(s, bytes):
        return escape(s.decode()).encode()
    return "".join(["\\" + c if c in "\\.^$*+?{}[]()|-&#~ \t\n\r\v\f" else c for c in s])
