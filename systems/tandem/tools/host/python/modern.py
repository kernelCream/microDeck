# Newer Python, and what scripts lean on without saying: the order of dicts, unpacking, dataclasses, enums, JSON.
import json, math, random, sys
from dataclasses import dataclass, field, asdict, astuple, replace, fields
from enum import Enum, IntEnum, Flag, IntFlag, auto, unique
from typing import NamedTuple, List, Dict, Optional, ClassVar
from collections import deque, ChainMap, namedtuple, OrderedDict, Counter, defaultdict
from abc import ABC, abstractmethod
a, b, d = [1, 2], (3, 4), {"x": 1, "y": 2}
print([*a, 9], [0, *a, *b], (*a, 5), {*a, *a} == {1, 2}, {**d, "z": 3}, {"x": 0, **d}, {**d, **{"y": 5}}, [*range(3)], [*"ab", *[]], (*b,))
def f(p, /, q=2, *, r=3, **k): return p, q, r, k
print(f(1), f(1, 5, r=6, s=7), f(*a, **{"r": 8, "t": 9}), (lambda x, /, y: x - y)(5, 3)); x = *a, 7; print(x)
# dicts keep their order, whatever is done to them: against a list of pairs
random.seed(3)
for size in (5, 9, 40, 700, 5000):
    m, order = {}, {}
    seen = []
    for i in range(size * 4):
        k = (i * 7919) % size if i % 3 else str(i % size)
        if i % 5 == 4 and k in m: del m[k]; seen.remove(k)
        else:
            if k not in m: seen.append(k)
            m[k] = i
    assert list(m) == seen and len(m) == len(seen) and all(k in m for k in seen), size
    c = dict(m); assert list(c.items()) == list(m.items()) and c == m
    while len(c) > 3: c.popitem()
    assert list(c) == seen[:3]; c["new"] = 1; assert list(c)[-1] == "new"
    for k in seen[::2]: m.pop(k)
    assert list(m) == seen[1::2]; m.clear(); assert not m; m[1] = 2; assert m == {1: 2}
big = {i: -i for i in range(20000)}; assert big[19999] == -19999 and next(iter(big)) == 0 and sum(big) == 19999 * 10000; del big
def kw(**k): return list(k)
print(kw(z=1, a=2, m=3), {k: v for k, v in zip("cab", range(3))}, dict(b=1, a=2), {"b": 1} | {"a": 2}, OrderedDict([("q", 1)])["q"], Counter("hello").most_common(2), set("a") | {"a"}, list({"a": 1, "b": 2}.items()), {1: "a", True: "b"}, {"a": 1}.setdefault("b", 4))
@dataclass
class Host:
    ip: str
    port: int = 80
    tags: List[str] = field(default_factory=list)
    kind: ClassVar[str] = "host"
    secret: Optional[str] = field(default=None, repr=False)
    def url(self) -> str: return f"http://{self.ip}:{self.port}"
@dataclass(order=True, frozen=True)
class V: major: int; minor: int = 0
@dataclass
class Web(Host): title: str = ""; n: int = field(init=False, default=0)
h = Host("10.0.0.1", tags=["x"]); w = Web("h", 8080, title="t"); w.__post_init__ if hasattr(w, "__post_init__") else None
print(h, h.url(), Host.kind, h == Host("10.0.0.1", 80, ["x"]), h != w, asdict(h), astuple(V(1, 2)), replace(h, port=1).port, [x.name for x in fields(Web)], w, sorted([V(2), V(1, 5), V(1)]), V(1) in {V(1): 0}, Host("a").tags is Host("a").tags)
for bad in (lambda: setattr(V(1), "major", 3), lambda: Host(), lambda: Host("a", nope=1), lambda: Host(1, 2, [], None, 5)):
    try: bad()
    except Exception as e: print(type(e).__name__, end=" ")
class Color(Enum):
    RED = 1; GREEN = 2; ALSO = 1
    def low(self): return self.name.lower()
class Pri(IntEnum): LOW = auto(); HIGH = auto()
class Perm(Flag): R = auto(); W = auto(); X = auto()
class Planet(Enum):
    EARTH = (5.97, 6.37); MARS = (0.64, 3.39)
    def __init__(self, mass, radius): self.mass = mass; self.radius = radius
print(Color.RED, repr(Color.GREEN), Color(2), Color["RED"] is Color.RED, Color.ALSO is Color.RED, [c.name for c in Color], len(Color), Color.RED.low(), Color.RED == 1, Pri.HIGH > Pri.LOW, Pri.HIGH == 2, Pri.LOW + 1, max(Pri).name, f"{Color.RED}", {Color.RED: "r"}[Color(1)], isinstance(Color.RED, Color), Planet.MARS.radius, Planet.EARTH.value, Color.RED in Color)
p = Perm.R | Perm.X; print(Perm.R in p, Perm.W in p, bool(p & Perm.W), p.value, (p ^ Perm.R).name)
try: Color(9)
except ValueError as e: print(e)
class Pt(NamedTuple): x: int; y: int = 5
q = Pt(1); x, y = q; print(q, x + y, q[0], q._replace(x=3), q == (1, 5), len(q), Pt._fields); N = namedtuple("N", "a, b c", defaults=[7, 8]); print(N(1), N._make([1, 2, 3])._asdict(), N(1).index(8), N._fields)
class Shape(ABC):
    kinds = []
    def __init_subclass__(cls, tag=None, **k): super().__init_subclass__(**k); cls.kinds.append((cls.__name__, tag))
    @abstractmethod
    def area(self): ...
class Sq(Shape, tag="s"):
    def area(self): return 4
print(Shape.kinds, Sq().area(), Sq.__name__, Sq.__qualname__, Sq.__doc__)
o = {"b": [1, 2.5, None, True, "é\n\"q\""], "a": {}, "n": {"k": []}, "z": -1e20, 5: "five"}
print(json.dumps(o), json.dumps(o, indent=2, sort_keys=False), json.dumps({"b": 1, "a": 2}, sort_keys=True, separators=(",", ":")), json.dumps("é😀", ensure_ascii=False), json.dumps("é😀"), json.loads(json.dumps(o))["b"], json.loads('{"a": [1, {"b": "\\u00e9"}]}'))
try: json.loads("{bad")
except json.JSONDecodeError as e: print("bad json")
try: json.dumps({1, 2})
except TypeError as e: print(e)
class Enc(json.JSONEncoder):
    def default(self, x): return sorted(x) if isinstance(x, set) else super().default(x)
print(json.dumps({"s": {2, 1}}, cls=Enc), json.dumps([math.inf, 1.0, 10 ** 20]), json.dumps(dict(a=(1, 2)), default=str))
print("hELLO wORLD".swapcase(), "a\tb".expandtabs(4), "hello".translate(str.maketrans("el", "ip", "o")), "A Title".istitle(), "x1".isidentifier(), "1x".isidentifier(), "12".isdecimal(), "Straße".casefold() if 0 else "ok", "{a}-{b}".format_map({"a": 1, "b": 2}), "a,b,c".split(",", maxsplit=1), "a b c".rsplit(" ", maxsplit=1), "É".lower(), "straße я".upper(), "é".isascii())
s, t, v = "héllo wörld", (1, 2, 3, 4, 5), b"abcdef"; print(s[::2], s[::-1], s[-3:0:-2], s[8:2:-1], t[::-1], t[::2], t[4:0:-2], v[::-1], v[1::2], bytearray(v)[::3], [1, 2, 3][::-1], ""[::-1], s[20::-1])
print("é".encode("latin-1"), b"\xe9".decode("latin-1"), b"\xff\xfea".decode("utf-8", errors="ignore"), "é".encode("ascii", "ignore"), "é".encode(encoding="utf-8"), b"\xef\xbb\xbfhi".decode("utf-8-sig"))
print(f"{1234567.891:,.2f}|{-1234.5:12,.1f}|{1e6:,}|{999:,}|{1234567:_}|{0.5:.1%}|{3:03d}|{'é':>3}|{5:<4}|{-5:+d}|{1e-5:g}|{255:08b}|{math.pi!r:.4}|{3.0}|{12345.678:e}")
print((255).bit_length(), int("0x1f", 0), int("101", base=2), (5.0).is_integer(), int.from_bytes(b"\x01\x02", byteorder="little"), round(2.5, ndigits=0), sum([1], start=5), pow(3, -1, 7), ascii("é"), format(3.14159, ".2f"), format(5, "03d"), vars(h)["port"])
print(math.gcd(12, 18, 8), math.lcm(4, 6), math.prod([1, 2, 3]), math.comb(5, 2), math.perm(5, 2), math.isqrt(10 ** 20), math.hypot(3, 4), math.fsum([.1] * 10), math.dist((0, 0), (3, 4)))
Q = deque([1, 2, 3]); Q.rotate(1); Q.extendleft([8, 9]); print(Q, Q.popleft(), len(Q), deque("abc", 2), ChainMap({"a": 1}, {"a": 2, "b": 3})["b"])
def rec(n): return rec(n + 1)
for bad in (lambda: rec(0), lambda: __import__("nope"), lambda: b"\xff".decode(), lambda: "é".encode("ascii"), lambda: f(), lambda: {}[1], lambda: [].pop(), lambda: int([]), lambda: "a".foo, lambda: 1 .x):
    try: bad()
    except Exception as e: print(type(e).__name__, end=" ")
def ub():
    try: print(zz); zz = 1
    except UnboundLocalError: print("unbound")
ub()
if (n := len(a)) > 1: print(f"{n=} {a[0]=}")
r = [(random.randint(0, 9), i) for i in range(500)]; print(sorted(r, key=lambda t: t[0]) == sorted(r), [i for k, i in sorted(r, key=lambda t: t[0], reverse=True)][:0] == [], all(x[0] > y[0] or (x[0] == y[0] and x[1] < y[1]) for x, y in zip(sorted(r, key=lambda t: t[0], reverse=True), sorted(r, key=lambda t: t[0], reverse=True)[1:])), sorted([3, 1, 2.5, -1]), sorted(["b", "a", "C"], key=str.lower))
print(*(x for x in range(3)), sep=",", end=".\n"); print(type(1).__name__, type(h).__name__, type(None).__name__, isinstance(True, int), callable(len), list[int] is not None, dict[str, int] is not None)
class Ctx:
    def __enter__(self): print("in"); return self
    def __exit__(self, *e): print("out", e[0].__name__ if e[0] else None); return True
with Ctx() as c, Ctx(): raise KeyError("x")
def agen(): r = yield from [1, 2]; return r
print(list(agen()), sys.version_info >= (3, 6), __name__)
print(f"{'':─^12}|{'é':═<5}|{'añb':>6}|{'añbcd':.3}|{'ab':^7}|" + "|%-6s|%6s|%.2s|" % ("né", "ü", "éàb"), Counter("aab"), [Counter("a")], str(True + 1), f"{True:>6}|{None!s:>6}|{2.0}|{1e22}|{7.0:8}|{-0.5:08.2f}|{1e6:>12,}")
class Low(dict):
    def __init__(self, *a, **k): super().__init__(*a, **k); self.n = 0
    def __setitem__(self, k, v): self.n += 1; dict.__setitem__(self, k.lower(), v)
    def __getitem__(self, k): return dict.__getitem__(self, k.lower())
    def __contains__(self, k): return super().__contains__(k.lower())
    def __len__(self): return super().__len__() + 10
    def __missing__(self, k): return "?"
L = Low(a=1); L["B"] = 2; print(L["b"], "B" in L, "c" in L, L.n, len(L), L, dict(L), sorted(L), {**L}, isinstance(L, dict))
class Stack(list):
    def push(self, x): list.append(self, x); return self
    def append(self, x): super().append(x * 2)
    def __getitem__(self, i): return ("got", list.__getitem__(self, i))
s = Stack([3]); s.push(1).push(2); s.append(5); print(s, s[0], len(s), list.index(s, 2), sum(s), sorted(s, reverse=True), list.pop(s))
class Name(str):
    def shout(self): return str.upper(self) + "!"
print(Name("bo").shout(), str.join(Name("-"), "ab"))
try: dict.__setitem__([], 1, 2)
except TypeError: print("no")
