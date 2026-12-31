QUOTE_MINIMAL, QUOTE_ALL, QUOTE_NONNUMERIC, QUOTE_NONE = 0, 1, 2, 3


class Error(Exception):
    pass


def reader(lines, delimiter=",", quotechar='"', skipinitialspace=False, **k):
    row, f, q, was = [], "", False, False
    for l in lines:
        i, n = 0, len(l)
        while i < n:
            c = l[i]
            i += 1
            if q:
                if c == quotechar:
                    if l[i : i + 1] == quotechar:
                        f += c
                        i += 1
                    else:
                        q = False
                else:
                    f += c
            elif c == quotechar and not f:
                q = was = True
            elif c == delimiter:
                row.append(f)
                f, was = "", True
            elif c not in "\r\n" and not (skipinitialspace and c == " " and not f):
                f += c
        if not q:
            if f or was or row:
                row.append(f)
            yield row
            row, f, was = [], "", False


class writer:
    def __init__(self, f, delimiter=",", quotechar='"', quoting=0, lineterminator="\r\n", **k):
        self.f, self.d, self.q, self.a, self.e = f, delimiter, quotechar, quoting, lineterminator

    def _c(self, v):
        s = "" if v is None else str(v)
        if self.a == 1 or (self.a == 2 and not isinstance(v, (int, float))) or self.d in s or self.q in s or "\n" in s or "\r" in s:
            s = self.q + s.replace(self.q, self.q * 2) + self.q
        return s

    def writerow(self, row):
        return self.f.write(self.d.join([self._c(v) for v in row]) + self.e)

    def writerows(self, rows):
        for r in rows:
            self.writerow(r)


class DictReader:
    def __init__(self, f, fieldnames=None, **k):
        self._r, self.fieldnames = reader(f, **k), fieldnames
        if fieldnames is None:
            self.fieldnames = next(self._r, None)

    def __iter__(self):
        from collections import OrderedDict

        for r in self._r:
            if r:
                yield OrderedDict(zip(self.fieldnames, r + [None] * (len(self.fieldnames) - len(r))))


class DictWriter:
    def __init__(self, f, fieldnames, restval="", **k):
        self.fieldnames, self._v, self._w = fieldnames, restval, writer(f, **k)

    def writeheader(self):
        return self._w.writerow(self.fieldnames)

    def writerow(self, d):
        return self._w.writerow([d.get(k, self._v) for k in self.fieldnames])

    def writerows(self, rows):
        for r in rows:
            self.writerow(r)
