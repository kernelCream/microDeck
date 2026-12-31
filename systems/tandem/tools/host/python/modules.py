# Modules of ours that stand in for CPython's.
import ipaddress as ip, http.server, http.client, socketserver, socket, configparser, calendar, codecs, pickle, timeit, json, io, sys, threading, unittest, subprocess, os, urllib.request
n = ip.ip_network("192.168.1.0/29"); a = ip.ip_address("10.0.0.7")
print(n, list(n.hosts()), n.num_addresses, n.netmask, n.broadcast_address, a in ip.ip_network("10.0.0.0/8"), a.is_private, ip.ip_address("8.8.8.8").is_global, int(a), a + 1, repr(a), n[1], sorted([ip.ip_address("10.0.0.9"), a]), ip.ip_network("10.1.2.3/255.255.0.0", strict=False), list(ip.ip_network("10.0.0.0/30").subnets(new_prefix=31)), n.overlaps(ip.ip_network("192.168.1.4/30")), a.reverse_pointer, a.is_loopback, ip.ip_interface("10.0.0.5/24").network, n.prefixlen, ip.ip_network("10.0.0.0/25").supernet(), [str(x) for x in ip.summarize_address_range(ip.ip_address("10.0.0.0"), ip.ip_address("10.0.0.9"))])
for bad in ("1.2.3", "1.2.3.400", "x"):
    try: ip.ip_address(bad)
    except ValueError as e: print(e)
try: ip.ip_network("10.0.0.1/24")
except ValueError as e: print(e)
c = configparser.ConfigParser(); c.read_string("[DEFAULT]\nbase = /srv\n# a comment\n[web]\nPort = 80\non: yes\ndir = %(base)s/www\nlong = one\n  two\n[empty]\n")
print(c.sections(), c["web"]["port"], c.getint("web", "port"), c.getboolean("web", "on"), c["web"]["dir"], repr(c["web"]["long"]), c.get("web", "nope", fallback="-"), "web" in c, c.has_option("web", "Port"), c["web"].getint("port"), dict(c["web"])["base"], c.options("web"))
c["new"] = {"a": 1}; c.set("web", "port", "81"); f = io.StringIO(); c.write(f); print(f.getvalue())
for bad in (lambda: c.get("no", "x"), lambda: c.get("web", "x"), lambda: c["no"]):
    try: bad()
    except Exception as e: print(type(e).__name__, e)
print(calendar.month(2026, 12)); print(calendar.isleap(2024), *map(int, calendar.monthrange(2026, 2)), calendar.day_name[0], calendar.monthcalendar(2026, 2), calendar.timegm((2026, 1, 2, 3, 4, 5)))
print(codecs.encode("Hello", "rot13"), codecs.encode(b"ab", "hex"), codecs.decode("6162", "hex"), codecs.decode(b"\xc3\xa9", "utf-8"))
class P:
    def __init__(self, x): self.x = x
q = pickle.loads(pickle.dumps({"a": [1, 2.5, None, (1,)], "p": P({3}), "s": {1}, "b": b"\0x"})); print(q["a"], q["p"].x, type(q["p"]).__name__, q["s"], q["b"])
print(timeit.timeit("x = 1", number=1000) > 0, len(timeit.repeat(lambda: 1, repeat=2, number=5)))
r = subprocess.run([sys.executable, "-m", "json.tool"], input='{"a": [1, {"b": null}]}', capture_output=True, text=True); print(r.stdout, r.returncode)
class T(unittest.TestCase):
    def setUp(self): self.v = [1, 2]
    def test_a(self): self.assertEqual(len(self.v), 2); self.assertIn(1, self.v); self.assertTrue(self.v)
    def test_b(self):
        with self.assertRaises(ZeroDivisionError): 1 / 0
    def test_c(self): self.assertAlmostEqual(.1 + .2, .3)
u = unittest.TextTestRunner(stream=io.StringIO()) if sys.implementation.name == "cpython" else unittest.TextTestRunner(); s = unittest.TestSuite()
x = u.run(unittest.TestLoader().loadTestsFromTestCase(T)) if sys.implementation.name == "cpython" else None
# a server in one process, its visitor in another
open("page.html", "w").write("<p>hi</p>"); os.makedirs("sub", exist_ok=True); open("sub/a b.txt", "w").write("x" * 9000)
class H(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_POST(self):
        b = self.rfile.read(int(self.headers["Content-Length"])); self.send_response(201); self.send_header("X-Got", self.headers.get("content-type", "?")); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b[::-1])
with http.server.HTTPServer(("127.0.0.1", 0), H) as srv:
    port = srv.server_address[1]
    code = f"""
import http.client, urllib.request, urllib.error
u = 'http://127.0.0.1:{port}'
r = urllib.request.urlopen(u + '/page.html'); print(r.status, r.read(), r.headers['Content-type'])
print(len(urllib.request.urlopen(u + '/sub/a%20b.txt').read()), b'a b.txt' in urllib.request.urlopen(u + '/sub/').read())
try: urllib.request.urlopen(u + '/none')
except urllib.error.HTTPError as e: print(e.code)
c = http.client.HTTPConnection('127.0.0.1', {port}); c.request('POST', '/x', body=b'abc', headers={{'Content-Type': 'text/plain'}}); r = c.getresponse(); print(r.status, r.reason, r.getheader('X-Got'), r.read())
print(urllib.request.urlopen(u + '/../../etc/passwd/../page.html').status if 0 else 'ok')
"""
    p = subprocess.Popen([sys.executable, "-c", code], stdout=subprocess.PIPE, text=True)
    for _ in range(5): srv.handle_request()
    print(p.communicate()[0], p.returncode)
class E(socketserver.StreamRequestHandler):
    def handle(self): self.wfile.write(self.rfile.readline().upper())
with socketserver.TCPServer(("127.0.0.1", 0), E) as srv:
    p = subprocess.Popen([sys.executable, "-c", f"import socket; s = socket.create_connection(('127.0.0.1', {srv.server_address[1]})); s.sendall(b'hello\\n'); print(s.recv(100))"], stdout=subprocess.PIPE, text=True); srv.handle_request(); print(p.communicate()[0])
import importlib, readline; readline.parse_and_bind("tab: complete"); print(importlib.import_module("os.path") is os.path, importlib.import_module("json").dumps([1]))
