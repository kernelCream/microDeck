import requests as _r
from .error import HTTPError, URLError
from .parse import quote, unquote


class Request:
    def __init__(self, url, data=None, headers={}, method=None):
        self.full_url, self.data, self.headers, self.method = url, data, dict(headers), method

    def add_header(self, k, v):
        self.headers[k] = v

    def get_method(self):
        return self.method or ("POST" if self.data is not None else "GET")


class _Answer:
    def __init__(self, r):
        self._r = r
        self.status = self.code = r.status_code
        self.reason, self.headers, self.url = r.reason, r.headers, r.url

    def read(self, n=-1):
        return self._r.raw.read(n)

    def readline(self):
        return self._r.raw.readline()

    def __iter__(self):
        while True:
            l = self.readline()
            if not l:
                return
            yield l

    def getcode(self):
        return self.status

    def geturl(self):
        return self.url

    def info(self):
        return self.headers

    def getheader(self, k, default=None):
        return self.headers.get(k, default)

    def close(self):
        self._r.close()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()


def urlopen(url, data=None, timeout=None, context=None):
    q = url if isinstance(url, Request) else Request(url, data)
    if data is not None:
        q.data = data
    try:
        r = _r.request(q.get_method(), q.full_url, data=q.data, headers=q.headers, timeout=timeout, stream=True, verify=context is None or bool(context.verify_mode))
    except OSError as e:
        raise URLError(e)
    if r.status_code >= 400:
        raise HTTPError(r.url, r.status_code, r.reason, r.headers, r)
    return _Answer(r)


def urlretrieve(url, filename=None):
    with urlopen(url) as r:
        name = filename or "/tmp/" + (url.rstrip("/").rpartition("/")[2] or "index")
        with open(name, "wb") as f:
            while True:
                b = r.read(4096)
                if not b:
                    break
                f.write(b)
    return name, r.headers
