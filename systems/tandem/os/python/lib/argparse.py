import os
import sys

SUPPRESS = "==SUPPRESS=="
REMAINDER, OPTIONAL, ZERO_OR_MORE, ONE_OR_MORE = "...", "?", "*", "+"


class ArgumentError(Exception):
    pass


class ArgumentTypeError(Exception):
    pass


class Namespace:
    def __init__(self, **k):
        for a, v in k.items():
            setattr(self, a, v)

    def __contains__(self, k):
        return k in self.__dict__

    def __repr__(self):
        return "Namespace(" + ", ".join(["%s=%r" % x for x in self.__dict__.items()]) + ")"


class HelpFormatter:
    pass


RawTextHelpFormatter = RawDescriptionHelpFormatter = ArgumentDefaultsHelpFormatter = HelpFormatter


class FileType:
    def __init__(self, mode="r", *a, **k):
        self.mode = mode

    def __call__(self, s):
        if s == "-":
            return sys.stdin if "r" in self.mode else sys.stdout
        try:
            return open(s, self.mode)
        except OSError as e:
            raise ArgumentTypeError("can't open '%s': %s" % (s, e))


class _Arg:
    def __init__(self, names, action="store", nargs=None, const=None, default=None, type=None, choices=None, required=False, help=None, metavar=None, dest=None, version=None):
        self.names, self.opt = names, names[0].startswith("-") if names else False
        self.action, self.nargs, self.const, self.default, self.type = action, nargs, const, default, type
        self.choices, self.required, self.help, self.metavar, self.version = choices, required, help, metavar, version
        if dest is None:
            long = [n for n in names if n.startswith("--")]
            dest = (long or names)[0].lstrip("-").replace("-", "_") if self.opt else names[0]
        self.dest = dest
        if action in ("store_true", "store_false"):
            self.const = action == "store_true"
            self.default = not self.const if default is None else default
        self.takes = action in ("store", "append", "extend")

    def value(self):
        m = self.metavar or ("{" + ",".join([str(c) for c in self.choices]) + "}" if self.choices else self.dest.upper() if self.opt else self.dest)
        if isinstance(m, tuple):
            return " ".join(m)
        n = self.nargs
        return m if n is None else "[%s]" % m if n == "?" else "[%s ...]" % m if n == "*" else "%s [%s ...]" % (m, m) if n == "+" else "..." if n == "..." else " ".join([m] * n)

    def convert(self, s):
        v = s
        if self.type:
            try:
                v = self.type(s)
            except ArgumentTypeError as e:
                raise ArgumentError("argument %s: %s" % ("/".join(self.names), e))
            except (ValueError, TypeError):
                raise ArgumentError("argument %s: invalid %s value: '%s'" % ("/".join(self.names), getattr(self.type, "__name__", "value"), s))
        if self.choices is not None and v not in self.choices:
            raise ArgumentError("argument %s: invalid choice: %r (choose from %s)" % ("/".join(self.names), v, ", ".join([repr(c) for c in self.choices])))
        return v


class _Group:
    def __init__(self, p, one=False, required=False):
        self.p, self.one, self.required, self.args = p, one, required, []

    def add_argument(self, *n, **k):
        a = self.p.add_argument(*n, **k)
        self.args.append(a)
        return a


class _Subs:
    def __init__(self, p, dest, required):
        self.p, self.dest, self.required, self.all, self.helps = p, dest, required, {}, []

    def add_parser(self, name, help=None, aliases=(), **k):
        k.setdefault("prog", self.p.prog + " " + name)
        q = ArgumentParser(**k)
        for n in (name,) + tuple(aliases):
            self.all[n] = q
        self.helps.append((name, help or ""))
        return q


class ArgumentParser:
    def __init__(self, prog=None, usage=None, description=None, epilog=None, add_help=True, formatter_class=None, parents=(), **k):
        self.prog = prog or os.path.basename(sys.argv[0] if sys.argv else "") or "python"
        self.usage, self.description, self.epilog = usage, description, epilog
        self._a, self._g, self._s, self._d = [], [], None, {}
        if add_help:
            self.add_argument("-h", "--help", action="help", help="show this help message and exit")
        for p in parents:
            self._a += [a for a in p._a if a.action != "help"]

    def add_argument(self, *names, **k):
        if not names:
            names = (k.pop("dest"),)
        a = _Arg(names, **k)
        self._a.append(a)
        return a

    def add_argument_group(self, *a, **k):
        return _Group(self)

    def add_mutually_exclusive_group(self, required=False):
        g = _Group(self, True, required)
        self._g.append(g)
        return g

    def add_subparsers(self, dest=None, required=False, **k):
        self._s = _Subs(self, dest, required)
        return self._s

    def set_defaults(self, **k):
        self._d.update(k)

    def format_usage(self):
        if self.usage:
            return "usage: " + self.usage.replace("%(prog)s", self.prog) + "\n"
        u = ["usage: " + self.prog]
        flag = lambda a: a.names[0] + (" " + a.value() if a.takes else "")
        told = []
        for a in self._a:
            if a.opt and a.help != SUPPRESS and a not in told:
                g = [g for g in self._g if a in g.args]
                told += g[0].args if g else [a]
                s = " | ".join([flag(b) for b in g[0].args]) if g else flag(a)
                u.append(s if a.required else ("(%s)" if g and g[0].required else "[%s]") % s)
        u += [a.value() for a in self._a if not a.opt]
        if self._s:
            u.append("{" + ",".join([n for n, _ in self._s.helps]) + "} ...")
        return " ".join(u) + "\n"

    def format_help(self):
        t = self.format_usage()
        if self.description:
            t += "\n" + self.description.strip("\n") + "\n"
        for title, opt in (("positional arguments", False), ("options", True)):
            rows = [(", ".join([n + (" " + a.value() if a.takes else "") for n in a.names]) if opt else a.value() if a.choices else str(a.metavar or a.dest), a) for a in self._a if a.opt == opt and a.help != SUPPRESS]
            if not opt and self._s:
                rows += [(n, h) for n, h in self._s.helps]
            if rows:
                t += "\n" + title + ":\n"
            for n, a in rows:
                h = a if isinstance(a, str) else (a.help or "").replace("%(default)s", str(a.default)).replace("%(prog)s", self.prog).replace("%%", "%")
                t += "  " + (n.ljust(20) + "  " + h if len(n) <= 20 or not h else n + "\n" + " " * 24 + h).rstrip() + "\n"
        if self.epilog:
            t += "\n" + self.epilog.strip("\n") + "\n"
        return t

    def print_usage(self, file=None):
        (file or sys.stdout).write(self.format_usage())

    def print_help(self, file=None):
        (file or sys.stdout).write(self.format_help())

    def exit(self, status=0, message=None):
        if message:
            sys.stderr.write(message)
        sys.exit(status)

    def error(self, message):
        self.print_usage(sys.stderr)
        self.exit(2, "%s: error: %s\n" % (self.prog, message))

    def parse_args(self, args=None, namespace=None):
        n, left = self.parse_known_args(args, namespace)
        if left:
            self.error("unrecognized arguments: " + " ".join(left))
        return n

    def parse_known_args(self, args=None, namespace=None):
        try:
            return self._parse(list(sys.argv[1:] if args is None else args), namespace or Namespace())
        except ArgumentError as e:
            self.error(str(e))

    def _find(self, s):
        for a in self._a:
            if s in a.names:
                return a
        if s.startswith("--"):
            m = [a for a in self._a if any([n.startswith(s) for n in a.names])]
            if len(m) > 1:
                raise ArgumentError("ambiguous option: %s could match %s" % (s, ", ".join([a.names[-1] for a in m])))
            return m[0] if m else None

    def _store(self, a, ns, v, name):
        if a.action == "append":
            v = (getattr(ns, a.dest) or []) + [v]
        elif a.action == "extend":
            v = (getattr(ns, a.dest) or []) + v
        setattr(ns, a.dest, v)

    def _parse(self, args, ns):
        for a in self._a:
            if a.action not in ("help", "version") and a.default != SUPPRESS and not hasattr(ns, a.dest):
                d = a.default
                setattr(ns, a.dest, a.convert(d) if isinstance(d, str) and a.type else d)
        for k, v in self._d.items():
            setattr(ns, k, v)
        if self._s and self._s.dest:
            setattr(ns, self._s.dest, None)
        pos = [a for a in self._a if not a.opt]
        seen, left, loose, i, only, went = set(), [], [], 0, False, False

        def isopt(s):
            if only or len(s) < 2 or s[0] != "-":
                return False
            try:
                float(s)
                return self._find(s) is not None
            except ValueError:
                return " " not in s

        while i < len(args):
            s = args[i]
            if s == "--" and not only:
                only = True
                i += 1
                continue
            if not isopt(s):
                if pos and pos[0].nargs == "..." and not loose:
                    loose = args[i:]
                    i = len(args)
                    break
                if self._s and len(loose) >= len(pos):
                    if s not in self._s.all:
                        raise ArgumentError("argument %s: invalid choice: %r (choose from %s)" % (self._s.dest or "command", s, ", ".join([repr(n) for n, _ in self._s.helps])))
                    if self._s.dest:
                        setattr(ns, self._s.dest, s)
                    _, l = self._s.all[s].parse_known_args(args[i + 1 :], ns)
                    left += l
                    went = True
                    break
                loose.append(s)
                i += 1
                continue
            i += 1
            name, eq, given = s.partition("=") if s.startswith("--") else (s, "", "")
            a = self._find(name)
            if a is None and not s.startswith("--") and self._find(s[:2]):
                a, name = self._find(s[:2]), s[:2]   # -p80, -vv
                if a.takes:
                    eq, given = "=", s[2:].lstrip("=")
                else:
                    args.insert(i, "-" + s[2:])
            if a is None:
                left.append(s)
                continue
            seen.add(a.dest)
            if a.action == "help":
                self.print_help()
                self.exit()
            elif a.action == "version":
                print((a.version or "").replace("%(prog)s", self.prog))
                self.exit()
            elif a.action == "count":
                setattr(ns, a.dest, (getattr(ns, a.dest) or 0) + 1)
            elif a.action == "append_const":
                setattr(ns, a.dest, (getattr(ns, a.dest) or []) + [a.const])
            elif not a.takes:
                if eq:
                    raise ArgumentError("argument %s: ignored explicit argument '%s'" % ("/".join(a.names), given))
                setattr(ns, a.dest, a.const)
            else:
                v = [given] if eq else []
                most = {None: 1, "?": 1, "*": 1 << 20, "+": 1 << 20, "...": 1 << 20}.get(a.nargs, a.nargs)
                while not eq and i < len(args) and len(v) < most and not isopt(args[i]) and args[i] != "--":
                    v.append(args[i])
                    i += 1
                if a.nargs is None and not v:
                    raise ArgumentError("argument %s: expected one argument" % "/".join(a.names))
                if a.nargs == "+" and not v:
                    raise ArgumentError("argument %s: expected at least one argument" % "/".join(a.names))
                if isinstance(a.nargs, int) and len(v) != a.nargs:
                    raise ArgumentError("argument %s: expected %d arguments" % ("/".join(a.names), a.nargs))
                v = [a.convert(x) for x in v]
                self._store(a, ns, v[0] if a.nargs is None else (v[0] if v else a.const) if a.nargs == "?" else v, name)
        need = []
        for k, a in enumerate(pos):
            after = sum([0 if b.nargs in ("?", "*", "...") else b.nargs if isinstance(b.nargs, int) else 1 for b in pos[k + 1 :]])
            have = max(0, len(loose) - after)
            n = 1 if a.nargs is None else min(1, have) if a.nargs == "?" else a.nargs if isinstance(a.nargs, int) else have
            if len(loose) < n or (a.nargs == "+" and not have):
                need.append(str(a.metavar or a.dest))
                continue
            v, loose = [a.convert(x) for x in loose[:n]], loose[n:]
            if v or a.nargs in ("...",) or (a.nargs == "*" and a.default is None):
                setattr(ns, a.dest, v[0] if a.nargs in (None, "?") else v)
        need += ["/".join(a.names) for a in self._a if a.opt and a.required and a.dest not in seen]
        if self._s and self._s.required and not went:
            need.append(self._s.dest or "command")
        if need:
            raise ArgumentError("the following arguments are required: " + ", ".join(need))
        for g in self._g:
            got = [a for a in g.args if a.dest in seen]
            if len(got) > 1:
                raise ArgumentError("argument %s: not allowed with argument %s" % ("/".join(got[1].names), "/".join(got[0].names)))
            if g.required and not got:
                raise ArgumentError("one of the arguments %s is required" % " ".join(["/".join(a.names) for a in g.args]))
        return ns, left + loose
