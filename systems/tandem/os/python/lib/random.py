from urandom import *
import urandom as _r


def shuffle(v):
    for i in range(len(v) - 1, 0, -1):
        j = _r.randrange(i + 1)
        v[i], v[j] = v[j], v[i]


def sample(v, k):
    v = list(v)
    if not 0 <= k <= len(v):
        raise ValueError("Sample larger than population or is negative")
    for i in range(k):
        j = _r.randrange(i, len(v))
        v[i], v[j] = v[j], v[i]
    return v[:k]


def choices(v, weights=None, k=1):
    if weights is None:
        return [_r.choice(v) for _ in range(k)]
    t, out = sum(weights), []
    for _ in range(k):
        x, i = _r.random() * t, 0
        while i < len(v) - 1 and x >= weights[i]:
            x -= weights[i]
            i += 1
        out.append(v[i])
    return out


def gauss(mu=0.0, sigma=1.0):
    from math import cos, log, pi, sqrt

    return mu + sigma * sqrt(-2 * log(1 - _r.random())) * cos(2 * pi * _r.random())


normalvariate = gauss


def expovariate(l=1.0):
    from math import log

    return -log(1 - _r.random()) / l


def triangular(lo=0.0, hi=1.0, mode=None):
    u, c = _r.random(), 0.5 if mode is None else (mode - lo) / (hi - lo)
    return lo + (hi - lo) * (u * c) ** 0.5 if u <= c else hi - (hi - lo) * ((1 - u) * (1 - c)) ** 0.5
