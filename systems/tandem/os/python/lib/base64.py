import binascii as _b

_32 = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"


def _bytes(s):
    return s.encode() if isinstance(s, str) else bytes(s)


def b64encode(s, altchars=None):
    r = _b.b2a_base64(s)[:-1]
    return r if altchars is None else r.replace(b"+", altchars[:1]).replace(b"/", altchars[1:])


def b64decode(s, altchars=None, validate=False):
    s = _bytes(s)
    if altchars is not None:
        a = _bytes(altchars)
        s = s.replace(a[:1], b"+").replace(a[1:], b"/")
    if len(s.strip()) % 4:
        raise ValueError("Incorrect padding")
    return _b.a2b_base64(s)


standard_b64encode, standard_b64decode = b64encode, b64decode


def urlsafe_b64encode(s):
    return b64encode(s, b"-_")


def urlsafe_b64decode(s):
    return b64decode(s, b"-_")


encodebytes = _b.b2a_base64
decodebytes = _b.a2b_base64


def b32encode(s):
    out = b""
    for i in range(0, len(s), 5):
        p = bytes(s[i : i + 5])
        v = int.from_bytes(p + b"\0" * (5 - len(p)), "big")
        n = (len(p) * 8 + 4) // 5
        out += bytes([_32[v >> (35 - 5 * k) & 31] if k < n else 61 for k in range(8)])
    return out


def b32decode(s, casefold=False):
    s = _bytes(s)
    if casefold:
        s = s.upper()
    if len(s) % 8:
        raise ValueError("Incorrect padding")
    out = b""
    for i in range(0, len(s), 8):
        p = s[i : i + 8].rstrip(b"=")
        v = 0
        for c in p:
            k = _32.find(bytes([c]))
            if k < 0:
                raise ValueError("Non-base32 digit found")
            v = v << 5 | k
        out += (v << 5 * (8 - len(p))).to_bytes(5, "big")[: len(p) * 5 // 8]
    return out


def b16encode(s):
    return _b.hexlify(s).upper()


def b16decode(s, casefold=False):
    return _b.unhexlify(_bytes(s))
