class _Missing:
    def __repr__(self):
        return "MISSING"


MISSING, KW_ONLY = _Missing(), None


class FrozenInstanceError(AttributeError):
    pass


class Field:
    def __init__(self, default=MISSING, default_factory=MISSING, init=True, repr=True, hash=None, compare=True, metadata=None, kw_only=False):
        self.name = None
        self.default, self.default_factory, self.init, self.repr, self.compare, self.metadata, self.kw_only = default, default_factory, init, repr, compare, metadata or {}, kw_only

    def __repr__(self):
        return "Field(name=%r)" % self.name


def field(**k):
    return Field(**k)


def _values(x, fs):
    return tuple([getattr(x, f.name) for f in fs])


def dataclass(cls=None, *, init=True, repr=True, eq=True, order=False, unsafe_hash=False, frozen=False, kw_only=False, slots=False, match_args=True):
    def make(c):
        fs = {}
        for b in reversed(c.__bases__):
            fs.update(getattr(b, "__dataclass_fields__", {}))
        own = c.__dict__
        only = kw_only
        for n in own.get("__annotations__", ()):
            if n == "_":
                only = True
                continue
            v = own.get(n, MISSING)
            f = v if isinstance(v, Field) else Field(v)
            if isinstance(f.default, (list, dict, set)):
                raise ValueError("mutable default %r for field %s is not allowed: use default_factory" % (type(f.default), n))
            f.name, f.kw_only = n, f.kw_only or only
            fs[n] = f
            if f.default is not MISSING:
                setattr(c, n, f.default)
            elif v is not MISSING:
                delattr(c, n)
        c.__dataclass_fields__ = fs
        all = list(fs.values())
        placed = [f for f in all if f.init and not f.kw_only]
        named = {f.name for f in all if f.init}
        put = object.__setattr__

        def __init__(self, *a, **k):
            if len(a) > len(placed):
                raise TypeError("__init__() takes %d positional arguments but %d were given" % (len(placed) + 1, len(a) + 1))
            for f, v in zip(placed, a):
                if f.name in k:
                    raise TypeError("__init__() got multiple values for argument '%s'" % f.name)
                k[f.name] = v
            for n in k:
                if n not in named:
                    raise TypeError("__init__() got an unexpected keyword argument '%s'" % n)
            for f in all:
                n = f.name
                if n in k:
                    v = k[n]
                elif f.default_factory is not MISSING:
                    v = f.default_factory()
                elif f.default is not MISSING:
                    v = f.default
                elif f.init:
                    gone = [g.name for g in all if g.init and g.name not in k and g.default is MISSING and g.default_factory is MISSING]
                    raise TypeError("__init__() missing %d required positional argument%s: %s" % (len(gone), "s" * (len(gone) > 1), " and ".join(["'%s'" % g for g in gone])))
                else:
                    continue
                put(self, n, v) if frozen else setattr(self, n, v)
            if hasattr(self, "__post_init__"):
                self.__post_init__()

        same = [f for f in all if f.compare]
        if init and "__init__" not in own:
            c.__init__ = __init__
        if repr and "__repr__" not in own:
            shown = [f.name for f in all if f.repr]
            c.__repr__ = lambda self: type(self).__name__ + "(" + ", ".join(["%s=%r" % (n, getattr(self, n)) for n in shown]) + ")"
        if eq and "__eq__" not in own:
            c.__eq__ = lambda self, o: type(self) is type(o) and _values(self, same) == _values(o, same)
        if order:
            c.__lt__ = lambda self, o: _values(self, same) < _values(o, same)
            c.__le__ = lambda self, o: _values(self, same) <= _values(o, same)
            c.__gt__ = lambda self, o: _values(self, same) > _values(o, same)
            c.__ge__ = lambda self, o: _values(self, same) >= _values(o, same)
        if (frozen and eq or unsafe_hash) and "__hash__" not in own:
            c.__hash__ = lambda self: hash(_values(self, same))
        if frozen:

            def no(self, n, v=None):
                raise FrozenInstanceError("cannot assign to field '%s'" % n)

            c.__setattr__ = c.__delattr__ = no
        return c

    return make if cls is None else make(cls)


def fields(x):
    return tuple(x.__dataclass_fields__.values())


def is_dataclass(x):
    return hasattr(x, "__dataclass_fields__")


def _plain(x, how, d):
    if is_dataclass(x) and not isinstance(x, type):
        return how(x)
    if isinstance(x, list):
        return [_plain(v, how, d) for v in x]
    if type(x) is tuple:
        return tuple([_plain(v, how, d) for v in x])
    if isinstance(x, dict):
        return {k: _plain(v, how, d) for k, v in x.items()}
    return x


def asdict(x, *, dict_factory=dict):
    r = {f.name: _plain(getattr(x, f.name), lambda y: asdict(y, dict_factory=dict_factory), None) for f in fields(x)}
    return r if dict_factory is dict else dict_factory(list(r.items()))


def astuple(x):
    return tuple([_plain(getattr(x, f.name), astuple, None) for f in fields(x)])


def replace(x, **k):
    for f in fields(x):
        if f.init and f.name not in k:
            k[f.name] = getattr(x, f.name)
    return type(x)(**k)
