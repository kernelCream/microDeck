import requests as _r

HTTP_PORT, HTTPS_PORT = 80, 443
from . import _WORDS as responses


class HTTPException(Exception):
    pass


class HTTPResponse:
    def __init__(self, r):
        self._r, self._at = r, 0
        self.status = self.code = r.status_code
        self.reason, self.headers = r.reason, r.headers

    def read(self, n=-1):
        b = self._r.content
        e = len(b) if n is None or n < 0 else self._at + n
        b, self._at = b[self._at : e], min(e, len(b))
        return b

    def getheader(self, k, d=None):
        return self.headers.get(k, d)

    def getheaders(self):
        return list(self.headers.items())

    def close(self):
        pass


class HTTPConnection:
    _scheme = "http"

    def __init__(self, host, port=None, timeout=None, context=None, **k):
        self.host, self.port, self.timeout, self._verify = host, port, timeout, not context or bool(context.verify_mode)

    def request(self, method, url, body=None, headers=None, **k):
        at = self._scheme + "://" + self.host + (":%d" % self.port if self.port else "")
        self._got = _r.request(method, at + (url if url.startswith("/") else "/" + url), data=body, headers=dict(headers or {}), timeout=self.timeout, allow_redirects=False, verify=self._verify)

    def getresponse(self):
        return HTTPResponse(self._got)

    def connect(self):
        pass

    def close(self):
        pass


class HTTPSConnection(HTTPConnection):
    _scheme = "https"
