"""Reading Wikimedia's SQL table dumps (page, linktarget, categorylinks) without a database."""
import gzip, re

def _tuples(s, i):
    """the (...) rows in s from i on"""
    n = len(s)
    while i < n:
        if s[i] != '(':
            i += 1
            continue
        i += 1
        row = []
        while True:
            c = s[i]
            if c == "'":
                j = i + 1
                buf = []
                while True:
                    c2 = s[j]
                    if c2 == '\\':
                        nx = s[j + 1]
                        buf.append({'n': '\n', 't': '\t', 'r': '\r', '0': '\0'}.get(nx, nx))
                        j += 2
                    elif c2 == "'":
                        break
                    else:
                        k = j
                        while s[k] not in "\\'": k += 1
                        buf.append(s[j:k])
                        j = k
                row.append(''.join(buf))
                i = j + 1
            elif c == 'N' and s.startswith('NULL', i):
                row.append(None)
                i += 4
            else:
                j = i
                while s[j] not in ',)': j += 1
                t = s[i:j]
                try: row.append(int(t))
                except ValueError:
                    try: row.append(float(t))
                    except ValueError: row.append(t)
                i = j
            if s[i] == ',':
                i += 1
                continue
            i += 1   # ')'
            break
        yield row


def rows(path):
    """Every row of every INSERT in a .sql.gz (one row per line, or many on the INSERT line)."""
    inside = False
    with gzip.open(path, 'rb') as f:
        for line in f:
            if line.startswith(b'INSERT INTO'):
                inside = True
                s = line.decode('utf-8', 'replace')
                yield from _tuples(s, s.index('VALUES') + 6)
                continue
            if inside and line.startswith(b'('):
                yield from _tuples(line.decode('utf-8', 'replace'), 0)
            elif inside and not line.strip():
                continue
            else:
                inside = inside and line.startswith(b'(')


def load(dumpdir, wiki='enwikibooks'):
    """-> pages {id: (ns, title, is_redirect, len)}, cats {page id: [category title, ...]}"""
    pages = {}
    for r in rows('%s/%s-latest-page.sql.gz' % (dumpdir, wiki)):
        pages[r[0]] = (r[1], r[2], bool(r[3]), r[9])
    targets = {}
    for r in rows('%s/%s-latest-linktarget.sql.gz' % (dumpdir, wiki)):
        if r[1] == 14:
            targets[r[0]] = r[2]
    cats = {}
    for r in rows('%s/%s-latest-categorylinks.sql.gz' % (dumpdir, wiki)):
        t = targets.get(r[6])
        if t is not None:
            cats.setdefault(r[0], []).append(t)
    return pages, cats
