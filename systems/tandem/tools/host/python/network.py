# Sockets, programs and arguments.
import socket, select, subprocess, argparse, sys, os
s = socket.socket(socket.AF_INET, socket.SOCK_STREAM); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("127.0.0.1", 0)); s.listen(2); port = s.getsockname()[1]
c = socket.create_connection(("127.0.0.1", port), 3); a, who = s.accept(); print(who[0], who == c.getsockname(), a.getsockname() == c.getpeername())
c.sendall(b"GET / HTTP/1.0\r\n\r\n" + b"x" * 5000); print(a.recv(16)); n = 0
while n < 5002: n += len(a.recv(4096))
print(n, select.select([a], [], [], 0)[0]); c.send(b"more"); print(len(select.select([a], [], [], 2)[0]), a.recv(99)); c.shutdown(socket.SHUT_WR); print(a.recv(10)); a.close(); c.close()
with socket.socket() as t:
    t.settimeout(0.5); print(t.connect_ex(("127.0.0.1", port)) == 0); 
s.settimeout(0.05); s.accept()[0].close()
try: s.accept()
except socket.timeout: print("timeout")
s.close()
try: socket.create_connection(("127.0.0.1", port), 1)
except ConnectionRefusedError as e: print("refused", e.errno)
try: s.recv(1)
except OSError as e: print("closed")
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind(("127.0.0.1", 0)); u.sendto(b"ping", u.getsockname()); print(u.recvfrom(100)[0], socket.gethostbyname("localhost"), socket.inet_aton("1.2.3.4"), socket.inet_ntoa(b"\x7f\0\0\1"), socket.htons(80), socket.getservbyname("https")); u.close()
r = subprocess.run(["echo", "a b", "$HOME"], capture_output=True, text=True); print(r, r.stdout.split())
r = subprocess.run("echo out; echo err >&2; exit 3", shell=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE); print(r.returncode, r.stdout, r.stderr)
print(subprocess.check_output(["tr", "a-z", "A-Z"], input=b"shout"), subprocess.run("echo both; echo two >&2", shell=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout, subprocess.call(["false"]))
for f in (lambda: subprocess.run(["false"], check=True), lambda: subprocess.run(["no-such-thing"]), lambda: subprocess.run(["sleep", "9"], timeout=0.2)):
    try: f()
    except Exception as e: print(type(e).__name__, e.returncode if isinstance(e, subprocess.CalledProcessError) else str(e).split("after")[0])
p = subprocess.Popen(["sort"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True); print(p.communicate("b\na\n"), p.returncode)
p = subprocess.Popen(["sleep", "9"]); print(p.poll()); p.terminate(); print(p.wait())
with subprocess.Popen("for i in 1 2 3; do echo line $i; done", shell=True, stdout=subprocess.PIPE, text=True) as p:
    for l in p.stdout: print(l.strip(), end=";")
print(p.returncode, os.popen("echo hi").read(), os.system("exit 2") >> 8, subprocess.getoutput("echo x"), subprocess.run(["pwd"], cwd="/", capture_output=True, text=True).stdout, subprocess.run("echo $Z", shell=True, env={"Z": "q", "PATH": os.environ["PATH"]}, capture_output=True).stdout)
P = argparse.ArgumentParser(prog="scan", description="Look for open ports.", epilog="Only what's yours.")
P.add_argument("host", nargs="+", help="who"); P.add_argument("-p", "--ports", default="1-1024", metavar="LIST", help="which (default: %(default)s)"); P.add_argument("-t", type=float, default=.5, dest="wait"); P.add_argument("-v", "--verbose", action="count", default=0); P.add_argument("--fast", action="store_true"); P.add_argument("--mode", choices=["a", "b"], default="a"); P.add_argument("--tag", action="append")
print(P.parse_args(["h1", "h2", "-p80,443", "-vv", "--fast", "--tag", "x", "--tag=y", "-t", "2"])); print(vars(P.parse_args(["h"]))["wait"], P.parse_known_args(["h", "--zz"])[1])
for bad in ([], ["h", "--mode", "c"], ["h", "-t", "x"], ["h", "-p"], ["h", "--nope"]):
    try: P.parse_args(bad)
    except SystemExit as e: print("exit", e.code if hasattr(e, "code") else e.args[0])
Q = argparse.ArgumentParser(prog="tool"); S = Q.add_subparsers(dest="cmd"); x = S.add_parser("get"); x.add_argument("url"); y = S.add_parser("put"); y.add_argument("-n", type=int); print(Q.parse_args(["get", "u"]).url, Q.parse_args(["put", "-n", "3"]).n, Q.parse_args([]).cmd)
G = argparse.ArgumentParser(prog="g"); m = G.add_mutually_exclusive_group(); m.add_argument("-a", action="store_true"); m.add_argument("-b", action="store_true"); G.add_argument("f", nargs="?", default="-"); G.add_argument("rest", nargs="*"); print(G.parse_args(["-a", "1", "2", "3"]))
try: G.parse_args(["-a", "-b"])
except SystemExit: print("not both")
print(sys.argv[1:]); sys.exit(4)
