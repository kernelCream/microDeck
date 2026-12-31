import _tandem as _t

sep = "/"


def _s(p):
    return p if isinstance(p, (str, bytes)) else str(p)


def _mode(p, follow=True):
    try:
        return _t.stat(_s(p), follow)[0] & 0xF000
    except OSError:
        return 0


def exists(p):
    return _mode(p) != 0


def lexists(p):
    return _mode(p, False) != 0


def isdir(p):
    return _mode(p) == 0x4000


def isfile(p):
    return _mode(p) == 0x8000


def islink(p):
    return _mode(p, False) == 0xA000


def ismount(p):
    return abspath(p) in ("/", "/mnt/sd", "/proc", "/sys", "/dev")


def isabs(p):
    return _s(p).startswith("/")


def abspath(p):
    return _t.text("a", _s(p))


def normpath(p):
    p = _s(p)
    out = []
    for c in p.split("/"):
        if c == ".." and out and out[-1] != "..":
            out.pop()
        elif c and c != "." and not (c == ".." and p.startswith("/")):
            out.append(c)
    r = "/".join(out)
    return "/" + r if p.startswith("/") else r or "."


def realpath(p):
    try:
        return _t.text("r", _s(p))
    except OSError:
        return abspath(p)


def relpath(p, start="."):
    a, b = abspath(start).strip("/").split("/"), abspath(p).strip("/").split("/")
    i = 0
    while i < len(a) and i < len(b) and a[i] == b[i]:
        i += 1
    return "/".join([".."] * (len(a) - i if a != [""] else 0) + b[i:]) or "."


def join(a, *more):
    r = _s(a)
    for p in more:
        p = _s(p)
        if p.startswith("/"):
            r = p
        elif not r or r.endswith("/"):
            r += p
        else:
            r += "/" + p
    return r


def split(p):
    p = _s(p)
    d, s, f = p.rpartition("/")
    if s and not d.strip("/"):
        return s + d, f
    return d.rstrip("/"), f


def dirname(p):
    return split(p)[0]


def basename(p):
    return split(p)[1]


def splitext(p):
    p = _s(p)
    d, f = split(p)
    i = f.rfind(".")
    if i <= 0 or not f[:i].strip("."):
        return p, ""
    n = len(f) - i
    return p[:-n], p[-n:]


def getsize(p):
    return _t.stat(_s(p), True)[6]


def getmtime(p):
    return float(_t.stat(_s(p), True)[8])


getatime = getctime = getmtime


def expanduser(p):
    p = _s(p)
    if p == "~" or p.startswith("~/"):
        return (_t.text("e", "HOME") or "/") + p[1:]
    return p


def expandvars(p):
    import re

    return re.sub(r"\$(\w+)", lambda m: _t.text("e", m.group(1)) or m.group(0), _s(p))


def commonprefix(v):
    if not v:
        return ""
    a, b = min(v), max(v)
    for i, c in enumerate(a):
        if c != b[i]:
            return a[:i]
    return a
