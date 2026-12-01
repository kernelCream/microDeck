# Chapter 2 - Variables
LESSONS = (
    ("Naming things", (
        ('t', "A variable is a name that points to a value - like a labelled box.\n\n"
              "`score = 10` puts 10 in a box called score. The `=` means 'store', not 'equals'.\n"
              "Later, just write `score` to use the value."),
        ('ex', "score = 10\nbonus = 5\nprint(score + bonus)", "Names make code readable. "
               "score + bonus is much clearer than 10 + 5."),
        ('do', "Create a variable called name that holds your name (as a string).",
         "isa('name', str) and len(v('name')) > 0",
         "Something like: name = 'Ada'", "name = 'Ada'"),
        ('t', "Rules: names can use letters, digits and _, but can't start with a digit. "
              "They're case-sensitive: `Score` and `score` are different boxes.\n\nGood: "
              "`player_hp`, `x2`. Bad: `2x`, `my-name`."),
        ('q', "Which is a valid variable name?", ("2fast", "top_score", "my-var"), 1,
         "Only letters, digits and _ allowed, and no digit at the start."),
    )),
    ("Changing values", (
        ('t', "Variables can change - that's why they're called variables!\n\n"
              "`lives = 3` then `lives = lives - 1` makes lives 2. Python works out the right "
              "side first, then stores it.\nShortcut: `lives -= 1` does the same."),
        ('ex', "coins = 0\ncoins = coins + 50\ncoins += 25\nprint('coins:', coins)",
         "+= -= *= /= are shortcuts for updating a variable."),
        ('do', "Make a variable xp = 100, then on another line double it using *=",
         "v('xp') == 200 and '*=' in src",
         "Run xp = 100 first, then xp *= 2", "xp = 100\nxp *= 2"),
        ('q', "After a = 5 then a += 3 then a *= 2, what is a?", ("16", "13", "10"), 0,
         "5 + 3 = 8, then 8 * 2 = 16."),
    )),
    ("Types of data", (
        ('t', "Every value has a type:\n`int` whole numbers: 42\n`float` decimals: 3.14\n"
              "`str` text: 'hi'\n`bool` True or False\n\n`type(x)` tells you what x is."),
        ('ex', "print(type(42))\nprint(type(3.14))\nprint(type('42'))\nprint(type(True))",
         "Notice '42' with quotes is a str, not an int!"),
        ('do', "Create a variable pi that holds the float 3.14 and check type(pi).",
         "isa('pi', float)", "pi = 3.14 then type(pi)", "pi = 3.14\ntype(pi)"),
        ('q', "What is type(7 / 2)?", ("int", "float", "str"), 1,
         "Normal division / always gives a float: 3.5."),
    )),
    ("Converting types", (
        ('t', "You can convert between types:\n`int('42')` -> 42\n`str(42)` -> '42'\n"
              "`float('2.5')` -> 2.5\n\nThis matters a lot: text from users or networks "
              "always arrives as strings."),
        ('ex', "age = '15'\nprint(int(age) + 1)\nprint('Age: ' + str(16))",
         "You can't do '15' + 1 - convert first!"),
        ('do', "Turn the string '1337' into a number and add 1 to it.",
         "res == 1338 or '1338' in out", "int('1337') + 1", "int('1337') + 1"),
        ('t', "Some conversions fail: `int('hello')` gives a ValueError. Good programs "
              "expect bad input. Attackers LOVE programs that don't. We'll fix that later!"),
        ('q', "What does str(10) + str(5) give?", ("15", "'105'", "Error"), 1,
         "Both become strings, so + glues them: '105'."),
    )),
    ("Asking questions", (
        ('t', "`input()` asks the user to type something. It ALWAYS returns a string.\n\n"
              "`name = input('Name? ')` shows a prompt, waits for ENTER and stores the answer.\n"
              "On the Cardputer an input bar pops up at the bottom."),
        ('ex', "name = input('Your hacker alias? ')\nprint('Welcome, ' + name)",
         "Type something into the bar and press ENTER."),
        ('do', "Ask for a number with input(), convert it with int() and print it doubled.",
         "uses('input', 'int') and ok",
         "n = int(input('Number? ')) then print(n * 2)",
         "#SKIP needs keyboard"),
        ('q', "input() returns which type?", ("int", "str", "Depends on what you type"), 1,
         "Always str. Even if you type 42 you get '42'."),
    )),
)
