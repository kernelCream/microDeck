from collections import namedtuple as _nt

_SAFE = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-~"


def quote(s, safe="/"):
    ok = _SAFE + safe.encode()
    return "".join([chr(c) if c in ok else "%%%02X" % c for c in (s.encode() if isinstance(s, str) else s)])


def quote_plus(s, safe=""):
    return quote(s, safe + " ").replace(" ", "+")


def unquote_to_bytes(s):
    p = s.split("%")
    out = p[0].encode()
    for x in p[1:]:
        try:
            out += bytes([int(x[:2], 16)]) + x[2:].encode()
        except ValueError:
            out += b"%" + x.encode()
    return out


def unquote(s):
    return unquote_to_bytes(s).decode()


def unquote_plus(s):
    return unquote(s.replace("+", " "))


def urlencode(q, doseq=False):
    out = []
    for k, v in q.items() if hasattr(q, "items") else q:
        for x in v if doseq and isinstance(v, (list, tuple)) else (v,):
            out.append(quote_plus(str(k)) + "=" + quote_plus(x if isinstance(x, (str, bytes)) else str(x)))
    return "&".join(out)


def parse_qsl(q, keep_blank_values=False):
    r = []
    for p in q.split("&"):
        k, e, v = p.partition("=")
        if k and (v or keep_blank_values):
            r.append((unquote_plus(k), unquote_plus(v)))
    return r


def parse_qs(q, keep_blank_values=False):
    d = {}
    for k, v in parse_qsl(q, keep_blank_values):
        d.setdefault(k, []).append(v)
    return d


class SplitResult(_nt("SplitResult", ("scheme", "netloc", "path", "query", "fragment"))):
    @property
    def hostname(self):
        return self[1].rpartition("@")[2].partition(":")[0].lower() or None

    @property
    def port(self):
        p = self[1].rpartition("@")[2].partition(":")[2]
        return int(p) if p else None

    @property
    def username(self):
        u, a, _ = self[1].rpartition("@")
        return u.partition(":")[0] if a else None

    @property
    def password(self):
        u, a, _ = self[1].rpartition("@")
        return u.partition(":")[2] if a else None

    params = ""

    def geturl(self):
        return urlunsplit(self)


def urlsplit(u, scheme=""):
    u, _, frag = u.partition("#")
    u, _, q = u.partition("?")
    s, c, rest = u.partition(":")
    if c and s and s[0].isalpha() and "/" not in s and not rest[:1].isdigit():
        scheme, u = s.lower(), rest
    host = ""
    if u.startswith("//"):
        host, s, u = u[2:].partition("/")
        u = s + u
    return SplitResult(scheme, host, u, q, frag)


urlparse = urlsplit


def urlunsplit(p):
    s, n, path, q, f = p
    u = path
    if n:
        u = "//" + n + (path if path.startswith("/") or not path else "/" + path)
    return (s + ":" if s else "") + u + ("?" + q if q else "") + ("#" + f if f else "")


def urlunparse(p):
    return urlunsplit((p[0], p[1], p[2], p[-2], p[-1]))


def urljoin(base, u, allow_fragments=True):
    if not u:
        return base
    b, r = urlsplit(base), urlsplit(u)
    if r[0] and r[0] != b[0]:
        return u
    if r[1]:
        return urlunsplit((b[0],) + tuple(r)[1:])
    if not r[2]:
        return urlunsplit((b[0], b[1], b[2], r[3] or b[3], r[4]))
    p = r[2] if r[2].startswith("/") else b[2].rpartition("/")[0] + "/" + r[2]
    out = []
    for c in p.split("/"):
        if c == "..":
            if len(out) > 1:
                out.pop()
        elif c != ".":
            out.append(c)
    if p.endswith(("/.", "/..")):
        out.append("")
    return urlunsplit((b[0], b[1], "/".join(out), r[3], r[4]))
