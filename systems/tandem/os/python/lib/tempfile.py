import os
import random


def gettempdir():
    return "/tmp"


def _name(suffix, prefix, dir):
    while True:
        p = "%s/%s%08x%s" % (dir or "/tmp", prefix or "tmp", random.getrandbits(32), suffix or "")
        if not os.path.lexists(p):
            return p


def mktemp(suffix="", prefix="tmp", dir=None):
    return _name(suffix, prefix, dir)


def mkdtemp(suffix=None, prefix=None, dir=None):
    p = _name(suffix, prefix, dir)
    os.mkdir(p, 0o700)
    return p


class TemporaryDirectory:
    def __init__(self, suffix=None, prefix=None, dir=None):
        self.name = mkdtemp(suffix, prefix, dir)

    def cleanup(self):
        import shutil

        shutil.rmtree(self.name)

    def __enter__(self):
        return self.name

    def __exit__(self, *a):
        self.cleanup()


class NamedTemporaryFile:
    def __init__(self, mode="w+b", suffix=None, prefix=None, dir=None, delete=True, **k):
        self.name, self._d = _name(suffix, prefix, dir), delete
        self.file = open(self.name, mode)

    def __getattr__(self, n):
        return getattr(self.file, n)

    def __iter__(self):
        return iter(self.file)

    def close(self):
        if not self.file.closed:
            self.file.close()
            if self._d and os.path.exists(self.name):
                os.remove(self.name)

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()


TemporaryFile = SpooledTemporaryFile = NamedTemporaryFile
