#!/usr/bin/env python3
"""The infobox rows an article had no room for (mkwiki.py keeps 24), for Ask: a country's population,
currency and area come after its leaders.

    python3 tools/mkfacts.py DUMP.xml.bz2 WIKIDIR       (writes WIKIDIR/ask/facts.bin and facts.idx)

facts.idx: per article that has them, sorted: u32 article, u32 offset in facts.bin, u32 length
facts.bin: the article's whole infobox, lines of key \\t value (Windows-1252, links as in articles.bin)"""
import sys, os, re, struct, zlib, time, multiprocessing as mp
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mkwiki
from mkwiki import pages, norm_title, to_cp, Conv, G

mkwiki.ROW_CAP = 120

def capped(wikidir):
    """the articles whose infobox reached the cap"""
    idx = open(os.path.join(wikidir, 'articles.idx'), 'rb').read()
    out = set()
    with open(os.path.join(wikidir, 'articles.bin'), 'rb') as f:
        for i in range(len(idx) // 16):
            off, cl, l = struct.unpack_from('<QII', idx, i * 16)
            f.seek(off)
            raw = zlib.decompress(f.read(cl), -15)
            if raw.count(b'\n\x13') >= 24: out.add(i)
    return out

def rows_of(args):
    aid, title, text = args
    c = Conv(title)
    try: c.convert(text)
    except RecursionError: return aid, b''
    if not c.infobox: return aid, b''
    lines = []
    for k, v in c.infobox[1]:
        l = k + '\t' + v
        parts = re.split(r'(\x04[-]{4})', l)
        lines.append(b''.join(bytes([4] + [ord(ch) - 0xE000 for ch in p[1:]]) if p.startswith('\x04') else to_cp(p) for p in parts))
    return aid, b'\n'.join(lines)

def main():
    src, wikidir = sys.argv[1], sys.argv[2]
    t0 = time.time()
    want = capped(wikidir)
    print('%d articles with a full infobox (%.0f s)' % (len(want), time.time() - t0))
    # the same ids as mkwiki.py: every article title, sorted
    articles, redirects = set(), {}
    for title, ns, red, text in pages(src):
        if ns != 0: continue
        if red: redirects[norm_title(title)] = norm_title(red); continue
        if re.match(r'\s*#redirect', text, re.I): continue
        articles.add(norm_title(title))
    titles = sorted(articles)
    ids = {t: i for i, t in enumerate(titles)}
    mi = open(os.path.join(wikidir, 'meta.idx'), 'rb').read()
    assert len(titles) == len(mi) // 4, 'not the dump these files were made from'
    def resolve(t):
        for _ in range(4):
            if t in ids: return ids[t]
            if t in redirects: t = redirects[t]
            else: return None
        return None
    G['resolve'] = resolve
    G['cat_id'] = {}
    print('pass 1: %d articles (%.0f s)' % (len(titles), time.time() - t0))
    def jobs():
        for title, ns, red, text in pages(src):
            if ns != 0 or red: continue
            t = norm_title(title)
            i = ids.get(t)
            if i in want: yield i, t, text
    got = {}
    with mp.Pool(max(1, mp.cpu_count() - 1)) as pool:
        for aid, b in pool.imap_unordered(rows_of, jobs(), chunksize=16):
            if b: got[aid] = b
    os.makedirs(os.path.join(wikidir, 'ask'), exist_ok=True)
    fb, fi = bytearray(), bytearray()
    for aid in sorted(got):
        fi += struct.pack('<III', aid, len(fb), len(got[aid]))
        fb += got[aid]
    open(os.path.join(wikidir, 'ask', 'facts.bin'), 'wb').write(fb)
    open(os.path.join(wikidir, 'ask', 'facts.idx'), 'wb').write(fi)
    print('%d articles, %d KB (%.0f s)' % (len(got), len(fb) >> 10, time.time() - t0))

if __name__ == '__main__':
    main()
