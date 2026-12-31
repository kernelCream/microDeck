def quote(s):
    if not s:
        return "''"
    for c in s:
        if not (c.isalpha() or c.isdigit() or c in "@%+=:,./-_"):
            return "'" + s.replace("'", "'\"'\"'") + "'"
    return s


def join(v):
    return " ".join([quote(s) for s in v])


def split(s, comments=False, posix=True):
    out, w, q, i = [], None, "", 0
    while i < len(s):
        c = s[i]
        i += 1
        if q:
            if c == q:
                q = ""
            elif c == "\\" and q == '"' and i < len(s) and s[i] in '"\\':
                w += s[i]
                i += 1
            else:
                w += c
        elif c in "'\"":
            q, w = c, w or ""
        elif c == "\\" and i < len(s):
            w = (w or "") + s[i]
            i += 1
        elif c.isspace():
            if w is not None:
                out.append(w)
                w = None
        elif c == "#" and comments and w is None:
            while i < len(s) and s[i] != "\n":
                i += 1
        else:
            w = (w or "") + c
    if q:
        raise ValueError("No closing quotation")
    if w is not None:
        out.append(w)
    return out
