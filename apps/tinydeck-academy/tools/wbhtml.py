"""A Wikibooks page as Parsoid renders it (the Enterprise HTML dump, or the REST API) -> Academy's lines.

A page, unpacked, is Windows-1252 text in lines (see shared/adata.h):
  \\x10 L text     heading (L = '2'..'6')         \\x11 D text   bullet item (D = depth '1'..)
  \\x12 D text     numbered item                  \\x18 text     indented / quoted
  \\x1C text       a line of code (verbatim, monospace; consecutive lines are one block)
  \\x1A ID text    a figure: image ID, then its caption
  \\x1B ID         a formula on its own line (image ID)
  \\x17            a table starts      \\x14 / \\x16 cells \\t ...   a row / a header row
  other lines      paragraphs
Inline: \\x02 bold on/off, \\x03 italic on/off, \\x0E code on/off, \\x0B superscript on/off, \\x0C subscript
on/off, \\x04 ID ... \\x05 a link to page ID, \\x06 ID an inline picture (a formula, or words in a script the
fonts lack), \\x1F a line break. An ID is 4 bytes of 7 bits, each with the top bit set.

While converting, ids are private-use characters (U+E080..U+E0FF, one per byte); tocp() turns them back.
The caller supplies:
  page_id(title) -> int or None            a page in the pack
  formula(tex, display) -> int             an image id for a formula
  figure(src, w, h, kind) -> int or None   an image id for a figure (None: leave it out)
  words(text) -> int or None               an image id for words the fonts can't draw (None: transliterate)
"""
import json, re, unicodedata, posixpath
from urllib.parse import unquote
import lxml.html
from unidecode import unidecode

DROP_CLASSES = {'mw-editsection', 'noprint', 'navbox', 'metadata', 'mw-references-wrap', 'reference', 'printfooter',
                'mw-empty-elt', 'toc', 'catlinks', 'mw-cite-backlink', 'reflist', 'references', 'portal', 'sistersitebox',
                'mw-kartographer-maplink', 'ambox', 'mbox-small', 'stub', 'hatnote', 'mw-jump-link', 'BookNav', 'wikitable-nav'}
SKIP_SECTIONS = {'references', 'notes', 'external links', 'see also', 'further reading', 'sources', 'footnotes',
                 'bibliography', 'citations', 'notes and references', 'external link', 'licensing', 'license',
                 'contributors', 'authors', 'gnu free documentation license'}
BLOCK = {'p', 'div', 'section', 'ul', 'ol', 'li', 'dl', 'dt', 'dd', 'table', 'tr', 'td', 'th', 'pre', 'blockquote',
         'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'figure', 'center', 'tbody', 'thead', 'caption', 'hr', 'body', 'gallery'}


def enc_id(i):
    return bytes([0x80 | ((i >> 21) & 127), 0x80 | ((i >> 14) & 127), 0x80 | ((i >> 7) & 127), 0x80 | (i & 127)])


def id_chars(i):
    return ''.join(chr(0xE000 + b) for b in enc_id(i))


def fits_cp1252(ch):
    try:
        ch.encode('cp1252')
        return True
    except UnicodeEncodeError:
        return False


SPACES = '          '


def tocp(s):
    """Unicode text (ids as private-use characters) -> Windows-1252 bytes."""
    out = bytearray()
    for ch in s:
        o = ord(ch)
        if 0xE080 <= o <= 0xE0FF:
            out.append(o - 0xE000)
            continue
        if o < 0x80:
            out.append(o)
            continue
        try:
            out += ch.encode('cp1252')
        except UnicodeEncodeError:
            if ch in '−‐‑‒': out += b'-'
            elif ch in SPACES or ch == ' ': out += b' '
            elif ch in '​‎‏﻿­': pass
            else:
                d = unidecode(ch)
                try: out += d.encode('cp1252')
                except UnicodeEncodeError: pass
    return bytes(out)


# scripts unidecode spells badly or the reader would want to see: drawn as pictures instead
def foreign(ch):
    o = ord(ch)
    return (0x0370 <= o <= 0x03FF or 0x0400 <= o <= 0x052F or 0x0590 <= o <= 0x05FF or 0x0600 <= o <= 0x06FF or
            0x0900 <= o <= 0x0DFF or 0x0E00 <= o <= 0x0EFF or 0x10A0 <= o <= 0x10FF or 0x1100 <= o <= 0x11FF or
            0x2190 <= o <= 0x21FF or 0x2200 <= o <= 0x22FF or 0x3040 <= o <= 0x30FF or 0x3100 <= o <= 0x31FF or
            0x3400 <= o <= 0x9FFF or 0xAC00 <= o <= 0xD7AF or 0xF900 <= o <= 0xFAFF or 0xFF00 <= o <= 0xFFEF or
            0x0530 <= o <= 0x058F or 0x0700 <= o <= 0x074F or 0x1200 <= o <= 0x139F)


class Page:
    def __init__(self, title, hooks, zim=False):
        self.title = title
        self.h = hooks
        self.zim = zim           # a Kiwix ZIM page: links and pictures relative to the page's own path
        self.lines = []          # finished lines (unicode, ids as private-use chars)
        self.cur = []            # the paragraph being built
        self.prefix = ''         # its line code ('' paragraph)
        self.skip_level = 0      # inside a skipped section (its heading level)
        self.figures = 0
        self.formulas = 0
        self.tex = {}            # inline formula id -> TeX (to draw it again, larger, when it stands alone)

    # ---------------------------------------------------------------- output
    def flush(self):
        t = ''.join(self.cur)
        t = re.sub(r'[ \t\r\n]+', ' ', t)
        t = re.sub(r' ?\x1f ?', '\x1f', t).strip(' \x1f')
        t = re.sub(r'\x02\x02|\x03\x03|\x0e\x0e|\x0b\x0b|\x0c\x0c', '', t)
        # formulas standing alone (one, or several split by line breaks): drawn larger, each on its own line
        if self.prefix in ('', '\x18') and '\x06' in t:
            pieces = t.split('\x1f')
            ms = [re.fullmatch(r'[\x02\x03 ]*\x06(....)[\x02\x03 ]*([.,;:]?)[\x02\x03 ]*', x) for x in pieces]
            if all(m and m.group(1) in self.tex for m in ms):
                if not self.skip_level:
                    for m in ms:
                        self.lines.append('\x1b' + id_chars(self.h['formula'](self.tex[m.group(1)], True)))
                self.cur = []
                self.prefix = ''
                return
        if t.strip('\x02\x03\x0e\x0b\x0c '):
            if not self.skip_level:
                self.lines.append(self.prefix + t)
        self.cur = []
        self.prefix = ''

    def emit(self, line):
        self.flush()
        if not self.skip_level:
            self.lines.append(line)

    # ---------------------------------------------------------------- inline
    def text(self, s):
        if not s:
            return
        # words in scripts the fonts lack -> a picture each run (when the hook takes them)
        if any(foreign(c) for c in s) and self.h.get('words'):
            parts = re.split(r'((?:[^\x00-ɏ -⁯₠-⃏\s]|[Ͱ-Ͽ])+(?:\s+(?:[^\x00-ɏ -⁯₠-⃏\s]|[Ͱ-Ͽ])+)*)', s)
            for k, part in enumerate(parts):
                if k % 2 and any(foreign(c) for c in part):
                    iid = self.h['words'](part)
                    if iid is not None:
                        self.cur.append('\x06' + id_chars(iid))
                        continue
                self.cur.append(part)
            return
        self.cur.append(s)

    def inline(self, el, mode=None):
        """el's content into the current paragraph"""
        self.text(el.text)
        for ch in el:
            self.node(ch, inline=True)
            self.text(ch.tail)

    # ---------------------------------------------------------------- nodes
    def dropped(self, el):
        cls = set((el.get('class') or '').split())
        if cls & DROP_CLASSES:
            return True
        if el.get('typeof') in ('mw:Extension/references',):
            return True
        if el.tag in ('style', 'script', 'link', 'meta', 'noscript', 'input', 'button', 'audio', 'video', 'map'):
            return True
        if (el.get('style') or '').replace(' ', '').lower().find('display:none') >= 0:
            return True
        if el.get('role') == 'navigation':
            return True
        return False

    def math(self, el):
        tex = None
        try:
            tex = json.loads(el.get('data-mw') or '{}').get('body', {}).get('extsrc')
        except ValueError:
            pass
        if tex is None:
            tex = el.get('alttext')
        if tex is None and el.tag == 'math':
            # no TeX (a ZIM): the MathML itself
            tail, el.tail = el.tail, None
            tex = lxml.html.tostring(el, encoding='unicode')
            el.tail = tail
            if el.get('display') == 'block':
                return tex.strip(), True
        if tex is None:
            return None, False
        try:
            attrs = json.loads(el.get('data-mw') or '{}').get('attrs', {})
        except ValueError:
            attrs = {}
        display = 'mwe-math-element-block' in (el.get('class') or '') or attrs.get('display') == 'block'
        return tex.strip(), display

    def figure(self, el):
        img = el.find('.//img')
        if img is None:
            return
        cap = el.find('.//figcaption')
        src = img.get('src') or ''
        try:
            fw = int(img.get('data-file-width') or img.get('width') or 0)
            fh = int(img.get('data-file-height') or img.get('height') or 0)
        except ValueError:
            fw = fh = 0
        name = unquote((img.get('resource') or '').split('File:', 1)[-1]).replace('_', ' ')
        if self.zim:
            src = posixpath.normpath(posixpath.join(posixpath.dirname(self.title), unquote(src.split('?', 1)[0])))
            name = unquote(src.rsplit('/', 1)[-1]).replace('_', ' ')
        iid = self.h['figure'](src, fw, fh, img.get('data-file-type') or '', name) if src else None
        if iid is None:
            return
        sub = Page(self.title, self.h, self.zim)
        if cap is not None:
            sub.inline(cap)
        caption = ''.join(sub.cur)
        caption = re.sub(r'\s+', ' ', caption).strip()
        self.emit('\x1a' + id_chars(iid) + caption)
        self.figures += 1

    def node(self, el, inline=False):
        if not isinstance(el.tag, str):
            return
        if self.dropped(el):
            return
        tag = el.tag
        typeof = el.get('typeof') or ''
        if tag == 'math' or 'mw:Extension/math' in typeof:
            tex, display = self.math(el)
            if tex:
                iid = self.h['formula'](tex, display)
                self.formulas += 1
                if display and not ''.join(self.cur).strip():
                    self.emit('\x1b' + id_chars(iid))
                else:
                    self.tex[id_chars(iid)] = tex
                    self.cur.append('\x06' + id_chars(iid))
            return
        if 'mwe-math-fallback' in (el.get('class') or ''):
            return
        if tag == 'figure' or ('mw:File' in typeof and tag in ('span', 'figure-inline')):
            if tag == 'figure':
                self.figure(el)
            else:
                img = el.find('.//img')
                w = int(img.get('width') or 0) if img is not None and (img.get('width') or '').isdigit() else 0
                if w >= 80:   # a real picture placed inline: after the paragraph
                    self.figure(el)
            return
        if tag == 'img':
            return
        if tag in ('h1', 'h2', 'h3', 'h4', 'h5', 'h6'):
            level = int(tag[1])
            sub = Page(self.title, self.h, self.zim)
            sub.inline(el)
            h = re.sub(r'\s+', ' ', ''.join(sub.cur)).strip()
            plain = re.sub(r'[\x02\x03\x0e\x0b\x0c\x05]|\x04....|\x06....', '', h).strip().lower()
            self.flush()
            if self.skip_level and level <= self.skip_level:
                self.skip_level = 0
            if plain in SKIP_SECTIONS:
                self.skip_level = level
                return
            if h and not self.skip_level:
                self.lines.append('\x10' + str(min(6, max(2, level))) + h)
            return
        if tag == 'section':
            for ch in el:
                self.node(ch)
            self.flush()
            return
        if tag == 'pre' or (tag == 'div' and 'mw-highlight' in (el.get('class') or '')):
            pre = el if tag == 'pre' else el.find('.//pre')
            if pre is None:
                return
            code = pre.text_content().replace('\r', '').expandtabs(4).rstrip('\n')
            self.flush()
            for line in code.split('\n')[:400]:
                self.emit('\x1c' + line[:200].rstrip())
            return
        if tag == 'table':
            self.table(el)
            return
        if tag in ('ul', 'ol'):
            self.flush()
            self.list(el, tag, 1)
            return
        if tag == 'dl':
            self.flush()
            for ch in el:
                if not isinstance(ch.tag, str) or self.dropped(ch):
                    continue
                if ch.tag == 'dt':
                    self.cur.append('\x02')
                    self.inline(ch)
                    self.cur.append('\x02')
                    self.flush()
                elif ch.tag == 'dd':
                    self.block_into(ch, '\x18')
            return
        if tag == 'blockquote':
            self.block_into(el, '\x18')
            return
        if tag in ('p', 'center') or (tag == 'div' and not inline):
            if tag == 'p':
                self.flush()
            # a div may hold blocks or just text
            has_block = any(isinstance(c.tag, str) and c.tag in BLOCK for c in el)
            if has_block:
                self.flush()
                self.text(el.text)
                for ch in el:
                    if isinstance(ch.tag, str) and ch.tag in BLOCK:
                        self.flush()
                        self.node(ch)
                        self.flush()
                    else:
                        self.node(ch, inline=True)
                    self.text(ch.tail)
                self.flush()
            else:
                self.inline(el)
                if tag == 'p' or tag == 'div':
                    self.flush()
            return
        if tag == 'hr':
            self.flush()
            return
        if tag == 'br':
            self.cur.append('\x1f')
            return
        # ---- inline formatting
        if tag in ('b', 'strong'):
            self.cur.append('\x02'); self.inline(el); self.cur.append('\x02'); return
        if tag in ('i', 'em', 'cite', 'var', 'dfn'):
            self.cur.append('\x03'); self.inline(el); self.cur.append('\x03'); return
        if tag in ('code', 'tt', 'kbd', 'samp'):
            self.cur.append('\x0e'); self.inline(el); self.cur.append('\x0e'); return
        if tag == 'sup':
            self.cur.append('\x0b'); self.inline(el); self.cur.append('\x0b'); return
        if tag == 'sub':
            self.cur.append('\x0c'); self.inline(el); self.cur.append('\x0c'); return
        if tag == 'a':
            href = el.get('href') or ''
            rel = el.get('rel') or ''
            pid = None
            if href.startswith('./') and 'mw:WikiLink' in rel:
                t = unquote(href[2:].split('#', 1)[0]).replace(' ', '_')
                pid = self.h['page_id'](t)
            elif self.zim and href and not re.match(r'(https?:|//|#|mailto:)', href):
                t = posixpath.normpath(posixpath.join(posixpath.dirname(self.title), unquote(href.split('#', 1)[0]))).replace(' ', '_')
                pid = self.h['page_id'](t)
            if pid is not None:
                self.cur.append('\x04' + id_chars(pid))
                self.inline(el)
                self.cur.append('\x05')
            else:
                self.inline(el)
            return
        if tag in ('li', 'dt', 'dd', 'tr', 'td', 'th'):
            self.inline(el)
            return
        # span, small, big, font, abbr, u, s, ... : just the content
        self.inline(el)

    def block_into(self, el, prefix):
        """el's content as lines that start with prefix (nested blocks keep their own codes)"""
        self.flush()
        has_block = any(isinstance(c.tag, str) and c.tag in BLOCK and c.tag not in ('br',) for c in el)
        if not has_block:
            self.prefix = prefix
            self.inline(el)
            if not self.prefix:
                self.prefix = prefix
            self.flush()
            return
        self.prefix = prefix
        self.text(el.text)
        for ch in el:
            if isinstance(ch.tag, str) and ch.tag in BLOCK:
                self.flush()
                if ch.tag in ('p', 'div'):
                    self.block_into(ch, prefix)
                else:
                    self.node(ch)
                self.flush()
                self.prefix = prefix
            else:
                self.node(ch, inline=True)
            self.text(ch.tail)
        self.flush()

    @staticmethod
    def _owner(tr):
        p = tr.getparent()
        while p is not None and p.tag != 'table':
            p = p.getparent()
        return p

    def node_as_div(self, el):
        """el's content, as if it were a div"""
        self.flush()
        self.text(el.text)
        for ch in el:
            if isinstance(ch.tag, str) and ch.tag in BLOCK:
                self.flush()
                self.node(ch)
                self.flush()
            else:
                self.node(ch, inline=True)
            self.text(ch.tail)
        self.flush()

    def list(self, el, tag, depth):
        n = 0
        for li in el:
            if not isinstance(li.tag, str) or li.tag != 'li' or self.dropped(li):
                continue
            code = ('\x11' if tag == 'ul' else '\x12') + str(min(9, depth))
            self.prefix = code
            self.text(li.text)
            for ch in li:
                if isinstance(ch.tag, str) and ch.tag in ('ul', 'ol'):
                    self.flush()
                    self.list(ch, ch.tag, depth + 1)
                elif isinstance(ch.tag, str) and ch.tag in ('pre', 'table', 'figure', 'blockquote', 'dl') or (
                        isinstance(ch.tag, str) and ch.tag == 'div' and 'mw-highlight' in (ch.get('class') or '')):
                    self.flush()
                    self.node(ch)
                elif isinstance(ch.tag, str) and ch.tag in ('p', 'div'):
                    if ''.join(self.cur).strip():
                        self.cur.append('\x1f')
                    if not self.prefix:
                        self.prefix = code
                    self.inline(ch)
                else:
                    if not self.prefix and not ''.join(self.cur).strip():
                        self.prefix = code
                    self.node(ch, inline=True)
                self.text(ch.tail)
            if not self.prefix and ''.join(self.cur).strip():
                self.prefix = code
            self.flush()
            n += 1

    def table(self, el):
        trs = [tr for tr in el.iter('tr') if self._owner(tr) is el]
        ncell = max((len([td for td in tr if isinstance(td.tag, str) and td.tag in ('td', 'th')]) for tr in trs), default=0)
        if ncell <= 1:
            # a box drawn with a table: its content as blocks
            self.flush()
            for tr in trs:
                for td in tr:
                    if isinstance(td.tag, str) and td.tag in ('td', 'th') and not self.dropped(td):
                        self.node_as_div(td)
            return
        rows = []
        for tr in el.iter('tr'):
            # rows of a table inside this one belong to it
            if self._owner(tr) is not el:
                continue
            cells, header = [], False
            for td in tr:
                if not isinstance(td.tag, str) or td.tag not in ('td', 'th') or self.dropped(td):
                    continue
                header = header or td.tag == 'th'
                sub = Page(self.title, self.h, self.zim)
                # a cell's blocks become one line of text
                for x in td.iter():
                    if isinstance(x.tag, str) and x.tag in ('p', 'li', 'div', 'dd', 'dt') and x is not td:
                        x.tail = ' ' + (x.tail or '')
                sub.inline(td)
                sub.flush()

                def cell_line(l):
                    # a formula or picture on its own line stays a picture in the cell; other codes go
                    if l[:1] in ('\x1b', '\x1a'):
                        return '\x06' + l[1:5]
                    return re.sub(r'^(?:[\x10\x11\x12][1-9]|[\x13-\x18\x1c])', '', l)
                c = re.sub(r'[\s\x1f]+', ' ', ' '.join(cell_line(l) for l in sub.lines)).strip()
                cells.append(c.replace('\t', ' '))
            if any(x.strip() for x in cells):
                rows.append((header and not any(td.tag == 'td' for td in tr if isinstance(td.tag, str)), cells))
        if not rows:
            return
        ncol = max(len(r) for _, r in rows)
        # a layout table (one cell, or one column) is just its text
        if ncol == 1:
            self.flush()
            for _, r in rows:
                for c in r:
                    if c:
                        self.emit(c)
            return
        if ncol > 8:
            return
        self.emit('\x17')
        for h, r in rows[:200]:
            self.emit(('\x16' if h else '\x14') + '\t'.join(c[:300] for c in r))


def convert(html, title, hooks, zim=False):
    """-> (lines as bytes, stats dict)"""
    try:
        doc = lxml.html.fromstring(html)
    except Exception:
        return [], {}
    body = None
    if zim:
        found = doc.xpath('//div[contains(concat(" ", normalize-space(@class), " "), " mw-parser-output ")]')
        body = found[0] if found else None
    if body is None:
        body = doc.find('.//body')
    if body is None:
        body = doc
    pg = Page(title, hooks, zim)
    for ch in body:
        pg.node(ch)
    pg.flush()
    lines = pg.lines
    while lines and lines[-1].startswith('\x10'):
        lines.pop()
    # no two empty table starts, no table start without rows
    out = []
    for i, l in enumerate(lines):
        if l == '\x17' and (i + 1 >= len(lines) or lines[i + 1][:1] not in '\x14\x16'):
            continue
        out.append(l)
    return [tocp(l) for l in out], {'figures': pg.figures, 'formulas': pg.formulas}


def show(lines):
    """the lines, readable (for testing)"""
    names = {0x10: 'H', 0x11: '*', 0x12: '#', 0x18: '>', 0x1C: '|', 0x1A: 'FIG', 0x1B: 'MATH', 0x17: 'TABLE', 0x14: 'row', 0x16: 'hdr'}
    out = []
    for b in lines:
        code = b[0] if b else 0
        s = b.decode('cp1252', 'replace')
        s = re.sub(r'[\x80-\xff]{0}', '', s)
        s = re.sub('\x04(....)', '[', s).replace('\x05', ']')
        s = re.sub('\x06(....)', '{f}', s)
        s = s.replace('\x02', '*').replace('\x03', '/').replace('\x0e', '`').replace('\x0b', '^').replace('\x0c', '_').replace('\x1f', ' // ')
        if code in names:
            s = '%-5s %s' % (names[code], s[1:])
        out.append(s)
    return '\n'.join(out)
