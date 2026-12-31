import _tandem as _t
from collections import namedtuple as _nt

name = "posix"
sep = "/"
linesep = "\n"
curdir = "."
pardir = ".."
pathsep = ":"
devnull = "/dev/null"
F_OK, R_OK, W_OK, X_OK = 0, 4, 2, 1
error = OSError
stat_result = _nt("stat_result", ("st_mode", "st_ino", "st_dev", "st_nlink", "st_uid", "st_gid", "st_size", "st_atime", "st_mtime", "st_ctime"))
terminal_size = _nt("terminal_size", ("columns", "lines"))
urandom = _t.urandom


def fspath(p):
    return p if isinstance(p, (str, bytes)) else str(p)


def stat(p):
    return stat_result(*_t.stat(fspath(p), True))


def lstat(p):
    return stat_result(*_t.stat(fspath(p), False))


def listdir(p="."):
    return _t.listdir(fspath(p))


def ilistdir(p="."):
    p = fspath(p)
    for n in _t.listdir(p):
        try:
            s = _t.stat(p + "/" + n, True)
            yield n, s[0] & 0xF000, s[1], s[6]
        except OSError:
            yield n, 0x8000, 0, 0


class DirEntry:
    def __init__(self, d, n):
        self.name = n
        self.path = d + n if d.endswith("/") else d + "/" + n

    def stat(self):
        return stat(self.path)

    def is_dir(self):
        return path.isdir(self.path)

    def is_file(self):
        return path.isfile(self.path)

    def is_symlink(self):
        return path.islink(self.path)

    def __repr__(self):
        return "<DirEntry '%s'>" % self.name


class _Scan:
    def __init__(self, d):
        self._i = iter([DirEntry(d, n) for n in _t.listdir(d)])

    def __iter__(self):
        return self._i

    def __enter__(self):
        return self

    def __exit__(self, *a):
        pass


def scandir(p="."):
    return _Scan(fspath(p))


def mkdir(p, mode=0o777):
    _t.path("m", fspath(p), None, mode)


def makedirs(p, mode=0o777, exist_ok=False):
    p = path.abspath(p)
    if path.isdir(p):
        if exist_ok:
            return
        mkdir(p, mode)
    d = path.dirname(p)
    if d != p and not path.exists(d):
        makedirs(d, mode, True)
    mkdir(p, mode)


def rmdir(p):
    _t.path("d", fspath(p))


def remove(p):
    _t.path("u", fspath(p))


unlink = remove


def rename(a, b):
    _t.path("r", fspath(a), fspath(b))


replace = rename


def chdir(p):
    _t.path("c", fspath(p))


def getcwd():
    return _t.text("c", "")


def chmod(p, mode):
    _t.path("p", fspath(p), None, mode)


def truncate(p, n):
    _t.path("t", fspath(p), None, n)


def symlink(to, p):
    _t.path("s", fspath(to), fspath(p))


def readlink(p):
    return _t.text("l", fspath(p))


def utime(p, times=None):
    import time

    _t.path("w", fspath(p), None, int(times[1] if times else time.time()))


def access(p, mode):
    if mode == F_OK:
        return path.exists(p)
    return bool(_t.path("a", fspath(p), None, mode))


def walk(top, topdown=True, onerror=None, followlinks=False):
    top = fspath(top)
    dirs, files = [], []
    try:
        for e in scandir(top):
            (dirs if e.is_dir() else files).append(e.name)
    except OSError as e:
        if onerror:
            onerror(e)
        return
    if topdown:
        yield top, dirs, files
    for d in dirs:
        p = path.join(top, d)
        if followlinks or not path.islink(p):
            yield from walk(p, topdown, onerror, followlinks)
    if not topdown:
        yield top, dirs, files


class _Environ(dict):
    def __setitem__(self, k, v):
        _t.env(k, v)
        super().__setitem__(k, v)

    def __delitem__(self, k):
        super().__delitem__(k)
        _t.env(k, None)

    def copy(self):
        return dict(list(self.items()))


environ = _Environ()
for _e in _t.environ():
    _k, _, _v = _e.partition("=")
    super(_Environ, environ).__setitem__(_k, _v)


def getenv(k, default=None):
    return environ.get(k, default)


def putenv(k, v):
    environ[k] = v


def unsetenv(k):
    if k in environ:
        del environ[k]


def getpid():
    return _t.id(0)


def getppid():
    return _t.id(1)


def getuid():
    return _t.id(2)


def getgid():
    return _t.id(3)


def geteuid():
    return _t.id(4)


def getlogin():
    return environ.get("USER", "deck")


def cpu_count():
    return 2


def kill(pid, sig):
    _t.kill(pid, sig)


def get_terminal_size(fd=1):
    return terminal_size(_t.id(5), _t.id(6))


def uname():
    r = _t.run("uname -s; uname -n; uname -r; uname -v; uname -m", None, 1, 2, 0)[1].decode().split("\n")
    return _nt("uname_result", ("sysname", "nodename", "release", "version", "machine"))(*r[:5])


def system(cmd):
    return _t.run(cmd, None, 0, 0, 0)[0] << 8


def popen(cmd, mode="r"):
    import subprocess

    if mode[0] == "w":
        return subprocess.Popen(cmd, shell=True, stdin=subprocess.PIPE, text=True).stdin
    return subprocess.Popen(cmd, shell=True, stdout=subprocess.PIPE, text=True).stdout


def _exit(n=0):
    raise SystemExit(n)


# Files by number: 0, 1 and 2 are the program's own, the others are what open() here gave out.
O_RDONLY, O_WRONLY, O_RDWR, O_CREAT, O_EXCL, O_TRUNC, O_APPEND = 0, 1, 2, 64, 128, 512, 1024
_fds = {}


def open(p, flags=0, mode=0o777):
    import builtins

    p = fspath(p)
    there = access(p, F_OK)
    if there and flags & O_CREAT and flags & O_EXCL:
        raise FileExistsError(17, "File exists", p)
    if not there and not flags & O_CREAT:
        raise FileNotFoundError(2, "No such file or directory", p)
    how = "ab" if flags & O_APPEND else "wb" if flags & O_TRUNC and flags & 3 or not there else "rb" if not flags & 3 else "r+b"
    if flags & O_RDWR and how != "r+b":
        how += "+"
    f = builtins.open(p, how)
    if not there:
        chmod(p, mode & 0o755)
    n = 3
    while n in _fds:
        n += 1
    _fds[n] = f, p
    return n


def _file(fd):
    if fd not in _fds:
        raise OSError(9, "Bad file descriptor")
    return _fds[fd][0]


def read(fd, n):
    return _t.fdread(fd, n) if 0 <= fd < 3 else _file(fd).read(n)


def write(fd, b):
    if 0 <= fd < 3:
        return _t.fdwrite(fd, b)
    f = _file(fd)
    n = f.write(b)
    f.flush()
    return n


def lseek(fd, at, how=0):
    return _file(fd).seek(at, how)


def close(fd):
    if fd > 2:
        _file(fd).close()
        del _fds[fd]


def isatty(fd):
    return _t.isatty(fd) if 0 <= fd < 3 else False


def fdopen(fd, mode="r", *a, **k):
    import builtins

    if fd < 3:
        import sys

        return (sys.stdin, sys.stdout, sys.stderr)[fd]
    _file(fd).flush()
    p = _fds[fd][1]
    close(fd)
    return builtins.open(p, "r+" + ("b" if "b" in mode else "") if "w" in mode else mode, *a, **k)


from . import path
