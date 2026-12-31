# Chapter 9 - Errors & files
LESSONS = (
    ("Catching errors", (
        ('t', "Crashing is bad - especially for security tools. `try`/`except` catches errors "
              "so your program can react:\n\n`try:`\n`    n = int(text)`\n`except ValueError:`\n"
              "`    print('not a number')`"),
        ('ex', "for text in ['42', 'hello', '7']:\n    try:\n        print(int(text) * 2)\n"
               "    except ValueError:\n        print(text, 'is not a number')",
         "The loop survives the bad input."),
        ('do', "Write safe_div(a, b) that returns a / b, but returns None if b is 0 (catch ZeroDivisionError).",
         "fn('safe_div') and call('safe_div', 6, 3) == 2 and call('safe_div', 1, 0) is None",
         "try: return a / b  except ZeroDivisionError: return None",
         "def safe_div(a, b):\n    try:\n        return a / b\n    except ZeroDivisionError:\n        return None"),
        ('q', "When does the except block run?", ("Always", "Only if an error happens in try", "Never"), 1,
         "except only runs when a matching error is raised in the try block."),
    )),
    ("Raising errors", (
        ('t', "You can raise your own errors to refuse bad data:\n\n`if age < 0:`\n"
              "`    raise ValueError('age must be >= 0')`\n\n`finally:` runs no matter what - "
              "great for cleanup."),
        ('ex', "def withdraw(bal, amt):\n    if amt > bal:\n        raise ValueError('insufficient funds')\n"
               "    return bal - amt\n\ntry:\n    withdraw(10, 50)\nexcept ValueError as e:\n    print('Blocked:', e)",
         "`as e` gives you the error object and its message."),
        ('do', "Write check_port(p) that raises ValueError if p is not between 1 and 65535, else returns p.",
         "fn('check_port') and call('check_port', 80) == 80 and isinstance(call('check_port', 70000), ValueError)"
         " and isinstance(call('check_port', 0), ValueError)",
         "if p < 1 or p > 65535: raise ValueError('bad port')",
         "def check_port(p):\n    if p < 1 or p > 65535:\n        raise ValueError('bad port')\n    return p"),
        ('q', "Valid TCP port numbers range from...", ("0-255", "1-65535", "1-1024"), 1,
         "Ports are 16-bit numbers. 1-1023 are 'well known' ports."),
    )),
    ("Writing files", (
        ('t', "Your microDeck keeps files! Write one:\n\n`with open('notes.txt', 'w') as f:`\n"
              "`    f.write('hello\\n')`\n\n'w' overwrites, 'a' appends. `with` closes the file "
              "for you."),
        ('ex', "with open('log.txt', 'w') as f:\n    f.write('boot ok\\n')\n    f.write('byte awake\\n')\nprint(open('log.txt').read())",
         "Try ls() and cat('log.txt') at the prompt too."),
        ('do', "Write the line 'secret plans' into a file called plans.txt.",
         "'secret plans' in open('plans.txt').read()",
         "with open('plans.txt', 'w') as f: f.write('secret plans')",
         "with open('plans.txt', 'w') as f:\n    f.write('secret plans')"),
        ('q', "Which mode adds to the end of a file?", ("'w'", "'r'", "'a'"), 2,
         "'a' = append. 'w' would wipe the file first!"),
    )),
    ("Reading files", (
        ('t', "Read it back:\n`open(name).read()` whole file\n`for line in open(name):` line by line\n\n"
              "`.strip()` removes the newline at the end of each line."),
        ('ex', "with open('users.txt', 'w') as f:\n    f.write('alice\\nbob\\nmallory\\n')\n"
               "for line in open('users.txt'):\n    print('user:', line.strip())",
         "In security stories, Mallory is always the attacker."),
        ('do', "Read users.txt into a list called users (one name per item, no newlines).",
         "v('users') == ['alice', 'bob', 'mallory']",
         "users = [l.strip() for l in open('users.txt')]",
         "users = [l.strip() for l in open('users.txt')]"),
        ('t', "Tidy up: `import os` then `os.remove('users.txt')` deletes a file. Careful - "
              "there's no recycle bin!"),
        ('q', "What does open('missing.txt') do if the file doesn't exist?", ("Creates it", "FileNotFoundError", "Returns ''"), 1,
         "FileNotFoundError is a kind of OSError, so except OSError catches it too."),
    )),
)
