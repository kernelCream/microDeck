"""As in threading: the work is done inside submit(), one after the other."""
FIRST_COMPLETED, FIRST_EXCEPTION, ALL_COMPLETED = "FIRST_COMPLETED", "FIRST_EXCEPTION", "ALL_COMPLETED"


class Future:
    def __init__(self, f, a, k):
        self._r = self._e = None
        try:
            self._r = f(*a, **k)
        except Exception as e:
            self._e = e

    def result(self, timeout=None):
        if self._e:
            raise self._e
        return self._r

    def exception(self, timeout=None):
        return self._e

    def done(self):
        return True

    def running(self):
        return False

    cancelled = cancel = running

    def add_done_callback(self, f):
        f(self)


class Executor:
    def __init__(self, max_workers=None, *a, **k):
        pass

    def submit(self, f, *a, **k):
        return Future(f, a, k)

    def map(self, f, *v, timeout=None, chunksize=1):
        return map(f, *v)

    def shutdown(self, wait=True, cancel_futures=False):
        pass

    def __enter__(self):
        return self

    def __exit__(self, *a):
        pass


ThreadPoolExecutor = ProcessPoolExecutor = Executor


def as_completed(v, timeout=None):
    return iter(v)


def wait(v, timeout=None, return_when=ALL_COMPLETED):
    return set(v), set()
