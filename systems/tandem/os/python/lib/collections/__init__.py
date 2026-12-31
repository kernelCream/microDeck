from ucollections import *
from .defaultdict import defaultdict


class deque(list):
    def __init__(self, v=(), maxlen=None):
        super().__init__(v)
        self.maxlen = maxlen
        self._fit()

    def _fit(self):
        if self.maxlen is not None:
            while len(self) > self.maxlen:
                self.pop(0)

    def append(self, x):
        super().append(x)
        if self.maxlen is not None:
            self._fit()

    def appendleft(self, x):
        self.insert(0, x)
        if self.maxlen is not None and len(self) > self.maxlen:
            self.pop()

    def popleft(self):
        return self.pop(0)

    def extend(self, v):
        super().extend(v)
        self._fit()

    def extendleft(self, v):
        for x in v:
            self.appendleft(x)

    def rotate(self, n=1):
        if len(self):
            for _ in range(n % len(self)):
                self.insert(0, self.pop())

    def copy(self):
        return deque(self, self.maxlen)

    __copy__ = copy

    def __deepcopy__(self, memo):
        from copy import deepcopy

        return deque([deepcopy(x, memo) for x in self], self.maxlen)

    def __repr__(self):
        return "deque([" + ", ".join([repr(x) for x in self]) + ("])" if self.maxlen is None else "], maxlen=%d)" % self.maxlen)


class ChainMap:
    def __init__(self, *m):
        self.maps = list(m) or [{}]

    def __getitem__(self, k):
        for m in self.maps:
            if k in m:
                return m[k]
        raise KeyError(k)

    def get(self, k, d=None):
        return self[k] if k in self else d

    def __setitem__(self, k, v):
        self.maps[0][k] = v

    def __contains__(self, k):
        return any([k in m for m in self.maps])

    def __iter__(self):
        d = {}
        for m in reversed(self.maps):
            d.update(m)
        return iter(d)

    def __len__(self):
        return len(list(iter(self)))

    def items(self):
        return [(k, self[k]) for k in self]

    def keys(self):
        return list(self)

    def values(self):
        return [self[k] for k in self]

    def new_child(self, m=None):
        return ChainMap({} if m is None else m, *self.maps)


class Counter(dict):
    def __init__(self, v=None, **k):
        super().__init__()
        self.update(v or (), **k)

    def __getitem__(self, k):
        return self.get(k, 0)

    def update(self, v=(), **k):
        if hasattr(v, "items"):
            for a, n in v.items():
                self[a] = self.get(a, 0) + n
        else:
            for a in v:
                self[a] = self.get(a, 0) + 1
        for a, n in k.items():
            self[a] = self.get(a, 0) + n

    def subtract(self, v):
        for a, n in v.items() if hasattr(v, "items") else [(x, 1) for x in v]:
            self[a] = self.get(a, 0) - n

    def most_common(self, n=None):
        r = sorted(self.items(), key=lambda x: x[1], reverse=True)
        return r if n is None else r[:n]

    def elements(self):
        for a, n in self.items():
            for _ in range(n):
                yield a

    def total(self):
        return sum(self.values())

    def __add__(self, o):
        r = Counter(self)
        r.update(o)
        return r

    def __repr__(self):
        return "Counter({" + ", ".join(["%r: %r" % x for x in self.most_common()]) + "})"
