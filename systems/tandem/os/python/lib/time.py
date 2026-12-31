import _tandem as _t
from collections import namedtuple as _nt

time, time_ns, sleep, sleep_ms, sleep_us = _t.time, _t.time_ns, _t.sleep, _t.sleep_ms, _t.sleep_us
perf_counter = monotonic = process_time = thread_time = _t.perf_counter
ticks_ms, ticks_us, ticks_diff, ticks_add = _t.ticks_ms, _t.ticks_us, _t.ticks_diff, _t.ticks_add
ticks_cpu = ticks_us
struct_time = _nt("struct_time", ("tm_year", "tm_mon", "tm_mday", "tm_hour", "tm_min", "tm_sec", "tm_wday", "tm_yday", "tm_isdst"))


def perf_counter_ns():
    return _t.us() * 1000


monotonic_ns = perf_counter_ns


def localtime(t=None):
    return struct_time(*_t.broken(int(time() if t is None else t), True))


def gmtime(t=None):
    return struct_time(*_t.broken(int(time() if t is None else t), False))


def mktime(t):
    return _t.mktime(tuple(t))


def strftime(f, t=None):
    return _t.strftime(f, tuple(localtime() if t is None else t))


def asctime(t=None):
    t = tuple(localtime() if t is None else t)
    return "%s %2d %s" % (_t.strftime("%a %b", t), t[2], _t.strftime("%H:%M:%S %Y", t))


def ctime(t=None):
    return asctime(localtime(t))


def __getattr__(n):
    if n in ("timezone", "altzone", "tzname"):
        w = time()
        off = int(mktime(gmtime(w)[:8] + (0,)) - int(w))
        return (strftime("%Z"),) * 2 if n == "tzname" else off
    raise AttributeError(n)


_MON = ("jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec")


def strptime(s, f="%a %b %d %H:%M:%S %Y"):
    v = {"Y": 1900, "m": 1, "d": 1, "H": 0, "M": 0, "S": 0}
    i = k = 0
    pm = None

    def number(most):
        nonlocal i
        a = i
        while i < len(s) and i - a < most and s[i].isdigit():
            i += 1
        if a == i:
            raise ValueError("time data '%s' does not match format '%s'" % (s, f))
        return int(s[a:i])

    f = f.replace("%T", "%H:%M:%S").replace("%D", "%m/%d/%y").replace("%F", "%Y-%m-%d").replace("%R", "%H:%M")
    while k < len(f):
        c = f[k]
        k += 1
        if c != "%":
            if c.isspace():
                while i < len(s) and s[i].isspace():
                    i += 1
            elif i < len(s) and s[i] == c:
                i += 1
            else:
                raise ValueError("time data '%s' does not match format '%s'" % (s, f))
            continue
        c = f[k]
        k += 1
        if c in "mdHMS":
            v[c] = number(2)
        elif c == "I":
            v["H"] = number(2)
        elif c == "Y":
            v["Y"] = number(4)
        elif c == "y":
            y = number(2)
            v["Y"] = y + (2000 if y < 69 else 1900)
        elif c in "bBaA":
            a = i
            while i < len(s) and s[i].isalpha():
                i += 1
            if c in "bB":
                if s[a : a + 3].lower() not in _MON:
                    raise ValueError("no such month: " + s[a:i])
                v["m"] = _MON.index(s[a : a + 3].lower()) + 1
        elif c == "p":
            pm = s[i : i + 2].lower() == "pm"
            i += 2
        elif c == "f":
            number(9)
        else:
            raise ValueError("'%s' is a bad directive in format '%s'" % (c, f))
    if i != len(s):
        raise ValueError("unconverted data remains: " + s[i:])
    if pm is not None:
        v["H"] = v["H"] % 12 + (12 if pm else 0)
    y, m, d = v["Y"], v["m"], v["d"]
    if not (1 <= m <= 12 and 1 <= d <= 31 and v["H"] < 24 and v["M"] < 60 and v["S"] < 62):
        raise ValueError("time data '%s' does not match format '%s'" % (s, f))
    days = (0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334)
    yd = days[m - 1] + d + (1 if m > 2 and (y % 4 == 0 and (y % 100 or y % 400 == 0)) else 0)
    a = y - (m < 3)
    wd = (a + a // 4 - a // 100 + a // 400 + (0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4)[m - 1] + d - 1) % 7
    return struct_time(y, m, d, v["H"], v["M"], v["S"], wd, yd, -1)
