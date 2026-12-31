"""MicroPython's network module, for scripts that were made for a board. The Wi-Fi is Tandem's: it's joined for everything here."""
import _tandem as _t

STA_IF, AP_IF = 0, 1
AUTH_OPEN, AUTH_WPA2_PSK = 0, 3
_SEC = {"": 0, "open": 0, "--": 0, "WEP": 1, "WPA": 2, "WPA2": 3, "WPA3": 6}


def _nmcli(rest, ms=10000):
    return _t.run("nmcli " + rest, None, 1, 2, ms)


def _address():
    s = _t.run("ip -4 addr show dev wlan0; ip route; grep nameserver /etc/resolv.conf", None, 1, 2, 5000)[1].decode().split()
    a = s[s.index("inet") + 1] if "inet" in s else "0.0.0.0/0"
    ip, _, bits = a.partition("/")
    m = 0xFFFFFFFF << 32 - int(bits) & 0xFFFFFFFF
    get = lambda k: s[s.index(k) + 1] if k in s else "0.0.0.0"
    return ip, ".".join(str(m >> i & 255) for i in (24, 16, 8, 0)), get("via"), get("nameserver")


class WLAN:
    IF_STA, IF_AP = 0, 1

    def __init__(self, which=0):
        if which:
            raise OSError("this deck can't be an access point for scripts")

    def active(self, on=None):
        if on:
            _nmcli("radio wifi on")
        return True

    def scan(self):
        """(name, address, channel, dBm, security, hidden)"""
        import deck
        from binascii import unhexlify

        return [(n.encode(), unhexlify(m.replace(":", "")), c, r, _SEC.get(s.split("/")[-1].split("-")[0], 3), not n) for n, r, c, s, m in deck.wifi()]

    def connect(self, ssid=None, key=None, **k):
        from shlex import quote

        _nmcli("dev wifi connect " + quote(ssid) + (" password " + quote(key) if key else ""), 30000)

    def disconnect(self):
        _nmcli("dev disconnect wlan0")

    def isconnected(self):
        return _address()[0] != "0.0.0.0"

    def status(self, what=None):
        return 1010 if self.isconnected() else 1000

    def ifconfig(self):
        return _address()

    def config(self, what=None, **k):
        if what in ("mac", "essid", "ssid"):
            if what == "mac":
                from binascii import unhexlify

                return unhexlify(open("/sys/class/net/wlan0/address").read().strip().replace(":", ""))
            s = _t.run("iwgetid -r", None, 1, 2, 5000)[1]
            return s.decode().strip()


def hostname(name=None):
    return open("/etc/hostname").read().strip()
