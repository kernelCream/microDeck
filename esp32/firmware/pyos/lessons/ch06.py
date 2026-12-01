# Chapter 6 - Lists
LESSONS = (
    ("Making lists", (
        ('t', "A list holds many values in order, inside square brackets:\n\n"
              "`ports = [22, 80, 443]`\n`ports[0]` -> 22\n`len(ports)` -> 3\n\n"
              "Lists can hold anything: numbers, strings, even other lists."),
        ('ex', "tools = ['nmap', 'wireshark', 'python']\nprint(tools[2])\nprint(tools[-1], len(tools))",
         "Indexing and slicing work just like strings."),
        ('do', "Make a list called primes with the first five primes: 2, 3, 5, 7, 11.",
         "v('primes') == [2, 3, 5, 7, 11]", "primes = [2, 3, 5, 7, 11]", "primes = [2, 3, 5, 7, 11]"),
        ('q', "x = [10, 20, 30]. What is x[1:]?", ("[10]", "[20, 30]", "20"), 1,
         "Slicing a list gives a new list."),
    )),
    ("Changing lists", (
        ('t', "Lists are mutable - you can change them:\n`.append(x)` add to end\n"
              "`.insert(i, x)` add at position\n`.remove(x)` delete a value\n`.pop()` take the "
              "last one out\n`lst[0] = 'new'` replace"),
        ('ex', "inv = ['sword']\ninv.append('shield')\ninv.insert(0, 'map')\ninv[1] = 'laser'\nprint(inv)\n"
               "print(inv.pop(), inv)", "pop() returns the removed item."),
        ('do', "Start with found = [] and append the strings 'flag1' and 'flag2' to it.",
         "v('found') == ['flag1', 'flag2'] and uses('append')",
         "found = [] then found.append('flag1') ...",
         "found = []\nfound.append('flag1')\nfound.append('flag2')"),
        ('ex', "nums = [5, 2, 9, 1]\nnums.sort()\nprint(nums)\nprint(sorted(nums, reverse=True))\n"
               "print(min(nums), max(nums), sum(nums))", "sort() changes the list; sorted() makes a new one."),
        ('q', "a = [1, 2]; a.append([3]). What is len(a)?", ("3", "4", "2"), 0,
         "append adds ONE item - here the list [3] itself."),
    )),
    ("Looping over lists", (
        ('t', "for loops and lists are best friends:\n\n`for p in ports:`\n`    print('scan', p)`\n\n"
              "Need the index too? `enumerate()` gives (index, item) pairs."),
        ('ex', "hosts = ['router', 'laptop', 'fridge']\nfor i, h in enumerate(hosts):\n    print(i, h)",
         "Yes, smart fridges are on networks. Yes, they get hacked."),
        ('do', "Given scores = [70, 95, 40, 88], make a new list high with only scores over 80, "
               "using a loop and append.",
         "v('high') == [95, 88]",
         "high = [] then for s in scores: if s > 80: high.append(s)",
         "scores = [70, 95, 40, 88]\nhigh = []\nfor s in scores:\n    if s > 80:\n        high.append(s)"),
        ('q', "What does enumerate(['a', 'b']) give pairs of?", ("(item, index)", "(index, item)", "(index, length)"), 1,
         "Index first, then the item: (0, 'a'), (1, 'b')."),
    )),
    ("List comprehensions", (
        ('t', "A comprehension builds a list in one line:\n\n`[x * 2 for x in nums]`\n"
              "`[x for x in nums if x > 0]`\n\nRead it as: 'x times 2, for each x in nums'. "
              "Very Pythonic!"),
        ('ex', "print([n * n for n in range(1, 8)])\nprint([c for c in 'h4ck3r' if c.isdigit()])",
         "The if part filters items."),
        ('do', "Use a comprehension to make evens: all even numbers from 0 to 20.",
         "v('evens') == list(range(0, 21, 2)) and uses('for', '[')",
         "evens = [n for n in range(21) if n % 2 == 0]",
         "evens = [n for n in range(21) if n % 2 == 0]"),
        ('t', "Tuples are like lists but can't be changed: `point = (3, 4)`. Use them for "
              "fixed data. You can unpack them: `x, y = point`."),
        ('ex', "point = (3, 4)\nx, y = point\nprint(x, y)\na, b = 1, 2\na, b = b, a\nprint(a, b)",
         "a, b = b, a swaps two variables. Neat trick."),
        ('q', "[c.upper() for c in 'py'] gives?", ("'PY'", "['P', 'Y']", "['py']"), 1,
         "A comprehension always produces a list."),
    )),
)
