# Chapter 3 - Strings
LESSONS = (
    ("f-strings", (
        ('t', "Gluing strings with + gets messy. f-strings are the pro way: put an `f` before "
              "the quotes and drop variables inside `{ }`.\n\n`f'Hi {name}, you have {hp} HP'`"),
        ('ex', "name = 'Neo'\nlevel = 7\nprint(f'{name} is level {level}')\nprint(f'2 + 2 = {2 + 2}')",
         "You can even put maths inside the { }."),
        ('do', "Make hp = 42 then print it with an f-string like: HP: 42",
         "uses(\"f'\") and said('42') or uses('f\"') and said('42')",
         "hp = 42 then print(f'HP: {hp}')", "hp = 42\nprint(f'HP: {hp}')"),
        ('ex', "pi = 3.14159\nprint(f'{pi:.2f}')\nprint(f'[{7:>4}]')",
         "After a : you can format: .2f = 2 decimals, >4 = right-align in 4 spaces."),
        ('q', "x = 5. What does f'{x}{x}' give?", ("10", "'55'", "'{x}{x}'"), 1,
         "Each {x} becomes 5, side by side: '55'."),
    )),
    ("Indexing", (
        ('t', "A string is a sequence of characters. Each has a position (index), starting at "
              "0!\n\n`word = 'python'`\n`word[0]` -> 'p'\n`word[5]` -> 'n'\n`word[-1]` -> 'n' "
              "(negative counts from the end)"),
        ('ex', "word = 'SnakeByte'\nprint(word[0], word[5], word[-1])\nprint(len(word))",
         "`len()` gives the length. The last index is always len - 1."),
        ('do', "With s = 'cardputer', get the letter 'p' using an index.",
         "res == 'p' and '[' in src", "Count from 0: c=0 a=1 r=2 d=3 p=4", "s = 'cardputer'\ns[4]"),
        ('q', "s = 'hack'. What is s[-2]?", ("'a'", "'c'", "'k'"), 1,
         "-1 is 'k', -2 is 'c'."),
    )),
    ("Slicing", (
        ('t', "Slices grab a chunk: `s[start:end]` - from start up to (not including) end.\n\n"
              "`'firmware'[0:4]` -> 'firm'\n`s[:3]` first 3 chars\n`s[3:]` everything after "
              "index 3\n`s[-3:]` the last 3"),
        ('ex', "s = 'firmware'\nprint(s[0:4], s[4:])\nprint(s[-3:])\nprint(''.join(reversed(s)))",
         "To reverse a string in MicroPython use `''.join(reversed(s))`. (Desktop Python also "
         "allows `s[::-1]`, but MicroPython keeps strings simple.)"),
        ('do', "Reverse the word 'stressed' (hint: reversed + join).",
         "said('desserts') or res == 'desserts'",
         "''.join(reversed('stressed'))", "''.join(reversed('stressed'))"),
        ('t', "Lists DO support a step in MicroPython: `[1, 2, 3, 4][::2]` -> [1, 3] and "
              "`lst[::-1]` reverses a list. Strings are immutable - slicing always makes a new one."),
        ('q', "What is 'password'[:4]?", ("'pass'", "'word'", "'passw'"), 0,
         "Indexes 0,1,2,3 -> 'pass'. The end index is not included."),
    )),
    ("String powers", (
        ('t', "Strings have built-in methods (functions attached with a dot):\n"
              "`.upper()` `.lower()` `.strip()` remove spaces\n`.replace(a, b)` `.split()` "
              "`.count(x)` `.find(x)` `.startswith(x)`"),
        ('ex', "msg = '  Hello Hacker  '\nprint(msg.strip().upper())\nprint('a,b,c'.split(','))\n"
               "print('banana'.count('a'))", "split() turns a string into a list - super useful "
               "for parsing data."),
        ('do', "Replace every 'e' in 'leet speek' with '3' using .replace()",
         "'l33t sp33k' in out", "'leet speek'.replace('e', '3')", "'leet speek'.replace('e', '3')"),
        ('t', "`in` checks if text appears inside a string:\n`'admin' in 'user=admin'` -> True\n\n"
              "Security tools use exactly this to search logs and traffic for suspicious words."),
        ('ex', "log = 'GET /login.php?user=admin'\nprint('admin' in log)\nprint(log.find('?'))",
         "find() returns the index, or -1 if not found."),
        ('q', "What does 'a-b-c'.split('-') give?", ("'abc'", "['a', 'b', 'c']", "3"), 1,
         "split cuts at each '-' and returns a list of the pieces."),
    )),
)
