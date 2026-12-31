import os

token_bytes = lambda n=32: os.urandom(n)
token_hex = lambda n=32: "".join(["%02x" % b for b in os.urandom(n)])


def randbelow(n):
    k = 1
    while 1 << (8 * k) < n:
        k += 1
    most = (1 << (8 * k)) // n * n
    while True:
        v = int.from_bytes(os.urandom(k), "big")
        if v < most:
            return v % n


def choice(v):
    return v[randbelow(len(v))]


def token_urlsafe(n=32):
    import binascii

    return binascii.b2a_base64(os.urandom(n)).decode().strip().replace("+", "-").replace("/", "_").replace("=", "")
