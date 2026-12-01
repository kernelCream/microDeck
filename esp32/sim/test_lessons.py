# Validates every lesson: examples must run, challenge solutions must pass their checks.
import sys
sys.path.insert(0, '../../firmware')
from pyos import hal_sim
from pyos.engine import Engine
from pyos.lessons.index import CHAPTERS
from pyos.learn import run_check
import gc


class FakeOS:
    pass


fos = FakeOS()
fos.breaker = hal_sim.Breaker(None, None)
eng = Engine(fos)
only = sys.argv[1:] if len(sys.argv) > 1 else None
fails = 0
total = 0
for ci, ch in enumerate(CHAPTERS):
    if only and ch[0] not in only:
        continue
    mod = __import__('pyos.lessons.' + ch[0], None, None, ('LESSONS',))
    L = mod.LESSONS
    if len(L) != ch[3]:
        print('!! %s: index says %d lessons, file has %d' % (ch[0], ch[3], len(L)))
        fails += 1
    for li, (title, steps) in enumerate(L):
        eng.reset()
        eng.ns['input'] = lambda p='': '21'
        for si, st in enumerate(steps):
            k = st[0]
            tag = '%s %d.%d step %d' % (ch[0], ci + 1, li + 1, si)
            if k not in ('t', 'ex', 'do', 'q'):
                print('!!', tag, 'bad kind', k); fails += 1; continue
            if k == 'q':
                if not (0 <= st[3] < len(st[2])) or len(st) != 5:
                    print('!!', tag, 'bad quiz'); fails += 1
                continue
            if k == 't':
                continue
            code = st[1] if k == 'ex' else st[4]
            if code.startswith('#SKIP') or (k == 'ex' and ('network' in code or 'socket' in code)):
                continue
            out = []
            eng.sink = out.append
            total += 1
            lines = code.split('\n')
            if k == 'do' and len(lines) > 1 and not lines[-1].startswith(' ') and not lines[-2].endswith(':'):
                # the console runs the last top-level line as its own command
                eng.run('\n'.join(lines[:-1]) + '\n')
                out.clear()
                code = lines[-1]
            val, err, expr, _ = eng.run(code + ('\n' if '\n' in code else ''))
            o = ''.join(out)
            if k == 'ex' and err is not None and not code.startswith('#ERR'):
                print('!!', tag, 'example error:', type(err).__name__, err)
                fails += 1
            if k == 'do':
                ctx = {'ns': eng.ns, 'src': code, 'res': val, 'err': type(err).__name__ if err else None,
                       'out': o.rstrip('\n') + ('\n' + repr(val) if (expr and val is not None) else ''),
                       'allout': o}
                if not run_check(st[2], ctx):
                    print('!!', tag, 'solution fails check:', st[2], '| err=', ctx['err'], '| out=', repr(o[:80]))
                    fails += 1
    del sys.modules['pyos.lessons.' + ch[0]]
    gc.collect()
print('checked', total, 'runnable steps;', fails, 'problems')
