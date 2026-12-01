#!/usr/bin/env python3
"""The spelling dictionary: every word of the system's American and British English word lists in a
Bloom filter (2^21 bits = 256 KB, 7 hashes: about 1 wrong "yes" in 4000), lower case Windows-1252.
-> cardputer/main/data/spell.bin. shared/spell.cpp hashes the same way."""
import os
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
M = 1 << 21
K = 7
def fnv(b):
    h = 2166136261
    for c in b:
        h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    return h
def mix(h):
    h ^= h >> 16; h = (h * 0x85EBCA6B) & 0xFFFFFFFF
    h ^= h >> 13; h = (h * 0xC2B2AE35) & 0xFFFFFFFF
    h ^= h >> 16
    return h
words = set()
for f in ['/usr/share/dict/american-english', '/usr/share/dict/british-english']:
    if not os.path.exists(f): continue
    for w in open(f, encoding='utf-8'):
        w = w.strip().replace('’', "'")
        if not w or w.endswith("'s"): continue
        try: b = w.lower().encode('cp1252')
        except UnicodeEncodeError: continue
        words.add(b)
bits = bytearray(M // 8)
for b in words:
    h1 = fnv(b)
    h2 = mix(h1 ^ 0x9E3779B9) | 1
    for i in range(K):
        k = (h1 + i * h2) & (M - 1)
        bits[k >> 3] |= 1 << (k & 7)
open(os.path.join(ROOT, 'cardputer', 'main', 'data', 'spell.bin'), 'wb').write(bits)
print('%d words, %d bytes' % (len(words), len(bits)))
