def pformat(o, indent=1, width=80, depth=None, sort_dicts=True, **k):
    return _f(o, 0, width, sort_dicts)


def _f(o, at, w, srt):
    r = repr(o)
    t = type(o)
    if len(r) + at <= w and not (srt and isinstance(o, dict)):
        return r
    pad = ",\n" + " " * (at + 1)
    if isinstance(o, dict) and o:
        ks = list(o.keys())
        if srt:
            try:
                ks.sort()
            except TypeError:
                pass
        one = "{" + ", ".join([repr(x) + ": " + _f(o[x], 0, 1 << 20, srt) for x in ks]) + "}"
        if len(one) + at <= w:
            return one
        return "{" + pad.join([repr(x) + ": " + _f(o[x], at + len(repr(x)) + 3, w, srt) for x in ks]) + "}"
    if t is list and o:
        return "[" + pad.join([_f(x, at + 1, w, srt) for x in o]) + "]"
    if t is tuple and len(o) > 1:
        return "(" + pad.join([_f(x, at + 1, w, srt) for x in o]) + ")"
    return r


def pprint(o, stream=None, indent=1, width=80, **k):
    s = pformat(o, indent, width, **k)
    stream.write(s + "\n") if stream else print(s)


pp = pprint
