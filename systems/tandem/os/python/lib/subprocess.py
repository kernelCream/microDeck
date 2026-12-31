import _tandem as _t

PIPE, STDOUT, DEVNULL = -1, -2, -3


class SubprocessError(Exception):
    pass


class CalledProcessError(SubprocessError):
    def __init__(self, returncode, cmd, output=None, stderr=None):
        super().__init__(returncode, cmd)
        self.returncode, self.cmd, self.output, self.stdout, self.stderr = returncode, cmd, output, output, stderr

    def __str__(self):
        return "Command '%s' returned non-zero exit status %d." % (self.cmd, self.returncode)


class TimeoutExpired(SubprocessError):
    def __init__(self, cmd, timeout, output=None, stderr=None):
        super().__init__(cmd, timeout)
        self.cmd, self.timeout, self.output, self.stdout, self.stderr = cmd, timeout, output, output, stderr

    def __str__(self):
        return "Command '%s' timed out after %s seconds" % (self.cmd, self.timeout)


class CompletedProcess:
    def __init__(self, args, returncode, stdout=None, stderr=None):
        self.args, self.returncode, self.stdout, self.stderr = args, returncode, stdout, stderr

    def check_returncode(self):
        if self.returncode:
            raise CalledProcessError(self.returncode, self.args, self.stdout, self.stderr)

    def __repr__(self):
        return "CompletedProcess(args=%r, returncode=%d%s%s)" % (
            self.args, self.returncode, "" if self.stdout is None else ", stdout=%r" % self.stdout, "" if self.stderr is None else ", stderr=%r" % self.stderr)


def _line(args, shell, cwd=None, env=None):
    from shlex import quote, join

    if shell:
        c = args if isinstance(args, str) else args[0]
    else:
        v = [args] if isinstance(args, str) else [a if isinstance(a, str) else str(a) for a in args]
        import shutil

        if "/" not in v[0] and not shutil.which(v[0]):
            raise FileNotFoundError(2, "No such file or directory: '%s'" % v[0])
        c = join(v)
    if env is not None:
        c = "env -i " + " ".join([k + "=" + quote(x) for k, x in env.items()]) + " " + ("bash -c " + quote(c) if shell else c)
    if cwd is not None:
        c = "cd " + quote(str(cwd)) + " && " + c
    return c


def run(args, *, stdin=None, input=None, stdout=None, stderr=None, capture_output=False, shell=False, cwd=None, timeout=None, check=False,
        encoding=None, errors=None, text=None, env=None, universal_newlines=None):
    text = text or universal_newlines or encoding
    if capture_output:
        stdout = stderr = PIPE
    if hasattr(stdin, "read"):
        input = stdin.read()
    elif stdin == DEVNULL:
        input = b""
    if isinstance(input, str):
        input = input.encode()
    line = _line(args, shell, cwd, env)
    how = lambda f: 0 if f is None else 2 if f == DEVNULL else 3 if f == STDOUT else 1
    try:
        st, o, e = _t.run(line, input, how(stdout), how(stderr), int(timeout * 1000) or 1 if timeout is not None else 0)
    except TimeoutError:
        raise TimeoutExpired(args, timeout)
    for f, b in ((stdout, o), (stderr, e)):
        if hasattr(f, "write") and b:
            try:
                f.write(b)
            except TypeError:
                f.write(b.decode())
    o = o if stdout == PIPE else None
    e = e if stderr == PIPE else None
    if text:
        o = o.decode() if o is not None else None
        e = e.decode() if e is not None else None
    if check and st:
        raise CalledProcessError(st, args, o, e)
    return CompletedProcess(args, st, o, e)


def call(args, **k):
    return run(args, **k).returncode


def check_call(args, **k):
    return run(args, check=True, **k).returncode


def check_output(args, **k):
    return run(args, stdout=PIPE, check=True, **k).stdout


def getoutput(cmd):
    return getstatusoutput(cmd)[1]


def getstatusoutput(cmd):
    r = run(cmd, shell=True, stdout=PIPE, stderr=STDOUT, text=True)
    return r.returncode, r.stdout[:-1] if r.stdout.endswith("\n") else r.stdout


class Popen:
    def __init__(self, args, bufsize=-1, stdin=None, stdout=None, stderr=None, shell=False, cwd=None, env=None, text=None, universal_newlines=None, encoding=None, **k):
        text = text or universal_newlines or encoding
        self.args, self.returncode = args, None
        self.stdin = self.stdout = self.stderr = None
        ours, kept = [], []

        def end(f, writes):
            if f == PIPE:
                r, w = _t.pipe()
                theirs, mine = (w, r) if writes else (r, w)
                ours.append(theirs)
                return theirs, _t.text_file(mine) if text else mine
            if f == DEVNULL:
                f = open("/dev/null", "wb" if writes else "rb")
                ours.append(f)
            return f if hasattr(f, "fileno") or f is None or hasattr(f, "write") else None, None

        i, self.stdin = end(stdin, False)
        o, self.stdout = end(stdout, True)
        if stderr == STDOUT:
            e = None
        else:
            e, self.stderr = end(stderr, True)
        self.pid = _t.spawn(_line(args, shell, cwd, env), i, o, e, stderr == STDOUT)
        for f in ours:
            f.close()

    def poll(self):
        if self.returncode is None:
            self.returncode = _t.wait(self.pid, True)
        return self.returncode

    def wait(self, timeout=None):
        if timeout is None:
            if self.returncode is None:
                self.returncode = _t.wait(self.pid, False)
            return self.returncode
        t0 = _t.perf_counter()
        while self.poll() is None:
            if _t.perf_counter() - t0 > timeout:
                raise TimeoutExpired(self.args, timeout)
            _t.sleep_ms(20)
        return self.returncode

    def communicate(self, input=None, timeout=None):
        if self.stdin:
            if input:
                self.stdin.write(input)
            self.stdin.close()
        o = self.stdout.read() if self.stdout else None
        e = self.stderr.read() if self.stderr else None
        self.wait(timeout)
        return o, e

    def send_signal(self, s):
        if self.poll() is None:
            _t.kill(self.pid, s)

    def terminate(self):
        self.send_signal(15)

    def kill(self):
        self.send_signal(9)

    def __enter__(self):
        return self

    def __exit__(self, *a):
        for f in (self.stdin, self.stdout, self.stderr):
            if f:
                f.close()
        self.wait()
