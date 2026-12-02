#!/usr/bin/env python3
"""Builds Academy's SD-card pack from Wikibooks: every book, its chapters in order, the subjects they
belong to, the text, the formulas (drawn here) and the figures (fetched and shrunk here).

    tools/mkacademy.py [stage ...]        (no stage: all of them, each skipped when its cache is there)

Stages: struct, html, convert, formulas, figures, pack.  Input: data/academy/dump (see README), work files
in data/academy/cache, the pack in data/academy/pack/academy -> copy it to the card's /academy.

Text CC BY-SA (Wikibooks contributors); figures under their own free licences (Wikimedia Commons /
Wikibooks); each book's page in the app says where it came from.
"""
import os, sys, re, json, time, math, pickle, zlib, struct, tarfile, collections, multiprocessing as mp
from urllib.parse import quote
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import wbsql, wbhtml

ROOT = os.path.normpath(os.path.join(HERE, '..', '..', '..'))
DATA = os.path.join(ROOT, 'data', 'academy')
DUMP = os.path.join(DATA, 'dump')
CACHE = os.path.join(DATA, 'cache')
MAIN_CACHE = CACHE
OUT = os.path.join(DATA, 'pack', 'academy')
HTML_DUMP = os.path.join(DUMP, 'enwikibooks-NS0-20250320-ENTERPRISE-HTML.json.tar.gz')
ZIM = os.path.join(DATA, 'zim', 'wikibooks_en_all_maxi_2026-10.zim')   # Kiwix: every page rendered, the pictures in it
_ZIM = {}


def zim():
    """the ZIM, opened once per process"""
    pid = os.getpid()
    if _ZIM.get('pid') != pid:
        from libzim.reader import Archive
        _ZIM['pid'], _ZIM['a'] = pid, Archive(ZIM)
    return _ZIM['a']


def zim_path(key):
    ns, t = key
    return ('Wikijunior:' + t) if ns == 110 else t


def zim_bytes(path):
    try:
        e = zim().get_entry_by_path(path)
        if e.is_redirect:
            e = e.get_redirect_entry()
        return bytes(e.get_item().content)
    except Exception:
        return None


def zim_html(key):
    b = zim_bytes(zim_path(key))
    return b.decode('utf-8', 'replace') if b else None
UA = 'TinyDeckAcademy/0.1 (offline reader builder)'

STATUS = [('Featured_books', 5), ('Completed_books', 4), ('Books_nearing_completion', 3),
          ('Half-finished_books', 2), ('Partly_developed_books', 1), ('Freshly_started_books', 0)]
STATUS_NAME = ['Just started', 'Partly developed', 'Half finished', 'Nearly complete', 'Complete', 'Featured']
MIN_BOOK_BYTES = 4000
FIG_BASE, WORD_BASE = 1 << 24, 2 << 24     # the pictures' ids while converting: formulas, figures, words (packed later)
SKIP_PAGE = re.compile(r'/(print[_ ]?version|printable[_ ]?version|print|all[_ ]?chapters|print[_ ]?book|single[_ ]?page[_ ]?version|'
                       r'cover|pdf[_ ]?version|collection)$', re.I)
SKIP_SUBJECTS = {'Subject:Help', 'Subject:Wikibooks'}


def log(*a):
    print(time.strftime('%H:%M:%S'), *a, flush=True)


def cached(name, build):
    path = os.path.join(CACHE, name + '.pkl')
    if os.path.exists(path):
        with open(path, 'rb') as f:
            return pickle.load(f)
    v = build()
    with open(path + '.tmp', 'wb') as f:
        pickle.dump(v, f, protocol=pickle.HIGHEST_PROTOCOL)
    os.replace(path + '.tmp', path)
    return v


# ==================================================================== 1. structure
def build_struct():
    pages, cats = wbsql.load(DUMP)
    log('sql: %d pages' % len(pages))
    # subjects: categories "Subject:X", their parents, their books
    sub_children = collections.defaultdict(set)
    sub_books = collections.defaultdict(set)
    status = {}
    for pid, cs in cats.items():
        p = pages.get(pid)
        if not p:
            continue
        ns, t, red = p[0], p[1], p[2]
        for c in cs:
            if ns in (0, 110) and not red:
                for name, rank in STATUS:
                    if c == name:
                        status[(ns, t)] = max(status.get((ns, t), -1), rank)
            if not c.startswith('Subject:') or c.endswith(('/all_books', '/all_subjects')):
                continue
            if ns == 14 and t.startswith('Subject:') and '/' not in t:
                sub_children[c].add(t)
            elif ns in (0, 110) and not red and '/' not in t:
                sub_books[c].add((ns, t))
    # the books and their pages
    roots = set()
    for bs in sub_books.values():
        roots |= bs
    book_pages = collections.defaultdict(list)
    for pid, (ns, t, red, ln) in pages.items():
        if ns not in (0, 110) or red:
            continue
        root = (ns, t.split('/', 1)[0])
        if root in roots and not SKIP_PAGE.search(t):
            book_pages[root].append((t, ln))
    books = {}
    for r in roots:
        ps = book_pages.get(r, [])
        size = sum(l for _, l in ps)
        if size < MIN_BOOK_BYTES or not any(t == r[1] for t, _ in ps):
            continue
        books[r] = {'pages': sorted(t for t, _ in ps), 'bytes': size, 'status': status.get(r, -1)}
    # subjects tree from Subject:Books_by_subject, only what leads to books we keep
    def reach(c, seen):
        if c in seen:
            return set()
        seen.add(c)
        s = {b for b in sub_books[c] if b in books}
        for k in sub_children[c]:
            s |= reach(k, seen)
        return s
    subjects = {}
    def walk(c, parent, seen):
        if c in subjects or c in SKIP_SUBJECTS:
            return
        allb = reach(c, set())
        if not allb:
            return
        subjects[c] = {'parent': parent, 'children': [], 'books': sorted(b for b in sub_books[c] if b in books), 'total': len(allb)}
        for k in sorted(sub_children[c]):
            if k not in seen:
                walk(k, c, seen | {c})
                if k in subjects and subjects[k]['parent'] == c:
                    subjects[c]['children'].append(k)
    walk('Subject:Books_by_subject', None, set())
    log('struct: %d books, %d pages, %d subjects' % (len(books), sum(len(b['pages']) for b in books.values()), len(subjects)))
    return {'books': books, 'subjects': subjects}


# ==================================================================== 2. the pages' HTML
def page_key(ns, t):
    return (ns, t)


def build_html(S):
    """the pages the ZIM has (their HTML is read from it as needed)"""
    want = set()
    for (ns, root), b in S['books'].items():
        for t in b['pages']:
            want.add((ns, t))
    have = {}
    z = zim()
    for key in want:
        try:
            e = z.get_entry_by_path(zim_path(key))
            have[key] = True
        except KeyError:
            pass
    log('html: %d of %d pages are in the ZIM' % (len(have), len(want)))
    return have


def read_dump(want):
    store = {}
    t0 = time.time()
    with tarfile.open(HTML_DUMP, 'r:gz') as tar:
        for m in tar:
            f = tar.extractfile(m)
            if f is None:
                continue
            for line in f:
                try:
                    d = json.loads(line)
                except ValueError:
                    continue
                t = d.get('name', '').replace(' ', '_')
                if (0, t) in want:
                    store[(0, t)] = zlib.compress(d['article_body']['html'].encode('utf-8'), 6)
            log('  %s: %d pages so far (%.0f s)' % (m.name, len(store), time.time() - t0))
    return store


def fetch_path(key):
    import hashlib
    h = hashlib.sha1(('%d:%s' % key).encode()).hexdigest()
    return os.path.join(DATA, 'fetch', h[:2], h + '.z')


def fetch_missing(keys):
    """one at a time, as fast as Wikimedia allows (Retry-After honoured); each page kept as it comes"""
    import urllib.request, urllib.error
    todo = [k for k in keys if not os.path.exists(fetch_path(k))]
    log('  %d pages to fetch' % len(todo))
    delay = 0.3
    t0 = time.time()
    for n, key in enumerate(todo):
        ns, t = key
        full = ('Wikijunior:' + t) if ns == 110 else t
        url = 'https://en.wikibooks.org/w/rest.php/v1/page/%s/html' % quote(full, safe='')
        data = None
        for attempt in range(8):
            try:
                req = urllib.request.Request(url, headers={'User-Agent': UA})
                with urllib.request.urlopen(req, timeout=60) as r:
                    data = zlib.compress(r.read(), 6)
                break
            except urllib.error.HTTPError as e:
                if e.code == 404:
                    data = b''
                    break
                wait = float(e.headers.get('Retry-After') or 5) if e.code == 429 else 3 + attempt * 3
                if e.code == 429:
                    delay = min(5.0, delay * 1.5 + 0.2)
                time.sleep(wait + 0.5)
            except Exception:
                time.sleep(3 + attempt * 3)
        if data is None:
            continue   # tried again on the next run
        path = fetch_path(key)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path + '.tmp', 'wb') as f:
            f.write(data)
        os.replace(path + '.tmp', path)
        delay = max(0.3, delay * 0.97)
        time.sleep(delay)
        if (n + 1) % 200 == 0:
            log('  fetched %d / %d (%.0f s, %.2f s apart)' % (n + 1, len(todo), time.time() - t0, delay))


# ==================================================================== 3. converting
W = {}   # the workers' view (set before the pool forks)


def conv_page(key):
    html = zim_html(key) or ''
    forms, figs, words = [], [], []
    loc_f, loc_g, loc_w = {}, {}, {}
    base = 1 << 26     # local ids: base + k (patched to the real ids afterwards)

    def formula(tex, display):
        k = (tex, display)
        if k not in loc_f:
            loc_f[k] = len(forms)
            forms.append(k)
        return base + loc_f[k]

    def figure(src, w, h, kind, name):
        if not useful_figure(src, w, h, kind, name):
            return None
        if src not in loc_g:
            loc_g[src] = len(figs)
            figs.append((src, w, h, kind, name))
        return (base << 1) + loc_g[src]

    def word(text):
        if text not in loc_w:
            loc_w[text] = len(words)
            words.append(text)
        return (base * 3) + loc_w[text]

    hooks = {'page_id': W['page_id'], 'formula': formula, 'figure': figure, 'words': word}
    lines, st = wbhtml.convert(html, zim_path(key), hooks, zim=True)
    return key, lines, forms, figs, words


DECOR = re.compile(r'(^|\b)(metercat|star[ _](empty|full|half)|\d+%|stub|wikipedia[-_ ]logo|wiki(books|pedia)[-_ ]?logo|commons-logo|'
                   r'ambox|nuvola|crystal[ _]clear|gnome-|edit-|go-(next|previous|up|home)|arrow|tab[ _]spacer|tab \d|icon|'
                   r'toicon|folder|button|bullet|symbol (support|oppose)|yes check|x mark|green check|red x|question book|'
                   r'information|padlock|merge|split|printer|pdf)', re.I)


def useful_figure(src, w, h, kind, name):
    if not src or kind in ('audio', 'video', 'multimedia'):
        return False
    low = name.lower()
    if low.endswith(('.djvu', '.pdf', '.ogg', '.oga', '.ogv', '.webm', '.mp3', '.wav', '.mid', '.midi', '.tif', '.tiff')):
        return False
    if w and h and (w < 48 or h < 32):
        return False
    if DECOR.search(low) and (w < 200 or h < 120):
        return False
    if low.endswith(('.svg.png', '.svg.webp')):
        name = name[:-4]
    return W['fig_uses'].get(name, 0) < 40   # the same picture on many pages: a decoration


def build_convert(S, H):
    keys = sorted(H)
    page_ids = {}
    for i, k in enumerate(keys):
        page_ids[k[1]] = i      # (Wikijunior titles live in their own namespace, but links name them the same way)
    # how often each figure is used (decorations are everywhere)
    uses = collections.Counter()
    T = None
    try:
        import wbcache
        T = wbcache.texts(os.path.join(DUMP, 'enwikibooks-latest-pages-articles.xml.bz2'), os.path.join(MAIN_CACHE, 'texts.pkl'))
    except Exception:
        T = {}
    for k, s in T.items():
        for name in set(m.group(1).strip().replace('_', ' ') for m in re.finditer(r'\[\[\s*(?:File|Image)\s*:\s*([^|\]]+)', s, re.I)):
            uses[name] += 1
    del T
    W['page_id'] = lambda t: page_ids.get(t[len('Wikijunior:'):] if t.startswith('Wikijunior:') else t)
    W['fig_uses'] = uses
    formulas, figures, words = {}, {}, {}
    pages = {}
    t0 = time.time()
    base = 1 << 26

    def patch(lines, fmap, gmap, wmap):
        out = []
        for b in lines:
            def rep(m):
                i = wbhtml_dec(m.group(2))
                if i >= base * 3: j = WORD_BASE + wmap[i - base * 3]
                elif i >= base * 2: j = FIG_BASE + gmap[i - base * 2]
                elif i >= base: j = fmap[i - base]
                else: j = i
                return m.group(1) + wbhtml.enc_id(j)
            out.append(re.sub(rb'([\x06\x1a\x1b])([\x80-\xff]{4})', rep, b))
        return out

    with mp.Pool(max(1, mp.cpu_count() - 1)) as pool:
        for n, (key, lines, forms, figs, wds) in enumerate(pool.imap_unordered(conv_page, keys, chunksize=32)):
            fmap = [formulas.setdefault(f, len(formulas)) for f in forms]
            gmap = [figures.setdefault(g[0], (len(figures), g))[0] for g in figs]
            wmap = [words.setdefault(w, len(words)) for w in wds]
            pages[key] = patch(lines, fmap, gmap, wmap)
            if (n + 1) % 5000 == 0:
                log('  %d / %d pages (%.0f s): %d formulas, %d figures, %d words' % (n + 1, len(keys), time.time() - t0, len(formulas), len(figures), len(words)))
    log('convert: %d pages, %d formulas, %d figures, %d foreign words' % (len(pages), len(formulas), len(figures), len(words)))
    return {'pages': pages, 'keys': keys, 'formulas': formulas, 'figures': figures, 'words': words}


def wbhtml_dec(b):
    return (b[0] & 127) << 21 | (b[1] & 127) << 14 | (b[2] & 127) << 7 | (b[3] & 127)


# ==================================================================== 4. formulas -> ink masks
PX_PER_EX = 6.5        # MathJax's ex in pixels: formulas the size of the CYD's text (14 px, 90 %)
MAX_W = 300            # the text column on the CYD
MATHJAX = os.path.join(DATA, 'mathjax', 'node_modules')


def mask_blob(alpha, w, h):
    """8-bit coverage (bytes, w*h) -> an IMG_MASK picture"""
    rows = bytearray()
    for y in range(h):
        r = alpha[y * w:(y + 1) * w]
        for x in range(0, w, 2):
            a = r[x] >> 4
            b = (r[x + 1] >> 4) if x + 1 < w else 0
            rows.append(a << 4 | b)
    comp = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    z = comp.compress(bytes(rows)) + comp.flush()
    return struct.pack('<HHBB', w, h, 1, 0) + z


def svg_mask(svg):
    import cairosvg, io
    from PIL import Image
    m = re.search(r'width="([\d.]+)ex" height="([\d.]+)ex"', svg)
    va = re.search(r'vertical-align:\s*(-?[\d.]+)ex', svg)
    if not m:
        return None
    w_ex, h_ex = float(m.group(1)), float(m.group(2))
    depth_ex = -float(va.group(1)) if va else 0.0
    k = PX_PER_EX
    if w_ex * k > MAX_W:
        k = max(PX_PER_EX * 0.6, MAX_W / w_ex)
    w, h = max(1, int(w_ex * k + 0.5)), max(1, int(h_ex * k + 0.5))
    if w > 640 or h > 400:
        return None
    png = cairosvg.svg2png(bytestring=svg.encode(), output_width=w, output_height=h)
    im = Image.open(io.BytesIO(png)).convert('RGBA')
    alpha = im.getchannel('A').tobytes()
    return mask_blob(alpha, w, h), w, h, int(round(depth_ex * k))


def formula_worker(jobs):
    """[(id, tex, display)] -> [(id, (blob, w, h, depth) or None)]"""
    import subprocess
    env = dict(os.environ, NODE_PATH=MATHJAX)
    p = subprocess.Popen(['node', os.path.join(HERE, 'tex2svg.js')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env, text=True, bufsize=1)
    out = []
    for i, tex, display in jobs:
        job = {'id': i, 'display': display}
        job['mml' if tex.startswith('<math') else 'tex'] = tex
        p.stdin.write(json.dumps(job) + '\n')
        p.stdin.flush()
        r = json.loads(p.stdout.readline())
        res = None
        if 'svg' in r:
            try:
                res = svg_mask(r['svg'])
            except Exception:
                res = None
        out.append((i, res))
    p.stdin.close()
    p.wait()
    return out


def build_formulas(C):
    items = [(i, tex, disp) for (tex, disp), i in C['formulas'].items()]
    chunks = [items[k:k + 400] for k in range(0, len(items), 400)]
    res = {}
    t0 = time.time()
    bad = 0
    with mp.Pool(max(1, mp.cpu_count() - 1)) as pool:
        for n, part in enumerate(pool.imap_unordered(formula_worker, chunks)):
            for i, r in part:
                res[i] = r
                bad += r is None
            if n % 50 == 0:
                log('  formulas: %d / %d (%d failed, %.0f s)' % (len(res), len(items), bad, time.time() - t0))
    log('formulas: %d drawn, %d failed' % (len(res) - bad, bad))
    return res


# ==================================================================== 5. figures -> 256 colours
FIG_W, FIG_H = 300, 220      # the most a figure takes on the CYD
FIGS = os.path.join(DATA, 'figs')


def thumb_url(src, w):
    """the picture at the width the CYD wants (a standard thumbnail step), from the src Parsoid gave"""
    if src.startswith('//'):
        src = 'https:' + src
    src = src.split('?', 1)[0]
    src = src.replace('://thumb.wikimedia.org/', '://upload.wikimedia.org/')
    m = re.match(r'(https://upload\.wikimedia\.org/[^/]+/[^/]+)/thumb/(\w/\w\w/[^/]+)/(\d+)px-([^/]+)$', src)
    if not m:
        return src
    base, path, _, tail = m.groups()
    name = path.split('/')[-1]
    vector = name.lower().endswith(('.svg', '.svgz'))
    want = 330 if (w >= 330 or vector or not w) else 0
    if want:
        return '%s/thumb/%s/%dpx-%s' % (base, path, want, tail)
    return '%s/%s' % (base, path)     # smaller than a thumbnail: the file itself


def fig_path(src):
    import hashlib
    h = hashlib.sha1(src.encode()).hexdigest()
    return os.path.join(FIGS, h[:2], h + '.img')


def fetch_fig(job):
    import urllib.request
    src, w = job
    path = fig_path(src)
    if os.path.exists(path):
        return src, True
    os.makedirs(os.path.dirname(path), exist_ok=True)
    url = thumb_url(src, w)
    for attempt in range(5):
        try:
            req = urllib.request.Request(url, headers={'User-Agent': UA})
            with urllib.request.urlopen(req, timeout=60) as r:
                data = r.read()
            with open(path + '.tmp', 'wb') as f:
                f.write(data)
            os.replace(path + '.tmp', path)
            return src, True
        except Exception as e:
            code = getattr(e, 'code', 0)
            if code in (404, 400, 403, 410):
                open(path, 'wb').close()   # none: an empty file, not tried again
                return src, False
            if code == 429:
                time.sleep(float(getattr(e, 'headers', {}).get('Retry-After') or 10) + 1)
            else:
                time.sleep(2 + attempt * 3)
    return src, False


def fig_blob(data):
    """a picture's bytes -> an IMG_PAL picture (or None)"""
    import io
    from PIL import Image
    if not data:
        return None
    try:
        im = Image.open(io.BytesIO(data))
        im.load()
    except Exception:
        return None
    if getattr(im, 'n_frames', 1) > 1:
        im.seek(0)
    im = im.convert('RGBA')
    bg = Image.new('RGBA', im.size, (255, 255, 255, 255))
    bg.alpha_composite(im)
    im = bg.convert('RGB')
    w, h = im.size
    k = min(FIG_W / w, FIG_H / h, 1.0)
    if k < 1:
        im = im.resize((max(1, int(w * k + 0.5)), max(1, int(h * k + 0.5))), Image.LANCZOS)
    w, h = im.size
    if w < 16 or h < 12:
        return None
    colours = im.getcolors(256)
    if colours is not None:       # a drawing: its own colours, exactly
        q = im.quantize(colors=max(2, len(colours)), method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    else:                          # a photograph: 256 colours, dithered
        q = im.quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    pal = q.getpalette()[:3 * 256]
    n = max(q.tobytes()) + 1
    pal565 = b''.join(struct.pack('<H', ((pal[3 * i] >> 3) << 11) | ((pal[3 * i + 1] >> 2) << 5) | (pal[3 * i + 2] >> 3)) for i in range(n))
    comp = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    z = comp.compress(q.tobytes()) + comp.flush()
    return struct.pack('<HHBB', w, h, 0, n - 1) + pal565 + z, w, h


def conv_fig(job):
    gid, src = job
    try:
        return gid, fig_blob(zim_bytes(src))
    except Exception:
        return gid, None


def build_figures(C):
    figs = C['figures']                   # ZIM path -> (id, (path, w, h, kind, name))
    res = {}
    t0 = time.time()
    with mp.Pool(max(1, mp.cpu_count() - 1)) as pool:
        for n, (gid, r) in enumerate(pool.imap_unordered(conv_fig, [(v[0], src) for src, v in figs.items()], chunksize=16)):
            res[gid] = r
            if (n + 1) % 5000 == 0:
                log('  figures: %d / %d (%.0f s)' % (n + 1, len(figs), time.time() - t0))
    log('figures: %d usable of %d' % (sum(1 for r in res.values() if r), len(res)))
    return res


# ==================================================================== 6. words in other scripts -> ink masks
WORD_PX = 15
_FONTS = {}


def font_for(text):
    """the Noto (or other) font that has these letters"""
    import subprocess
    from PIL import ImageFont
    o = max(text, key=lambda c: ord(c) > 0x2000)
    o = ord(o) if not isinstance(o, int) else o
    if 0x3040 <= o <= 0x30FF or 0x3400 <= o <= 0x9FFF or 0xF900 <= o <= 0xFAFF or 0xFF00 <= o <= 0xFFEF: fam = 'Noto Sans CJK JP'
    elif 0xAC00 <= o <= 0xD7AF or 0x1100 <= o <= 0x11FF or 0x3100 <= o <= 0x31FF: fam = 'Noto Sans CJK KR'
    elif 0x0900 <= o <= 0x097F: fam = 'Noto Sans Devanagari'
    elif 0x0980 <= o <= 0x09FF: fam = 'Noto Sans Bengali'
    elif 0x0B80 <= o <= 0x0BFF: fam = 'Noto Sans Tamil'
    elif 0x0600 <= o <= 0x06FF: fam = 'Noto Sans Arabic'
    elif 0x0590 <= o <= 0x05FF: fam = 'Noto Sans Hebrew'
    elif 0x0E00 <= o <= 0x0E7F: fam = 'Noto Sans Thai'
    elif 0x10A0 <= o <= 0x10FF: fam = 'Noto Sans Georgian'
    elif 0x0530 <= o <= 0x058F: fam = 'Noto Sans Armenian'
    elif 0x1200 <= o <= 0x139F: fam = 'Noto Sans Ethiopic'
    else: fam = 'DejaVu Sans'
    if fam not in _FONTS:
        path = subprocess.run(['fc-match', '-f', '%{file}', fam], capture_output=True, text=True).stdout.strip()
        try:
            _FONTS[fam] = ImageFont.truetype(path, WORD_PX, layout_engine=ImageFont.Layout.RAQM)
        except Exception:
            _FONTS[fam] = None
    return _FONTS[fam]


def word_job(job):
    from PIL import Image, ImageDraw
    i, text = job
    try:
        f = font_for(text)
        if f is None:
            return i, None
        x0, y0, x1, y1 = f.getbbox(text, anchor='ls')
        w, h = x1 - x0 + 2, y1 - y0 + 2
        if w <= 0 or h <= 0 or w > 600:
            return i, None
        im = Image.new('L', (w, h), 0)
        ImageDraw.Draw(im).text((1 - x0, 1 - y0), text, font=f, fill=255, anchor='ls')
        return i, (mask_blob(im.tobytes(), w, h), w, h, max(0, y1 + 1))
    except Exception:
        return i, None


def build_words(C):
    items = [(i, t) for t, i in C['words'].items()]
    with mp.Pool(max(1, mp.cpu_count() - 1)) as pool:
        res = dict(pool.imap_unordered(word_job, items, chunksize=64))
    log('words: %d drawn of %d' % (sum(1 for r in res.values() if r), len(res)))
    return res


# ==================================================================== 7. the pack
def nice(t):
    return t.replace('_', ' ').strip()


def plain(b):
    """a converted line (bytes) -> its text"""
    b = re.sub(rb'[\x04\x06\x1a\x1b][\x80-\xff]{4}', b'', b)
    b = re.sub(rb'[\x00-\x1f]', b'', b)
    return b.decode('cp1252', 'replace')


def toc_of(book, pages):
    """the chapters in the order the book's front page (or its contents page) lists them: [(title, link text, depth)]"""
    import lxml.html, posixpath
    from urllib.parse import unquote
    ns, root = book
    have = set(pages)

    def links(key):
        html = zim_html(key)
        if not html:
            return []
        try:
            doc = lxml.html.fromstring(html)
        except Exception:
            return []
        found = doc.xpath('//div[contains(concat(" ", normalize-space(@class), " "), " mw-parser-output ")]')
        doc = found[0] if found else doc
        base = posixpath.dirname(zim_path(key))
        out = []
        for a in doc.iter('a'):
            href = a.get('href') or ''
            if not href or re.match(r'(https?:|//|#|mailto:)', href):
                continue
            t = posixpath.normpath(posixpath.join(base, unquote(href.split('#', 1)[0]))).replace(' ', '_')
            if t.startswith('Wikijunior:'):
                t = t[len('Wikijunior:'):]
            if t in have and t != root:
                depth = sum(1 for x in a.iterancestors() if x.tag in ('li', 'dd'))
                out.append((t, re.sub(r'\s+', ' ', a.text_content()).strip(), depth))
        return out
    first = links(book)
    # a front page that just points at a contents page: that page's list
    if len(first) < 4:
        for t, _, _ in first:
            if re.search(r'(contents|table_of_contents|toc|chapters|index)$', t, re.I):
                more = links((ns, t))
                if len(more) > len(first):
                    first = first + more
                break
    # each chapter once, in the order first listed, named by the most telling text that points at it
    texts = collections.defaultdict(list)
    depth = {}
    order = []
    for t, label, d in first:
        if t not in texts:
            order.append(t)
            depth[t] = d
        texts[t].append(label)
    base = min(depth.values()) if depth else 0
    out = []
    for t in order:
        good = [x for x in texts[t] if len(re.findall(r'[A-Za-z]', x)) >= 3 and x.lower() not in GENERIC and len(x) <= 90]
        out.append((t, max(good, key=len) if good else '', min(3, depth[t] - base)))
    return out


GENERIC = {'here', 'this', 'next', 'previous', 'back', 'contents', 'edit', 'more', 'link', 'top', 'home', 'index',
           'contribute', 'click here', 'this page', 'next page', 'previous page', 'read more', 'start', 'main page'}
META_PAGE = re.compile(r'/(contribut\w*|authors?|about[_ ]the[_ ]book|license|licensing|gnu[_ ]free[_ ]documentation[_ ]license|'
                       r'gfdl|how[_ ]to[_ ]contribute|wikibooks[_ ]?policy|cover|print[_ ]?version)$', re.I)


def build_pack(S, C, F, G, Wd, out_dir):
    import shutil
    from unidecode import unidecode
    os.makedirs(out_dir, exist_ok=True)
    keys = C['keys']
    pages = C['pages']
    key_index = {k: i for i, k in enumerate(keys)}
    # ---- the pictures that made it, numbered 0..
    def as_text(src):
        if not src.startswith('<math'):
            return src
        try:
            import lxml.html
            return re.sub(r'\s+', ' ', lxml.html.fromstring(src).text_content()).strip()
        except Exception:
            return '?'
    tex_of = {i: as_text(tex) for (tex, disp), i in C['formulas'].items()}
    disp_of = {i: disp for (tex, disp), i in C['formulas'].items()}
    word_of = {i: t for t, i in C['words'].items()}
    remap = {}
    pics = []          # (blob, w, h, depth, kind)
    for i in sorted(F):
        r = F[i]
        if r:
            remap[i] = len(pics); pics.append((r[0], r[1], r[2], r[3], 1))
    for i in sorted(G):
        r = G[i]
        if r:
            remap[FIG_BASE + i] = len(pics); pics.append((r[0], r[1], r[2], 0, 0))
    for i in sorted(Wd):
        r = Wd[i]
        if r:
            remap[WORD_BASE + i] = len(pics); pics.append((r[0], r[1], r[2], r[3], 1))
    log('pack: %d pictures' % len(pics))

    def fix(line):
        """ids -> the packed ones; what has no picture -> words"""
        if line[:1] == b'\x1a':
            i = wbhtml_dec(line[1:5])
            if i in remap:
                return b'\x1a' + wbhtml.enc_id(remap[i]) + line[5:]
            return None
        if line[:1] == b'\x1b':
            i = wbhtml_dec(line[1:5])
            if i in remap:
                return b'\x1b' + wbhtml.enc_id(remap[i])
            return b'\x1c' + wbhtml.tocp(tex_of.get(i, ''))[:200]

        def rep(m):
            i = wbhtml_dec(m.group(1))
            if i in remap:
                return b'\x06' + wbhtml.enc_id(remap[i])
            if i >= WORD_BASE:
                return wbhtml.tocp(unidecode(word_of.get(i - WORD_BASE, '')))
            return b'\x0e' + wbhtml.tocp(tex_of.get(i, '?')) + b'\x0e'
        return re.sub(rb'\x06([\x80-\xff]{4})', rep, line)

    # ---- books in order of title; chapters from their front pages
    books = sorted(S['books'], key=lambda b: nice(b[1]).lower())
    book_id = {b: i for i, b in enumerate(books)}
    page_book = [0xFFFF] * len(keys)
    page_ch = [0xFFFF] * len(keys)
    page_title = {}
    brecs = []
    for bi, b in enumerate(books):
        info = S['books'][b]
        bp = [t for t in info['pages'] if (b[0], t) in key_index]
        order = [(t, l, d) for t, l, d in toc_of(b, bp) if not META_PAGE.search(t)]
        listed = [t for t, _, _ in order]
        rest = sorted(t for t in bp if t != b[1] and t not in set(listed) and not META_PAGE.search(t))
        chapters = []
        if (b[0], b[1]) in key_index:
            chapters.append((b[1], 'Overview', 0))
        for t, label, d in order:
            chapters.append((t, label or nice(t.split('/')[-1]), d))
        for t in rest:
            chapters.append((t, nice(t.split('/')[-1]), 0))
        recs = []
        for ci, (t, label, dlev) in enumerate(chapters):
            k = key_index[(b[0], t)]
            page_book[k] = bi
            page_ch[k] = ci
            label = re.sub(r'\s+', ' ', label)[:120] or nice(t)
            page_title[k] = label
            recs.append((k, dlev, label))
        # the description: the front page's first real paragraph
        desc = ''
        for line in pages.get((b[0], b[1]), []):
            if line[:1] and line[0] >= 0x20:
                d = plain(line).strip()
                if len(d) > 40:
                    desc = d if len(d) <= 320 else d[:317].rsplit(' ', 1)[0] + '...'
                    break
        brecs.append((b, info, recs, desc))
    # ---- subjects: 0 the top, then the rest breadth first
    subj = S['subjects']
    top = 'Subject:Books_by_subject'
    sorder, qd = [], [top]
    while qd:
        c = qd.pop(0)
        if c in sorder:
            continue
        sorder.append(c)
        kids = subj[c]['children']
        kids = sorted(kids, key=lambda k: -subj[k]['total']) if c == top else sorted(kids, key=lambda k: nice(k[8:]).lower())
        qd.extend(kids)
    sid = {c: i for i, c in enumerate(sorder)}
    book_subjects = collections.defaultdict(list)
    for c in sorder:
        for b in subj[c]['books']:
            if b in book_id:
                book_subjects[book_id[b]].append(sid[c])
    # ---- write
    def u8s(t, n=255):
        b = wbhtml.tocp(t)[:n]
        return bytes([len(b)]) + b
    sb, si = bytearray(), bytearray()
    for c in sorder:
        si += struct.pack('<I', len(sb))
        d = subj[c]
        name = 'All subjects' if c == top else nice(c[8:])
        kids = [k for k in (sorted(d['children'], key=lambda k: -subj[k]['total']) if c == top else sorted(d['children'], key=lambda k: nice(k[8:]).lower())) if k in sid]
        bl = sorted((book_id[b] for b in d['books'] if b in book_id), key=lambda i: (-(S['books'][books[i]]['status']), nice(books[i][1]).lower()))
        sb += struct.pack('<HH', 0xFFFF if d['parent'] is None or d['parent'] not in sid else sid[d['parent']], min(65535, d['total'])) + u8s(name)
        sb += struct.pack('<H', len(kids)) + b''.join(struct.pack('<H', sid[k]) for k in kids)
        sb += struct.pack('<H', len(bl)) + b''.join(struct.pack('<H', i) for i in bl)
    open(os.path.join(out_dir, 'subjects.bin'), 'wb').write(sb)
    open(os.path.join(out_dir, 'subjects.idx'), 'wb').write(si)
    bb, bidx = bytearray(), bytearray()
    for bi, (b, info, recs, desc) in enumerate(brecs):
        bidx += struct.pack('<I', len(bb))
        st = info['status'] if info['status'] >= 0 else 255
        root = recs[0][0] if recs else 0
        tb = wbhtml.tocp(nice(b[1]))[:255]
        db = wbhtml.tocp(desc)[:1000]
        sj = book_subjects.get(bi, [])[:20]
        bb += struct.pack('<BBIIHB', st, 1 if b[0] == 110 else 0, root, info['bytes'], len(recs), len(tb)) + tb
        bb += struct.pack('<H', len(db)) + db + bytes([len(sj)]) + b''.join(struct.pack('<H', x) for x in sj)
        for k, level, label in recs:
            bb += struct.pack('<IB', k, level) + u8s(label, 120)
    open(os.path.join(out_dir, 'books.bin'), 'wb').write(bb)
    open(os.path.join(out_dir, 'books.idx'), 'wb').write(bidx)
    # pages
    pidx = bytearray(20 * len(keys))
    total_raw = 0
    with open(os.path.join(out_dir, 'pages.bin'), 'wb') as f:
        for k, key in enumerate(keys):
            lines = [x for x in (fix(l) for l in pages.get(key, [])) if x is not None]
            title = wbhtml.tocp(page_title.get(k, nice(key[1].split('/')[-1])))
            raw = b'\n'.join([title] + lines)
            comp = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
            z = comp.compress(raw) + comp.flush()
            struct.pack_into('<QIIHH', pidx, k * 20, f.tell(), len(z), len(raw), page_book[k], page_ch[k])
            f.write(z)
            total_raw += len(raw)
    open(os.path.join(out_dir, 'pages.idx'), 'wb').write(pidx)
    # pictures, at most 1 GB a file
    iidx = bytearray()
    fi, f = 0, open(os.path.join(out_dir, 'images0.bin'), 'wb')
    for blob, w, h, depth, kind in pics:
        if f.tell() + len(blob) > 1 << 30:
            f.close(); fi += 1
            f = open(os.path.join(out_dir, 'images%d.bin' % fi), 'wb')
        iidx += struct.pack('<BBHHhII', fi, kind, w, h, depth, f.tell(), len(blob))
        f.write(blob)
    f.close()
    open(os.path.join(out_dir, 'images.idx'), 'wb').write(iidx)
    # search: book titles (flag 8) and chapter titles, every word start
    def skey(t):
        t = unidecode(t).lower()
        return re.sub(r'[^a-z0-9]+', ' ', t).strip()
    entries = []
    for bi, (b, info, recs, desc) in enumerate(brecs):
        score = min(255, 40 * max(0, info['status']) + int(math.log2(1 + info['bytes'] / 1000) * 8))
        for text, ident, flag, sc in [(nice(b[1]), bi, 8, score)] + [(label, k, 0, score // 3) for k, _, label in recs[1:]]:
            key = skey(text)
            if not key:
                continue
            words = key.split(' ')
            for wi in range(min(8, len(words))):
                kk = ' '.join(words[wi:])[:48]
                entries.append((kk, -sc, flag | (1 if wi == 0 else 0) | (4 if wi == 0 else 0), ident))
    entries.sort()
    sbin, sidx = bytearray(), bytearray()
    for n, (k, nsc, flags, ident) in enumerate(entries):
        kb = k.encode('ascii')
        if n % 64 == 0:
            sidx += struct.pack('<Q', len(sbin)) + bytes([min(31, len(kb))]) + kb[:31].ljust(31, b'\0')
        sbin += bytes([len(kb)]) + kb + bytes([-nsc, flags]) + struct.pack('<I', ident)
    open(os.path.join(out_dir, 'search.bin'), 'wb').write(sbin)
    open(os.path.join(out_dir, 'search.idx'), 'wb').write(sidx)
    with open(os.path.join(out_dir, 'info.txt'), 'w') as f:
        f.write('name=Wikibooks\nbooks=%d\npages=%d\nsubjects=%d\nimages=%d\nbuilt=%s\nlicense=CC BY-SA 4.0 (text); figures under their own free licences\n'
                % (len(brecs), len(keys), len(sorder), len(pics), time.strftime('%Y-%m-%d')))
    size = sum(os.path.getsize(os.path.join(out_dir, x)) for x in os.listdir(out_dir))
    log('pack: %d books, %d pages (%d MB text), %d subjects, %d pictures, %d search keys -> %s (%d MB)' % (
        len(brecs), len(keys), total_raw >> 20, len(sorder), len(pics), len(entries), out_dir, size >> 20))


# ==================================================================== main
SAMPLE = '--sample' in sys.argv
SAMPLE_BOOKS = ['Calculus', 'Human_Physiology', 'Python_Programming', 'Spanish', 'Japanese', 'Cookbook', 'Linear_Algebra',
                'Organic_Chemistry', 'Chess', 'First_Aid', 'Survival_Skills', 'Basic_Physics_of_Nuclear_Medicine', 'Wilderness_First_Aid', 'Solar_System', 'Human_Anatomy', 'Botany']
def main():
    global CACHE
    stages = [a for a in sys.argv[1:] if not a.startswith('--')] or ['struct', 'html', 'convert', 'formulas', 'figures', 'words', 'pack']
    os.makedirs(CACHE, exist_ok=True)
    S = cached('struct', build_struct)
    if stages == ['struct']:
        return
    out_dir = OUT
    if SAMPLE:
        CACHE = os.path.join(CACHE, 'sample')
        os.makedirs(CACHE, exist_ok=True)
        keep = {b: v for b, v in S['books'].items() if b[1] in SAMPLE_BOOKS}
        subj = {c: dict(d, books=[b for b in d['books'] if b in keep]) for c, d in S['subjects'].items()}
        S = {'books': keep, 'subjects': subj}
        out_dir = os.path.join(DATA, 'pack-sample', 'academy')
    H = cached('html', lambda: build_html(S))
    if stages == ['html']:
        return
    # only what the ZIM has
    S = {'books': {b: dict(v, pages=[t for t in v['pages'] if (b[0], t) in H]) for b, v in S['books'].items()}, 'subjects': S['subjects']}
    C = cached('convert', lambda: build_convert(S, H))
    if stages == ['convert']:
        return
    F = cached('formulas', lambda: build_formulas(C))
    G = {} if '--no-figs' in sys.argv else cached('figures', lambda: build_figures(C))
    Wd = cached('words', lambda: build_words(C))
    if 'pack' in stages:
        build_pack(S, C, F, G, Wd, out_dir)


if __name__ == '__main__':
    main()
