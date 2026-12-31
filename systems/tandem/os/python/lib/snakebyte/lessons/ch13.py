# Chapter 13 - Hashes & passwords
LESSONS = (
    ("Hash functions", (
        ('t', "A hash turns any data into a fixed-size fingerprint. SHA-256 always gives 32 "
              "bytes. It's ONE-WAY: you can't turn a hash back into the data.\n\nChange one "
              "letter and the hash changes completely (the avalanche effect)."),
        ('ex', "import hashlib, binascii\nfor w in ['hello', 'hellp']:\n    h = hashlib.sha256(w.encode()).digest()\n"
               "    print(w, binascii.hexlify(h).decode()[:24])",
         "MicroPython has no .hexdigest(), so we use binascii.hexlify()."),
        ('do', "Store the SHA-256 hex string of 'snakebyte' in a variable h.",
         "v('h') == __import__('binascii').hexlify(__import__('hashlib').sha256(b'snakebyte').digest()).decode()",
         "h = binascii.hexlify(hashlib.sha256(b'snakebyte').digest()).decode()",
         "import hashlib, binascii\nh = binascii.hexlify(hashlib.sha256(b'snakebyte').digest()).decode()"),
        ('t', "Websites (should!) store password HASHES, not passwords. When you log in, they "
              "hash what you typed and compare. If the database leaks, attackers only get "
              "hashes... in theory."),
        ('q', "Can you 'decrypt' a SHA-256 hash?", ("Yes, with the key", "No, it's one-way", "Only on Linux"), 1,
         "Hashes aren't encryption. You can only guess inputs and compare."),
    )),
    ("Password strength", (
        ('t', "Strong passwords are long and varied. Each extra character multiplies the work "
              "for an attacker.\n\n8 lowercase letters: 26^8 = 200 billion guesses.\n12 mixed "
              "chars: ~10^23. Length beats complexity!"),
        ('ex', "print(26 ** 8)\nprint(94 ** 12)\nprint('days at 1e9/s:', 94 ** 12 // 10 ** 9 // 86400)",
         "94 = printable characters on a keyboard."),
        ('do', "Write strength(pw) that scores 1 point each for: length >= 8, a digit, an "
               "uppercase letter, a symbol (not a letter or digit). Return the score 0-4.",
         "fn('strength') and call('strength', 'abc') == 0 and call('strength', 'password') == 1 "
         "and call('strength', 'P4ssw0rd!') == 4 and call('strength', 'ABCDEFGH1') == 3",
         "Use any(c.isdigit() for c in pw), c.isupper(), and not (c.isalpha() or c.isdigit())",
         "def strength(pw):\n    s = 0\n    if len(pw) >= 8:\n        s += 1\n    if any(c.isdigit() for c in pw):\n        s += 1\n"
         "    if any(c.isupper() for c in pw):\n        s += 1\n    if any(not (c.isalpha() or c.isdigit()) for c in pw):\n        s += 1\n    return s"),
        ('q', "Which is strongest?", ("P@ss1", "correcthorsebatterystaple", "Tr0ub4"), 1,
         "Length wins: 25 random-ish letters beat 5-6 'complex' characters."),
    )),
    ("Cracking a hash", (
        ('t', "Attackers with leaked hashes try a dictionary attack: hash every word in a list "
              "of common passwords and compare. Let's do it on a hash WE made - on our own "
              "data that's legal and educational."),
        ('ex', "import hashlib\ntarget = hashlib.sha256(b'dragon').digest()\nfor w in ['123456', 'qwerty', 'dragon', 'letmein']:\n"
               "    if hashlib.sha256(w.encode()).digest() == target:\n        print('cracked:', w)",
         "'dragon' really is in the top-10 most used passwords. Ugh."),
        ('do', "secret = hashlib.sha256(b'monkey').digest(). Loop over words = ['admin', 'monkey', 'sunshine'] "
               "and store the matching word in found.",
         "v('found') == 'monkey'",
         "for w in words: if hashlib.sha256(w.encode()).digest() == secret: found = w",
         "import hashlib\nsecret = hashlib.sha256(b'monkey').digest()\nwords = ['admin', 'monkey', 'sunshine']\n"
         "for w in words:\n    if hashlib.sha256(w.encode()).digest() == secret:\n        found = w"),
        ('t', "Defences: salts (random data added per user, so identical passwords hash "
              "differently) and SLOW hashes (bcrypt, argon2) that make each guess expensive. "
              "And you: never reuse passwords. Use a password manager."),
        ('q', "Why are common passwords dangerous even when hashed?", ("They're short", "They're in every attack wordlist", "They aren't"), 1,
         "Attackers try the most common passwords first."),
    )),
    ("Salts and secure randomness", (
        ('t', "`random` is predictable - fine for games, terrible for secrets. For security "
              "use `os.urandom(n)`: n bytes of hardware randomness (the ESP32 has a true RNG!)."),
        ('ex', "import os, hashlib, binascii\nsalt = os.urandom(8)\nh = hashlib.sha256(salt + b'hunter2').digest()\n"
               "print('salt', binascii.hexlify(salt).decode())\nprint('hash', binascii.hexlify(h).decode()[:20])",
         "Run it twice: different salt, different hash, same password."),
        ('do', "Write make_token(n) returning a hex string of n random bytes from os.urandom.",
         "fn('make_token') and len(call('make_token', 16)) == 32 and call('make_token', 8) != call('make_token', 8)",
         "return binascii.hexlify(os.urandom(n)).decode()",
         "import os, binascii\ndef make_token(n):\n    return binascii.hexlify(os.urandom(n)).decode()"),
        ('q', "Best source for a password-reset token?", ("random.randint", "os.urandom", "time.time()"), 1,
         "Cryptographically secure randomness is unpredictable."),
    )),
)
