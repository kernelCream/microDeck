from umath import *


def gcd(*v):
    r = 0
    for b in v:
        r = abs(r)
        b = abs(b)
        while b:
            r, b = b, r % b
    return r


def lcm(*v):
    r = 1
    for b in v:
        if not b:
            return 0
        r = abs(r * b) // gcd(r, b)
    return r


def hypot(*v):
    return sqrt(fsum([x * x for x in v]))


def dist(p, q):
    return sqrt(fsum([(a - b) ** 2 for a, b in zip(p, q)]))


def prod(v, *, start=1):
    for x in v:
        start *= x
    return start


def fsum(v):   # exact, by Shewchuk's partial sums
    parts = []
    for x in v:
        i = 0
        for y in parts:
            if abs(x) < abs(y):
                x, y = y, x
            hi = x + y
            lo = y - (hi - x)
            if lo:
                parts[i] = lo
                i += 1
            x = hi
        parts[i:] = [x]
    return sum(reversed(parts), 0.0)


def comb(n, k):
    if k > n:
        return 0
    k = min(k, n - k)
    r = 1
    for i in range(k):
        r = r * (n - i) // (i + 1)
    return r


def perm(n, k=None):
    r = 1
    for i in range(n if k is None else k):
        r *= n - i
    return r


def isqrt(n):
    if n < 0:
        raise ValueError("isqrt() argument must be nonnegative")
    if not n:
        return 0
    x = 1 << (n.bit_length() + 1) // 2
    while True:
        y = (x + n // x) // 2
        if y >= x:
            return x
        x = y


def cbrt(x):
    return copysign(abs(x) ** (1 / 3), x)
