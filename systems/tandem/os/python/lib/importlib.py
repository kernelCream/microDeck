import sys


def import_module(name, package=None):
    if name.startswith("."):
        name = package + name
    __import__(name)
    return sys.modules[name]


def reload(m):
    n = m.__name__
    sys.modules.pop(n, None)
    new = import_module(n)
    for k in dir(new):
        setattr(m, k, getattr(new, k))
    sys.modules[n] = m
    return m


def invalidate_caches():
    pass
