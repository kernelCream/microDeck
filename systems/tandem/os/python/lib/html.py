_E = {"amp": "&", "lt": "<", "gt": ">", "quot": '"', "apos": "'", "nbsp": "\xa0", "copy": "\xa9", "reg": "\xae", "mdash": "\u2014", "ndash": "\u2013", "hellip": "\u2026",
      "lsquo": "\u2018", "rsquo": "\u2019", "ldquo": "\u201c", "rdquo": "\u201d", "deg": "\xb0", "euro": "\u20ac", "eacute": "\xe9", "middot": "\xb7", "bull": "\u2022"}


def escape(s, quote=True):
    s = s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
    return s.replace('"', "&quot;").replace("'", "&#x27;") if quote else s


def unescape(s):
    p = s.split("&")
    out = [p[0]]
    for x in p[1:]:
        n, semi, rest = x.partition(";")
        c = None
        if semi:
            try:
                c = chr(int(n[2:], 16)) if n[:2] in ("#x", "#X") else chr(int(n[1:])) if n[:1] == "#" else _E.get(n)
            except ValueError:
                pass
        out.append("&" + x if c is None else c + rest)
    return "".join(out)
