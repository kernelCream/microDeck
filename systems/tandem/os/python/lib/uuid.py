import os


class UUID:
    def __init__(self, hex=None, bytes=None, int=None, version=None):
        if hex is not None:
            import binascii

            bytes = binascii.unhexlify(hex.replace("urn:uuid:", "").strip("{}").replace("-", ""))
        elif int is not None:
            bytes = int.to_bytes(16, "big")
        if len(bytes) != 16:
            raise ValueError("badly formed hexadecimal UUID string")
        self.bytes = bytes

    @property
    def hex(self):
        return self.bytes.hex()

    @property
    def int(self):
        return _int.from_bytes(self.bytes, "big")

    @property
    def version(self):
        return self.bytes[6] >> 4

    def __str__(self):
        h = self.hex
        return "-".join((h[:8], h[8:12], h[12:16], h[16:20], h[20:]))

    def __repr__(self):
        return "UUID('%s')" % self

    def __eq__(self, o):
        return isinstance(o, UUID) and self.bytes == o.bytes

    def __hash__(self):
        return hash(self.bytes)


_int = int


def _made(b, v):
    b = bytearray(b[:16])
    b[6] = b[6] & 15 | v << 4
    b[8] = b[8] & 63 | 128
    return UUID(bytes=bytes(b))


def uuid4():
    return _made(os.urandom(16), 4)


def uuid5(ns, name):
    import hashlib

    return _made(hashlib.sha1(ns.bytes + name.encode()).digest(), 5)


def uuid3(ns, name):
    import hashlib

    return _made(hashlib.md5(ns.bytes + name.encode()).digest(), 3)


NAMESPACE_DNS = UUID("6ba7b810-9dad-11d1-80b4-00c04fd430c8")
NAMESPACE_URL = UUID("6ba7b811-9dad-11d1-80b4-00c04fd430c8")
