# The well-known requests, in small: get, post and the others, sessions, JSON, forms, redirects, checked certificates.
import json as _json
import socket as _s
from urllib.parse import quote as _q, urlencode as _enc, urljoin as _join, urlsplit as _split

__version__ = "2.0"


class RequestException(OSError):
    pass


class ConnectionError(RequestException):
    pass


class Timeout(RequestException):
    pass


class HTTPError(RequestException):
    pass


class SSLError(ConnectionError):
    pass


class TooManyRedirects(RequestException):
    pass


ConnectTimeout = ReadTimeout = Timeout


class exceptions:
    RequestException, ConnectionError, Timeout, HTTPError, SSLError = RequestException, ConnectionError, Timeout, HTTPError, SSLError
    ConnectTimeout = ReadTimeout = Timeout
    TooManyRedirects = TooManyRedirects
    JSONDecodeError = ValueError


class codes:
    ok, created, no_content, not_found, forbidden, unauthorized = 200, 201, 204, 404, 403, 401


class Headers(dict):
    def __getitem__(self, k):
        return super().__getitem__(self._k(k))

    def __contains__(self, k):
        return self._k(k) is not None and super().__contains__(self._k(k))

    def get(self, k, default=None):
        return super().get(self._k(k), default)

    def _k(self, k):
        l = k.lower()
        for x in self.keys():
            if x.lower() == l:
                return x
        return k


class _Body:
    def __init__(self, s, n):
        self.s, self.n, self.chunked = s, n, n == -2

    def readinto(self, b):
        if self.chunked and self.n <= 0:
            if self.n == 0:
                return 0
            self.n = int(self.s.readline().split(b";")[0] or b"0", 16)
            if not self.n:
                while self.s.readline() not in (b"\r\n", b""):
                    pass
                return 0
        if self.n == 0 or not len(b):
            return 0
        if self.n > 0 and len(b) > self.n:
            b = memoryview(b)[: self.n]
        k = self.s.recv_into(b)
        if self.n > 0:
            self.n -= k
            if not k:
                raise ConnectionError("the connection ended too soon")
            if self.chunked and not self.n:
                self.s.readline()
                self.n = -2
        return k

    def read(self, n=-1):
        if n == 0:
            return b""
        if n > 0:
            b = bytearray(n)
            got, v = 0, memoryview(b)
            while got < n:
                k = self.readinto(v[got:])
                if not k:
                    break
                got += k
            return bytes(v[:got])
        if self.n > 0 and not self.chunked:
            return self.read(self.n)
        out, b = bytearray(), bytearray(2048)
        while True:
            k = self.readinto(b)
            if not k:
                return bytes(out)
            out += memoryview(b)[:k]

    def readline(self):
        out, b = bytearray(), bytearray(1)
        while self.readinto(b):
            out += b
            if b == b"\n":
                break
        return bytes(out)

    def close(self):
        self.s.close()


class Response:
    def __init__(self, raw, code, reason, headers, url):
        self.raw, self.status_code, self.reason, self.headers, self.url = raw, code, reason, headers, url
        self.encoding, self.history, self.elapsed, self._c = "utf-8", [], 0, None

    @property
    def ok(self):
        return self.status_code < 400

    @property
    def content(self):
        if self._c is None:
            self._c = self.raw.read()
            self.raw.close()
        return self._c

    @property
    def text(self):
        b = self.content
        try:
            return b.decode()
        except UnicodeError:
            return "".join([chr(c) for c in b])

    def json(self):
        return _json.loads(self.content)

    def iter_content(self, chunk_size=1024, decode_unicode=False):
        while True:
            b = self.raw.read(chunk_size)
            if not b:
                return
            yield b

    def iter_lines(self):
        while True:
            l = self.raw.readline()
            if not l:
                return
            yield l.rstrip(b"\r\n")

    def raise_for_status(self):
        if self.status_code >= 400:
            e = HTTPError("%d %s Error: %s for url: %s" % (self.status_code, "Client" if self.status_code < 500 else "Server", self.reason, self.url))
            e.response = self
            raise e

    def close(self):
        self.raw.close()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def __bool__(self):
        return self.ok

    def __repr__(self):
        return "<Response [%d]>" % self.status_code


def request(method, url, params=None, data=None, json=None, headers=None, timeout=None, auth=None, stream=False, verify=True, allow_redirects=True, cookies=None, files=None, **k):
    if files:
        raise NotImplementedError("files=")
    if params:
        p = params if isinstance(params, str) else _enc(params, True)
        url += ("&" if "?" in url else "?") + p
    if isinstance(timeout, tuple):
        timeout = timeout[0]
    h = Headers()
    for a, b in (("User-Agent", "python-requests/2 (MicroPython)"), ("Accept", "*/*"), ("Connection", "close")):
        h[a] = b
    for a, b in (headers or {}).items():
        dict.__setitem__(h, h._k(a), b)
    if json is not None:
        data = _json.dumps(json)
        if "Content-Type" not in h:
            h["Content-Type"] = "application/json"
    elif data is not None and not isinstance(data, (str, bytes, bytearray)) and not hasattr(data, "read"):
        data = _enc(data, True)
        if "Content-Type" not in h:
            h["Content-Type"] = "application/x-www-form-urlencoded"
    if hasattr(data, "read"):
        data = data.read()
    if isinstance(data, str):
        data = data.encode()
    if auth:
        import binascii

        h["Authorization"] = "Basic " + binascii.b2a_base64((auth[0] + ":" + auth[1]).encode()).decode().strip()
    if cookies:
        h["Cookie"] = "; ".join([a + "=" + b for a, b in cookies.items()])
    past = []
    while True:
        u = _split(url)
        if u.scheme not in ("http", "https"):
            raise RequestException("Invalid URL '%s': No scheme supplied. Perhaps you meant https://%s?" % (url, url))
        s = _s.socket()
        try:
            s.settimeout(timeout)
            s.connect((u.hostname, u.port or (443 if u.scheme == "https" else 80)))
            if u.scheme == "https":
                try:
                    s.starttls(u.hostname, bool(verify))
                except TimeoutError:
                    raise
                except OSError as e:
                    raise SSLError(e.args[-1])
            path = _q(u.path or "/", "/%:@!$&'()*+,;=~") + ("?" + _q(u.query, "/%:@!$&'()*+,;=~?") if u.query else "")
            o = [method.upper(), " ", path, " HTTP/1.1\r\nHost: ", u.netloc.rpartition("@")[2], "\r\n"]
            for a, b in h.items():
                o += [a, ": ", str(b), "\r\n"]
            if data is not None or method.upper() in ("POST", "PUT", "PATCH"):
                o += ["Content-Length: ", str(len(data or b"")), "\r\n"]
            s.sendall("".join(o + ["\r\n"]).encode())
            if data:
                s.sendall(data)
            first = s.readline().decode().split(None, 2)
            if len(first) < 2:
                raise ConnectionError("no answer from " + u.netloc)
            code, back = int(first[1]), Headers()
            while True:
                l = s.readline()
                if l in (b"\r\n", b"\n", b""):
                    break
                a, _, b = l.decode().partition(":")
                b = b.strip()
                back[a] = back[a] + ", " + b if a in back else b
        except TimeoutError:
            s.close()
            raise Timeout("%s timed out" % u.netloc)
        except RequestException:
            s.close()
            raise
        except OSError as e:
            s.close()
            raise ConnectionError("%s: %s" % (u.netloc, e.args[-1] if e.args else e))
        except BaseException:
            s.close()
            raise
        n = 0 if method.upper() == "HEAD" or code in (204, 304) else -2 if "chunked" in back.get("Transfer-Encoding", "").lower() else int(back.get("Content-Length", -1))
        r = Response(_Body(s, n), code, first[2].strip() if len(first) > 2 else "", back, url)
        r.history = past
        if allow_redirects and code in (301, 302, 303, 307, 308) and "Location" in back:
            s.close()
            if len(past) >= 10:
                raise TooManyRedirects("Exceeded 10 redirects.")
            past = past + [r]
            to = _join(url, back["Location"])
            if _split(to).hostname != u.hostname and "Authorization" in h:   # it's not that host's to know
                del h[h._k("Authorization")]
            url = to
            if code in (301, 302, 303) and method.upper() != "HEAD":
                method, data = "GET", None
            continue
        if not stream:
            r.content
        return r


def get(url, params=None, **k):
    return request("GET", url, params=params, **k)


def head(url, **k):
    k.setdefault("allow_redirects", False)
    return request("HEAD", url, **k)


def post(url, data=None, json=None, **k):
    return request("POST", url, data=data, json=json, **k)


def put(url, data=None, **k):
    return request("PUT", url, data=data, **k)


def patch(url, data=None, **k):
    return request("PATCH", url, data=data, **k)


def delete(url, **k):
    return request("DELETE", url, **k)


def options(url, **k):
    return request("OPTIONS", url, **k)


class Session:
    def __init__(self):
        self.headers, self.auth, self.verify, self.cookies = {}, None, True, {}

    def request(self, method, url, headers=None, **k):
        h = dict(self.headers)
        h.update(headers or {})
        k.setdefault("auth", self.auth)
        k.setdefault("verify", self.verify)
        k.setdefault("cookies", self.cookies)
        r = request(method, url, headers=h, **k)
        for c in r.headers.get("Set-Cookie", "").split(", "):
            a, e, b = c.partition(";")[0].partition("=")
            if e and " " not in a:
                self.cookies[a] = b
        return r

    def get(self, url, **k):
        return self.request("GET", url, **k)

    def post(self, url, **k):
        return self.request("POST", url, **k)

    def put(self, url, **k):
        return self.request("PUT", url, **k)

    def delete(self, url, **k):
        return self.request("DELETE", url, **k)

    def head(self, url, **k):
        return self.request("HEAD", url, **k)

    def close(self):
        pass

    def __enter__(self):
        return self

    def __exit__(self, *a):
        pass


session = Session
