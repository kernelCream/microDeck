class AddressValueError(ValueError):
    pass


class NetmaskValueError(ValueError):
    pass


def _num(s):
    if isinstance(s, int):
        if not 0 <= s < 1 << 32:
            raise AddressValueError("%d is not permitted as an IPv4 address" % s)
        return s
    if isinstance(s, (bytes, bytearray)):
        return int.from_bytes(s, "big")
    v = str(s).split(".")
    if len(v) != 4 or not all([x.isdigit() and len(x) < 4 and int(x) < 256 for x in v]):
        raise AddressValueError("Expected 4 octets in %r" % str(s) if len(v) != 4 else "%r does not appear to be an IPv4 address" % str(s))
    n = 0
    for x in v:
        n = n << 8 | int(x)
    return n


def _text(n):
    return "%d.%d.%d.%d" % (n >> 24, n >> 16 & 255, n >> 8 & 255, n & 255)


_PRIVATE = ((0x0A000000, 8), (0xAC100000, 12), (0xC0A80000, 16), (0x7F000000, 8), (0xA9FE0000, 16), (0, 8), (0xF0000000, 4), (0xC0000200, 24), (0xC6336400, 24), (0xCB007100, 24), (0xC6120000, 15))


class IPv4Address:
    version, max_prefixlen = 4, 32

    def __init__(self, a):
        self._n = _num(a)

    def _in(self, net, bits):
        return self._n >> 32 - bits == net >> 32 - bits

    is_loopback = property(lambda self: self._in(0x7F000000, 8))
    is_multicast = property(lambda self: self._in(0xE0000000, 4))
    is_link_local = property(lambda self: self._in(0xA9FE0000, 16))
    is_unspecified = property(lambda self: not self._n)
    is_private = property(lambda self: any([self._in(*p) for p in _PRIVATE]))
    is_global = property(lambda self: not self.is_private and not self._in(0x64400000, 10))
    is_reserved = property(lambda self: self._in(0xF0000000, 4))
    packed = property(lambda self: self._n.to_bytes(4, "big"))
    reverse_pointer = property(lambda self: ".".join(reversed(str(self).split("."))) + ".in-addr.arpa")

    def __int__(self):
        return self._n

    def __str__(self):
        return _text(self._n)

    def __repr__(self):
        return "IPv4Address('%s')" % self

    def __hash__(self):
        return hash(self._n)

    def __eq__(self, o):
        return isinstance(o, IPv4Address) and self._n == o._n

    def __lt__(self, o):
        return self._n < o._n

    def __le__(self, o):
        return self._n <= o._n

    def __gt__(self, o):
        return self._n > o._n

    def __ge__(self, o):
        return self._n >= o._n

    def __add__(self, k):
        return IPv4Address(self._n + k)

    def __sub__(self, k):
        return IPv4Address(self._n - k)


class IPv4Network:
    version, max_prefixlen = 4, 32

    def __init__(self, a, strict=True):
        if isinstance(a, tuple):
            a = "%s/%s" % a
        a, _, m = str(a).partition("/")
        if not m:
            p = 32
        elif m.isdigit() and int(m) <= 32:
            p = int(m)
        else:
            try:
                n = _num(m)
            except ValueError:
                raise NetmaskValueError("%r is not a valid netmask" % m)
            n = n if n >> 31 or not n else n ^ 0xFFFFFFFF
            p = 0
            while p < 32 and n >> 31 - p & 1:
                p += 1
            if n << p & 0xFFFFFFFF:
                raise NetmaskValueError("%r is not a valid netmask" % m)
        self.prefixlen = p
        self._m = 0xFFFFFFFF << 32 - p & 0xFFFFFFFF
        n = _num(a)
        if strict and n & ~self._m:
            raise ValueError("%s/%d has host bits set" % (a, p))
        self._n = n & self._m

    network_address = property(lambda self: IPv4Address(self._n))
    broadcast_address = property(lambda self: IPv4Address(self._n | self._m ^ 0xFFFFFFFF))
    netmask = property(lambda self: IPv4Address(self._m))
    hostmask = property(lambda self: IPv4Address(self._m ^ 0xFFFFFFFF))
    num_addresses = property(lambda self: 1 << 32 - self.prefixlen)
    with_prefixlen = property(lambda self: str(self))
    with_netmask = property(lambda self: "%s/%s" % (self.network_address, self.netmask))
    is_private = property(lambda self: self.network_address.is_private and self.broadcast_address.is_private)

    def hosts(self):
        a, n = self._n, self.num_addresses
        for i in range(a, a + n) if n <= 2 else range(a + 1, a + n - 1):
            yield IPv4Address(i)

    def __iter__(self):
        for i in range(self._n, self._n + self.num_addresses):
            yield IPv4Address(i)

    def __getitem__(self, i):
        n = self.num_addresses
        if not -n <= i < n:
            raise IndexError("address out of range")
        return IPv4Address(self._n + i % n)

    def __contains__(self, a):
        return a._n & self._m == self._n and isinstance(a, IPv4Address)

    def overlaps(self, o):
        m = self._m & o._m
        return self._n & m == o._n & m

    def subnet_of(self, o):
        return self.prefixlen >= o.prefixlen and self._n & o._m == o._n

    def supernet_of(self, o):
        return o.subnet_of(self)

    def subnets(self, prefixlen_diff=1, new_prefix=None):
        p = self.prefixlen + prefixlen_diff if new_prefix is None else new_prefix
        if not self.prefixlen <= p <= 32:
            raise ValueError("new prefix must be longer")
        for i in range(self._n, self._n + self.num_addresses, 1 << 32 - p):
            yield IPv4Network("%s/%d" % (_text(i), p))

    def supernet(self, prefixlen_diff=1, new_prefix=None):
        return IPv4Network("%s/%d" % (_text(self._n), self.prefixlen - prefixlen_diff if new_prefix is None else new_prefix), strict=False)

    def __str__(self):
        return "%s/%d" % (_text(self._n), self.prefixlen)

    def __repr__(self):
        return "IPv4Network('%s')" % self

    def __hash__(self):
        return hash((self._n, self.prefixlen))

    def __eq__(self, o):
        return isinstance(o, IPv4Network) and (self._n, self.prefixlen) == (o._n, o.prefixlen)

    def __lt__(self, o):
        return (self._n, self.prefixlen) < (o._n, o.prefixlen)


class IPv4Interface(IPv4Address):
    def __init__(self, a):
        super().__init__(str(a).split("/")[0])
        self.network = IPv4Network(a, strict=False)
        self.ip = IPv4Address(self._n)

    def __str__(self):
        return "%s/%d" % (self.ip, self.network.prefixlen)

    def __repr__(self):
        return "IPv4Interface('%s')" % self


def ip_address(a):
    try:
        return IPv4Address(a)
    except AddressValueError:
        raise ValueError("%r does not appear to be an IPv4 or IPv6 address" % a)


def ip_network(a, strict=True):
    try:
        return IPv4Network(a, strict)
    except (AddressValueError, NetmaskValueError):
        raise ValueError("%r does not appear to be an IPv4 or IPv6 network" % a)


def ip_interface(a):
    return IPv4Interface(a)


def summarize_address_range(a, b):
    n, e = a._n, b._n
    while n <= e:
        p = 32
        while p and not n & (1 << 33 - p) - 1 and n + (1 << 33 - p) - 1 <= e:
            p -= 1
        yield IPv4Network("%s/%d" % (_text(n), p))
        n += 1 << 32 - p
