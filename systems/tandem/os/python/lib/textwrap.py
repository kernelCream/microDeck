def wrap(text, width=70, initial_indent="", subsequent_indent="", break_long_words=True, **k):
    out, line, first = [], "", True
    ind = initial_indent
    for w in text.split():
        while True:
            room = max(1, width - len(ind))
            if not line:
                if len(w) > room and break_long_words:
                    out.append(ind + w[:room])
                    ind, w = subsequent_indent, w[room:]
                    continue
                line = w
            elif len(line) + 1 + len(w) <= room:
                line += " " + w
            else:
                out.append(ind + line)
                ind, line = subsequent_indent, ""
                continue
            break
    if line:
        out.append(ind + line)
    return out


def fill(text, width=70, **k):
    return "\n".join(wrap(text, width, **k))


def shorten(text, width, placeholder=" [...]", **k):
    t = " ".join(text.split())
    if len(t) <= width:
        return t
    r = ""
    for w in t.split():
        if len(r) + (1 if r else 0) + len(w) + len(placeholder) > width:
            break
        r += (" " if r else "") + w
    return r + placeholder if r else placeholder.strip()


def dedent(text):
    m = None
    v = text.split("\n")
    for l in v:
        if l.strip():
            i = l[: len(l) - len(l.lstrip(" \t"))]
            if m is None:
                m = i
            while not i.startswith(m):
                m = m[:-1]
    n = len(m or "")
    return "\n".join([l[n:] if l.strip() else "" for l in v])


def indent(text, prefix, predicate=None):
    return "".join([prefix + l if (predicate(l) if predicate else l.strip()) else l for l in text.splitlines(True)])


class TextWrapper:
    def __init__(self, width=70, **k):
        self.width, self.k = width, k

    def wrap(self, t):
        return wrap(t, self.width, **self.k)

    def fill(self, t):
        return fill(t, self.width, **self.k)
