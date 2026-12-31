def _one(p, i, c):   # does c fit what's at p[i]? (yes or no, where the next begins)
    if p[i] == "?":
        return True, i + 1
    if p[i] == "[":
        j = i + 1
        no = p[j : j + 1] in ("!", "^")
        j += no
        k = p.find("]", j + 1)
        if k > 0:
            hit = False
            while j < k:
                if j + 2 < k and p[j + 1] == "-":
                    hit = hit or p[j] <= c <= p[j + 2]
                    j += 3
                else:
                    hit = hit or p[j] == c
                    j += 1
            return hit != no, k + 1
    return p[i] == c, i + 1


def fnmatchcase(s, p):
    i = k = 0
    star, back = -1, 0
    while k < len(s):
        if i < len(p) and p[i] == "*":
            star, back = i, k
            i += 1
            continue
        if i < len(p):
            ok, n = _one(p, i, s[k])
            if ok:
                i = n
                k += 1
                continue
        if star < 0:
            return False
        back += 1
        i, k = star + 1, back
    return not p[i:].strip("*")


fnmatch = fnmatchcase


def filter(names, p):
    return [n for n in names if fnmatchcase(n, p)]
