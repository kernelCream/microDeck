# Chapter 5 - Loops
LESSONS = (
    ("for loops", (
        ('t', "Loops repeat code. `for` walks through each item of a sequence:\n\n"
              "`for letter in 'abc':`\n`    print(letter)`\n\nThe variable letter becomes "
              "each item in turn."),
        ('ex', "for ch in 'BYTE':\n    print(ch, ord(ch))",
         "ord() gives the number behind a character. Hackers love that (later!)."),
        ('t', "`range()` makes number sequences:\n`range(5)` -> 0,1,2,3,4\n`range(2, 6)` -> 2..5\n"
              "`range(0, 10, 2)` -> 0,2,4,6,8"),
        ('do', "Use a for loop with range() to print the numbers 1 to 10.",
         "uses('for', 'range') and said('1', '10')",
         "for i in range(1, 11): print(i)", "for i in range(1, 11):\n    print(i)"),
        ('q', "How many numbers does range(3, 8) produce?", ("5", "6", "8"), 0,
         "3,4,5,6,7 - the end (8) isn't included."),
    )),
    ("Adding things up", (
        ('t', "A classic pattern: start a total at 0, then add inside a loop. This is called "
              "an accumulator.\n\n`total = 0`\n`for n in range(1, 101):`\n`    total += n`"),
        ('ex', "total = 0\nfor n in range(1, 101):\n    total += n\nprint(total)",
         "Young Gauss supposedly did this in his head. You did it with 3 lines."),
        ('do', "Calculate 1 * 2 * 3 * ... * 10 (10 factorial) with a loop into a variable called fact.",
         "v('fact') == 3628800",
         "fact = 1 (not 0!) then for i in range(1, 11): fact *= i",
         "fact = 1\nfor i in range(1, 11):\n    fact *= i"),
        ('q', "Why start a product at 1 and not 0?", ("Tradition", "Anything times 0 is 0", "Speed"), 1,
         "Multiplying by 0 would wipe everything out."),
    )),
    ("while loops", (
        ('t', "`while` repeats as long as a condition is True:\n\n`n = 3`\n`while n > 0:`\n"
              "`    print(n)`\n`    n -= 1`\n\nForget to change n and it loops forever! "
              "(ESC stops runaway code here.)"),
        ('ex', "n = 5\nwhile n > 0:\n    print('T-minus', n)\n    n -= 1\nprint('Liftoff!')",
         "Use while when you don't know in advance how many times to loop."),
        ('do', "Start x = 1 and keep doubling it in a while loop while x < 1000.",
         "v('x') == 1024 and uses('while')",
         "x = 1, then while x < 1000: x *= 2", "x = 1\nwhile x < 1000:\n    x *= 2"),
        ('q', "while True: ... runs how many times?", ("Once", "Never", "Forever (until break)"), 2,
         "True is always True. Pair it with break to escape."),
    )),
    ("break and continue", (
        ('t', "`break` exits a loop immediately.\n`continue` skips to the next round.\n\n"
              "Brute-force tools break as soon as they find the answer - no point "
              "trying more."),
        ('ex', "for i in range(1, 20):\n    if i % 2 == 0:\n        continue\n    if i > 9:\n        break\n"
               "    print(i)", "continue skipped even numbers, break stopped after 9."),
        ('do', "Find the PIN: loop pin over range(10000) and break when pin * 7 == 61537. "
               "Print the pin you found.",
         "uses('break') and said('8791')",
         "for pin in range(10000): if pin * 7 == 61537: print(pin) and break",
         "for pin in range(10000):\n    if pin * 7 == 61537:\n        print(pin)\n        break"),
        ('t', "You just brute-forced a 4-digit PIN! A computer can try all 10,000 in "
              "milliseconds. That's why real systems lock you out after a few wrong tries."),
        ('q', "continue does what?", ("Ends the loop", "Skips to the next iteration", "Pauses"), 1,
         "It jumps back to the top of the loop for the next item."),
    )),
)
