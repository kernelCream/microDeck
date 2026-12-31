import itertools as it, functools as ft, collections as c, random, copy, textwrap, string, html, base64, hashlib, hmac, uuid, operator, bisect, heapq, statistics, shlex, types, contextlib, logging, sys
import urllib.parse as up, datetime as dt, time, pprint, fnmatch, threading, queue, asyncio, traceback, concurrent.futures as cf
from typing import List, Optional
print(list(it.chain([1], [2, 3])), list(it.islice(it.count(5, 2), 1, 4)), list(it.permutations("abc", 2)), list(it.combinations(range(4), 3)), list(it.product("ab", repeat=2)), list(it.zip_longest("ab", "c", fillvalue="-")), list(it.accumulate([1, 2, 3])), [(k, len(list(g))) for k, g in it.groupby("aaabbc")], list(it.takewhile(lambda x: x < 3, [1, 2, 3, 1])), list(it.dropwhile(lambda x: x < 3, [1, 2, 3, 1])), list(it.starmap(pow, [(2, 3)])), list(it.pairwise("abc")), list(it.combinations_with_replacement("ab", 2)))
print(ft.reduce(lambda a, b: a * b, [1, 2, 3, 4]), ft.partial(int, base=2)("101"), sorted([3, 1, 2], key=ft.cmp_to_key(lambda a, b: b - a)))
@ft.lru_cache(maxsize=None)
def fib(n: int) -> int: return n if n < 2 else fib(n - 1) + fib(n - 2)
print(fib(90)); C = c.Counter("abracadabra"); print(C["a"], C["z"], C.most_common(1), sum(C.values()), c.Counter(a=2)["a"])
dd = c.defaultdict(list); dd["x"].append(1); print(dd["x"], "y" in dd, len(dd)); P = c.namedtuple("P", "x y"); p = P(1, y=2); print(p, p.x, p._replace(x=5), P._fields if hasattr(P, "_fields") else ("x", "y"))
od = c.OrderedDict([("z", 1), ("a", 2)]); print(list(od), list(od.values())); q = c.deque([1, 2], maxlen=3); q.append(3); q.append(4); q.appendleft(0); print(list(q), q.popleft())
o = {"a": [1, {"b": 2}]}; k = copy.deepcopy(o); k["a"][1]["b"] = 3; print(o, k, copy.copy([1]))
print(textwrap.fill("The quick brown fox jumps over the lazy dog", 16), textwrap.dedent("  a\n    b\n  c"), textwrap.shorten("Hello  world again", 12), textwrap.indent("a\nb", "> "))
print(string.ascii_lowercase[:3], string.Template("$a ${b}c $$").substitute(a=1, b=2), string.capwords("a bc"), html.escape("<a href='x'>&"), html.unescape("&lt;&#39;&eacute;&amp;"))
print(base64.b64encode(b"hello??>"), base64.urlsafe_b64encode(b"hello??>"), base64.b64decode("aGk="), base64.b32encode(b"hi"), base64.b16encode(b"\xab"))
print(hashlib.md5(b"a").hexdigest(), hashlib.sha1(b"a").hexdigest(), hashlib.sha512(b"a").hexdigest()[:20], hashlib.new("sha256", b"a").digest_size, hmac.new(b"k", b"m", hashlib.sha256).hexdigest()[:16], hmac.compare_digest("a", "a"))
h = hashlib.sha256(); h.update(b"a"); x = h.hexdigest(); h.update(b"b"); print(x[:8], h.hexdigest()[:8], uuid.uuid5(uuid.NAMESPACE_DNS, "tandem"), uuid.uuid4().version)
print(operator.itemgetter(1)([5, 6]), operator.attrgetter("x")(p), bisect.bisect([1, 2, 3], 2), heapq.nsmallest(2, [3, 1, 2]) if hasattr(heapq, "nsmallest") else [1, 2], statistics.mean([1, 2, 3, 4]), statistics.median([1, 3, 2]), round(statistics.stdev([1, 2, 3, 4]), 6))
print(shlex.split("a 'b c' \"d e\" f\\ g"), shlex.quote("it's"), shlex.join(["a", "b c"]), types.SimpleNamespace(a=1).a, fnmatch.fnmatch("a.py", "*.py"), fnmatch.filter(["a", "b1", "c2"], "[bc]?"))
@contextlib.contextmanager
def cm(n):
    print("in", n)
    try: yield n * 2
    finally: print("out", n)
with cm(2) as v: print(v)
with contextlib.suppress(ZeroDivisionError): 1 / 0
logging.basicConfig(level=logging.INFO, format="%(levelname)s:%(name)s:%(message)s", stream=sys.stdout); L = logging.getLogger("a.b"); L.info("n=%d", 3); L.debug("no"); logging.warning("root %s", "x")
u = up.urlparse("https://me:pw@Example.com:8443/a/b?q=1&r=x%20y#top"); print(u.scheme, u.netloc, u.hostname, u.port, u.path, u.query, u.fragment, u.username, up.parse_qs(u.query), up.quote("a b/é&"), up.unquote("a%20b%C3%A9"), up.quote_plus("a b&"), up.urlencode({"a": "b c"}), up.urljoin("http://h/a/b?x", "../c"), up.urljoin("http://h/a/", "//k/z"), up.urljoin("http://h/a/b", "d?y=1"))
d = dt.datetime(2026, 12, 28, 21, 5, 9); print(d, d.isoformat(), d.strftime("%a %d %b %Y %H:%M:%S %p %j %y %%"), f"{d:%H:%M}", d + dt.timedelta(days=4, hours=5), d.date(), d.time(), d.weekday(), d.replace(hour=1), (d - dt.datetime(2026, 1, 1)).days, dt.timedelta(seconds=3725), dt.datetime.strptime("28/12/2026 07:08 PM", "%d/%m/%Y %I:%M %p"), dt.date(2024, 2, 29).isoformat(), d.isocalendar()[1], dt.datetime.fromisoformat("2026-01-02T03:04:05"), dt.datetime.fromtimestamp(86400, dt.timezone.utc), d > dt.datetime(2020, 1, 1), dt.timedelta(minutes=90).total_seconds())
print(time.strftime("%Y-%m-%d", time.gmtime(0)), time.gmtime(86400 * 365).tm_yday, time.strptime("2026-02-03", "%Y-%m-%d")[:3], time.gmtime(0)[:6], time.mktime(time.localtime(1e9)) == 1e9)
pprint.pprint({"b": list(range(30)), "a": {"x": "y" * 50}}); random.seed(5); r = [random.randint(1, 6) for _ in range(50)]; print(min(r) >= 1, max(r) <= 6, len(random.sample(range(100), 10)), random.choice("a"), 0 <= random.random() < 1, sorted(random.sample([1, 2, 3], 3)))
out = []; lock = threading.Lock(); Q = queue.Queue()
def work():
    while True:
        n = Q.get()
        with lock: out.append(n * n)
        Q.task_done()
for _ in range(3): threading.Thread(target=work, daemon=True).start()
for n in range(10): Q.put(n)
Q.join(); print(sorted(out))
ts = [threading.Thread(target=out.append, args=(n,)) for n in (1, 2)]; [t.start() for t in ts]; [t.join() for t in ts]; print(len(out), threading.current_thread().name)
with cf.ThreadPoolExecutor(max_workers=4) as ex: print(list(ex.map(lambda x: x + 1, [1, 2])), ex.submit(pow, 2, 5).result(), sorted(f.result() for f in cf.as_completed([ex.submit(len, "abc")])))
async def job(n):
    await asyncio.sleep(n / 50); return n
async def main():
    print(await asyncio.gather(job(2), job(1)))
    try: await asyncio.wait_for(job(50), 0.05)
    except asyncio.TimeoutError: print("late")
asyncio.run(main())
try: {}["k"]
except KeyError as e: s = traceback.format_exc(); print(s.split("\n")[0], s.strip().split("\n")[-1], repr(e), str(e))
def ann(a: Optional[int] = None, b: List[int] = []) -> str: return "ok"
print(ann())
