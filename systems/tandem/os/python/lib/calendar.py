from datetime import date

MONDAY, TUESDAY, WEDNESDAY, THURSDAY, FRIDAY, SATURDAY, SUNDAY = range(7)
day_name = ["Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"]
day_abbr = [d[:3] for d in day_name]
month_name = ["", "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"]
month_abbr = [m[:3] for m in month_name]
_first = 0


def isleap(y):
    return y % 4 == 0 and (y % 100 != 0 or y % 400 == 0)


def leapdays(a, b):
    a, b = a - 1, b - 1
    return (b // 4 - b // 100 + b // 400) - (a // 4 - a // 100 + a // 400)


def weekday(y, m, d):
    return date(y, m, d).weekday()


def monthrange(y, m):
    return weekday(y, m, 1), 29 if m == 2 and isleap(y) else [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31][m - 1]


def setfirstweekday(d):
    global _first
    _first = d


def firstweekday():
    return _first


def monthcalendar(y, m):
    a, n = monthrange(y, m)
    v = [0] * ((a - _first) % 7) + list(range(1, n + 1))
    v += [0] * (-len(v) % 7)
    return [v[i : i + 7] for i in range(0, len(v), 7)]


def month(y, m, w=0, l=0):
    w, l = max(2, w), max(1, l)
    t = [(month_name[m] + " " + str(y)).center(7 * (w + 1) - 1).rstrip(), " ".join([day_abbr[(_first + i) % 7][:w].center(w) for i in range(7)]).rstrip()]
    t += [" ".join([("%2d" % d if d else "").center(w) for d in r]).rstrip() for r in monthcalendar(y, m)]
    return ("\n" * l).join(t) + "\n" * l


def prmonth(y, m, w=0, l=0):
    print(month(y, m, w, l), end="")


def calendar(y, w=2, l=1, c=6, m=3):
    wide = 7 * (w + 1) - 1
    o = [str(y).center(wide * m + c * (m - 1)).rstrip(), ""]
    for a in range(1, 13, m):
        v = [[month_name[k].center(wide)] + month(y, k, w).split("\n")[1:-1] for k in range(a, min(a + m, 13))]
        for i in range(max([len(x) for x in v])):
            o.append((" " * c).join([(x[i] if i < len(x) else "").ljust(wide) for x in v]).rstrip())
        o.append("")
    return "\n".join(o)


def prcal(y, w=0, l=0, c=6, m=3):
    print(calendar(y, w or 2, l or 1, c, m), end="")


def timegm(t):
    return (date(t[0], t[1], t[2]).toordinal() - 719163) * 86400 + t[3] * 3600 + t[4] * 60 + t[5]


if __name__ == "__main__":
    import sys

    a = [int(x) for x in sys.argv[1:]] or [date.today().year]
    if len(a) > 1:
        prmonth(*a[:2])
    else:
        prcal(a[0])
