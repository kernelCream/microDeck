# Chapter 14 - Encoding & data
LESSONS = (
    ("Base64", (
        ('t', "Base64 turns any bytes into safe printable text (A-Z a-z 0-9 + /). It's used "
              "in emails, web tokens and... malware hiding payloads.\n\nIt is NOT encryption: "
              "anyone can decode it."),
        ('ex', "import binascii\nenc = binascii.b2a_base64(b'SnakeByte rocks').strip()\nprint(enc)\n"
               "print(binascii.a2b_base64(enc))", "The = at the end is padding."),
        ('do', "Decode the base64 string 'SGFjayB0aGUgcGxhbmV0' with binascii.a2b_base64.",
         "said('hack the planet') or res == b'Hack the planet'",
         "binascii.a2b_base64('SGFjayB0aGUgcGxhbmV0')",
         "import binascii\nbinascii.a2b_base64('SGFjayB0aGUgcGxhbmV0')"),
        ('q', "Base64 is...", ("Encryption", "An encoding", "A hash"), 1,
         "Encodings change representation; no key is needed to reverse them."),
    )),
    ("Hex dumps", (
        ('t', "Security analysts inspect raw data as a hex dump: offset, hex bytes, and the "
              "printable characters. Let's build one!"),
        ('ex', "def hexdump(data):\n    for i in range(0, len(data), 8):\n        chunk = data[i:i + 8]\n"
               "        hx = ' '.join('%02x' % b for b in chunk)\n        txt = ''.join(chr(b) if 32 <= b < 127 else '.' for b in chunk)\n"
               "        print('%04x %-23s %s' % (i, hx, txt))\n\nhexdump(b'GET /admin HTTP/1.1\\r\\n')",
         "Non-printable bytes show as dots, like in real tools."),
        ('do', "Turn the hex string '4861636b' back into bytes (binascii.unhexlify or bytes.fromhex).",
         "res == b'Hack' or said('hack')",
         "binascii.unhexlify('4861636b')", "import binascii\nbinascii.unhexlify('4861636b')"),
        ('q', "'%02x' % 10 gives?", ("'10'", "'0a'", "'a'"), 1,
         "2-digit hex with a leading zero: 0a."),
    )),
    ("Packing packets", (
        ('t', "Network packets are packed binary structures. The `struct` module packs numbers "
              "into bytes:\n`'>H'` = big-endian 2-byte unsigned int\n`'>B'` = 1 byte\n`'>I'` = 4 bytes\n\n"
              "'>' is network byte order (big-endian)."),
        ('ex', "import struct\nhdr = struct.pack('>HHB', 51000, 443, 6)\nprint(hdr, len(hdr))\n"
               "src, dst, proto = struct.unpack('>HHB', hdr)\nprint(src, dst, proto)",
         "This looks a lot like a mini TCP header: source port, dest port, protocol."),
        ('do', "Pack the port number 443 as 2 big-endian bytes with struct.pack.",
         "res == b'\\x01\\xbb' or v('_') == b'\\x01\\xbb'",
         "struct.pack('>H', 443)", "import struct\nstruct.pack('>H', 443)"),
        ('q', "Big-endian means...", ("Smallest byte first", "Biggest byte first", "Random order"), 1,
         "The most significant byte comes first: 443 = 0x01BB -> 01 bb."),
    )),
    ("Checksums", (
        ('t', "How do you know data wasn't corrupted or tampered with? Checksums! The simplest: "
              "add all bytes, keep the last 8 bits (`% 256`). IP headers, ZIP files and "
              "firmware updates all use checksums (or stronger hashes)."),
        ('ex', "def checksum(data):\n    return sum(data) % 256\n\nmsg = b'transfer $100'\nprint(checksum(msg))\n"
               "print(checksum(b'transfer $900'))", "A changed byte changes the checksum."),
        ('do', "Write checksum(data) that returns sum(data) % 256.",
         "fn('checksum') and call('checksum', b'abc') == 38 and call('checksum', b'') == 0",
         "def checksum(data): return sum(data) % 256",
         "def checksum(data):\n    return sum(data) % 256"),
        ('t', "Simple checksums catch accidents but not attackers - they can fix the sum. "
              "Against tampering you need cryptographic hashes or signatures (HMAC)."),
        ('q', "Can an attacker forge a simple sum checksum?", ("No", "Yes, easily", "Only with a GPU"), 1,
         "They just adjust a byte to make the sum match again."),
    )),
)
