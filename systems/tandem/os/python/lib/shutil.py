import os
from collections import namedtuple as _nt


class Error(OSError):
    pass


class SameFileError(Error):
    pass


def copyfileobj(a, b, length=4096):
    while True:
        x = a.read(length)
        if not x:
            return
        b.write(x)


def copyfile(a, b):
    if os.path.realpath(a) == os.path.realpath(b):
        raise SameFileError("'%s' and '%s' are the same file" % (a, b))
    with open(a, "rb") as f:
        with open(b, "wb") as g:
            copyfileobj(f, g)
    return b


def copy(a, b):
    if os.path.isdir(b):
        b = os.path.join(b, os.path.basename(a))
    copyfile(a, b)
    copymode(a, b)
    return b


def copymode(a, b):
    try:
        os.chmod(b, os.stat(a).st_mode & 0o7777)
    except OSError:
        pass   # the card keeps none


def copy2(a, b):
    b = copy(a, b)
    m = int(os.path.getmtime(a))
    os.utime(b, (m, m))
    return b


def copytree(a, b, dirs_exist_ok=False):
    os.makedirs(b, exist_ok=dirs_exist_ok)
    for e in os.scandir(a):
        to = os.path.join(b, e.name)
        if e.is_symlink():
            os.symlink(os.readlink(e.path), to)
        elif e.is_dir():
            copytree(e.path, to, dirs_exist_ok)
        else:
            copy2(e.path, to)
    return b


def rmtree(p, ignore_errors=False):
    try:
        if os.path.islink(p):
            raise OSError("Cannot call rmtree on a symbolic link")
        for n in os.listdir(p):
            x = os.path.join(p, n)
            if os.path.isdir(x) and not os.path.islink(x):
                rmtree(x, ignore_errors)
            else:
                os.remove(x)
        os.rmdir(p)
    except OSError:
        if not ignore_errors:
            raise


def move(a, b):
    if os.path.isdir(b):
        b = os.path.join(b, os.path.basename(str(a).rstrip("/")))
    try:
        os.rename(a, b)
    except OSError as e:
        if e.errno != 18:   # from the card to the flash, or back
            raise
        if os.path.isdir(a) and not os.path.islink(a):
            copytree(a, b)
            rmtree(a)
        else:
            copy2(a, b)
            os.remove(a)
    return b


def which(cmd, mode=1, path=None):
    if "/" in cmd:
        return cmd if os.path.isfile(cmd) and os.access(cmd, mode) else None
    for d in (path or os.getenv("PATH", "/bin")).split(":"):
        p = os.path.join(d, cmd)
        if os.path.isfile(p) and os.access(p, mode):
            return p


def disk_usage(p):
    import subprocess

    v = subprocess.run(["df", "-k", str(p)], capture_output=True, text=True).stdout.strip().split("\n")[-1].split()
    return _nt("usage", ("total", "used", "free"))(int(v[1]) * 1024, int(v[2]) * 1024, int(v[3]) * 1024)


get_terminal_size = os.get_terminal_size
