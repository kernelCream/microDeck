import time

default_timer = time.perf_counter


class Timer:
    def __init__(self, stmt="pass", setup="pass", timer=default_timer, globals=None):
        self.stmt, self.setup, self.timer, self.globals = stmt, setup, timer, globals

    def timeit(self, number=100000):
        g = dict(self.globals or {})
        run = lambda f: f() if callable(f) else exec(f, g)
        run(self.setup)
        f = self.stmt
        if not callable(f):
            exec("def _inner(n):\n for _ in range(n):\n  " + f.replace("\n", "\n  "), g)
            t = self.timer()
            g["_inner"](number)
            return self.timer() - t
        t = self.timer()
        for _ in range(number):
            f()
        return self.timer() - t

    def repeat(self, repeat=5, number=100000):
        return [self.timeit(number) for _ in range(repeat)]


def timeit(stmt="pass", setup="pass", timer=default_timer, number=100000, globals=None):
    return Timer(stmt, setup, timer, globals).timeit(number)


def repeat(stmt="pass", setup="pass", timer=default_timer, repeat=5, number=100000, globals=None):
    return Timer(stmt, setup, timer, globals).repeat(repeat, number)


if __name__ == "__main__":
    import sys

    s = "\n".join(sys.argv[1:]) or "pass"
    n = 1
    while timeit(s, number=n) < 0.2:
        n *= 5
    b = min(repeat(s, repeat=3, number=n)) / n
    k, u = (1e9, "nsec") if b < 1e-6 else (1e6, "usec") if b < 1e-3 else (1e3, "msec") if b < 1 else (1, "sec")
    print("%d loops, best of 3: %.3g %s per loop" % (n, b * k, u))
