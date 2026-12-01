#!/usr/bin/env python3
"""Turns a Wikipedia dump (pages-articles.xml.bz2) into TinyDeck Wiki's files for the SD card.

    python3 tools/mkwiki.py DUMP.xml.bz2 OUTDIR [--limit N]

OUTDIR gets (all little-endian):
  info.txt                 name, date, counts
  articles.bin             every article, raw deflate, one after the other
  articles.idx             per article id: u64 offset, u32 compressed size, u32 size
  meta.bin / meta.idx      per article id: title \\0 short description (meta.idx: u32 offsets)
  search.bin / search.idx  sorted keys for finding titles by any word (search.idx: one in 64)
  cats.bin / cats.idx      the categories (id 0: the top topics), with their subcategories and articles

An article, unpacked, is Windows-1252 text in lines:
  line 1 the title, line 2 the short description, then
  \\x10 L text   heading (L = '2'..'5')      \\x11 D text   bullet item (D = depth '1'..)
  \\x12 D text   numbered item               \\x18 text     indented
  \\x15 name     an infobox starts           \\x13 key \\t value   an infobox row
  \\x17          a table starts              \\x14 / \\x16 cells \\t ...   a table row / header row
  \\x19 ids      the article's categories (4 bytes each)
  other lines    paragraphs
Inline: \\x02 bold on/off, \\x03 italic on/off, \\x04 + 4 bytes article id ... \\x05: a link.
An id is 4 bytes of 7 bits, each with the top bit set (never a line end)."""
import bz2, sys, os, re, zlib, struct, math, time, unicodedata, multiprocessing as mp
import xml.etree.ElementTree as ET
from collections import Counter, defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from unidecode import unidecode

NS = '{http://www.mediawiki.org/xml/export-0.11/}'
SKIP_SECTIONS = {'references', 'notes', 'other websites', 'external links', 'sources', 'further reading', 'footnotes',
                 'bibliography', 'citations', 'gallery', 'notes and references', 'references and notes', 'external link'}
NAMESPACES = {'file', 'image', 'category', 'template', 'wikipedia', 'wp', 'help', 'portal', 'user', 'talk', 'special', 'media',
              'wikt', 'wiktionary', 'w', 'en', 'simple', 'commons', 'meta', 'mw', 'module', 'draft', 'wikiquote', 'q', 's',
              'wikisource', 'b', 'wikibooks', 'n', 'wikinews', 'v', 'wikiversity', 'd', 'wikidata', 'species', 'voy', 'mediawiki'}

def enc_id(i):
    return bytes([0x80 | ((i >> 21) & 127), 0x80 | ((i >> 14) & 127), 0x80 | ((i >> 7) & 127), 0x80 | (i & 127)])

def norm_title(t):
    t = t.replace('_', ' ').strip()
    t = re.sub(r'\s+', ' ', t)
    if '#' in t: t = t.split('#', 1)[0].strip()
    if t: t = t[0].upper() + t[1:]
    return t

def to_cp(s):
    """Unicode text -> Windows-1252, what has no place there spelled in Latin letters."""
    out = []
    for ch in s:
        try:
            out.append(ch.encode('cp1252'))
        except UnicodeEncodeError:
            if ch in '−‐‑‒': out.append(b'-')
            elif ch in '     ': out.append(b' ')
            elif ch in '​‎‏﻿': pass
            else:
                d = unidecode(ch)
                try: out.append(d.encode('cp1252'))
                except UnicodeEncodeError: pass
    return b''.join(out)

def search_key(s):
    s = unidecode(s).lower()
    s = re.sub(r'[^a-z0-9]+', ' ', s)
    return s.strip()

# ------------------------------------------------------------------ reading the dump
def pages(path):
    with bz2.open(path, 'rb') as f:
        for ev, el in ET.iterparse(f, events=('end',)):
            if el.tag != NS + 'page':
                continue
            title = el.findtext(NS + 'title') or ''
            ns = int(el.findtext(NS + 'ns') or '0')
            red = el.find(NS + 'redirect')
            rev = el.find(NS + 'revision')
            text = rev.findtext(NS + 'text') if rev is not None else ''
            yield title, ns, (red.get('title') if red is not None else None), text or ''
            el.clear()

LINK_RE = re.compile(r'\[\[([^\[\]|#]+)(?:#[^\[\]|]*)?(?:\|[^\[\]]*)?\]\]')
CAT_RE = re.compile(r'\[\[\s*[Cc]ategory\s*:\s*([^\]|]+)(?:\|[^\]]*)?\]\]')

# ------------------------------------------------------------------ wikitext -> our lines
ROW_CAP = 24   # infobox rows kept in an article (tools/mkfacts.py keeps them all)
G = {}   # the workers' view of the titles (set before the pool forks)

def match_close(s, i, open_s, close_s):
    """s[i:] starts with open_s: the index after its matching close_s, or -1."""
    depth = 0
    n = len(s)
    lo, lc = len(open_s), len(close_s)
    while i < n:
        if s.startswith(open_s, i): depth += 1; i += lo; continue
        if s.startswith(close_s, i):
            depth -= 1; i += lc
            if depth == 0: return i
            continue
        i += 1
    return -1

def split_params(body):
    """a template's inside -> [name, params...] split at top-level |"""
    parts, depth_b, depth_l, cur = [], 0, 0, []
    i = 0
    while i < len(body):
        c = body[i]
        if body.startswith('{{', i): depth_b += 1; cur.append('{{'); i += 2; continue
        if body.startswith('}}', i): depth_b -= 1; cur.append('}}'); i += 2; continue
        if body.startswith('[[', i): depth_l += 1; cur.append('[['); i += 2; continue
        if body.startswith(']]', i): depth_l -= 1; cur.append(']]'); i += 2; continue
        if c == '|' and depth_b == 0 and depth_l == 0:
            parts.append(''.join(cur)); cur = []; i += 1; continue
        cur.append(c); i += 1
    parts.append(''.join(cur))
    return parts

MONTHS = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December']
def date_of(p):
    nums = [x.strip() for x in p if x.strip() and '=' not in x]
    try:
        y = int(nums[0]); m = int(nums[1]) if len(nums) > 1 else 0; d = int(nums[2]) if len(nums) > 2 else 0
        if m and d: return '%s %d, %d' % (MONTHS[m - 1], d, y)
        if m: return '%s %d' % (MONTHS[m - 1], y)
        return str(y)
    except (ValueError, IndexError):
        return ''

class Conv:
    def __init__(self, title):
        self.title = title
        self.infobox = None      # (name, [(k, v)])
        self.desc = ''
        self.cats = []

    # ---- templates: most go; a few leave their text
    def template(self, body):
        p = split_params(body)
        name = p[0].strip().replace('_', ' ')
        low = name.lower()
        args = p[1:]
        pos = [a for a in args if '=' not in a.split('|')[0]]
        def named(k):
            for a in args:
                if '=' in a:
                    kk, vv = a.split('=', 1)
                    if kk.strip().lower() == k: return vv.strip()
            return ''
        if low.startswith('infobox') or low.startswith('taxobox') or low in ('speciesbox', 'automatic taxobox', 'chembox', 'drugbox'):
            if self.infobox is None:
                rows = []
                for a in args:
                    if '=' not in a: continue
                    k, v = a.split('=', 1)
                    k = k.strip().replace('_', ' ')
                    if not k or not v.strip(): continue
                    kl = k.lower()
                    if kl in ('name', 'background', 'type', 'embed', 'child', 'nocat', 'italic title', 'fetchwikidata', 'onlysourced', 'noicon', 'mapframe'):
                        continue
                    if any(x in kl for x in ('image', 'caption', 'map', 'logo', 'alt', 'signature', 'pushpin', 'coor', 'flag', 'seal',
                                              'size', 'width', 'upright', 'footnote', 'module', 'blank', 'style', 'color', 'colour')):
                        continue
                    v = re.sub(r'\n\s*[*#]\s*', ', ', '\n' + v.strip()).lstrip(', ')
                    val = self.inline(v).strip()
                    val = re.sub(r'\s+', ' ', val)
                    val = re.sub(r'(,\s*){2,}', ', ', re.sub(r'^(,\s*)+', '', val)).strip(', ')
                    if not val or len(val) > 300: continue
                    rows.append((k[0].upper() + k[1:], val))
                    if len(rows) >= ROW_CAP: break
                kind = name[7:].strip() if low.startswith('infobox') else name
                self.infobox = (kind[:1].upper() + kind[1:] if kind else '', rows)
            return ''
        if low in ('short description',):
            self.desc = pos[0].strip() if pos else ''
            return ''
        if low in ('lang', 'lang-x', 'transl', 'transliteration', 'nowrap', 'small', 'big', 'nobr', 'smaller', 'larger', 'resize',
                   'em', 'strong', 'nobold', 'noitalic', 'not a typo', 'sic', 'proper name', 'vanchor', 'anchor', 'linktext', 'font',
                   'keep together', 'center', 'ill', 'interlanguage link', 'plainlist', 'flatlist', 'hlist', 'unbulleted list'):
            if low in ('lang', 'transl', 'transliteration'): t = pos[-1] if pos else ''
            elif low in ('ill', 'interlanguage link'): t = pos[0] if pos else ''
            elif low in ('plainlist', 'flatlist', 'unbulleted list', 'hlist'):
                t = ', '.join(x.strip().lstrip('*').strip() for x in (pos[0].split('\n') if len(pos) == 1 else pos) if x.strip().lstrip('*').strip())
            elif low == 'font': t = named('text') or (pos[0] if pos else '')
            else: t = pos[0] if pos else ''
            return t
        if low.startswith('lang-'): return pos[0] if pos else ''
        if low in ('convert', 'cvt'):
            if len(pos) >= 2:
                if len(pos) >= 4 and pos[1].strip() in ('-', 'to', 'and', '–'):
                    return '%s–%s %s' % (pos[0].strip(), pos[2].strip(), pos[3].strip())
                return '%s %s' % (pos[0].strip(), pos[1].strip())
            return ''
        if low in ('birth date', 'birth date and age', 'death date', 'death date and age', 'start date', 'end date', 'dob',
                   'start date and age', 'film date', 'date'):
            return date_of(pos if low != 'death date and age' else pos[:3])
        if low in ('birth year and age', 'death year and age'): return pos[0].strip() if pos else ''
        if low in ('circa', 'c.'): return 'c. ' + (pos[0].strip() if pos else '')
        if low in ('as of',): return 'As of ' + ' '.join(x.strip() for x in pos[:3])
        if low in ('frac', 'fraction'): return '/'.join(x.strip() for x in pos[:2]) if len(pos) >= 2 else (pos[0] if pos else '')
        if low in ('nbsp', '-'): return ' '
        if low in ('mdash', 'em dash', '--'): return '—'
        if low in ('ndash', 'en dash', 'snd', 'spaced ndash', 'spnd'): return ' – ' if low in ('snd', 'spaced ndash', 'spnd') else '–'
        if low in ('flag', 'flagcountry', 'flagu', 'flagdeco country'): return pos[0] if pos else ''
        if low in ('abbr', 'abbrlink'): return pos[0] if pos else ''
        if low in ('nihongo',): return (pos[0] if pos else '') + ((' (%s)' % pos[2].strip()) if len(pos) > 2 and pos[2].strip() else '')
        if low in ('main', 'main article', 'further', 'see also', 'details'):
            links = [x.strip() for x in pos if x.strip()]
            if links:
                return '\n\x18' + ('Main article: ' if low.startswith('main') else 'More: ') + ', '.join('[[%s]]' % l for l in links[:4]) + '\n'
            return ''
        if low in ('quote', 'blockquote', 'cquote', 'quotation'):
            t = named('text') or named('quote') or (pos[0] if pos else '')
            return '\n\x18' + t + '\n'
        if low in ('val',): return pos[0] if pos else ''
        if low in ('sup', 'sub'): return pos[0] if pos else ''
        if low in ('ipa', 'ipac-en', 'ipa-en', 'pronunciation', 'respell', 'audio', 'ipa audio link'): return ''
        if low in ('reflist', 'notelist', 'cite web', 'cite book', 'cite news', 'cite journal', 'citation needed', 'cn', 'fact', 'refn', 'efn'):
            return ''
        return ''

    def expand(self, s):
        """templates out (the few that leave text, in), innermost last"""
        out = []
        i = 0
        n = len(s)
        while i < n:
            j = s.find('{{', i)
            if j < 0: out.append(s[i:]); break
            out.append(s[i:j])
            e = match_close(s, j, '{{', '}}')
            if e < 0: out.append(s[j + 2:]); break
            if s.startswith('{{{', j):   # a parameter: nothing
                i = e; continue
            body = s[j + 2:e - 2]
            r = self.template(body)
            if r and '{{' in r: r = self.expand(r)
            out.append(r)
            i = e
        return ''.join(out)

    # ---- links, files, bold and italic -> our codes
    def links(self, s):
        out = []
        i = 0
        n = len(s)
        while i < n:
            j = s.find('[[', i)
            k = s.find('[', i)
            if k >= 0 and (j < 0 or k < j) and not s.startswith('[[', k):
                # an external link: [url text] -> text
                e = s.find(']', k)
                if e < 0: out.append(s[i:]); break
                out.append(s[i:k])
                inner = s[k + 1:e]
                if re.match(r'(https?:|ftp:|//)', inner):
                    sp = inner.find(' ')
                    out.append(inner[sp + 1:] if sp > 0 else '')
                else:
                    out.append('[' + inner + ']')
                i = e + 1
                continue
            if j < 0: out.append(s[i:]); break
            out.append(s[i:j])
            e = match_close(s, j, '[[', ']]')
            if e < 0: out.append(s[j + 2:]); break
            body = s[j + 2:e - 2]
            i = e
            target, _, label = body.partition('|')
            t = target.strip()
            if t.startswith(':'): t = t[1:]
            pre = t.split(':', 1)[0].strip().lower() if ':' in t else ''
            if pre in ('category',):
                if not target.strip().startswith(':'):
                    self.cats.append(norm_title(t.split(':', 1)[1]))
                continue
            if pre in ('file', 'image', 'media'):
                continue
            if (pre and len(pre) <= 3 and pre.isalpha() and pre not in ('st', 'mr', 'dr')) or pre in NAMESPACES:
                # another wiki or a page outside the articles: just its words
                if label: out.append(self.links(label) if '[[' in label else label)
                elif not target.strip().startswith(':') and pre in ('wikt', 'wiktionary'): out.append(t.split(':', 1)[1])
                continue
            # the letters right after ]] belong to the link
            m = re.match(r"[a-z]+", s[i:])
            trail = m.group(0) if m else ''
            i += len(trail)
            text = (label if label else target.split('#')[0] if not target.startswith('#') else target[1:]) + trail
            text = self.links(text) if '[[' in text else text
            tid = G['resolve'](norm_title(t)) if t and not t.startswith('#') else None
            if tid is None: out.append(text)
            # (the id as private-use characters here: chr(0x85) and chr(0xA0) would count as spaces to the regexes)
            else: out.append('\x04' + ''.join(chr(0xE000 + c) for c in enc_id(tid)) + text + '\x05')
        return ''.join(out)

    def inline(self, s):
        s = self.expand(s) if '{{' in s else s
        s = self.links(s)
        s = re.sub(r"'''''(.*?)'''''", '\x02\x03\\1\x03\x02', s)
        s = re.sub(r"'''(.*?)'''", '\x02\\1\x02', s)
        s = re.sub(r"''(.*?)''", '\x03\\1\x03', s)
        s = s.replace("'''", '').replace("''", '')
        s = re.sub(r'<[^>]{0,200}>', '', s)
        s = re.sub(r'__[A-Z]+__', '', s)
        s = s.replace('&nbsp;', ' ').replace('&ndash;', '–').replace('&mdash;', '—').replace('&amp;', '&').replace('&lt;', '<').replace('&gt;', '>')
        s = re.sub(r'&#(\d+);', lambda m: chr(int(m.group(1))), s)
        return s

    # ---- tables -> rows of cells
    def table(self, s):
        rows, cur, header = [], None, False
        for line in s.split('\n')[1:]:
            line = line.strip()
            if line.startswith('|}'): break
            if line.startswith('|-'):
                if cur: rows.append((header, cur))
                cur, header = [], False
                continue
            if line.startswith('|+'): continue
            if line.startswith('!') or line.startswith('|'):
                if cur is None: cur = []
                h = line.startswith('!')
                header = header or h
                cells = re.split(r'!!|\|\|', line[1:])
                for c in cells:
                    # attributes before a single |
                    parts = split_params(c)
                    c = parts[-1] if len(parts) > 1 and '=' in parts[0] else c
                    cur.append(self.inline(c).strip())
            elif cur:
                if cur: cur[-1] += ' ' + self.inline(line)
        if cur: rows.append((header, cur))
        rows = [(h, [re.sub(r'\s+', ' ', c).strip() for c in r]) for h, r in rows if any(x.strip() for x in r)]
        if not rows or max(len(r) for _, r in rows) > 8: return ''
        out = ['\x17']
        for h, r in rows[:60]:
            out.append(('\x16' if h else '\x14') + '\t'.join(c.replace('\t', ' ')[:120] for c in r))
        return '\n' + '\n'.join(out) + '\n'

    def convert(self, text):
        s = text
        s = re.sub(r'<!--.*?-->', '', s, flags=re.S)
        s = re.sub(r'<ref[^>]*/>', '', s, flags=re.I)
        s = re.sub(r'<ref[^>]*>.*?</ref>', '', s, flags=re.S | re.I)
        s = re.sub(r'<(gallery|timeline|score|imagemap|syntaxhighlight|source|graph|mapframe|templatedata|references)[^>]*>.*?</\1>', '', s, flags=re.S | re.I)
        s = re.sub(r'<math[^>]*>.*?</math>', '[formula]', s, flags=re.S | re.I)
        s = re.sub(r'<br\s*/?>', ' ', s, flags=re.I)
        s = re.sub(r'</?(nowiki|poem|center|div|span|small|big|blockquote|sup|sub|u|s|del|ins|abbr|cite|code|tt|font|p)[^>]*>', '', s, flags=re.I)
        # tables first (their cells are inline text)
        out = []
        i = 0
        while True:
            j = s.find('{|', i)
            if j < 0: out.append(s[i:]); break
            out.append(s[i:j])
            e = match_close(s, j, '{|', '|}')
            if e < 0: out.append(s[j:]); break
            out.append(self.table(s[j:e]))
            i = e
        s = ''.join(out)
        s = self.expand(s)
        lines = []
        para = []
        skip = False
        def flush():
            if para:
                t = self.inline(' '.join(para)).strip()
                t = re.sub(r'[ \t]+', ' ', t)
                if t and not skip: lines.append(t)
                para.clear()
        for raw in s.split('\n'):
            line = raw.rstrip()
            st = line.strip()
            m = re.match(r'^(={2,6})\s*(.*?)\s*\1\s*$', st)
            if m:
                flush()
                h = self.inline(m.group(2)).strip()
                level = min(5, len(m.group(1)))
                plain = re.sub(r'[\x02\x03\x05]|\x04....', '', h).strip().lower()
                skip = plain in SKIP_SECTIONS
                if not skip and h: lines.append('\x10' + str(level) + h)
                continue
            if skip: continue
            if not st: flush(); continue
            if st[0] in '\x14\x16\x17': flush(); lines.append(st); continue
            if st.startswith('\x18'): flush(); lines.append('\x18' + self.inline(st[1:]).strip()); continue
            if st.startswith('----'): flush(); continue
            if st[0] in '*#:;':
                flush()
                m = re.match(r'^([*#:;]+)\s*(.*)$', st)
                marks, body = m.group(1), m.group(2)
                t = self.inline(body).strip()
                if not t: continue
                depth = str(min(9, len(marks)))
                if marks[-1] == '*': lines.append('\x11' + depth + t)
                elif marks[-1] == '#': lines.append('\x12' + depth + t)
                elif marks[-1] == ';': lines.append('\x02' + t + '\x02')
                else: lines.append('\x18' + t)
                continue
            if st.startswith('[[') and re.match(r'\[\[\s*(file|image)\s*:', st, re.I) and st.endswith(']]'):
                self.links(st)   # (categories never hide in there, but nested links do: just drop it)
                continue
            para.append(st)
        flush()
        # empty headings at the end (their sections were references)
        while lines and lines[-1].startswith('\x10'): lines.pop()
        # tidy: no empty bold/italic pairs, no lone markers
        lines = [re.sub(r'\x02\x02|\x03\x03', '', l) for l in lines]
        lines = [l for l in lines if l.strip('\x02\x03 ')]
        return lines

def build_article(args):
    aid, title, text = args
    c = Conv(title)
    try:
        lines = c.convert(text)
    except RecursionError:
        lines = []
    body = []
    if c.infobox and c.infobox[1]:
        body.append('\x15' + c.infobox[0])
        for k, v in c.infobox[1]: body.append('\x13' + k + '\t' + v)
    body += lines
    desc = c.desc
    if not desc:
        # the first sentence, short
        for l in lines:
            if l and l[0] not in '\x10\x11\x12\x13\x14\x15\x16\x17\x18':
                t = re.sub(r'[\x02\x03\x05]|\x04....', '', l)
                t = re.sub(r'\s*\([^()]*\)', '', t)
                m = re.match(r'(.{20,}?[.!?])(\s|$)', t)
                t = m.group(1) if m else t
                desc = t if len(t) <= 90 else t[:87].rsplit(' ', 1)[0] + '...'
                break
    cat_ids = [G['cat_id'][x] for x in c.cats if x in G['cat_id']]
    data = [to_cp(title), to_cp(desc)]
    for l in body:
        # the ids are bytes 0x80..0xFF already: keep them as they are
        parts = re.split(r'(\x04[\ue080-\ue0ff]{4})', l)
        data.append(b''.join(bytes([4] + [ord(ch) - 0xE000 for ch in p[1:]]) if p.startswith('\x04') else to_cp(p) for p in parts))
    if cat_ids: data.append(b'\x19' + b''.join(enc_id(i) for i in cat_ids))
    raw = b'\n'.join(data)
    comp = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    z = comp.compress(raw) + comp.flush()
    return aid, z, len(raw), desc, cat_ids, len(text)

# ------------------------------------------------------------------ the top topics
TOP = [
    ('People', ['People']), ('Geography', ['Geography', 'Countries', 'Places']), ('History', ['History']),
    ('Science', ['Science']), ('Nature', ['Nature', 'Animals', 'Plants', 'Biology']), ('Technology', ['Technology', 'Computing', 'Engineering']),
    ('Mathematics', ['Mathematics']), ('Health', ['Health', 'Medicine']), ('Arts', ['Arts', 'Art', 'Music', 'Literature', 'Movies', 'Television']),
    ('Society', ['Society', 'Politics', 'Government', 'Economics', 'Law', 'Education']), ('Religion and belief', ['Religion', 'Philosophy', 'Mythology']),
    ('Sports and games', ['Sports', 'Games']), ('Language', ['Language', 'Languages', 'Writing']), ('Food and drink', ['Food', 'Drinks']),
    ('Culture', ['Culture']), ('Time', ['Years', 'Centuries', 'Calendars', 'Time']), ('Transport', ['Transport', 'Vehicles']),
    ('Space', ['Astronomy', 'Space']), ('Earth', ['Earth', 'Earth sciences', 'Weather']),
]

def main():
    src, outdir = sys.argv[1], sys.argv[2]
    limit = int(sys.argv[sys.argv.index('--limit') + 1]) if '--limit' in sys.argv else 0
    os.makedirs(outdir, exist_ok=True)
    t0 = time.time()
    # ---- pass 1: titles, redirects, categories, how often each is linked
    articles, redirects, cat_parents, cat_hidden, art_cats = {}, {}, defaultdict(set), set(), {}
    inlinks = Counter()
    n = 0
    for title, ns, red, text in pages(src):
        if ns == 0:
            if red:
                redirects[norm_title(title)] = norm_title(red)
                continue
            if re.match(r'\s*#redirect', text, re.I): continue
            t = norm_title(title)
            articles[t] = len(text)
            art_cats[t] = [norm_title(c) for c in CAT_RE.findall(text)]
            for m in LINK_RE.findall(text):
                if ':' in m and m.split(':', 1)[0].strip().lower() in NAMESPACES: continue
                inlinks[norm_title(m)] += 1
            n += 1
            if limit and n >= limit: break
        elif ns == 14:
            name = norm_title(title.split(':', 1)[1])
            if '__HIDDENCAT__' in text or re.search(r'\{\{\s*(hidden ?category|maintenance category|tracking category)', text, re.I):
                cat_hidden.add(name)
            for c in CAT_RE.findall(text): cat_parents[name].add(norm_title(c))
    print('pass 1: %d articles, %d redirects, %d categories (%.0f s)' % (len(articles), len(redirects), len(cat_parents), time.time() - t0))
    titles = sorted(articles)
    ids = {t: i for i, t in enumerate(titles)}
    def resolve(t):
        for _ in range(4):
            if t in ids: return ids[t]
            if t in redirects: t = redirects[t]
            else: return None
        return None
    # redirects count for their target
    pop = [0] * len(titles)
    for t, c in inlinks.items():
        i = resolve(t)
        if i is not None: pop[i] += c
    # ---- the categories: those with something in them, not hidden or maintenance
    def junk(c):
        cl = c.lower()
        return c in cat_hidden or any(w in cl for w in ('stub', 'articles ', 'pages ', 'wikipedia', 'cs1', 'webarchive', 'use dmy', 'use mdy',
                                                         'all articles', 'redirects', 'disambiguation pages', 'templates', 'infobox', 'user ',
                                                         'commons category', 'coordinates', 'wikidata', 'lua', 'short description', 'good article',
                                                         'very good', 'cleanup', 'unsourced', 'orphan', 'dead link', 'with ', 'needing'))
    members = defaultdict(list)
    for t, cs in art_cats.items():
        for c in cs:
            if not junk(c): members[c].append(ids[t])
    children = defaultdict(set)
    for c, ps in cat_parents.items():
        if junk(c): continue
        for p in ps:
            if not junk(p): children[p].add(c)
    # a category is kept if it (or something under it) has articles
    keep = set()
    def has_any(c, seen):
        if c in keep: return True
        if c in seen: return False
        seen.add(c)
        ok = bool(members.get(c))
        for s in children.get(c, ()):
            if has_any(s, seen): ok = True
        if ok: keep.add(c)
        return ok
    sys.setrecursionlimit(100000)
    allcats = set(members) | set(children)
    for c in allcats: has_any(c, set())
    cats = ['(top)'] + sorted(keep)
    cat_id = {c: i for i, c in enumerate(cats)}
    print('categories kept: %d' % len(keep))
    # ---- pass 2: the articles
    G['resolve'] = resolve
    G['cat_id'] = cat_id
    abin = open(os.path.join(outdir, 'articles.bin'), 'wb')
    aidx = bytearray(16 * len(titles))
    descs = [''] * len(titles)
    def jobs():
        k = 0
        for title, ns, red, text in pages(src):
            if ns != 0 or red: continue
            t = norm_title(title)
            if t not in ids: continue
            yield ids[t], t, text
            k += 1
            if limit and k >= limit: break
    done = 0
    raw_total = comp_total = 0
    with mp.Pool(max(1, mp.cpu_count() - 1)) as pool:
        for aid, z, rawlen, desc, cids, srclen in pool.imap_unordered(build_article, jobs(), chunksize=64):
            off = abin.tell()
            abin.write(z)
            struct.pack_into('<QII', aidx, aid * 16, off, len(z), rawlen)
            descs[aid] = desc
            raw_total += rawlen; comp_total += len(z)
            done += 1
            if done % 20000 == 0: print('  %d articles (%.0f s)' % (done, time.time() - t0))
    abin.close()
    open(os.path.join(outdir, 'articles.idx'), 'wb').write(aidx)
    print('pass 2: %d articles, %d MB text -> %d MB (%.0f s)' % (done, raw_total >> 20, comp_total >> 20, time.time() - t0))
    # ---- titles and descriptions
    mb, mi = bytearray(), bytearray()
    for i, t in enumerate(titles):
        mi += struct.pack('<I', len(mb))
        mb += to_cp(t) + b'\0' + to_cp(descs[i]) + b'\0'
    open(os.path.join(outdir, 'meta.bin'), 'wb').write(mb)
    open(os.path.join(outdir, 'meta.idx'), 'wb').write(mi)
    # ---- search: every word start of every title (and of the redirects to it)
    def score(i): return min(255, int(math.log2(1 + pop[i]) * 18))
    entries = []
    def add(text, i, redirect_title=None):
        key = search_key(text)
        if not key: return
        words = key.split(' ')
        pos = 0
        for w_i, w in enumerate(words[:8]):
            k = ' '.join(words[w_i:])[:48]
            flags = (1 if w_i == 0 else 0) | (2 if redirect_title else 0) | (4 if k == key else 0)
            entries.append((k, -score(i), flags, i, redirect_title))
    for i, t in enumerate(titles): add(t, i)
    for r, tgt in redirects.items():
        i = resolve(tgt)
        if i is None or r == titles[i]: continue
        if search_key(r) == search_key(titles[i]): continue
        add(r, i, r)
    entries.sort(key=lambda e: (e[0], e[1], e[3]))
    sb, si = bytearray(), bytearray()
    for n_, (k, ns_, flags, i, rt) in enumerate(entries):
        if n_ % 64 == 0:
            kb = k.encode('ascii')[:31]
            si += struct.pack('<Q', len(sb)) + bytes([len(kb)]) + kb.ljust(31, b'\0')
        kb = k.encode('ascii')
        rec = bytes([len(kb)]) + kb + bytes([-ns_, flags]) + struct.pack('<I', i)
        if rt:
            rb = to_cp(rt)[:255]
            rec += bytes([len(rb)]) + rb
        sb += rec
    open(os.path.join(outdir, 'search.bin'), 'wb').write(sb)
    open(os.path.join(outdir, 'search.idx'), 'wb').write(si)
    print('search: %d keys' % len(entries))
    # ---- categories (0: the top topics)
    tops = []
    for name, cands in TOP:
        found = [c for c in cands if c in cat_id]
        if found: tops.append((name, found))
    cb, ci = bytearray(), bytearray()
    def rec_cat(name, subs, arts):
        nb = to_cp(name)[:255]
        r = bytearray(struct.pack('<H', len(nb)) + nb + struct.pack('<II', len(subs), len(arts)))
        for sid, sname in subs:
            sb_ = to_cp(sname)[:255]
            cnt = len(members.get(cats[sid], ())) if sid < len(cats) and sid > 0 else 0
            nsub = len([x for x in children.get(cats[sid], ()) if x in cat_id]) if sid > 0 else 0
            r += struct.pack('<IHH', sid, min(65535, cnt), min(65535, nsub)) + bytes([len(sb_)]) + sb_
        for aid in arts:
            tb = to_cp(titles[aid])[:255]
            r += struct.pack('<I', aid) + bytes([len(tb)]) + tb
        return r
    for cid, c in enumerate(cats):
        ci += struct.pack('<Q', len(cb))
        if cid == 0:
            # the top: the chosen topics, each pointing at its first real category (the others as its children)
            subs = [(cat_id[f[0]], name) for name, f in tops]
            cb += rec_cat('All topics', subs, [])
        else:
            subs = sorted((cat_id[s], s) for s in children.get(c, ()) if s in cat_id)
            subs.sort(key=lambda x: x[1].lower())
            arts = sorted(set(members.get(c, ())), key=lambda a: titles[a].lower())
            cb += rec_cat(c, subs, arts)
    open(os.path.join(outdir, 'cats.bin'), 'wb').write(cb)
    open(os.path.join(outdir, 'cats.idx'), 'wb').write(ci)
    with open(os.path.join(outdir, 'info.txt'), 'w') as f:
        f.write('name=Simple English Wikipedia\nlang=simple\narticles=%d\ncategories=%d\nsearch=%d\nbuilt=%s\nsource=%s\n' %
                (len(titles), len(cats), len(entries), time.strftime('%Y-%m-%d'), os.path.basename(src)))
    print('done in %.0f s' % (time.time() - t0))

if __name__ == '__main__':
    main()
