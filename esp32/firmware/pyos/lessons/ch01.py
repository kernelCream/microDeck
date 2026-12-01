# Chapter 1 - Hello, Python
# Steps: ('t', text) | ('ex', code, note) | ('do', task, check, hint, solution)
#        ('q', question, options, correct_index, explanation)
LESSONS = (
    ("Your first words", (
        ('t', "Welcome to Python! It's one of the most popular languages on Earth: used for "
              "websites, AI, games and tons of cyber-security tools.\n\nA program is just a list "
              "of instructions. Let's give the computer its first one."),
        ('t', "To make Python show something, use `print()`. Whatever you put inside the "
              "brackets appears on the screen.\n\nText must be wrapped in quotes, like "
              "`'hello'` or `\"hello\"`. Quoted text is called a string."),
        ('ex', "print('Hello, world!')", "This is the most famous line of code ever written. "
               "Press ENTER to run it and see what happens."),
        ('do', "Use print() to make the screen say: Hello, Byte!",
         "uses('print') and said('hello', 'byte')",
         "Type exactly: print('Hello, Byte!') then press ENTER.",
         "print('Hello, Byte!')"),
        ('q', "What does print('3 + 4') show?", ("7", "3 + 4", "An error"), 1,
         "It's in quotes, so Python treats it as text and prints it as-is."),
    )),
    ("Python the calculator", (
        ('t', "Python is an excellent calculator. Without quotes, numbers and maths get "
              "calculated:\n`+` add   `-` subtract\n`*` multiply   `/` divide\n`**` power   "
              "`//` whole division   `%` remainder"),
        ('ex', "print(7 * 6)\nprint(2 ** 10)\nprint(17 // 5, 17 % 5)",
         "`2 ** 10` is 2 to the power of 10. `//` gives the whole part, `%` the remainder."),
        ('t', "In the console you don't even need print() for maths: type `5 + 5` and the "
              "answer appears in cyan. That's the REPL (Read, Eval, Print, Loop) at work."),
        ('do', "How many seconds are in a day? Make Python calculate 60 * 60 * 24.",
         "res == 86400 or '86400' in out",
         "Type 60 * 60 * 24 and press ENTER.", "60 * 60 * 24"),
        ('q', "What is 17 % 5 ?", ("3", "2", "3.4"), 1,
         "% gives the remainder: 17 = 3*5 + 2. Hackers use % all the time (ciphers!)."),
    )),
    ("Text meets numbers", (
        ('t', "Strings can be glued together with `+` and repeated with `*`:\n"
              "`'snake' + 'byte'` -> 'snakebyte'\n`'ha' * 3` -> 'hahaha'\n\nprint() can also "
              "show several things at once, separated by commas."),
        ('ex', "print('Py' + 'thon')\nprint('na' * 8 + ' Batman!')\nprint('Level', 1, 'hacker')",
         "Commas in print() add spaces between the items."),
        ('do', "Print a line of 20 dashes using string repetition (*).",
         "'-' * 20 in out and '*' in src",
         "Multiply a string by a number: print('-' * 20)", "print('-' * 20)"),
        ('q', "What does print('5' + '5') show?", ("10", "55", "Error"), 1,
         "'5' is text, so + glues the strings together instead of adding."),
    )),
    ("Comments and mistakes", (
        ('t', "Anything after a `#` is a comment. Python ignores it - it's a note for humans.\n\n"
              "Mistakes are normal! When Python can't understand you it shows an error in red, "
              "and I'll explain it in yellow. Every pro sees errors daily."),
        ('ex', "# this line is ignored\nprint('comments are for humans')  # me too",
         "Comments help you (and future you) understand code."),
        ('do', "Make an error on purpose! Try: print(hello) without quotes.",
         "err == 'NameError'",
         "Without quotes, Python thinks hello is a variable name it doesn't know.",
         "print(hello)"),
        ('t', "See? A NameError means Python doesn't know that name. Read errors from the "
              "bottom: the last line says WHAT went wrong. That habit will save you hours."),
        ('q', "Which line is a comment?", ("print('#1 fan')", "# print('hi')", "'# hey'"), 1,
         "Only a # outside of quotes starts a comment."),
    )),
)
