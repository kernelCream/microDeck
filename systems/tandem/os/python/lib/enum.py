class auto:
    pass


class EnumMeta(type):
    pass


def unique(c):
    seen = {}
    for n, m in c.__members__.items():
        if n != m.name:
            raise ValueError("duplicate values found in %r: %s -> %s" % (c, n, m.name))
    return c


_function, _native = type(unique), (property, staticmethod, classmethod)


class Enum:
    __members__ = {}

    def __init_subclass__(c, **k):
        own, all = c.__dict__, {}
        setup = own.get("__init__")
        if setup:
            delattr(c, "__init__")
        last = 0
        c.__members__ = all
        c._of = {}
        for n, v in own.items():
            if n.startswith("_") or isinstance(v, _function) or isinstance(v, _native):
                continue
            if isinstance(v, auto):
                v = c._next(n, last)
            last = v
            m = c._of.get(v) if isinstance(v, (int, str)) else next((x for x in all.values() if x.value == v), None)
            if m is None:
                m = object.__new__(c)
                m._name_ = m.name = n
                m._value_ = m.value = v
                if setup:
                    setup(m, *(v if isinstance(v, tuple) else (v,)))
                if isinstance(v, (int, str)):
                    c._of[v] = m
            all[n] = m
            setattr(c, n, m)

    def _next(n, last):
        return last + 1 if isinstance(last, int) else 1

    def __new__(c, v):
        for m in c.__members__.values():
            if m is v or m._value_ == v:
                return m
        m = c._missing_(v)
        if m is None:
            raise ValueError("%r is not a valid %s" % (v, c.__name__))
        return m

    @classmethod
    def _missing_(c, v):
        return None

    @classmethod
    def __class_iter__(c):
        return [m for n, m in c.__members__.items() if n == m.name]

    @classmethod
    def __class_getitem__(c, n):
        return c.__members__[n]

    def __repr__(self):
        return "<%s.%s: %r>" % (type(self).__name__, self.name, self.value)

    def __str__(self):
        return type(self).__name__ + "." + self.name

    def __format__(self, s):
        return format(str(self), s)

    def __hash__(self):
        return hash(self._value_)

    def __eq__(self, o):
        return self is o


def _v(x):
    return x._value_ if isinstance(x, Enum) else x


class _Valued(Enum):   # compares and counts as what it stands for
    def _json(self):
        return self._value_

    def __str__(self):
        return str(self._value_)

    def __format__(self, s):
        return format(self._value_, s)

    def __hash__(self):
        return hash(self._value_)

    def __eq__(self, o):
        return self._value_ == _v(o)

    def __lt__(self, o):
        return self._value_ < _v(o)

    def __le__(self, o):
        return self._value_ <= _v(o)

    def __gt__(self, o):
        return self._value_ > _v(o)

    def __ge__(self, o):
        return self._value_ >= _v(o)

    def __add__(self, o):
        return self._value_ + _v(o)

    def __radd__(self, o):
        return _v(o) + self._value_

    def __mul__(self, o):
        return self._value_ * _v(o)

    __rmul__ = __mul__

    def __mod__(self, o):
        return self._value_ % _v(o)

    def __len__(self):
        return len(self._value_)


class IntEnum(_Valued):
    def __int__(self):
        return self._value_

    __index__ = __int__

    def __sub__(self, o):
        return self._value_ - _v(o)

    def __rsub__(self, o):
        return _v(o) - self._value_

    def __floordiv__(self, o):
        return self._value_ // _v(o)

    def __truediv__(self, o):
        return self._value_ / _v(o)

    def __and__(self, o):
        return self._value_ & _v(o)

    def __or__(self, o):
        return self._value_ | _v(o)

    def __bool__(self):
        return self._value_ != 0


class StrEnum(_Valued):
    def _next(n, last):
        return n.lower()

    def __getitem__(self, i):
        return self._value_[i]


class Flag(Enum):
    def _next(n, last):
        return 1 << last.bit_length() if last else 1

    def __new__(c, v):
        for m in c.__members__.values():
            if m._value_ == v:
                return m
        m = object.__new__(c)
        n = [x for x in c.__members__.values() if x._value_ & v]
        m._name_ = m.name = "|".join([x.name for x in n]) or None
        m._value_ = m.value = v
        return m

    def __eq__(self, o):
        return type(self) is type(o) and self._value_ == o._value_

    def __hash__(self):
        return hash(self._value_)

    def __or__(self, o):
        return type(self)(self._value_ | _v(o))

    def __and__(self, o):
        return type(self)(self._value_ & _v(o))

    def __xor__(self, o):
        return type(self)(self._value_ ^ _v(o))

    def __invert__(self):
        a = 0
        for m in type(self).__members__.values():
            a |= m._value_
        return type(self)(a & ~self._value_)

    def __contains__(self, o):
        return o._value_ & self._value_ == o._value_

    def __bool__(self):
        return self._value_ != 0

    def __repr__(self):
        return "<%s%s: %d>" % (type(self).__name__, "." + self.name if self.name else "", self._value_)

    def __str__(self):
        return type(self).__name__ + ("." + self.name if self.name else "(0)")


class IntFlag(Flag):
    __index__ = __int__ = lambda self: self._value_

    def __eq__(self, o):
        return self._value_ == _v(o)

    def __hash__(self):
        return hash(self._value_)

    def __str__(self):
        return str(self._value_)
