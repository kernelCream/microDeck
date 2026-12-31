"""There is one thread here: a Thread does all its work inside start(), before start() returns. Scripts that split work
over threads run, one part after the other. A worker that finds its queue empty begins again when it's waited for; one
that waits for the rest of the script in another way can't go on. asyncio runs things side by side."""

_n = 0
_parked = []


class _Park(BaseException):
    pass


def _park():
    if _now is _main:
        raise RuntimeError("this would wait forever: threads run one after the other here")
    raise _Park()


def _again():
    v = _parked[:]
    del _parked[:]
    for t in v:
        t._go()


class Lock:
    def __init__(self):
        self._l = False

    def acquire(self, blocking=True, timeout=-1):
        if self._l and blocking and timeout < 0:
            raise RuntimeError("this would wait forever: threads run one after the other here")
        was, self._l = self._l, True
        return not was

    def release(self):
        if not self._l:
            raise RuntimeError("release unlocked lock")
        self._l = False

    def locked(self):
        return self._l

    def __enter__(self):
        self.acquire()
        return self

    def __exit__(self, *a):
        self.release()


class RLock(Lock):
    def __init__(self):
        self._c = 0

    def acquire(self, blocking=True, timeout=-1):
        self._c += 1
        return True

    def release(self):
        self._c -= 1


class Semaphore(RLock):
    def __init__(self, value=1):
        self._c = 0


BoundedSemaphore = Semaphore


class Event:
    def __init__(self):
        self._f = False

    def set(self):
        self._f = True

    def clear(self):
        self._f = False

    def is_set(self):
        return self._f

    def wait(self, timeout=None):
        if not self._f:
            if timeout is None:
                raise RuntimeError("this would wait forever: threads run one after the other here")
            import time

            time.sleep(timeout)
        return self._f


class Thread:
    def __init__(self, group=None, target=None, name=None, args=(), kwargs=None, daemon=None):
        global _n
        _n += 1
        self._target, self._args, self._kwargs = target, args, kwargs or {}
        self.name, self.daemon, self.ident = name or "Thread-%d" % _n, bool(daemon), None

    def run(self):
        if self._target:
            self._target(*self._args, **self._kwargs)

    def start(self):
        if self.ident is not None:
            raise RuntimeError("threads can only be started once")
        self.ident = _n
        self._go()

    def _go(self):
        global _now
        was, _now = _now, self
        try:
            self.run()
        except SystemExit:
            pass
        except _Park:
            _parked.append(self)
        except Exception as e:
            import sys

            sys.stderr.write("Exception in thread %s:\n" % self.name)
            sys.print_exception(e, sys.stderr)
        finally:
            _now = was

    def join(self, timeout=None):
        if self.ident is None:
            raise RuntimeError("cannot join thread before it is started")
        if self in _parked:
            _again()

    def is_alive(self):
        return _now is self


_main = _now = Thread(name="MainThread")
_main.ident = 1


def current_thread():
    return _now


def main_thread():
    return _main


def active_count():
    return 1 if _now is _main else 2


def get_ident():
    return _now.ident
