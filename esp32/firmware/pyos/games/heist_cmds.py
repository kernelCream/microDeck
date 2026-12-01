# SnakeByte OS - Net Heist commands: nmap, curl, wget, ftp, ssh, telnet, crack and a tiny
# remote shell. Mixed into the terminal screen (heist_term.Heist). All hosts are simulated.
import time
from pyos import sfx
from pyos.games.heist import is_ip
from pyos.games.heist_data import WORDLIST, HELP, _sha


class Cmds:
    # ------------------------------------------------------------ commands
    def in_scope(self, args, scan=False):
        """True if every IP in the command is allowed. Out-of-scope = penalty."""
        m = self.m
        for a in args:
            a = a.split('@')[-1]
            if scan and a == m['net']:
                continue
            ip = a.split('/')[0]
            if not is_ip(ip):
                continue
            if ip not in m['scope']:
                self.oos += 1
                sfx.play('error')
                self.os.byte.react('error', time.ticks_ms())
                self.out('bad', '!! OUT OF SCOPE: %s is not in your contract.' % ip)
                self.out('bad', 'In real life that is illegal. (-1 star)')
                return False
        return True

    def host(self, ip, port=None):
        h = self.m['hosts'].get(ip)
        if not h:
            self.out('bad', '%s: no route to host (nothing there)' % ip)
            return None
        if port and port not in h[1]:
            self.out('bad', 'connect to %s port %d: Connection refused' % (ip, port))
            return None
        return h

    def run(self, s):
        a = s.split()
        cmd, args = a[0], a[1:]
        if cmd == 'help':
            return self.out('fg', HELP)
        if cmd == 'clear':
            self.lines = []
            return
        if cmd == 'hint':
            return self.out('warn', self.next_hint())
        if cmd == 'scope':
            m = self.m
            self.out('good', 'IN SCOPE: ' + ', '.join(m['scope']))
            self.out('fg', 'Network scans of %s are OK.' % m['net'])
            return self.out('bad', 'OUT: ' + m['oos'])
        if self.ctx and self.ctx[0] == 'ftp':
            return self.ftp_cmd(cmd, args)
        if self.ctx:
            return self.shell_cmd(cmd, args)
        f = getattr(self, 'c_' + cmd, None)
        if f is None:
            return self.out('bad', '%s: command not found (try help)' % cmd)
        if not self.in_scope(args, cmd == 'nmap'):
            return
        f(args)

    def need(self, args, n, usage):
        if len(args) < n:
            self.out('warn', 'usage: ' + usage)
            return False
        return True

    def c_nmap(self, args):
        if not self.need(args, 1, 'nmap <network or ip>'):
            return
        m = self.m
        t = args[0]
        self.out('dim', 'Starting Nmap scan of %s ...' % t, 400)
        if t == m['net']:
            hs = sorted(m['hosts'], key=lambda ip: int(ip.split('.')[3]))
            self.out('fg', '%d hosts up:' % len(hs), 900)
            for ip in hs:
                tag = '' if ip in m['scope'] else '  OUT OF SCOPE'
                self.out('bad' if tag else 'good', '  %-10s %s%s' % (ip, m['hosts'][ip][0], tag), 250)
            self.out('dim', 'next: port-scan a host, e.g. nmap ' + m['scope'][0], 200)
            return
        h = self.host(t)
        if not h:
            return
        self.out('fg', 'Nmap report for %s (%s)' % (t, h[0]), 700)
        if not h[1]:
            self.out('dim', 'All ports closed. Nothing to attack.', 300)
        else:
            self.out('dim', 'PORT      STATE SERVICE', 100)
        for p in sorted(h[1]):
            self.out('good', '%-9s open  %s' % ('%d/tcp' % p, h[1][p]), 300)

    def _url(self, u):
        ip, sl, path = u.partition('/')
        return ip, '/' + path

    def _page(self, u):
        ip, path = self._url(u)
        if not self.host(ip, 80):
            return None, None
        w = self.m['web']
        for p in (path, path + '/', path.rstrip('/')):
            if ip + p in w:
                return ip, w[ip + p]
        self.out('bad', '404 Not Found: ' + path)
        return None, None

    def c_curl(self, args):
        if self.need(args, 1, 'curl <ip>/<path>'):
            ip, page = self._page(args[0])
            if page is not None:
                self.out('fg', page, 200)

    def c_wget(self, args):
        if self.need(args, 1, 'wget <ip>/<path>'):
            ip, page = self._page(args[0])
            if page is not None:
                name = args[0].rstrip('/').split('/')[-1] or 'index.html'
                if is_ip(name):
                    name = 'index.html'
                self.loot[name] = page
                self.out('dim', 'Connecting to %s:80... 200 OK' % ip, 300)
                self.out('good', "saved '%s' (%d bytes) - try: cat %s" % (name, len(page), name), 300)

    def c_ftp(self, args):
        if not self.need(args, 1, 'ftp <ip>'):
            return
        ip = args[0]
        if not self.host(ip, 21):
            return
        self.out('dim', 'Connected to %s. 220 FTP ready.' % ip, 300)
        if ip in self.m.get('ftp', {}):
            self.out('fg', 'Name: anonymous', 300)
            self.out('warn', '230 Anonymous login OK (no password!)', 300)
            self.out('dim', 'ftp commands: ls  get <file>  cat <file>  bye', 100)
            self.ctx = ('ftp', ip)
        else:
            self.out('bad', '530 Login incorrect.', 300)

    def c_ssh(self, args):
        if not self.need(args, 1, 'ssh user@<ip>'):
            return
        if '@' not in args[0]:
            return self.out('warn', 'Who are you logging in as? ssh user@' + args[0])
        user, ip = args[0].split('@', 1)
        if self.host(ip, 22):
            self.login(ip, user, self.m.get('ssh', {}).get(ip, {}))

    def c_telnet(self, args):
        if not self.need(args, 1, 'telnet <ip>'):
            return
        ip = args[0]
        if self.host(ip, 23):
            self.out('dim', 'Connected to %s. (telnet = NO encryption!)' % ip, 300)
            self.ask = ('login: ', False, lambda u: self.login(ip, u.strip(), self.m.get('telnet', {}).get(ip, {})))

    def login(self, ip, user, users):
        def check(pw):
            if users.get(user) == pw:
                self.fails = 0
                self.ctx = ('sh', ip, user)
                sfx.play('success')
                self.out('good', 'Welcome to %s! You are in as %s.' % (self.m['hosts'][ip][0], user), 300)
                self.out('dim', 'Try: ls, cat <file>, whoami, sudo -l, exit', 100)
            else:
                self.fails += 1
                sfx.play('error')
                self.out('bad', 'Permission denied.', 600)
                if self.fails >= 3:
                    self.out('warn', 'Guessing is slow and noisy. Find the password somewhere!', 100)
        self.ask = ('%s@%s password: ' % (user, ip), True, check)
        self.inp.secret = True

    def c_crack(self, args):
        if not self.need(args, 1, 'crack <file>'):
            return
        data = self.loot.get(args[0])
        if data is None:
            return self.out('bad', 'crack: %s: no such file (download it first)' % args[0])
        self.out('dim', 'Wordlist attack: %d common passwords' % len(WORDLIST), 300)
        for ln in data.split('\n'):
            if ':' not in ln:
                continue
            user, h = ln.split(':', 1)
            self.out('fg', '[*] %s: %s...' % (user, h[:16]), 300)
            for w in WORDLIST:
                if _sha(w) == h:
                    self.out('dim', '    sha256(%s) ... MATCH' % w, 150)
                    self.out('good', '[+] cracked %s : %s' % (user, w), 300)
                    break
                self.out('dim', '    sha256(%s) ... no' % w, 70)
            else:
                self.out('warn', '[-] %s: not in the wordlist. Strong passphrase, nice!' % user, 300)

    def c_ls(self, args):
        self.out('fg', '  '.join(sorted(self.loot)) if self.loot else '(empty - download something with wget)')

    def c_cat(self, args):
        if self.need(args, 1, 'cat <file>'):
            if args[0] in self.loot:
                self.out('fg', self.loot[args[0]])
            else:
                self.out('bad', 'cat: %s: No such file' % args[0])

    def c_whoami(self, args):
        self.out('fg', 'you (a pentester with a signed contract)')

    def c_exit(self, args):
        self.out('dim', 'Press ESC to leave the job.')

    def ftp_cmd(self, cmd, args):
        files = self.m['ftp'][self.ctx[1]]
        if cmd in ('ls', 'dir'):
            for f in sorted(files):
                self.out('fg', '-rw-r--r--  %4d  %s' % (len(files[f]), f))
        elif cmd in ('get', 'cat') and args:
            f = files.get(args[0])
            if f is None:
                return self.out('bad', '550 %s: no such file' % args[0])
            if cmd == 'get':
                self.loot[args[0]] = f
                self.out('good', "226 saved '%s' - read it later with cat" % args[0], 300)
            else:
                self.out('fg', f)
        elif cmd in ('bye', 'exit', 'quit'):
            self.ctx = None
            self.out('dim', '221 Goodbye.')
        else:
            self.out('warn', 'ftp commands: ls  get <file>  cat <file>  bye')

    def shell_cmd(self, cmd, args, root=False):
        _, ip, user = self.ctx
        files = self.m['files'].get(ip, {})
        home = '/root' if root else '/home/' + user

        def path(p):
            return p if p.startswith('/') else home + '/' + p

        if cmd == 'ls':
            d = path(args[0]).rstrip('/') if args else home
            if d.startswith('/root') and not root:
                return self.out('bad', "ls: cannot open '/root': Permission denied")
            fs = [p[len(d) + 1:] for p in files if p.startswith(d + '/')]
            self.out('fg', '  '.join(sorted(fs)) if fs else '(empty)')
        elif cmd == 'cat':
            if not args:
                return self.out('warn', 'usage: cat <file>')
            p = path(args[0])
            if p not in files:
                return self.out('bad', 'cat: %s: No such file' % args[0])
            if p.startswith('/root') and not root:
                return self.out('bad', 'cat: %s: Permission denied' % args[0])
            self.out('fg', files[p])
        elif cmd == 'whoami':
            self.out('fg', 'root' if root else user)
        elif cmd == 'id':
            self.out('fg', 'uid=0(root)' if root else 'uid=1000(%s) groups=%s' % (user, user))
        elif cmd == 'pwd':
            self.out('fg', home)
        elif cmd == 'sudo':
            rule = self.m.get('sudo', {}).get(ip)
            if args[:1] == ['-l']:
                if rule:
                    self.out('fg', 'User %s may run on this host:' % user)
                    self.out('warn', '  ' + rule[0])
                else:
                    self.out('bad', 'Sorry, %s may not run sudo here.' % user)
            elif args and rule and args[0] in rule[1]:
                self.out('dim', '(running as root)')
                self.shell_cmd(args[0], args[1:], True)
            else:
                self.out('bad', '%s is not allowed to run that as root.' % user)
        elif cmd in ('exit', 'logout'):
            self.ctx = None
            self.out('dim', 'Connection to %s closed.' % ip)
        elif cmd in ('nmap', 'ssh', 'curl', 'wget', 'crack', 'telnet', 'ftp'):
            self.out('warn', 'Run %s from your own machine: type exit first.' % cmd)
        else:
            self.out('bad', '%s: command not found' % cmd)
