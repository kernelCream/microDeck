import re

DEFAULTSECT = "DEFAULT"
_none = object()


class Error(Exception):
    pass


class NoSectionError(Error):
    def __init__(self, s):
        super().__init__("No section: %r" % s)


class NoOptionError(Error):
    def __init__(self, o, s):
        super().__init__("No option %r in section: %r" % (o, s))


class DuplicateSectionError(Error):
    def __init__(self, s):
        super().__init__("Section %r already exists" % s)


class MissingSectionHeaderError(Error):
    pass


class SectionProxy:
    def __init__(self, p, name):
        self._p, self.name = p, name

    def __getitem__(self, k):
        if not self._p.has_option(self.name, k):
            raise KeyError(k)
        return self._p.get(self.name, k)

    def __setitem__(self, k, v):
        self._p.set(self.name, k, v)

    def __delitem__(self, k):
        self._p.remove_option(self.name, k)

    def __contains__(self, k):
        return self._p.has_option(self.name, k)

    def __iter__(self):
        return iter(self._p._all(self.name))

    def __len__(self):
        return len(self._p._all(self.name))

    def __repr__(self):
        return "<Section: %s>" % self.name

    def get(self, k, fallback=None):
        return self._p.get(self.name, k, fallback=fallback)

    def getint(self, k, fallback=None):
        return self._p.getint(self.name, k, fallback=fallback)

    def getfloat(self, k, fallback=None):
        return self._p.getfloat(self.name, k, fallback=fallback)

    def getboolean(self, k, fallback=None):
        return self._p.getboolean(self.name, k, fallback=fallback)

    def keys(self):
        return list(self)

    def items(self):
        return [(k, self[k]) for k in self]

    def values(self):
        return [self[k] for k in self]


class RawConfigParser:
    _expand = False

    def __init__(self, defaults=None, allow_no_value=False, delimiters=("=", ":"), comment_prefixes=("#", ";"), interpolation=_none, strict=True, inline_comment_prefixes=None, **k):
        self._s, self._none, self._cut, self._rem, self._in = {DEFAULTSECT: {}}, allow_no_value, delimiters, tuple(comment_prefixes), inline_comment_prefixes or ()
        if interpolation is None:
            self._expand = False
        for a, v in (defaults or {}).items():
            self._s[DEFAULTSECT][self.optionxform(a)] = str(v)

    def optionxform(self, k):
        return k.lower()

    def _all(self, s):
        d = dict(self._s[s])
        for k, v in self._s[DEFAULTSECT].items():
            d.setdefault(k, v)
        return d

    def read(self, names, encoding=None):
        ok = []
        for n in [names] if isinstance(names, str) or not hasattr(names, "__iter__") else names:
            try:
                with open(n) as f:
                    self.read_file(f)
                ok.append(n)
            except OSError:
                pass
        return ok

    def read_file(self, f, source=None):
        self.read_string("".join([l if l.endswith("\n") else l + "\n" for l in f]))

    def read_dict(self, d, source=None):
        for s, v in d.items():
            self._s.setdefault(s, {})
            for k, x in v.items():
                self.set(s, str(k), str(x))

    def read_string(self, text, source=None):
        at = key = None
        for l in text.split("\n"):
            t = l.strip()
            if not t or t.startswith(self._rem):
                continue
            for c in self._in:
                i = t.find(" " + c)
                if i >= 0:
                    t = t[:i].rstrip()
            if l[0] in " \t" and key and at is not None:
                at[key] = (at[key] or "") + "\n" + t
                continue
            if t[0] == "[" and "]" in t:
                n = t[1 : t.rfind("]")]
                at, key = self._s.setdefault(n, {}), None
                continue
            if at is None:
                raise MissingSectionHeaderError("File contains no section headers.")
            i = min([t.find(c) for c in self._cut if c in t] or [-1])
            if i < 0 and not self._none:
                raise Error("Source contains parsing errors: %r" % t)
            key = self.optionxform((t if i < 0 else t[:i]).strip())
            at[key] = None if i < 0 else t[i + 1 :].strip()

    def sections(self):
        return [s for s in self._s if s != DEFAULTSECT]

    def has_section(self, s):
        return s != DEFAULTSECT and s in self._s

    def add_section(self, s):
        if s in self._s:
            raise DuplicateSectionError(s)
        self._s[s] = {}

    def remove_section(self, s):
        return self._s.pop(s, None) is not None

    def options(self, s):
        if s not in self._s:
            raise NoSectionError(s)
        return list(self._all(s))

    def has_option(self, s, k):
        return s in self._s and self.optionxform(k) in self._all(s)

    def remove_option(self, s, k):
        return self._s[s].pop(self.optionxform(k), _none) is not _none

    def defaults(self):
        return self._s[DEFAULTSECT]

    def get(self, s, k, *, raw=False, vars=None, fallback=_none):
        if s not in self._s:
            if fallback is not _none:
                return fallback
            raise NoSectionError(s)
        d = self._all(s)
        d.update({self.optionxform(a): v for a, v in (vars or {}).items()})
        k = self.optionxform(k)
        if k not in d:
            if fallback is not _none:
                return fallback
            raise NoOptionError(k, s)
        v = d[k]
        for _ in range(10):
            if raw or not self._expand or not v or "%(" not in v:
                break
            v = re.sub(r"%\(([^)]+)\)s", lambda m: d[self.optionxform(m.group(1))] or "", v)
        return v.replace("%%", "%") if self._expand and v and not raw else v

    def _as(self, how, s, k, o):
        v = self.get(s, k, **o)
        return how(v) if isinstance(v, str) else v

    def getint(self, s, k, **o):
        return self._as(int, s, k, o)

    def getfloat(self, s, k, **o):
        return self._as(float, s, k, o)

    def getboolean(self, s, k, **o):
        def b(v):
            v = v.lower()
            if v in ("1", "yes", "true", "on"):
                return True
            if v in ("0", "no", "false", "off"):
                return False
            raise ValueError("Not a boolean: " + v)

        return self._as(b, s, k, o)

    def set(self, s, k, v=None):
        if s not in self._s:
            raise NoSectionError(s)
        self._s[s][self.optionxform(k)] = v

    def items(self, s=None, raw=False):
        if s is None:
            return [(n, self[n]) for n in self._s]
        return [(k, self.get(s, k, raw=raw)) for k in self._all(s)]

    def write(self, f, space_around_delimiters=True):
        eq = " = " if space_around_delimiters else "="
        for s, d in self._s.items():
            if d or s != DEFAULTSECT:
                f.write("[%s]\n" % s)
                for k, v in d.items():
                    f.write(k + ("" if v is None else eq + str(v).replace("\n", "\n\t")) + "\n")
                f.write("\n")

    def __getitem__(self, s):
        if s not in self._s:
            raise KeyError(s)
        return SectionProxy(self, s)

    def __setitem__(self, s, d):
        self._s[s] = {}
        self.read_dict({s: d})

    def __delitem__(self, s):
        del self._s[s]

    def __contains__(self, s):
        return s in self._s

    def __iter__(self):
        return iter(self._s)

    def __len__(self):
        return len(self._s)


class ConfigParser(RawConfigParser):
    _expand = True


SafeConfigParser = ConfigParser
