def count(start=0, step=1):
    while True:
        yield start
        start += step


def cycle(v):
    v = list(v)
    while v:
        yield from v


def repeat(x, n=None):
    while n is None or n > 0:
        yield x
        if n is not None:
            n -= 1


class chain:
    def __init__(self, *v):
        self._i = self._go(v)

    @staticmethod
    def _go(v):
        for x in v:
            yield from x

    @classmethod
    def from_iterable(cls, v):
        return cls._go(v)

    def __iter__(self):
        return self._i

    def __next__(self):
        return next(self._i)


def islice(v, start, stop=(), step=1):
    if stop == ():
        start, stop = 0, start
    start, step, it, i = start or 0, step or 1, iter(v), 0
    want = start
    while stop is None or want < stop:
        try:
            x = next(it)
        except StopIteration:
            return
        if i == want:
            yield x
            want += step
        i += 1


def tee(v, n=2):
    v = list(v)
    return tuple([iter(v) for _ in range(n)])


def starmap(f, v):
    for a in v:
        yield f(*a)


def accumulate(v, func=lambda a, b: a + b, initial=None):
    it = iter(v)
    if initial is None:
        try:
            initial = next(it)
        except StopIteration:
            return
    yield initial
    for x in it:
        initial = func(initial, x)
        yield initial


def takewhile(f, v):
    for x in v:
        if not f(x):
            return
        yield x


def dropwhile(f, v):
    it = iter(v)
    for x in it:
        if not f(x):
            yield x
            break
    yield from it


def filterfalse(f, v):
    for x in v:
        if not (f(x) if f else x):
            yield x


def compress(v, s):
    for x, k in zip(v, s):
        if k:
            yield x


def pairwise(v):
    it = iter(v)
    try:
        a = next(it)
    except StopIteration:
        return
    for b in it:
        yield a, b
        a = b


def batched(v, n):
    it = iter(v)
    while True:
        b = tuple(islice(it, n))
        if not b:
            return
        yield b


def zip_longest(*v, fillvalue=None):
    its, left = [iter(x) for x in v], len(v)
    while left:
        row = []
        for i, it in enumerate(its):
            x = fillvalue
            if it is not None:
                try:
                    x = next(it)
                except StopIteration:
                    its[i] = None
                    left -= 1
            row.append(x)
        if left:
            yield tuple(row)


def groupby(v, key=None):
    group, was = None, None
    for x in v:
        k = key(x) if key else x
        if group is not None and k == was:
            group.append(x)
        else:
            if group is not None:
                yield was, iter(group)
            group, was = [x], k
    if group is not None:
        yield was, iter(group)


def product(*v, repeat=1):
    v = [tuple(x) for x in v] * repeat
    if not all(v):
        return
    at = [0] * len(v)
    while True:
        yield tuple([x[i] for x, i in zip(v, at)])
        k = len(v) - 1
        while k >= 0:
            at[k] += 1
            if at[k] < len(v[k]):
                break
            at[k] = 0
            k -= 1
        if k < 0:
            return


def permutations(v, r=None):
    v = tuple(v)
    r = len(v) if r is None else r

    def go(got, left):
        if len(got) == r:
            yield tuple([v[i] for i in got])
            return
        for i in left:
            yield from go(got + (i,), [x for x in left if x != i])

    return go((), list(range(len(v))))


def combinations(v, r):
    v = tuple(v)
    n = len(v)
    if r > n:
        return
    at = list(range(r))
    while True:
        yield tuple([v[i] for i in at])
        for i in range(r - 1, -1, -1):
            if at[i] != i + n - r:
                break
        else:
            return
        at[i] += 1
        for j in range(i + 1, r):
            at[j] = at[j - 1] + 1


def combinations_with_replacement(v, r):
    v = tuple(v)
    for at in product(range(len(v)), repeat=r):
        if all([at[i] <= at[i + 1] for i in range(r - 1)]):
            yield tuple([v[i] for i in at])
