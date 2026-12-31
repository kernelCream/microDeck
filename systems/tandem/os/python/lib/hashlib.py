import _tandem as _t

algorithms_guaranteed = algorithms_available = {"md5", "sha1", "sha224", "sha256", "sha384", "sha512"}


def new(name, data=b"", **k):
    return _t.hash(name, data)


def md5(data=b"", **k):
    return _t.hash("md5", data)


def sha1(data=b"", **k):
    return _t.hash("sha1", data)


def sha224(data=b"", **k):
    return _t.hash("sha224", data)


def sha256(data=b"", **k):
    return _t.hash("sha256", data)


def sha384(data=b"", **k):
    return _t.hash("sha384", data)


def sha512(data=b"", **k):
    return _t.hash("sha512", data)


def file_digest(f, name):
    h = new(name) if isinstance(name, str) else name()
    while True:
        b = f.read(4096)
        if not b:
            return h
        h.update(b)
