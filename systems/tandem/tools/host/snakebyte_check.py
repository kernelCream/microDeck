# Every lesson of SnakeByte's course on Tandem's Python: its examples run, its solutions pass its own checks (tests.sh runs it on the PC's Tandem).
import builtins, sys, os
from snakebyte.lessons.index import CHAPTERS
from snakebyte import learn

os.makedirs("/tmp/learn", exist_ok=True); os.chdir("/tmp/learn")
quiet = builtins.print
sh = learn.Shell()
steps = bad = 0
def oops(*a):
    global bad
    bad += 1
    print("BAD", *a)
learn.print = lambda *a, **k: None   # what the lessons say isn't wanted here
for ci, ch in enumerate(CHAPTERS):
    L = learn.lessons(ci)
    if len(L) != ch[3]: oops(ch[0], "has", len(L), "lessons, the index says", ch[3])
    for li, (title, st) in enumerate(L):
        sh.reset(); sh.ns["input"] = lambda p="": "21"
        for i, s in enumerate(st):
            at = "%d.%d step %d" % (ci + 1, li + 1, i)
            if s[0] == "q":
                if not (len(s) == 5 and 0 <= s[3] < len(s[2])): oops(at, "a question without an answer")
                continue
            if s[0] == "t": continue
            code = s[1] if s[0] == "ex" else s[4]
            if code.startswith("#SKIP") or s[0] == "ex" and ("network" in code or "socket" in code): continue
            steps += 1
            if s[0] == "do": sh.begin(s[2])
            if s[0] == "do" and learn.check(s[2], sh.run("0")): oops(at, "right before anything was typed")
            lines = code.split("\n")
            if s[0] == "do" and len(lines) > 1 and lines[-1][:1] != " " and not lines[-2].endswith(":"):   # typed as two
                sh.run("\n".join(lines[:-1])); code = lines[-1]
            c = sh.run(code)
            if s[0] == "ex" and c["err"] and not code.startswith("#ERR"): oops(at, "example:", c["err"], c["why"])
            if s[0] == "do" and not learn.check(s[2], c): oops(at, "its solution fails:", s[2], c["err"], c["why"], repr(c["out"][:80]))
import network
w = network.WLAN(network.STA_IF); w.active(True)
if not isinstance(w.isconnected(), bool) or len(w.ifconfig()) != 4: oops("network", w.ifconfig())
from snakebyte import *
scr.fill(rgb(10, 10, 40)); scr.circle(120, 67, 40, rgb(255, 0, 200)); scr.text("Hi", 0, 0); scr.text("Big", 100, 60, rgb(1, 2, 3), True); scr.line(-5, -5, 300, 200); scr.rect(1, 1, 9, 9, 0, False); scr.pixel(5, 200)
if scr.buf[0:4800].count(b"\xff\xff") < 3: oops("no letters drawn")
try:
    scr.show(False); oops("a picture without a window")
except OSError: pass
builtins.print("checked", steps, "steps,", bad, "bad")
