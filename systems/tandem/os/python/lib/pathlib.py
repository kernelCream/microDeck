import os


class PurePath:
    def __init__(self, *parts):
        p = os.path.join(*[str(x) for x in parts]) if parts else "."
        while "//" in p:
            p = p.replace("//", "/")
        c = [x for x in p.split("/") if x and x != "."]
        self._p = ("/" if p.startswith("/") else "") + "/".join(c) or "."

    def __str__(self):
        return self._p

    __fspath__ = as_posix = __str__

    def __repr__(self):
        return "PosixPath(%r)" % self._p

    def __truediv__(self, o):
        return Path(self._p, o)

    def __rtruediv__(self, o):
        return Path(o, self._p)

    def __eq__(self, o):
        return isinstance(o, PurePath) and self._p == o._p

    def __lt__(self, o):
        return self._p < o._p

    def __hash__(self):
        return hash(self._p)

    def joinpath(self, *o):
        return Path(self._p, *o)

    @property
    def name(self):
        return "" if self._p in ("/", ".") else os.path.basename(self._p)

    @property
    def suffix(self):
        return os.path.splitext(self._p)[1]

    @property
    def stem(self):
        return os.path.splitext(self.name)[0]

    @property
    def parent(self):
        return Path(os.path.dirname(self._p) or ".")

    @property
    def parents(self):
        v, p = [], self
        while p.parent != p:
            p = p.parent
            v.append(p)
        return v

    @property
    def parts(self):
        return tuple((["/"] if self._p.startswith("/") else []) + [x for x in self._p.split("/") if x and x != "."])

    def with_name(self, n):
        return self.parent / n

    def with_suffix(self, s):
        return self.parent / (self.stem + s)

    def with_stem(self, s):
        return self.parent / (s + self.suffix)

    def is_absolute(self):
        return self._p.startswith("/")

    def relative_to(self, o):
        o = str(Path(o)).rstrip("/")
        if self._p == o:
            return Path(".")
        if o != "." and not self._p.startswith(o + "/"):
            raise ValueError("'%s' is not in the subpath of '%s'" % (self._p, o))
        return Path(self._p if o == "." else self._p[len(o) + 1 :])

    def match(self, pat):
        from fnmatch import fnmatch

        return fnmatch(self._p if "/" in pat else self.name, pat)


class Path(PurePath):
    @staticmethod
    def cwd():
        return Path(os.getcwd())

    @staticmethod
    def home():
        return Path(os.path.expanduser("~"))

    def absolute(self):
        return Path(os.getcwd(), self._p)

    def resolve(self, strict=False):
        return Path(os.path.realpath(self._p))

    def expanduser(self):
        return Path(os.path.expanduser(self._p))

    def exists(self):
        return os.path.exists(self._p)

    def is_dir(self):
        return os.path.isdir(self._p)

    def is_file(self):
        return os.path.isfile(self._p)

    def is_symlink(self):
        return os.path.islink(self._p)

    def stat(self):
        return os.stat(self._p)

    def open(self, mode="r", *a, **k):
        return open(self._p, mode)

    def read_text(self, encoding=None, errors=None):
        with open(self._p) as f:
            return f.read()

    def read_bytes(self):
        with open(self._p, "rb") as f:
            return f.read()

    def write_text(self, s, encoding=None, errors=None, newline=None):
        with open(self._p, "w") as f:
            return f.write(s)

    def write_bytes(self, b):
        with open(self._p, "wb") as f:
            return f.write(b)

    def mkdir(self, mode=0o777, parents=False, exist_ok=False):
        if parents:
            os.makedirs(self._p, mode, exist_ok)
        elif not (exist_ok and self.is_dir()):
            os.mkdir(self._p, mode)

    def rmdir(self):
        os.rmdir(self._p)

    def unlink(self, missing_ok=False):
        if not missing_ok or os.path.lexists(self._p):
            os.remove(self._p)

    def rename(self, to):
        os.rename(self._p, str(to))
        return Path(to)

    replace = rename

    def touch(self, mode=0o666, exist_ok=True):
        if not self.exists():
            open(self._p, "w").close()
        elif not exist_ok:
            raise FileExistsError(17, "File exists: '%s'" % self._p)
        else:
            os.utime(self._p)

    def chmod(self, m):
        os.chmod(self._p, m)

    def symlink_to(self, to):
        os.symlink(str(to), self._p)

    def iterdir(self):
        for n in os.listdir(self._p):
            yield Path(self._p, n)

    def glob(self, pat):
        import glob

        for p in glob.iglob(os.path.join(self._p, pat), True):
            yield Path(p)

    def rglob(self, pat):
        from fnmatch import fnmatch

        for d, ds, fs in os.walk(self._p):
            for n in ds + fs:
                if fnmatch(n, pat):
                    yield Path(d, n)


PosixPath, PurePosixPath = Path, PurePath
