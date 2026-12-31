"""SnakeByte's course: 16 chapters of Python, read, run and tried out in the terminal. The learn command."""
import json
import os
import sys

import _tandem as _t
import snakebyte
from .lessons.index import CHAPTERS

BOLD, DIM, RED, GREEN, YELLOW, BLUE, VIOLET, CYAN, OFF = ("\x1b[%sm" % c for c in ("1", "2", "31", "32", "33", "34", "35", "36", "0"))
_KW = frozenset("False None True and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield".split())
_FILE = os.path.join(os.environ.get("HOME", "/"), ".config", "snakebyte.json")


class Leave(Exception):
    pass


# ---------------------------------------------------------------- how far one is
def _load():
    try:
        with open(_FILE) as f:
            return json.load(f)["stars"]
    except (OSError, ValueError, KeyError):
        return {}


def _save(stars):
    os.makedirs(os.path.dirname(_FILE), exist_ok=True)
    with open(_FILE + ".new", "w") as f:
        json.dump({"stars": stars}, f)
    os.replace(_FILE + ".new", _FILE)


def lessons(ci):
    return getattr(__import__("snakebyte.lessons." + CHAPTERS[ci][0], None, None, ("LESSONS",)), "LESSONS")


# ---------------------------------------------------------------- text
def _colour(s):
    """Python, in colours."""
    o, i, n = "", 0, len(s)
    idc = lambda c: c.isalpha() or c.isdigit() or c == "_"
    while i < n:
        c, j = s[i], i + 1
        if c == "#":
            while j < n and s[j] != "\n":
                j += 1
            o += DIM + s[i:j] + OFF
        elif c in "\"'":
            while j < n and s[j] != c:
                j += 2 if s[j] == "\\" else 1
            j = min(n, j + 1)
            o += GREEN + s[i:j] + OFF
        elif idc(c):
            while j < n and (idc(s[j]) or c.isdigit() and s[j] == "."):
                j += 1
            w = s[i:j]
            k = YELLOW if c.isdigit() else BLUE if w in _KW else VIOLET if s[j : j + 1] == "(" else ""
            o += k + w + OFF if k else w
        else:
            o += c
        i = j
    return o


def _say(text, first="", then=""):
    """Words wrapped to the window; `code` in a colour."""
    cols = max(20, _t.id(5) - 1)
    code = False
    for para in text.split("\n"):
        line, w = first, len(first)
        first = then
        blank = True
        for word in para.split(" "):
            n = len(word) - word.count("`")
            if not blank and w + 1 + n > cols:
                print(line + (OFF if code else ""))
                line, w, blank = then + (CYAN if code else ""), len(then), True
            if not blank:
                line += " "
                w += 1
            while "`" in word:
                a, _, word = word.partition("`")
                code = not code
                line += a + (CYAN if code else OFF)
            line += word
            w += n
            blank = False
        print(line)


def _enter(what="Enter goes on"):
    _t.fdwrite(1, (DIM + what + OFF + " ").encode())
    while True:
        k = _t.key(-1)
        if k in ("\r", "\n", " "):
            break
        if k in ("\x1b", "\x7f", "\x04", "\x03"):
            print()
            raise Leave
    print("\r\x1b[K", end="")


# ---------------------------------------------------------------- running and checking
class Shell:
    def __init__(self):
        import __main__

        self.ns = __main__.__dict__   # where Tab looks for names
        self.mine = set(self.ns)
        self.reset()

    def reset(self):
        for k in list(self.ns):
            if k not in self.mine:
                del self.ns[k]
        for k in snakebyte.__all__:
            self.ns[k] = getattr(snakebyte, k)
        self.ns["print"] = self._print
        self.said = []

    def _print(self, *a, sep=" ", end="\n", file=None, flush=False):
        if file is not None:
            return print(*a, sep=sep, end=end, file=file)
        s = (" " if sep is None else sep).join(str(x) for x in a) + ("\n" if end is None else end)
        self.said.append(s)
        print(s, end="")

    def run(self, src):
        """What a check wants to know about it."""
        self.said = []
        val = err = None
        try:
            try:
                code = compile(src, "<stdin>", "eval")
                expr = True
            except SyntaxError:
                code, expr = compile(src + "\n", "<stdin>", "exec"), False
            if expr:
                val = eval(code, self.ns)
                if val is not None:
                    self.ns["_"] = val
            else:
                exec(code, self.ns)
        except SystemExit:
            pass
        except BaseException as e:
            err = e
        out = "".join(self.said)
        return {"ns": self.ns, "src": src, "res": val, "err": type(err).__name__ if err else None, "why": err, "out": out.rstrip("\n") + ("\n" + repr(val) if val is not None else ""), "allout": out}

    def begin(self, test):
        """Before an exercise: what the example made and the exercise asks for as well goes, or anything would be right."""
        if check(test, self.run("None")):
            for k in test.replace('"', "'").split("'")[1::2]:
                if k in self.ns and k not in self.mine and k not in snakebyte.__all__ and k != "print":
                    del self.ns[k]

    def show(self, c):
        if c["out"] and not c["allout"].endswith("\n") and c["allout"]:
            print()
        if c["res"] is not None:
            print(CYAN + repr(c["res"]) + OFF)
        if c["err"]:
            t = str(c["why"])
            print(RED + c["err"] + (": " + t if t else "") + OFF)
            h = _t.explain(c["err"], t)
            if h:
                _say(DIM + h + OFF)


def check(expr, c):
    ns = c["ns"]

    def call(n, *a):
        try:
            return ns[n](*a)
        except Exception as e:
            return e

    env = dict(c)
    env.update(has=lambda n: n in ns, v=lambda n, d=None: ns.get(n, d), fn=lambda n: callable(ns.get(n)), ok=c["err"] is None, call=call,
               uses=lambda *w: all(x in c["src"] for x in w), said=lambda *w: all(x.lower() in c["out"].lower() for x in w), isa=lambda n, t: isinstance(ns.get(n), t))
    try:
        return bool(eval(expr, env))
    except Exception:
        return False


# ---------------------------------------------------------------- a lesson
def _example(sh, code, note):
    for l in _colour(code).split("\n"):
        print("  " + l)
    if note:
        _say(note)
    _enter("Enter runs it")
    sh.show(sh.run(code))
    print()
    _enter()


def _try(sh, task, test, hint, solution):
    """Stars lost."""
    _say(task, BOLD + "Try it: " + OFF)
    print(DIM + "? a hint, skip goes on, Ctrl D leaves" + OFF)
    sh.begin(test)
    lost = hints = 0
    while True:
        try:
            s = _t.ask()
        except KeyboardInterrupt:
            continue
        if s is None:
            raise Leave
        w = s.strip()
        if not w:
            continue
        if w == "skip":
            return 3
        if w == "?":
            hints += 1
            lost = min(2, hints)
            _say(hint, "Hint: ")
            if hints > 1 and not solution.startswith("#SKIP"):
                for l in _colour(solution).split("\n"):
                    print("  " + l)
            continue
        c = sh.run(s)
        sh.show(c)
        if check(test, c):
            print(GREEN + "Right." + OFF + "\n")
            return lost


def _quiz(q, options, right, why):
    lost = 0
    _say(q, BOLD + "Question: " + OFF)
    for i, o in enumerate(options):
        _say(o, "  %d  " % (i + 1), "     ")
    while True:
        k = _t.key(-1)
        if k in ("\x1b", "\x7f", "\x04", "\x03"):
            raise Leave
        if k in "123456789" and int(k) <= len(options):
            if int(k) - 1 == right:
                _say(why, GREEN + k + " is right. " + OFF)
                print()
                return lost
            lost = 1
            print(YELLOW + k + " isn't it." + OFF)


def lesson(ci, li, sh):
    title, steps = lessons(ci)[li]
    print("\x1b[H\x1b[2J" + BOLD + "%d.%d  %s" % (ci + 1, li + 1, title) + OFF + "\n")
    sh.reset()
    lost = 0
    for i, s in enumerate(steps):
        if s[0] == "t":
            _say(s[1])
            print()
            if i + 1 < len(steps) and steps[i + 1][0] in ("t", "q"):
                _enter()
        elif s[0] == "ex":
            _example(sh, s[1], s[2])
        elif s[0] == "do":
            lost += _try(sh, *s[1:])
        else:
            lost += _quiz(*s[1:])
    return max(1, 3 - lost)


# ---------------------------------------------------------------- the course
def _order():
    return [(c, l) for c in range(len(CHAPTERS)) for l in range(CHAPTERS[c][3])]


def _key(at):
    return "%d.%d" % (at[0] + 1, at[1] + 1)


def _list(stars):
    print("\x1b[H\x1b[2J" + BOLD + "Python, step by step" + OFF)
    wide = _t.id(5) > 58
    for i, c in enumerate(CHAPTERS):
        n = sum(1 for l in range(c[3]) if "%d.%d" % (i + 1, l + 1) in stars)
        print("%s%2d  %-19s%d of %d%s" % (GREEN if n == c[3] else "", i + 1, c[1], n, c[3], OFF) + (DIM + "  " + c[2] + OFF if wide else ""))


def _chapter(ci, stars):
    print("\n" + BOLD + CHAPTERS[ci][1] + OFF)
    for l, (title, _) in enumerate(lessons(ci)):
        k = "%d.%d" % (ci + 1, l + 1)
        print("%5s  %-24s%s" % (k, title, YELLOW + "*" * stars.get(k, 0) + OFF))


def _where(s):
    """5 or 5.2: (chapter, lesson or None)"""
    a, _, b = s.partition(".")
    c = int(a) - 1
    l = int(b) - 1 if b else None
    if not 0 <= c < len(CHAPTERS) or l is not None and not 0 <= l < CHAPTERS[c][3]:
        raise ValueError(s)
    return c, l


def main():
    if len(sys.argv) > 1 and sys.argv[1] in ("-h", "--help"):
        return print("usage: learn [chapter | chapter.lesson]\nA Python course with exercises, from SnakeByte. How far you are is kept.")
    if not (_t.isatty(0) and _t.isatty(1)):
        sys.exit("learn: this needs a terminal")
    stars, order = _load(), _order()
    at = None
    if len(sys.argv) > 1:
        try:
            at = _where(sys.argv[1])
        except ValueError:
            sys.exit("learn: there's no lesson " + sys.argv[1])
    os.makedirs("/tmp/learn", exist_ok=True)   # what the exercises write
    os.chdir("/tmp/learn")
    sh = Shell()
    while True:
        while at is None or at[1] is None:
            new = [a for a in order if _key(a) not in stars]
            go = at and next((a for a in new if a[0] == at[0]), (at[0], 0)) or (new or order)[0]
            if at:
                _chapter(at[0], stars)
            else:
                _list(stars)
            try:
                s = input("Enter: %s. Or a %s, q leaves: " % (_key(go), "lesson" if at else "chapter")).strip()
                if s in ("q", "exit", "exit()", "quit"):
                    return
                if at and s and "." not in s and int(s) <= CHAPTERS[at[0]][3]:
                    s = "%d.%s" % (at[0] + 1, s)
                at = _where(s) if s else go
            except ValueError:
                print("There's no " + s)
            except (EOFError, KeyboardInterrupt):
                return print()
        try:
            n = lesson(at[0], at[1], sh)
            k = _key(at)
            stars[k] = max(n, stars.get(k, 0))
            _save(stars)
            i = order.index(at) + 1
            print(BOLD + "Done. " + OFF + YELLOW + "*" * n + OFF)
            if i == len(order):
                print("That was the last one. You know Python now.")
                at = None
                _enter()
            else:
                at = order[i]
                _enter("Enter: %s %s. Esc: all" % (_key(at), lessons(at[0])[at[1]][0]))
        except (Leave, KeyboardInterrupt):
            at = None
