# What a script may use of the language: the same must come out of CPython.
import sys, math
print(f"{math.pi:.3f}|{'x':>4}|{'y':<4}|{'z':^5}|{42:06d}|{255:#x}|{1234567.5:,.1f}|{0.25:.0%}|{'a' + 'b'!r}|{-7 // 2}|{-7 % 3}|{2 ** 100}")
print("%5.2f %-4s| %04d %x %s %%" % (3.14159, "ab", 7, 255, [1, "a"]), "{0} {1} {0} {n}".format(1, 2, n=3))
a, *b, c = range(6); print(a, b, c, [*b, a], {**{"k": 1}}, [x * y for x in range(3) for y in range(2) if x])
class Animal:
    count = 0
    def __init__(self, name): self.name = name; Animal.count += 1
    def __repr__(self): return f"{type(self).__name__}({self.name!r})"
    def __eq__(self, o): return self.name == o.name
    def __lt__(self, o): return self.name < o.name
    def __len__(self): return len(self.name)
    def __contains__(self, x): return x in self.name
    def __add__(self, o): return Animal(self.name + o.name)
    def __getitem__(self, i): return self.name[i]
    def __call__(self, *a, **k): return a, k
    def __bool__(self): return True
    @property
    def loud(self): return self.name.upper()
    @loud.setter
    def loud(self, v): self.name = v.lower()
    @classmethod
    def make(cls, n): return cls(n)
    @staticmethod
    def two(): return 2
class Dog(Animal):
    def __init__(self, name, age=3): super().__init__(name); self.age = age
d = Dog.make("rex"); d.loud = "MAX"
print(d, d.loud, len(d), "a" in d, d + Animal("y"), d[1:], d(1, b=2), Dog.two(), isinstance(d, Animal), issubclass(Dog, Animal), Animal.count, sorted([Dog("b"), Dog("a")]), hasattr(d, "age"), getattr(d, "zzz", None))
def gen(n):
    try:
        for i in range(n):
            got = yield i
            if got: print("got", got)
    finally: print("closed")
g = gen(5); print(next(g), g.send("hi"), next(g)); g.close()
def deco(f):
    def w(*a, **k): print("call", a, k); return f(*a, **k)
    return w
@deco
def add(x, y=1, *rest, z=0, **k): return x + y + z + sum(rest)
print(add(1, 2, 3, z=4))
def outer():
    n = 0
    def inner(): nonlocal n; n += 1; return n
    return inner
i = outer(); i(); print(i())
for e in (lambda: 1 / 0, lambda: [][1], lambda: {}["k"], lambda: int("x"), lambda: None.x, lambda: "a" + 1, lambda: undefined, lambda: next(iter([])), lambda: open("/no/such")):
    try: e()
    except Exception as x: print(type(x).__name__, end=" ")
print()
try:
    try: raise ValueError("inner", 1)
    except ValueError as e: raise RuntimeError("outer") from e
except (RuntimeError, KeyError) as e: print(e, e.args)
else: print("no")
finally: print("finally")
try: open("/no/such")
except OSError as e: print(e, e.errno, e.strerror, isinstance(e, FileNotFoundError))
with open("/dev/null") as f, open("/dev/null") as h: print(f.closed)
print(f.closed, [k for k, v in sorted({"b": 2, "a": 1}.items())], {1, 2} | {3}, {1, 2, 3} & {2, 9}, {1, 2} - {1}, frozenset([1]) == {1})
s = "Hello, Wörld"
print(s.upper(), s.lower(), s.split(", "), s.find("W"), s.replace("l", "L", 2), s[::-1], s.startswith("He"), s.encode(), len(s), s.center(20, "*"), "a,b,,c".split(","), " x ".strip() + "|", "-".join("abc"))
print("ab".ljust(5, ".") + "|" + "ab".rjust(5) + "|", "7".zfill(3), "-7".zfill(4), "the big cat".title(), "hELLO".capitalize(), "ab1".isalnum(), "a b".isalnum(), "prefix_x".removeprefix("prefix_"), "x.py".removesuffix(".py"), "a\nb\n".splitlines(), "x=1=2".partition("="), "x=1=2".rpartition("="), "banana".count("an"))
print(bytes([1, 2, 255]), b"ab" + b"c", bytearray(b"xyz")[1], b"abc".hex(), bytes.fromhex("0a ff"), int.from_bytes(b"\x01\x02", "big"), (258).to_bytes(2, "little"), int("ff", 16), bin(10), oct(8), hex(255), chr(8364), ord("é"))
print(round(2.567, 2), round(2.5), abs(-3), divmod(17, 5), min(3, 1, 2), max([1, 5], key=lambda x: -x), sum([.1] * 3), any([0, 1]), all([]), pow(2, 10, 1000), 1e100, 1 / 3, float("inf"), 10 ** 20 // 3, 0.1 + 0.2, 1.0, 1e-7, 123456789.123)
print(list(zip("ab", [1, 2])), list(enumerate("ab", 1)), list(map(str, [1, 2])), list(filter(None, [0, 1, 2])), list(reversed([1, 2, 3])), sorted("hello", reverse=True), sorted([(1, "b"), (1, "a")], key=lambda t: t[1]))
x = 5
while x: 
    x -= 1
    if x == 3: continue
    if x == 1: break
else: print("never")
print(x, (y := 10) + y, 1 < 2 < 3, not 1, None is None, 1 if x else 2, [1, 2, 3][-1], (1,), {}, set(), ())
exec("q = 5"); print(q, eval("q * 2"), math.floor(-1.5), math.gcd(12, 18), math.factorial(20), math.isclose(.1 + .2, .3), math.log2(8), math.hypot(3, 4) if hasattr(math, "hypot") else 5.0)
print(1, 2, sep="-", end="!\n"); print("err", file=sys.stderr); print("flushed", flush=True)
