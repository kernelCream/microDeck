#!/usr/bin/env python3
"""Shows an article from the built files as text: show.py DIR TITLE|ID"""
import sys, struct, zlib, os
d = sys.argv[1]
idx = open(os.path.join(d, 'articles.idx'), 'rb').read()
mi = open(os.path.join(d, 'meta.idx'), 'rb').read()
mb = open(os.path.join(d, 'meta.bin'), 'rb').read()
n = len(idx) // 16
def title(i):
    o = struct.unpack_from('<I', mi, i * 4)[0]
    return mb[o:mb.index(b'\0', o)].decode('cp1252')
want = sys.argv[2]
aid = int(want) if want.isdigit() else next(i for i in range(n) if title(i) == want)
off, cl, rl = struct.unpack_from('<QII', idx, aid * 16)
with open(os.path.join(d, 'articles.bin'), 'rb') as f:
    f.seek(off); raw = zlib.decompress(f.read(cl), -15)
def dec(b):
    out, i = [], 0
    while i < len(b):
        c = b[i]
        if c == 4:
            v = ((b[i+1] & 127) << 21) | ((b[i+2] & 127) << 14) | ((b[i+3] & 127) << 7) | (b[i+4] & 127)
            out.append('[' ); i += 5; continue
        if c == 5: out.append('->]'); i += 1; continue
        if c == 2: out.append('*'); i += 1; continue
        if c == 3: out.append('_'); i += 1; continue
        out.append(bytes([c]).decode('cp1252', 'replace')); i += 1
    return ''.join(out)
for line in raw.split(b'\n'):
    t = line[:1]
    code = {b'\x10': 'H', b'\x11': '* ', b'\x12': '# ', b'\x13': 'INFO ', b'\x14': 'ROW ', b'\x15': 'INFOBOX ', b'\x16': 'HDR ', b'\x17': 'TABLE', b'\x18': '  > ', b'\x19': 'CATS'}.get(t)
    if code == 'CATS': print('CATS', (len(line) - 1) // 4); continue
    print((code or '') + dec(line[1:] if code else line))
