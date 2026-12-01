# Chapter 12 - Secret codes
LESSONS = (
    ("Caesar cipher", (
        ('t', "Julius Caesar shifted each letter by 3: a->d, b->e ... z->c. To code it:\n"
              "1. turn the letter into 0-25: `ord(c) - 97`\n2. add the shift, wrap with `% 26`\n"
              "3. turn it back: `chr(n + 97)`"),
        ('ex', "def caesar(text, shift):\n    out = ''\n    for c in text:\n        if 'a' <= c <= 'z':\n"
               "            out += chr((ord(c) - 97 + shift) % 26 + 97)\n        else:\n            out += c\n    return out\n\n"
               "print(caesar('attack at dawn', 3))\nprint(caesar('dwwdfn dw gdzq', -3))",
         "A negative shift decrypts. Non-letters pass through unchanged."),
        ('do', "Write your own caesar(text, shift) for lowercase letters (keep spaces as-is).",
         "fn('caesar') and call('caesar', 'abc', 3) == 'def' and call('caesar', 'xyz', 3) == 'abc' "
         "and call('caesar', 'a b', 1) == 'b c'",
         "Loop over chars; for a-z use chr((ord(c) - 97 + shift) % 26 + 97)",
         "def caesar(text, shift):\n    out = ''\n    for c in text:\n        if 'a' <= c <= 'z':\n"
         "            out += chr((ord(c) - 97 + shift) % 26 + 97)\n        else:\n            out += c\n    return out"),
        ('q', "Why % 26?", ("To make it faster", "To wrap around after z", "Random"), 1,
         "25 + 3 = 28, and 28 % 26 = 2 -> 'c'. It wraps!"),
    )),
    ("Breaking Caesar", (
        ('t', "Caesar has only 26 possible keys. An attacker just tries them all - a brute-force "
              "attack. Then they look for the one that reads like English."),
        ('ex', "def caesar(t, s):\n    return ''.join(chr((ord(c) - 97 + s) % 26 + 97) if 'a' <= c <= 'z' else c for c in t)\n\n"
               "msg = 'pbqr vf cbjre'\nfor s in range(1, 26):\n    print(s, caesar(msg, -s))",
         "Scroll the output: one line is real English (Fn+[ scrolls)."),
        ('do', "Crack 'wkh fdnh lv d olh': find the shift and store the decoded text in plain.",
         "v('plain') == 'the cake is a lie'",
         "Try caesar('wkh fdnh lv d olh', -s) for different s. It's a small number!",
         "plain = caesar('wkh fdnh lv d olh', -3)"),
        ('q', "How many keys does a Caesar brute force need to try?", ("26", "256", "Millions"), 0,
         "Only 25 real shifts. Modern ciphers have more keys than atoms in the universe."),
    )),
    ("XOR cipher", (
        ('t', "Remember `a ^ k ^ k == a`? XOR every byte with a key and you get a cipher. "
              "Run the same function again to decrypt!\n\n`bytes([b ^ key for b in data])`"),
        ('ex', "def xor(data, key):\n    return bytes([b ^ key for b in data])\n\nsecret = xor(b'meet at noon', 42)\n"
               "print(secret)\nprint(xor(secret, 42))", "Same function encrypts and decrypts."),
        ('do', "Decrypt this with key 42 and store it in plain: bytes([82, 69, 88, 10, 67, 89, 10, 71, 75, 77, 67, 73])",
         "v('plain') in (b'xor is magic', 'xor is magic')",
         "plain = bytes([b ^ 42 for b in data]) where data is that bytes object",
         "data = bytes([82, 69, 88, 10, 67, 89, 10, 71, 75, 77, 67, 73])\nplain = bytes([b ^ 42 for b in data])"),
        ('t', "Single-byte XOR is weak: only 256 keys, easy to brute force. Real crypto (AES) "
              "uses huge keys and many rounds. NEVER invent your own crypto for real secrets!"),
        ('q', "How many possible keys does single-byte XOR have?", ("26", "256", "65536"), 1,
         "A byte has 256 values, so 256 keys - trivial to brute force."),
    )),
    ("Frequency analysis", (
        ('t', "In English, 'e' is the most common letter, then t, a, o... Substitution "
              "ciphers keep these patterns, so counting letters can crack them - no brute "
              "force needed. Codebreakers used this for 1000 years."),
        ('ex', "msg = 'wkh hqhpb nqrzv wkh vbvwhp'\nfreq = {}\nfor c in msg.replace(' ', ''):\n"
               "    freq[c] = freq.get(c, 0) + 1\nprint(sorted(freq.items(), key=lambda kv: -kv[1])[:3])",
         "'h' is the most common - it's probably 'e', so the shift is 3!"),
        ('t', "ROT13 is Caesar with shift 13. Since 13 + 13 = 26, applying it twice gives the "
              "original. It's used online to hide spoilers - not secrets!"),
        ('do', "Write rot13(s) for lowercase text (keep other characters).",
         "fn('rot13') and call('rot13', 'hello') == 'uryyb' and call('rot13', 'uryyb, jbeyq') == 'hello, world'",
         "Same as caesar with shift 13",
         "def rot13(s):\n    return ''.join(chr((ord(c) - 84) % 26 + 97) if 'a' <= c <= 'z' else c for c in s)"),
        ('q', "Most common letter in English text?", ("a", "e", "s"), 1,
         "E! Then T, A, O, I, N."),
    )),
)
