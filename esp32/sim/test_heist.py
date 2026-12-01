# Plays every Net Heist mission through the real terminal screen (typing commands like a user)
# and checks the flag gets captured. Run from sim/scratch with the sim binary.
import sys, time
sys.path.insert(0, '../../firmware')
from pyos import hal_sim, prof
prof.PATH = 'heist_save.json'
from pyos import ui
from pyos.games.heist_term import Heist
from pyos.games.heist_data import MISSIONS

SOLUTIONS = (
    ('nmap 10.0.0.0/24', 'nmap 10.0.0.5', 'ftp 10.0.0.5', 'cat old_backup.txt', 'bye',
     'ssh baker@10.0.0.5', 'croissant42', 'cat flag.txt'),
    ('nmap 10.0.1.20', 'curl 10.0.1.20', 'curl 10.0.1.20/robots.txt', 'curl 10.0.1.20/old-admin',
     'ssh shop@10.0.1.20', 'Sp1derman!', 'cat /root/flag.txt', 'sudo -l', 'sudo cat /root/flag.txt'),
    ('nmap 10.0.2.0/24', 'curl 10.0.2.7', 'curl 10.0.2.7/debug', 'wget 10.0.2.7/debug/hashes.txt',
     'crack hashes.txt', 'ssh zoe@10.0.2.8', 'dragon', 'cat flag.txt'),
    ('nmap 10.0.3.0/24', 'nmap 10.0.3.2', 'curl 10.0.3.2/manual.txt', 'telnet 10.0.3.2', 'admin',
     'admin', 'ls', 'cat flag.txt'),
)

os_ = ui.OS()
fails = 0
for i, sol in enumerate(SOLUTIONS):
    h = Heist(os_, i)
    os_.stack = [h]
    for cmd in sol:
        for ch in cmd:
            h.key(ch)
        h.key('ENTER')
        while h.q:                       # let the queued output play out
            h.tick(time.ticks_add(time.ticks_ms(), 100000))
    ok = h.won and h.oos == 0
    fails += not ok
    print('mission %d %-15s %s stars=%d' % (i + 1, MISSIONS[i]['name'], 'OK' if ok else 'FAIL', h.stars()))
    if not ok:
        for c, ln in h.lines[-14:]:
            print('   ', ln)
# scope check: attacking an out-of-scope host must be refused and cost a star
h = Heist(os_, 0)
for ch in 'nmap 10.0.0.1':
    h.key(ch)
h.key('ENTER')
print('scope violation counted:', h.oos == 1)
fails += h.oos != 1
print('problems:', fails)
