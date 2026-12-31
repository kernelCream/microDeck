import sys
import time

CRITICAL, ERROR, WARNING, INFO, DEBUG, NOTSET = 50, 40, 30, 20, 10, 0
FATAL, WARN = CRITICAL, WARNING
_NAMES = {50: "CRITICAL", 40: "ERROR", 30: "WARNING", 20: "INFO", 10: "DEBUG", 0: "NOTSET"}
raiseExceptions = True


def getLevelName(l):
    return _NAMES.get(l, "Level %s" % l)


def addLevelName(l, n):
    _NAMES[l] = n


def _level(l):
    if isinstance(l, str):
        for k, v in _NAMES.items():
            if v == l:
                return k
        raise ValueError("Unknown level: '%s'" % l)
    return l


class LogRecord:
    def __init__(self, name, level, msg, args, exc):
        self.name, self.levelno, self.levelname, self.msg, self.args, self.exc_info = name, level, getLevelName(level), msg, args, exc
        self.created = time.time()
        self.msecs = int(self.created % 1 * 1000)
        self.message = str(msg) % (args[0] if len(args) == 1 and isinstance(args[0], dict) else args) if args else str(msg)

    def getMessage(self):
        return self.message


class Formatter:
    def __init__(self, fmt=None, datefmt=None, style="%"):
        self.fmt, self.datefmt, self.style = fmt or ("%(message)s" if style == "%" else "{message}"), datefmt, style

    def formatTime(self, r, datefmt=None):
        t = time.localtime(r.created)
        return time.strftime(datefmt, t) if datefmt else time.strftime("%Y-%m-%d %H:%M:%S", t) + ",%03d" % r.msecs

    def format(self, r):
        d = dict(r.__dict__)
        if "asctime" in self.fmt:
            d["asctime"] = self.formatTime(r, self.datefmt)
        d["process"], d["threadName"], d["module"], d["funcName"], d["lineno"], d["filename"] = 0, "MainThread", r.name, "?", 0, "?"
        s = self.fmt % d if self.style == "%" else self.fmt.format(**d)
        if r.exc_info:
            import io

            f = io.StringIO()
            sys.print_exception(r.exc_info, f)
            s += "\n" + f.getvalue().rstrip()
        return s


class Handler:
    def __init__(self, level=NOTSET):
        self.level, self.formatter = _level(level), None

    def setLevel(self, l):
        self.level = _level(l)

    def setFormatter(self, f):
        self.formatter = f

    def format(self, r):
        return (self.formatter or Formatter()).format(r)

    def handle(self, r):
        if r.levelno >= self.level:
            self.emit(r)

    def close(self):
        pass


class StreamHandler(Handler):
    def __init__(self, stream=None):
        super().__init__()
        self.stream = stream or sys.stderr

    def emit(self, r):
        self.stream.write(self.format(r) + "\n")

    def flush(self):
        self.stream.flush()


class FileHandler(StreamHandler):
    def __init__(self, filename, mode="a", **k):
        super().__init__(open(filename, mode))

    def emit(self, r):
        super().emit(r)
        self.stream.flush()

    def close(self):
        self.stream.close()


class NullHandler(Handler):
    def emit(self, r):
        pass


class Logger:
    def __init__(self, name, level=NOTSET):
        self.name, self.level, self.handlers, self.propagate, self.disabled = name, _level(level), [], True, False

    def _up(self):
        l = self
        while l:
            yield l
            if l is root:
                return
            n = l.name.rpartition(".")[0]
            while n and n not in _all:
                n = n.rpartition(".")[0]
            l = _all[n] if n else root

    def getEffectiveLevel(self):
        for l in self._up():
            if l.level:
                return l.level
        return NOTSET

    def isEnabledFor(self, l):
        return l >= self.getEffectiveLevel() and l > _off

    def setLevel(self, l):
        self.level = _level(l)

    def addHandler(self, h):
        if h not in self.handlers:
            self.handlers.append(h)

    def removeHandler(self, h):
        if h in self.handlers:
            self.handlers.remove(h)

    def hasHandlers(self):
        return any([l.handlers for l in self._up()])

    def log(self, level, msg, *a, exc_info=None, extra=None, stacklevel=1):
        if self.disabled or not self.isEnabledFor(level):
            return
        r = LogRecord(self.name, level, msg, a, (sys.exc_info()[1] if exc_info is True else exc_info) or None)
        any_ = False
        for l in self._up():
            for h in l.handlers:
                h.handle(r)
                any_ = True
            if not l.propagate:
                break
        if not any_ and level >= WARNING:
            sys.stderr.write(r.message + "\n")

    def debug(self, m, *a, **k):
        self.log(DEBUG, m, *a, **k)

    def info(self, m, *a, **k):
        self.log(INFO, m, *a, **k)

    def warning(self, m, *a, **k):
        self.log(WARNING, m, *a, **k)

    warn = warning

    def error(self, m, *a, **k):
        self.log(ERROR, m, *a, **k)

    def critical(self, m, *a, **k):
        self.log(CRITICAL, m, *a, **k)

    fatal = critical

    def exception(self, m, *a, **k):
        self.log(ERROR, m, *a, exc_info=True, **k)


_off = -1
_all = {}
root = Logger("root", WARNING)


def getLogger(name=None):
    if not name or name == "root":
        return root
    if name not in _all:
        _all[name] = Logger(name)
    return _all[name]


def basicConfig(filename=None, filemode="a", format=None, datefmt=None, style="%", level=None, stream=None, handlers=None, force=False, **k):
    if root.handlers and not force:
        return
    root.handlers = []
    for h in handlers or [FileHandler(filename, filemode) if filename else StreamHandler(stream)]:
        if h.formatter is None:
            h.setFormatter(Formatter(format or "%(levelname)s:%(name)s:%(message)s", datefmt, style))
        root.addHandler(h)
    if level is not None:
        root.setLevel(level)


def disable(l=CRITICAL):
    global _off
    _off = l


def shutdown():
    pass


def _by(n):
    def f(m, *a, **k):
        if not root.handlers:
            basicConfig()
        getattr(root, n)(m, *a, **k)

    return f


debug, info, warning, error, critical, exception, log = [_by(n) for n in ("debug", "info", "warning", "error", "critical", "exception", "log")]
warn, fatal = warning, critical
