# Chapter 4 - Decisions
LESSONS = (
    ("True or False", (
        ('t', "Comparisons give a bool - True or False:\n`==` equal   `!=` not equal\n"
              "`<` `>` `<=` `>=`\n\nCareful: `=` stores a value, `==` asks a question."),
        ('ex', "print(5 > 3)\nprint(2 == 2.0)\nprint('abc' == 'ABC')\nprint(10 != 10)",
         "String comparisons are case-sensitive."),
        ('do', "Check whether 2 ** 8 is equal to 256 using ==.",
         "res is True and '==' in src", "2 ** 8 == 256", "2 ** 8 == 256"),
        ('q', "What is 3 = 3 in Python?", ("True", "False", "A SyntaxError"), 2,
         "Single = is assignment; you can't assign to a number. Use == to compare."),
    )),
    ("if and else", (
        ('t', "`if` runs code only when a condition is True. The code inside is indented "
              "(4 spaces). A colon : starts the block.\n\n`if hp <= 0:`\n`    print('Game over')`\n"
              "`else:`\n`    print('Keep going')`"),
        ('t', "At the prompt, a line ending in : starts a block. The next one is indented for you. "
              "Press ENTER on an empty line to finish and run the whole block. DEL removes "
              "an indent level."),
        ('ex', "hp = 0\nif hp <= 0:\n    print('Game over')\nelse:\n    print('Keep going')",
         "In the Editor you can change hp and run it again with Ctrl R."),
        ('do', "Set pin = 1234. Write an if/else that prints 'Access granted' if pin == 1234, "
               "otherwise 'Denied'.",
         "uses('if', 'else') and said('access granted')",
         "pin = 1234 then: if pin == 1234: (ENTER) print('Access granted') (ENTER, DEL) else: ...",
         "pin = 1234\nif pin == 1234:\n    print('Access granted')\nelse:\n    print('Denied')"),
        ('q', "What groups lines into an if block in Python?", ("{ } braces", "Indentation", "BEGIN/END"), 1,
         "Python uses indentation. Consistent spaces matter!"),
    )),
    ("elif ladders", (
        ('t', "`elif` (else-if) checks more conditions in order. The first True one wins, the "
              "rest are skipped.\n\n`if s >= 90: grade = 'A'`\n`elif s >= 70: grade = 'B'`\n"
              "`else: grade = 'C'`"),
        ('ex', "temp = 31\nif temp > 30:\n    print('Overheating!')\nelif temp > 20:\n    print('Warm')\n"
               "else:\n    print('Cool')", "Only ONE branch runs, even if more are true."),
        ('do', "Write code that sets length = len('hunter2') and prints 'weak' if under 8, "
               "'ok' if under 12, else 'strong'.",
         "uses('elif') and said('weak')",
         "length = len('hunter2') then if length < 8: print('weak') elif length < 12: ...",
         "length = len('hunter2')\nif length < 8:\n    print('weak')\nelif length < 12:\n    print('ok')\nelse:\n    print('strong')"),
        ('q', "x = 15. if x > 10: A, elif x > 5: B. What runs?", ("A only", "A and B", "B only"), 0,
         "The first true condition wins; elif is skipped."),
    )),
    ("and, or, not", (
        ('t', "Combine conditions:\n`and` - both must be True\n`or` - at least one True\n"
              "`not` - flips True/False\n\n`if user == 'admin' and pw == 's3cret':`"),
        ('ex', "age = 16\nhas_ticket = True\nprint(age >= 13 and has_ticket)\nprint(not has_ticket)\n"
               "print(age < 12 or age > 65)", "and/or are how login checks, filters and firewalls make decisions."),
        ('do', "Make user = 'root' and pw = 'toor'. Print 'ALERT' if user is 'root' and pw is 'toor'.",
         "uses('and') and said('alert')",
         "if user == 'root' and pw == 'toor': print('ALERT')",
         "user = 'root'\npw = 'toor'\nif user == 'root' and pw == 'toor':\n    print('ALERT')"),
        ('t', "Fun fact: root/toor was a real default login on some security distros. Default "
              "passwords are one of the most common ways devices get hacked. Always change them!"),
        ('q', "True and not False ->", ("True", "False", "Error"), 0,
         "not False is True, and True and True is True."),
    )),
)
