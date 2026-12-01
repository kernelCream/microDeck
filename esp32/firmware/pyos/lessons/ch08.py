# Chapter 8 - Functions
LESSONS = (
    ("Your own commands", (
        ('t', "A function is a reusable named block of code. Define it with `def`:\n\n"
              "`def greet():`\n`    print('hi!')`\n\nThen call it with `greet()` as often as you "
              "like. You've been CALLING functions all along: print, len, int..."),
        ('ex', "def banner():\n    print('=' * 20)\n    print('  SnakeByte v1.0')\n    print('=' * 20)\n\n"
               "banner()", "Define once, use anywhere."),
        ('do', "Define a function called hello that prints 'Hello!' and then call it.",
         "fn('hello') and said('hello!')",
         "def hello(): (ENTER) print('Hello!') (ENTER ENTER) then hello()",
         "def hello():\n    print('Hello!')\n\nhello()"),
        ('q', "What does def do?", ("Runs code immediately", "Defines a function for later", "Deletes"), 1,
         "The body only runs when you call the function."),
    )),
    ("Inputs and outputs", (
        ('t', "Functions take parameters and give back results with `return`:\n\n"
              "`def area(w, h):`\n`    return w * h`\n\n`area(3, 4)` -> 12. return sends the "
              "value back AND ends the function."),
        ('ex', "def to_f(c):\n    return c * 9 / 5 + 32\n\nprint(to_f(100))\nprint(to_f(-40))",
         "-40 is the same in both. Party trick unlocked."),
        ('do', "Write a function square(n) that RETURNS n * n.",
         "fn('square') and call('square', 7) == 49 and call('square', -3) == 9",
         "def square(n): return n * n", "def square(n):\n    return n * n"),
        ('t', "print vs return: print just SHOWS a value. return HANDS it back so other code "
              "can use it. Functions that return are much more useful."),
        ('q', "def f(): print(5). What is x after x = f()?", ("5", "None", "Error"), 1,
         "f prints 5 but returns nothing, so x is None."),
    )),
    ("Defaults & keywords", (
        ('t', "Parameters can have defaults:\n`def scan(host, port=80):`\n\nCall it as "
              "`scan('pi')` or `scan('pi', 22)` or with keywords: `scan(port=22, host='pi')`."),
        ('ex', "def power(base, exp=2):\n    return base ** exp\n\nprint(power(5))\nprint(power(2, 8))\n"
               "print(power(exp=3, base=2))", "Keyword arguments make calls easy to read."),
        ('do', "Write is_strong(pw, min_len=8) returning True if len(pw) >= min_len.",
         "fn('is_strong') and call('is_strong', 'abc') is False and call('is_strong', 'abcdefgh') is True "
         "and call('is_strong', 'abc', 3) is True",
         "def is_strong(pw, min_len=8): return len(pw) >= min_len",
         "def is_strong(pw, min_len=8):\n    return len(pw) >= min_len"),
        ('q', "def f(a, b=1): return a + b. What is f(5)?", ("5", "6", "Error"), 1,
         "b defaults to 1, so 5 + 1 = 6."),
    )),
    ("Scope, lambda, recursion", (
        ('t', "Variables made inside a function are LOCAL - they vanish when it ends.\n\n"
              "`lambda` makes tiny one-line functions: `double = lambda x: x * 2`.\n"
              "They shine with sorted(): `sorted(users, key=lambda u: u[1])`"),
        ('ex', "pts = [('neo', 50), ('trin', 90), ('morph', 70)]\nprint(sorted(pts, key=lambda p: p[1]))",
         "Sorted by the second item of each tuple."),
        ('t', "Recursion: a function that calls itself. It needs a base case to stop!\n\n"
              "`def fact(n):`\n`    if n <= 1: return 1`\n`    return n * fact(n - 1)`"),
        ('do', "Write a recursive fib(n): fib(0)=0, fib(1)=1, else fib(n-1) + fib(n-2).",
         "fn('fib') and call('fib', 10) == 55 and call('fib', 1) == 1",
         "if n < 2: return n, else return fib(n - 1) + fib(n - 2)",
         "def fib(n):\n    if n < 2:\n        return n\n    return fib(n - 1) + fib(n - 2)"),
        ('q', "A recursive function without a base case...", ("returns 0", "runs forever / crashes", "is faster"), 1,
         "It keeps calling itself until it runs out of stack: RecursionError."),
    )),
)
