# Only so that annotated scripts run: nothing is checked.
class _Any:
    def __getitem__(self, k):
        return self

    def __call__(self, *a, **k):
        return self

    def __or__(self, o):
        return self

    __ror__ = __or__


Any = Union = Optional = List = Dict = Tuple = Set = FrozenSet = Callable = Iterable = Iterator = Generator = Sequence = Mapping = Type = Literal = Final = ClassVar = _Any()
Awaitable = Coroutine = AsyncIterator = Deque = DefaultDict = Text = IO = TextIO = BinaryIO = Hashable = MutableMapping = NoReturn = Pattern = Match = Annotated = Self = _Any()
TYPE_CHECKING = False


def TypeVar(n, *a, **k):
    return _Any()


def cast(t, v):
    return v


def overload(f):
    return f


def final(f):
    return f


class Generic:
    pass


class Protocol:
    pass


class NamedTuple:   # class P(NamedTuple): x: int
    def __new__(c, *a, **k):
        if c is not NamedTuple:
            return object.__new__(c)
        from collections import namedtuple

        return namedtuple(a[0], [f[0] for f in a[1]])

    def __init_subclass__(c, **k):
        c._fields = c.__dict__.get("__annotations__", ())
        c._field_defaults = {f: c.__dict__[f] for f in c._fields if f in c.__dict__}

    def __init__(self, *a, **k):
        f = self._fields
        if len(a) > len(f):
            raise TypeError("%s takes %d values but %d were given" % (type(self).__name__, len(f), len(a)))
        k.update(zip(f, a))
        for n in f:
            if n not in k and n not in self._field_defaults:
                raise TypeError("missing required argument '%s'" % n)
            setattr(self, n, k[n] if n in k else self._field_defaults[n])

    def _all(self):
        return tuple([getattr(self, n) for n in self._fields])

    def _asdict(self):
        return {n: getattr(self, n) for n in self._fields}

    def _replace(self, **k):
        d = self._asdict()
        d.update(k)
        return type(self)(**d)

    def __iter__(self):
        return iter(self._all())

    def __getitem__(self, i):
        return self._all()[i]

    def __len__(self):
        return len(self._fields)

    def __eq__(self, o):
        return self._all() == (o._all() if isinstance(o, NamedTuple) else o)

    def __lt__(self, o):
        return self._all() < (o._all() if isinstance(o, NamedTuple) else o)

    def __hash__(self):
        return hash(self._all())

    def __repr__(self):
        return type(self).__name__ + "(" + ", ".join(["%s=%r" % (n, getattr(self, n)) for n in self._fields]) + ")"
