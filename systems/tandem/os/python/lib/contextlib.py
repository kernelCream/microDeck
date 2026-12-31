class closing:
    def __init__(self, x):
        self.x = x

    def __enter__(self):
        return self.x

    def __exit__(self, *a):
        self.x.close()


class suppress:
    def __init__(self, *e):
        self.e = e

    def __enter__(self):
        pass

    def __exit__(self, t, v, tb):
        return t is not None and issubclass(t, self.e)


class nullcontext:
    def __init__(self, x=None):
        self.x = x

    def __enter__(self):
        return self.x

    def __exit__(self, *a):
        pass


class _Gen:
    def __init__(self, g):
        self.g = g

    def __enter__(self):
        return next(self.g)

    def __exit__(self, t, v, tb):
        if t is None:
            try:
                next(self.g)
            except StopIteration:
                return False
            raise RuntimeError("generator didn't stop")
        try:
            self.g.throw(v)
        except StopIteration:
            return True
        except BaseException as e:
            if e is v:
                return False
            raise
        raise RuntimeError("generator didn't stop after throw()")


def contextmanager(f):
    return lambda *a, **k: _Gen(f(*a, **k))
