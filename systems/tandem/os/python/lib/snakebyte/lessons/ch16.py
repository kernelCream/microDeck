# Chapter 16 - Defender mode
LESSONS = (
    ("Log detective", (
        ('t', "Servers write logs of every login attempt. Attackers trying thousands of "
              "passwords leave a trail of failures. Let's write a detector - the core idea "
              "behind tools like fail2ban."),
        ('ex', "LOG = '''FAIL 10.0.0.5\nOK 10.0.0.2\nFAIL 10.0.0.5\nFAIL 10.0.0.9\nFAIL 10.0.0.5\nFAIL 10.0.0.5'''\n"
               "fails = {}\nfor line in LOG.split('\\n'):\n    status, ip = line.split()\n    if status == 'FAIL':\n"
               "        fails[ip] = fails.get(ip, 0) + 1\nprint(fails)",
         "One IP failing again and again = brute-force attack."),
        ('do', "Using the fails dict, make a set called banned of every IP with 3 or more failures.",
         "v('banned') == {'10.0.0.5'}",
         "banned = {ip for ip, n in fails.items() if n >= 3}  (or a loop with .add)",
         "LOG = 'FAIL 10.0.0.5\\nOK 10.0.0.2\\nFAIL 10.0.0.5\\nFAIL 10.0.0.9\\nFAIL 10.0.0.5\\nFAIL 10.0.0.5'\n"
         "fails = {}\nfor line in LOG.split('\\n'):\n    status, ip = line.split()\n    if status == 'FAIL':\n"
         "        fails[ip] = fails.get(ip, 0) + 1\nbanned = set()\nfor ip in fails:\n    if fails[ip] >= 3:\n        banned.add(ip)"),
        ('q', "Many failed logins from one IP suggests...", ("A slow network", "A brute-force attack", "A happy user"), 1,
         "Rate-limiting and banning stop this attack."),
    )),
    ("Never trust input", (
        ('t', "Most hacks start with input the programmer didn't expect: way too long, weird "
              "characters, code instead of data (injection!). Defence: VALIDATE everything. "
              "Allow only what you expect - reject the rest."),
        ('ex', "def safe_name(s):\n    ok = 'abcdefghijklmnopqrstuvwxyz0123456789_'\n    return 0 < len(s) <= 16 and all(c in ok for c in s.lower())\n\n"
               "for s in ['neo', \"x'; DROP TABLE users;--\", 'a' * 40]:\n    print(safe_name(s), s[:20])",
         "An allow-list is safer than trying to block every bad thing."),
        ('do', "Write valid_ip(s): True only for 4 dot-separated numbers each 0-255.",
         "fn('valid_ip') and call('valid_ip', '192.168.1.1') is True and call('valid_ip', '999.1.1.1') is False "
         "and call('valid_ip', '1.2.3') is False and call('valid_ip', 'a.b.c.d') is False and call('valid_ip', '10.0.0.255') is True",
         "parts = s.split('.'); need len 4, each part .isdigit() and int(p) <= 255",
         "def valid_ip(s):\n    parts = s.split('.')\n    if len(parts) != 4:\n        return False\n    for p in parts:\n"
         "        if not p.isdigit() or int(p) > 255:\n            return False\n    return True"),
        ('q', "Best validation strategy?", ("Block known bad input", "Allow only known good input", "Trust the user"), 1,
         "Allow-lists beat block-lists: attackers invent new bad input daily."),
    )),
    ("Spot the phish", (
        ('t', "Phishing links imitate real sites: `paypa1.com`, `login-paypal.com.evil.io`, "
              "`http://` instead of https, or an `@` trick: `https://bank.com@evil.io` actually "
              "goes to evil.io! Code can flag these red flags."),
        ('ex', "def host(url):\n    rest = url.split('://')[-1]\n    rest = rest.split('/')[0]\n    return rest.split('@')[-1]\n\n"
               "for u in ['https://bank.com/login', 'https://bank.com@evil.io/x']:\n    print(host(u))",
         "The real destination is after the @."),
        ('do', "Write suspicious(url) returning True if the url has '@', starts with 'http://', or contains 'login-'.",
         "fn('suspicious') and call('suspicious', 'https://github.com') is False and call('suspicious', 'http://a.com') is True "
         "and call('suspicious', 'https://x.com@y.io') is True and call('suspicious', 'https://login-bank.co') is True",
         "return '@' in url or url.startswith('http://') or 'login-' in url",
         "def suspicious(url):\n    return '@' in url or url.startswith('http://') or 'login-' in url"),
        ('q', "Where does https://google.com@phish.io go?", ("google.com", "phish.io", "Nowhere"), 1,
         "Everything before @ is treated as a username. Sneaky!"),
    )),
    ("Final project: secret vault", (
        ('t', "Final boss! Combine everything: derive a key from a master password with SHA-256, "
              "XOR your secret with that key, and encode it as base64 to store it. (Real "
              "vaults use AES, but the ideas are the same.)"),
        ('ex', "import hashlib, binascii\ndef crypt(pw, data):\n    key = hashlib.sha256(pw.encode()).digest()\n"
               "    return bytes([b ^ key[i % len(key)] for i, b in enumerate(data)])\n\n"
               "box = binascii.b2a_base64(crypt('m4ster', b'wifi pw: hunter2')).strip()\nprint(box)\n"
               "print(crypt('m4ster', binascii.a2b_base64(box)))",
         "Wrong master password = garbage out."),
        ('do', "Write crypt(pw, data) like above, then store crypt('pw', crypt('pw', b'top secret')) in back.",
         "v('back') == b'top secret' and fn('crypt') and call('crypt', 'a', b'xyz') != b'xyz'",
         "key = sha256(pw).digest(); XOR each byte with key[i % len(key)]",
         "import hashlib\ndef crypt(pw, data):\n    key = hashlib.sha256(pw.encode()).digest()\n"
         "    return bytes([b ^ key[i % len(key)] for i, b in enumerate(data)])\n\nback = crypt('pw', crypt('pw', b'top secret'))"),
        ('t', "YOU DID IT! From print('hello') to building a crypto vault. What next?\n"
              "- Play CTFs: picoCTF, OverTheWire (Bandit)\n- TryHackMe and Hack The Box\n"
              "- Learn Linux, networking and full Python on a PC\nStay curious. Stay ethical. "
              "- Byte"),
        ('q', "The golden rule of hacking?", ("Never get caught", "Only hack with permission", "Use Linux"), 1,
         "Ethics and authorisation separate security pros from criminals."),
    )),
)
