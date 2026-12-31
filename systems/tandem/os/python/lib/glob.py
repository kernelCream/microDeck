import os
from fnmatch import fnmatch


def has_magic(s):
    return "*" in s or "?" in s or "[" in s


def iglob(p, recursive=False):
    d, n = os.path.split(p)
    if not has_magic(p):
        if os.path.lexists(p):
            yield p
        return
    dirs = iglob(d, recursive) if d and has_magic(d) else (d,)
    for x in dirs:
        if recursive and n == "**":
            yield x + "/" if x else ""
            for a, ds, fs in os.walk(x or "."):
                a = a[2:] if not x and a.startswith("./") else "" if not x and a == "." else a
                for f in ds + fs:
                    if not f.startswith("."):
                        yield os.path.join(a, f)
            continue
        if not has_magic(n):
            if os.path.lexists(os.path.join(x, n)):
                yield os.path.join(x, n)
            continue
        try:
            names = os.listdir(x or ".")
        except OSError:
            continue
        for f in names:
            if fnmatch(f, n) and (n.startswith(".") or not f.startswith(".")):
                yield os.path.join(x, f)


def glob(p, recursive=False):
    return list(iglob(p, recursive))
