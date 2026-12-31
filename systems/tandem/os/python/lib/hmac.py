import hashlib


class HMAC:
    def __init__(self, key, msg=None, digestmod="md5"):
        make = (lambda d=b"": hashlib.new(digestmod, d)) if isinstance(digestmod, str) else digestmod
        self._i, self._o = make(), make()
        n = self._i.block_size
        if len(key) > n:
            key = make(key).digest()
        key = bytes(key) + b"\0" * (n - len(key))
        self._i.update(bytes([b ^ 0x36 for b in key]))
        self._o.update(bytes([b ^ 0x5C for b in key]))
        self.digest_size, self.block_size, self._d = self._i.digest_size, n, None
        if msg is not None:
            self.update(msg)

    def update(self, m):
        self._i.update(m)

    def digest(self):
        if self._d is None:
            self._o.update(self._i.digest())
            self._d = self._o
        return self._d.digest()

    def hexdigest(self):
        self.digest()
        return self._d.hexdigest()


def new(key, msg=None, digestmod="md5"):
    return HMAC(key, msg, digestmod)


def digest(key, msg, digestmod):
    return HMAC(key, msg, digestmod).digest()


def compare_digest(a, b):
    if len(a) != len(b):
        return False
    if isinstance(a, str):
        a, b = a.encode(), b.encode()
    r = 0
    for x, y in zip(a, b):
        r |= x ^ y
    return r == 0
