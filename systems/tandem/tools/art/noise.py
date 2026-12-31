"""Blue noise, 64 x 64, 0..255: void and cluster. What gradients are dithered with. An ordered (Bayer) pattern lights every
other column at some levels, and the panel turns its polarity over line by line: columns like that shimmer."""
import os
import numpy as np
N = 64
_t = None
def table():
    global _t
    if _t is None:
        f = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'noise64.bin')
        if not os.path.exists(f): open(f, 'wb').write(make().astype('uint8').tobytes())
        _t = np.frombuffer(open(f, 'rb').read(), 'uint8').reshape(N, N).astype(float)
    return _t
def make(sigma=1.9):
    d = np.minimum(np.arange(N), N - np.arange(N)); k = np.exp(-(d[:, None] ** 2 + d[None] ** 2) / (2 * sigma ** 2))
    at = lambda i: np.roll(k, (i // N, i % N), (0, 1))
    r = np.random.default_rng(1); n0 = N * N // 10
    on = np.zeros(N * N, bool); on[r.choice(N * N, n0, False)] = True
    e = sum(at(i) for i in np.flatnonzero(on))
    while True:   # spread the first tenth out evenly
        c = int(np.argmax(np.where(on, e.ravel(), -1))); on[c] = False; e = e - at(c)
        v = int(np.argmin(np.where(on, 1e9, e.ravel()))); on[v] = True; e = e + at(v)
        if v == c: break
    rank = np.zeros(N * N, int); o2, e2 = on.copy(), e.copy()
    for k_ in range(n0 - 1, -1, -1): c = int(np.argmax(np.where(o2, e2.ravel(), -1))); o2[c] = False; e2 = e2 - at(c); rank[c] = k_
    for k_ in range(n0, N * N): v = int(np.argmin(np.where(on, 1e9, e.ravel()))); on[v] = True; e = e + at(v); rank[v] = k_
    return rank.reshape(N, N) * 256 // (N * N)
