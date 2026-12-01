#!/usr/bin/env python3
"""examples/* -> shared/examples.h (built into the firmware; copied to the SD card on first start)."""
import os
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
names = sorted(os.listdir(os.path.join(ROOT, 'examples')))
out = ['// Made by tools/mkexamples.py: do not edit.', '#pragma once', 'struct Example { const char *name, *text; };',
       'static const Example EXAMPLES[] = {']
for n in names:
    t = open(os.path.join(ROOT, 'examples', n)).read()
    esc = t.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n"\n"')
    out.append('    {"%s", "%s"},' % (n, esc))
out += ['};', 'static const int NEXAMPLES = %d;' % len(names)]
open(os.path.join(ROOT, 'shared', 'examples.h'), 'w').write('\n'.join(out) + '\n')
print(len(names), 'examples')
