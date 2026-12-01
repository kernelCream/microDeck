# Plays every lesson challenge through the REAL Console screen + Mission flow (like a user typing
# each solution line + ENTER) and verifies the mission completes.
import sys, gc
sys.path.insert(0, '../../firmware')
from pyos import hal_sim, prof
prof.PATH = 'mission_save.json'
from pyos import ui
from pyos.engine import Engine
from pyos.console import Console, Mission
from pyos.learn import run_check, load_chapter
from pyos.lessons.index import CHAPTERS

os_ = ui.OS()
os_.engine = Engine(os_)
os_.history = []
os_.console_seen = True
fails = total = 0
only = sys.argv[1:]
for ci, ch in enumerate(CHAPTERS):
    if only and ch[0] not in only:
        continue
    for li, (title, steps) in enumerate(load_chapter(ci)):
        os_.engine.reset()
        os_.engine.ns['input'] = lambda p='': '21'
        for si, st in enumerate(steps):
            tag = '%d.%d step %d' % (ci + 1, li + 1, si)
            if st[0] == 'ex' and 'network' not in st[1] and 'socket' not in st[1]:
                os_.engine.run(st[1] + ('\n' if '\n' in st[1] else ''))   # like pressing ENTER on an example
            if st[0] != 'do' or st[4].startswith('#'):
                continue
            total += 1
            done = []
            m = Mission(st[1], (lambda chk: (lambda ctx: run_check(chk, ctx)))(st[2]), st[3],
                        lambda m: done.append(1))
            c = Console(os_, m)
            os_.stack = [c]
            # type the solution the way a person would: line by line, ENTER after each,
            # blank line to close blocks (console auto-indents, so we send stripped lines)
            lines = st[4].split('\n')
            for i, ln in enumerate(lines):
                if c.block is not None:
                    # console pre-filled auto-indent; replace with the real indentation
                    c.inp.set(ln)
                else:
                    c.inp.set(ln)
                c.submit()
                nxt = lines[i + 1] if i + 1 < len(lines) else None
                if c.block is not None and (nxt is None or (nxt and not nxt.startswith(' ') and not nxt.startswith(('else', 'elif', 'except', 'finally')))):
                    c.inp.set('')
                    c.submit()          # blank line ends the block
            if c.block is not None:
                c.inp.set(''); c.submit()
            if not m.done:
                fails += 1
                print('!!', tag, ch[1], '|', st[1][:60])
                for k, t in c.lines[-6:]:
                    print('     ', k, t)
    gc.collect()
print('missions checked:', total, 'failed:', fails)
