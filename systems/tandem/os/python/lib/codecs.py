BOM_UTF8 = b"\xef\xbb\xbf"


def open(name, mode="r", encoding=None, errors="strict", buffering=-1):
    import builtins

    return builtins.open(name, mode)


def encode(x, encoding="utf-8", errors="strict"):
    e = encoding.replace("_", "").replace("-", "").lower()
    if e in ("hex", "hexcodec"):
        return x.hex().encode()
    if e in ("base64", "base64codec"):
        import base64

        return base64.encodebytes(x) if hasattr(base64, "encodebytes") else base64.b64encode(x) + b"\n"
    if e == "rot13":
        return _rot(x)
    return x.encode(encoding, errors)


def decode(x, encoding="utf-8", errors="strict"):
    e = encoding.replace("_", "").replace("-", "").lower()
    if e in ("hex", "hexcodec"):
        return bytes.fromhex(x.decode() if isinstance(x, bytes) else x)
    if e in ("base64", "base64codec"):
        import base64

        return base64.b64decode(x)
    if e == "rot13":
        return _rot(x)
    return x.decode(encoding, errors)


def _rot(s):
    a, b = "abcdefghijklmnopqrstuvwxyz", "nopqrstuvwxyzabcdefghijklm"
    return s.translate(str.maketrans(a + a.upper(), b + b.upper()))
