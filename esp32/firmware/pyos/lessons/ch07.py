# Chapter 7 - Dictionaries & sets
LESSONS = (
    ("Dictionaries", (
        ('t', "A dict maps keys to values, like a phone book:\n\n`user = {'name': 'neo', 'lvl': 7}`\n"
              "`user['name']` -> 'neo'\n\nKeys are usually strings; values can be anything."),
        ('ex', "services = {22: 'ssh', 80: 'http', 443: 'https'}\nprint(services[443])\nprint(len(services))",
         "Real tools map port numbers to services exactly like this."),
        ('do', "Make a dict called me with keys 'name' and 'level' (your name and 1).",
         "isa('me', dict) and 'name' in v('me') and 'level' in v('me')",
         "me = {'name': 'Ada', 'level': 1}", "me = {'name': 'Ada', 'level': 1}"),
        ('q', "d = {'a': 1}. What does d['b'] do?", ("Returns None", "KeyError", "Returns 0"), 1,
         "Missing keys raise KeyError. Use d.get('b') to get None instead."),
    )),
    ("Changing dicts", (
        ('t', "Add or change: `d[key] = value`\nDelete: `del d[key]` or `d.pop(key)`\n"
              "Safe read: `d.get(key, default)`\nCheck: `key in d`"),
        ('ex', "stock = {'apples': 3}\nstock['pears'] = 5\nstock['apples'] += 1\nprint(stock)\n"
               "print(stock.get('kiwis', 0))", "get() with a default avoids KeyErrors."),
        ('do', "Make inv = {} and set inv['potion'] = 3, then add 2 more potions.",
         "v('inv') == {'potion': 5}", "inv['potion'] += 2",
         "inv = {}\ninv['potion'] = 3\ninv['potion'] += 2"),
        ('q', "'x' in {'x': 0} is?", ("True", "False", "0"), 0,
         "in checks the keys, and 'x' is a key (its value doesn't matter)."),
    )),
    ("Looping & counting", (
        ('t', "Loop over a dict with `.items()` to get key and value together:\n\n"
              "`for port, name in services.items():`\n\nCounting things with a dict is a "
              "superpower for analysing data and logs."),
        ('ex', "text = 'the cat and the hat and the bat'\ncounts = {}\nfor w in text.split():\n"
               "    counts[w] = counts.get(w, 0) + 1\nprint(counts)",
         "This word-counter pattern is used everywhere."),
        ('do', "Count each letter in 'mississippi' into a dict called c.",
         "v('c') == {'m': 1, 'i': 4, 's': 4, 'p': 2}",
         "c = {} then for ch in 'mississippi': c[ch] = c.get(ch, 0) + 1",
         "c = {}\nfor ch in 'mississippi':\n    c[ch] = c.get(ch, 0) + 1"),
        ('q', "Which method gives key/value pairs?", (".keys()", ".values()", ".items()"), 2,
         ".items() gives (key, value) tuples."),
    )),
    ("Sets", (
        ('t', "A set is an unordered bag of UNIQUE items: `{1, 2, 3}`\n\n"
              "`set([1, 1, 2])` -> {1, 2}\n`a | b` union, `a & b` both, `a - b` difference.\n"
              "Great for removing duplicates and comparing groups."),
        ('ex', "seen = {'10.0.0.1', '10.0.0.7'}\nnow = {'10.0.0.7', '10.0.0.66'}\nprint('new:', now - seen)\n"
               "print('both:', seen & now)", "Spot the new device on the network!"),
        ('do', "Remove duplicates from [3, 1, 3, 2, 1] using set(), and store the result in u.",
         "v('u') == {1, 2, 3} or sorted(v('u', [])) == [1, 2, 3] and len(v('u')) == 3",
         "u = set([3, 1, 3, 2, 1])", "u = set([3, 1, 3, 2, 1])"),
        ('q', "len({'a', 'b', 'a'}) is?", ("3", "2", "1"), 1,
         "Duplicates vanish in a set."),
    )),
)
