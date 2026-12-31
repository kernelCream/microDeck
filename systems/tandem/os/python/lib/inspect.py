import sys

isfunction = lambda o: isinstance(o, type(isfunction))
isgeneratorfunction = lambda o: isinstance(o, type(_g))
isgenerator = lambda o: isinstance(o, type(_g()))
iscoroutinefunction, iscoroutine = isgeneratorfunction, isgenerator
isawaitable = lambda o: isgenerator(o) or hasattr(o, "__await__")
isclass = lambda o: isinstance(o, type)
ismodule = lambda o: isinstance(o, type(sys))
isbuiltin = lambda o: isinstance(o, type(len))


def _g():
    yield


class _C:
    def m(self):
        pass


_m = type(_C().m)
ismethod = lambda o: isinstance(o, _m)
isroutine = lambda o: isbuiltin(o) or isfunction(o) or ismethod(o)


def getmembers(o, f=None):
    v = [(n, getattr(o, n)) for n in sorted(dir(o)) if hasattr(o, n)]
    return [x for x in v if f is None or f(x[1])]


def getdoc(o):
    return getattr(o, "__doc__", None)
