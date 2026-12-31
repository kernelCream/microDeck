def attrgetter(*names):
    def one(o, n):
        for p in n.split("."):
            o = getattr(o, p)
        return o

    return (lambda o: one(o, names[0])) if len(names) == 1 else lambda o: tuple([one(o, n) for n in names])


def itemgetter(*k):
    return (lambda o: o[k[0]]) if len(k) == 1 else lambda o: tuple([o[i] for i in k])


def methodcaller(name, *a, **k):
    return lambda o: getattr(o, name)(*a, **k)


lt = lambda a, b: a < b
le = lambda a, b: a <= b
gt = lambda a, b: a > b
ge = lambda a, b: a >= b
eq = lambda a, b: a == b
ne = lambda a, b: a != b
add = lambda a, b: a + b
sub = lambda a, b: a - b
mul = lambda a, b: a * b
truediv = lambda a, b: a / b
floordiv = lambda a, b: a // b
mod = lambda a, b: a % b
pow = lambda a, b: a**b
and_ = lambda a, b: a & b
or_ = lambda a, b: a | b
xor = lambda a, b: a ^ b
lshift = lambda a, b: a << b
rshift = lambda a, b: a >> b
neg = lambda a: -a
not_ = lambda a: not a
inv = invert = lambda a: ~a
abs = abs
concat = add
contains = lambda a, b: b in a
getitem = lambda a, b: a[b]
is_ = lambda a, b: a is b
truth = bool


def setitem(a, b, c):
    a[b] = c
