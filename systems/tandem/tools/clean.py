#!/usr/bin/env python3
"""What the system before Tandem left in a core's flash, and how to clear it. Used by tools/clean.sh; works on files only.
    clean.py list  nvs.bin core1|core2                      what's in the settings, and what of it would go
    clean.py nvs   nvs.bin out.bin core1|core2              the same settings with only Tandem's and the board's own left
    clean.py spans core1|core2 image.bin                    what else to erase: "offset size" lines
    clean.py slot  otadata.bin                              which slot starts: 0 the first, 1 the second
Names only are shown: there are passwords and keys in there."""
import binascii, struct, sys
KEEP = {"core1": {"phy", "nvs.net80211"},
        "core2": {"cyds3", "tandem", "phy", "nvs.net80211", "dhcp_state"}}   # cyds3: how the panel is mounted and tuned
WHAT = {"tdhome": "Home's own settings", "tdk": "Home: how it's set up", "sdapps": "Home's list of installed apps", "slots": "Home's list of installed apps",
        "wifi": "Wi-Fi networks and passwords", "rollaway": "the fit of the two screens, Rollaway", "etsy": "Etsy: shop keys, Wi-Fi, tokens", "cartwright": "Cartwright: the AI key",
        "clump": "Clump: a saved game", "tiltw": "Tilt World: a saved game", "groove": "Groove: the lessons done", "tdmaps": "the old Maps' last view",
        "sky": "Sky's settings", "journal": "Field Journal's settings", "decklink": "Deck Link: your name there", "M5GFX": "the screen library's notes", "ssh": "SSH keys", "sshkh": "SSH: computers known"}
PAGE, HEAD, N = 4096, 64, 126
END = {"core1": 0x800000, "core2": 0x610000}   # Core 2's files start there: those stay

def entries(b):
    """(page, index, span, namespace, key, type) of everything written, the namespaces' own entries with namespace 0"""
    for p in range(0, len(b), PAGE):
        if b[p:p + 4] == b"\xff" * 4: continue
        i = 0
        while i < N:
            if b[p + 32 + i // 4] >> (i % 4 * 2) & 3 != 2: i += 1; continue
            e = b[p + HEAD + i * 32:p + HEAD + i * 32 + 32]
            span = max(1, min(e[2], N - i))
            yield p, i, span, e[0], e[8:24].split(b"\0")[0].decode("latin1"), e[24]
            i += span

def names(b): return {v: k for _, _, _, n, k, v in entries(b) if n == 0}

def clean(b, core):
    ns, out = names(b), bytearray(b)
    for p, i, span, n, k, v in entries(b):
        if (k if n == 0 else ns.get(n)) in KEEP[core]: continue
        for j in range(i, i + span):   # marked erased, and really gone
            out[p + 32 + j // 4] &= ~(3 << (j % 4 * 2)) & 255
            out[p + HEAD + j * 32:p + HEAD + j * 32 + 32] = bytes(32)
    # what had been erased before still has its old bytes in it
    for p in range(0, len(b), PAGE):
        if b[p:p + 4] == b"\xff" * 4: continue
        for i in range(N):
            if out[p + 32 + i // 4] >> (i % 4 * 2) & 3 == 0: out[p + HEAD + i * 32:p + HEAD + i * 32 + 32] = bytes(32)
    return bytes(out)

def slot(b):
    """Which slot the bootloader starts, from the two sectors of otadata: 0 the first, 1 the second."""
    best = 0
    for o in (0, 0x1000):
        seq, state, crc = struct.unpack("<I20xII", b[o:o + 32])
        if seq in (0, 0xFFFFFFFF) or state in (3, 4) or crc != binascii.crc32(b[o:o + 4], 0xFFFFFFFF): continue   # 3 invalid, 4 aborted
        best = max(best, seq)
    return (best - 1) % 2 if best else 0

def main(a):
    if a[0] == "slot": print(slot(open(a[1], "rb").read())); return
    if a[:1] == ["list"] and len(a) == 3:
        b = open(a[1], "rb").read(); ns = names(b); got = {}
        for _, _, _, n, k, _ in entries(b):
            if n: got.setdefault(ns.get(n, f"#{n}"), set()).add(k)
        for n in sorted(got):
            if n not in KEEP[a[2]]: print(f"  {n:12} {WHAT.get(n, ', '.join(sorted(got[n])))}")
    elif a[:1] == ["nvs"] and len(a) == 4:
        b = open(a[1], "rb").read()
        if len(b) % PAGE: sys.exit("that isn't a settings partition")
        open(a[2], "wb").write(clean(b, a[3]))
    elif a[:1] == ["spans"] and len(a) == 3:
        size = len(open(a[2], "rb").read()); at = (0x10000 + size + PAGE - 1) // PAGE * PAGE
        print(hex(at), hex(END[a[1]] - at))
    else: sys.exit(__doc__)
if __name__ == "__main__": main(sys.argv[1:])
