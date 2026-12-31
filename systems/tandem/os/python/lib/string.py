whitespace = " \t\n\r\v\f"
ascii_lowercase = "abcdefghijklmnopqrstuvwxyz"
ascii_uppercase = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
ascii_letters = ascii_lowercase + ascii_uppercase
digits = "0123456789"
hexdigits = "0123456789abcdefABCDEF"
octdigits = "01234567"
punctuation = """!"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"""
printable = digits + ascii_letters + punctuation + whitespace


def capwords(s, sep=None):
    return (sep or " ").join([w.capitalize() for w in s.split(sep)])


class Template:
    def __init__(self, t):
        self.template = t

    def _go(self, d, safe):
        t, out, i = self.template, "", 0
        while i < len(t):
            if t[i] != "$":
                out += t[i]
                i += 1
                continue
            j = i + 1
            if t[j : j + 1] == "$":
                out += "$"
                i += 2
                continue
            b = t[j : j + 1] == "{"
            j += b
            k = j
            while k < len(t) and (t[k].isalnum() or t[k] == "_"):
                k += 1
            n, e = t[j:k], k + b
            if n in d:
                out += str(d[n])
            elif safe or not n:
                out += t[i:e]
            else:
                raise KeyError(n)
            i = max(e, i + 1)
        return out

    def substitute(self, m={}, **k):
        d = dict(m)
        d.update(k)
        return self._go(d, False)

    def safe_substitute(self, m={}, **k):
        d = dict(m)
        d.update(k)
        return self._go(d, True)
