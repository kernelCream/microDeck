import _tandem as _t

socket = SocketType = _t.socket
AF_UNSPEC, AF_INET, AF_INET6 = 0, 2, 10
SOCK_STREAM, SOCK_DGRAM = 1, 2
IPPROTO_IP, IPPROTO_TCP, IPPROTO_UDP = 0, 6, 17
SOL_SOCKET = 1
# setsockopt's numbers are Tandem's own
SO_REUSEADDR, SO_BROADCAST, TCP_NODELAY, SO_KEEPALIVE = 1, 2, 3, 4
SHUT_RD, SHUT_WR, SHUT_RDWR = 0, 1, 2
SOMAXCONN = 8
INADDR_ANY = 0
error = gaierror = herror = OSError
timeout = TimeoutError
has_ipv6 = False


def gethostbyname(h):
    return _t.resolve(h)


def gethostname():
    with open("/proc/sys/kernel/hostname") as f:
        return f.read().strip()


getfqdn = lambda n="": n or gethostname()


def getaddrinfo(host, port, family=0, type=0, proto=0, flags=0):
    ip = _t.resolve(host or "0.0.0.0")
    if isinstance(port, str):
        port = int(port) if port.isdigit() else getservbyname(port)
    return [(AF_INET, t, IPPROTO_TCP if t == 1 else IPPROTO_UDP, "", (ip, port or 0)) for t in ((type,) if type else (1, 2))]


_PORTS = {"ftp": 21, "ssh": 22, "telnet": 23, "smtp": 25, "domain": 53, "http": 80, "pop3": 110, "ntp": 123, "netbios-ssn": 139, "imap": 143, "snmp": 161,
          "https": 443, "microsoft-ds": 445, "rtsp": 554, "ipp": 631, "imaps": 993, "pop3s": 995, "mqtt": 1883, "mysql": 3306, "ms-wbt-server": 3389, "postgresql": 5432,
          "vnc": 5900, "redis": 6379, "http-alt": 8080}


def getservbyname(n, proto="tcp"):
    if n in _PORTS:
        return _PORTS[n]
    raise OSError("service/proto not found")


def getservbyport(p, proto="tcp"):
    for n, q in _PORTS.items():
        if q == p:
            return n
    raise OSError("port/proto not found")


def create_connection(address, timeout=None, source_address=None):
    s = socket()
    try:
        s.settimeout(timeout)
        s.connect(address)
        return s
    except BaseException:
        s.close()
        raise


def create_server(address, backlog=5, reuse_port=False):
    s = socket()
    s.setsockopt(SOL_SOCKET, SO_REUSEADDR, 1)
    s.bind(address)
    s.listen(backlog)
    return s


def inet_aton(s):
    v = [int(x) for x in s.split(".")]
    if len(v) != 4 or min(v) < 0 or max(v) > 255:
        raise OSError("illegal IP address string passed to inet_aton")
    return bytes(v)


def inet_ntoa(b):
    return "%d.%d.%d.%d" % tuple(b)


def inet_pton(f, s):
    return inet_aton(s)


def inet_ntop(f, b):
    return inet_ntoa(b)


def htons(n):
    return (n >> 8 & 255) | (n & 255) << 8


def htonl(n):
    return htons(n >> 16) | htons(n & 0xFFFF) << 16


ntohs, ntohl = htons, htonl
_wait = None


def setdefaulttimeout(t):
    global _wait
    _wait = t


def getdefaulttimeout():
    return _wait
