"""Connect the Cardputer Etsy monitor to your Etsy shop.

Runs Etsy's OAuth login in your browser, finds your shop, then sends the
credentials to the Cardputer over USB. Nothing is saved on the PC.

Before running, in https://www.etsy.com/developers/your-apps add this
callback URL to your app:   https://localhost:3003/oauth/redirect

Usage:
    python tools/etsy_setup.py                 # auto-detects the Cardputer
    python tools/etsy_setup.py --port COM121 --wifi-ssid "My WiFi"
    python tools/etsy_setup.py --status        # show device status only
    python tools/etsy_setup.py --usps          # add USPS tracking keys only
    python tools/etsy_setup.py --instagram     # add an Instagram access token only

Needs: pyserial (pip install pyserial)
"""
import argparse
import base64
import getpass
import hashlib
import json
import os
import secrets
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    sys.exit("pyserial is required: pip install pyserial")

AUTH_URL = "https://www.etsy.com/oauth/connect"
TOKEN_URL = "https://api.etsy.com/v3/public/oauth/token"
API = "https://api.etsy.com/v3/application"
DEFAULT_REDIRECT = "https://localhost:3003/oauth/redirect"
USPS_TOKEN_URL = "https://apis.usps.com/oauth2/v3/token"
ESPRESSIF_VID = 0x303A

# Windows time zone id -> POSIX TZ string (DST rules included).
WINDOWS_TZ = {
    "GMT Standard Time": "GMT0BST,M3.5.0/1,M10.5.0",
    "Greenwich Standard Time": "GMT0",
    "W. Europe Standard Time": "CET-1CEST,M3.5.0,M10.5.0/3",
    "Romance Standard Time": "CET-1CEST,M3.5.0,M10.5.0/3",
    "Central Europe Standard Time": "CET-1CEST,M3.5.0,M10.5.0/3",
    "Central European Standard Time": "CET-1CEST,M3.5.0,M10.5.0/3",
    "GTB Standard Time": "EET-2EEST,M3.5.0/3,M10.5.0/4",
    "FLE Standard Time": "EET-2EEST,M3.5.0/3,M10.5.0/4",
    "Turkey Standard Time": "<+03>-3",
    "Arabian Standard Time": "<+04>-4",
    "Pakistan Standard Time": "PKT-5",
    "India Standard Time": "IST-5:30",
    "China Standard Time": "CST-8",
    "Tokyo Standard Time": "JST-9",
    "AUS Eastern Standard Time": "AEST-10AEDT,M10.1.0,M4.1.0/3",
    "E. Australia Standard Time": "AEST-10",
    "New Zealand Standard Time": "NZST-12NZDT,M9.5.0,M4.1.0/3",
    "Eastern Standard Time": "EST5EDT,M3.2.0,M11.1.0",
    "Central Standard Time": "CST6CDT,M3.2.0,M11.1.0",
    "Mountain Standard Time": "MST7MDT,M3.2.0,M11.1.0",
    "US Mountain Standard Time": "MST7",
    "Pacific Standard Time": "PST8PDT,M3.2.0,M11.1.0",
    "Alaskan Standard Time": "AKST9AKDT,M3.2.0,M11.1.0",
    "Hawaiian Standard Time": "HST10",
    "Atlantic Standard Time": "AST4ADT,M3.2.0,M11.1.0",
    "Canada Central Standard Time": "CST6",
    "E. South America Standard Time": "<-03>3",
}


def detect_tz():
    if os.name == "nt":
        try:
            win = subprocess.run(["tzutil", "/g"], capture_output=True, text=True, timeout=5).stdout.strip()
            if win in WINDOWS_TZ:
                return WINDOWS_TZ[win], win
        except OSError:
            pass
    else:
        # Linux/macOS: TZif v2+ files end with the POSIX TZ string (DST rules included).
        try:
            with open("/etc/localtime", "rb") as f:
                tail = f.read().rstrip(b"\n").rsplit(b"\n", 1)[-1].decode()
            if tail and not tail.startswith("TZif") and len(tail) < 64:
                name = os.path.realpath("/etc/localtime").split("zoneinfo/")[-1]
                return tail, name
        except (OSError, UnicodeDecodeError):
            pass
    # Fallback: fixed offset (no DST). POSIX offsets have the opposite sign.
    off = -time.timezone if time.localtime().tm_isdst == 0 else -time.altzone
    h, m = divmod(abs(off) // 60, 60)
    sign = "-" if off >= 0 else "+"
    name = f"<{'+' if off >= 0 else '-'}{h:02d}{m:02d}>"
    return f"{name}{sign}{h}" + (f":{m:02d}" if m else ""), "fixed offset"


# ---------------- Etsy ----------------

def b64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def http_json(url, data=None, headers=None):
    body = urllib.parse.urlencode(data).encode() if data is not None else None
    req = urllib.request.Request(url, data=body, headers=headers or {})
    if body is not None:
        req.add_header("Content-Type", "application/x-www-form-urlencoded")
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        detail = e.read().decode(errors="replace")[:300]
        sys.exit(f"Etsy returned HTTP {e.code} for {url.split('?')[0]}:\n  {detail}")


def oauth_login(keystring, redirect_uri, scopes):
    verifier = b64url(secrets.token_bytes(32))
    challenge = b64url(hashlib.sha256(verifier.encode()).digest())
    state = b64url(secrets.token_bytes(16))

    url = AUTH_URL + "?" + urllib.parse.urlencode({
        "response_type": "code",
        "client_id": keystring,
        "redirect_uri": redirect_uri,
        "scope": scopes,
        "state": state,
        "code_challenge": challenge,
        "code_challenge_method": "S256",
    }, quote_via=urllib.parse.quote)
    print("\nOpening Etsy in your browser to approve access...")
    print("If it doesn't open, visit:\n  " + url + "\n")
    webbrowser.open(url)
    # Etsy only allows https callbacks, so nothing listens on localhost: after
    # "Allow access" the browser shows a can't-connect page whose address holds the code.
    print("After you click 'Allow access', the browser will show a page that")
    print("can't load (that's expected). Copy the FULL address from the address")
    print(f"bar - it starts with {redirect_uri}?code=")
    result = {}
    while True:
        pasted = input("\nPaste the address here: ").strip().strip('"')
        q = urllib.parse.parse_qs(urllib.parse.urlparse(pasted).query)
        result = {k: v[0] for k, v in q.items()}
        if "code" in result or "error" in result:
            break
        print("That address has no ?code= in it - copy the whole thing from the address bar.")

    if "code" in result and result.get("state") != state:
        sys.exit("OAuth state mismatch - aborting.")
    if "code" not in result:
        sys.exit("Etsy login failed: " + result.get("error_description", result.get("error", "unknown")))

    return http_json(TOKEN_URL, {
        "grant_type": "authorization_code",
        "client_id": keystring,
        "redirect_uri": redirect_uri,
        "code": result["code"],
        "code_verifier": verifier,
    })


def usps_check(key, secret):
    """Get a USPS token on the PC first, so bad keys are caught here."""
    body = json.dumps({"client_id": key, "client_secret": secret, "grant_type": "client_credentials"}).encode()
    req = urllib.request.Request(USPS_TOKEN_URL, data=body, headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            tok = json.load(r)
    except urllib.error.HTTPError as e:
        detail = e.read().decode(errors="replace")[:300]
        sys.exit(f"USPS refused these keys (HTTP {e.code}):\n  {detail}")
    scope = tok.get("scope", "")
    print(f"USPS keys work. Granted: {scope or '(nothing listed)'}")
    if "tracking" not in scope.split():
        print("Warning: this USPS app wasn't granted tracking. Request Tracking access for it\n"
              "at https://developers.usps.com (or emailus.usps.com), then it starts working\n"
              "without re-running this. Sending the keys anyway.")


def setup_usps(dev):
    print("\nFrom https://developers.usps.com (My Apps > your app > Credentials):")
    key = os.environ.get("USPS_KEY") or input("  Consumer Key: ").strip()
    secret = os.environ.get("USPS_SECRET") or getpass.getpass("  Consumer Secret (hidden, right-click to paste): ").strip()
    if not key or not secret:
        sys.exit("Consumer Key and Consumer Secret are both required.")
    usps_check(key, secret)
    resp = command(dev, "CFG " + json.dumps({"usps_key": key, "usps_secret": secret}, separators=(",", ":")),
                   "OK", timeout=30)
    if resp != "OK":
        sys.exit(f"Device didn't accept the settings: {resp}")
    print("\nDone! The Cardputer is restarting; tracking lookups start a minute after it syncs.")


def graph_get(url, token):
    """GET a Meta Graph API URL. Returns (json, None) or (None, error text)."""
    req = urllib.request.Request(url, headers={"Authorization": f"Bearer {token}"})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            return json.load(r), None
    except urllib.error.HTTPError as e:
        body = e.read().decode(errors="replace")
        try:
            msg = json.loads(body)["error"]["message"]
        except (ValueError, KeyError, TypeError):
            msg = body[:300]
        return None, f"HTTP {e.code}: {msg}"


def setup_instagram(dev):
    print("\nFrom https://developers.facebook.com/apps > your app > Instagram > API setup:")
    print("click 'Generate token' next to your Instagram account and copy it.")
    token = os.environ.get("IG_TOKEN") or getpass.getpass("  Access token (hidden, right-click to paste): ").strip()
    if not token:
        sys.exit("An access token is required.")

    if token.startswith("IG"):
        host = "https://graph.instagram.com"
        me, err = graph_get(f"{host}/me?fields=user_id,username,account_type", token)
        if err:
            sys.exit(f"Instagram refused this token ({err}).\nGenerate a new one in the Meta dashboard and try again.")
        user_id = str(me.get("user_id") or me.get("id"))
    else:
        host = "https://graph.facebook.com"
        print("This is a Facebook-style token. The Instagram account ID is the number under")
        print("your account name in the Meta dashboard (Instagram > API setup).")
        user_id = os.environ.get("IG_USER_ID") or input("  Instagram account ID: ").strip()
        if not user_id.isdigit():
            sys.exit("The account ID is a number, like 17841400000000000.")

    prof, err = graph_get(f"{host}/{user_id}?fields=username,followers_count,media_count", token)
    if err:
        sys.exit(f"Couldn't read the Instagram profile ({err}).")
    print(f"Instagram: @{prof.get('username')} - {prof.get('followers_count')} followers, "
          f"{prof.get('media_count')} posts")

    now = int(time.time())
    _, err = graph_get(f"{host}/{user_id}/insights?metric=reach&period=day&metric_type=total_value"
                       f"&since={now - 7 * 86400}&until={now}", token)
    if err:
        print(f"Warning: reach/views stats were refused ({err}).\n"
              "Followers and posts will still show. Generating the token again and allowing\n"
              "insights access usually fixes it.")
    else:
        print("Insights (reach, views, interactions) work.")

    payload = {"ig_token": token, "ig_user_id": user_id, "ig_token_at": now}
    resp = command(dev, "CFG " + json.dumps(payload, separators=(",", ":")), "OK", timeout=30)
    if resp != "OK":
        sys.exit(f"Device didn't accept the settings: {resp}")
    print("\nDone! The Cardputer is restarting. Press 5 for the Instagram tab.")
    if token.startswith("IG"):
        print("It renews the login by itself every few days, so it keeps working past 60 days.")


# ---------------- device ----------------

def find_port(port):
    if port:
        return port
    for p in serial.tools.list_ports.comports():
        if p.vid == ESPRESSIF_VID:
            return p.device
    sys.exit("Cardputer not found on USB. Plug it in or pass --port COMx.")


class RawPort:
    """Linux/macOS: pyserial's open raises DTR/RTS, which resets the ESP32-S3 (the Etsy app
    closes). Open the tty raw instead, clear RTS then DTR, and turn off hang-up on close."""

    def __init__(self, port):
        import fcntl
        import struct
        import termios
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        bic = getattr(termios, "TIOCMBIC", 0x5417)
        for line in (getattr(termios, "TIOCM_RTS", 0x004), getattr(termios, "TIOCM_DTR", 0x002)):
            fcntl.ioctl(self.fd, bic, struct.pack("I", line))
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = attrs[1] = attrs[3] = 0               # raw: no echo, no line editing
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # no HUPCL
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        self.buf = b""

    def write(self, data):
        while data:
            try:
                data = data[os.write(self.fd, data):]
            except BlockingIOError:
                time.sleep(0.001)

    def _fill(self, wait):
        import select
        if select.select([self.fd], [], [], wait)[0]:
            try:
                self.buf += os.read(self.fd, 4096)
            except BlockingIOError:
                pass

    def readline(self, timeout=0.5):
        end = time.time() + timeout
        while b"\n" not in self.buf and time.time() < end:
            self._fill(max(0.0, end - time.time()))
        i = self.buf.find(b"\n")
        line, self.buf = (self.buf[:i + 1], self.buf[i + 1:]) if i >= 0 else (self.buf, b"")
        return line

    def reset_input_buffer(self):
        import termios
        termios.tcflush(self.fd, termios.TCIFLUSH)
        self.buf = b""


def open_device(port):
    if os.name != "nt":
        return RawPort(port)
    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.5
    s.dtr = False  # keep DTR/RTS low so opening the port doesn't reset the board
    s.rts = False
    s.open()
    return s


def command(s, line, expect, timeout=6.0):
    s.reset_input_buffer()
    s.write((line + "\n").encode())
    end = time.time() + timeout
    while time.time() < end:
        resp = s.readline().decode(errors="replace").strip()
        if resp.startswith(expect) or resp.startswith("ERR"):
            return resp
    return None


def wait_for_device(s):
    for _ in range(10):
        resp = command(s, "PING", "PONG", timeout=2)
        if resp and resp.startswith("PONG"):
            return resp
    sys.exit("The Cardputer didn't answer. Is the Etsy firmware installed and running?")


# ---------------- main ----------------

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port (default: auto-detect)")
    ap.add_argument("--wifi-ssid", help="also set WiFi network")
    ap.add_argument("--wifi-pass", help="WiFi password (prompted if --wifi-ssid given)")
    ap.add_argument("--redirect-uri", default=DEFAULT_REDIRECT,
                    help="callback URL registered on your Etsy app (must match exactly)")
    ap.add_argument("--scopes", default="transactions_r", help="space separated OAuth scopes")
    ap.add_argument("--status", action="store_true", help="print device status and exit")
    ap.add_argument("--usps", action="store_true", help="only add USPS tracking keys (developers.usps.com)")
    ap.add_argument("--instagram", action="store_true", help="only add an Instagram access token (Meta dashboard)")
    args = ap.parse_args()

    port = find_port(args.port)
    dev = open_device(port)
    print(f"Cardputer on {port}: {wait_for_device(dev)}")

    if args.status:
        print(command(dev, "STATUS", "{"))
        return
    if args.usps:
        setup_usps(dev)
        return
    if args.instagram:
        setup_instagram(dev)
        return

    print("\nFrom https://www.etsy.com/developers/your-apps (your app's API key):")
    keystring = os.environ.get("ETSY_KEYSTRING") or input("  Keystring: ").strip()
    secret = os.environ.get("ETSY_SHARED_SECRET") or getpass.getpass("  Shared secret (hidden): ").strip()
    if not keystring or not secret:
        sys.exit("Keystring and shared secret are both required.")

    tok = oauth_login(keystring, args.redirect_uri, args.scopes)
    access, refresh = tok["access_token"], tok["refresh_token"]
    user_id = access.split(".")[0]
    headers = {"x-api-key": f"{keystring}:{secret}", "Authorization": f"Bearer {access}"}

    shop = http_json(f"{API}/users/{user_id}/shops", headers=headers)
    shop_id, shop_name = str(shop["shop_id"]), shop.get("shop_name", "")
    print(f"Shop: {shop_name} (id {shop_id})")
    open_orders = http_json(
        f"{API}/shops/{shop_id}/receipts?was_paid=true&was_shipped=false&was_canceled=false&limit=1",
        headers=headers)
    print(f"Orders waiting to ship: {open_orders.get('count', 0)}")

    tz, tz_src = detect_tz()
    print(f"Time zone: {tz} ({tz_src})")

    payload = {
        "api_key": keystring,
        "api_secret": secret,
        "refresh_token": refresh,
        "shop_id": shop_id,
        "shop_name": shop_name,
        "tz": tz,
    }
    if args.wifi_ssid:
        payload["wifi_ssid"] = args.wifi_ssid
        payload["wifi_pass"] = args.wifi_pass if args.wifi_pass is not None else getpass.getpass("  WiFi password (hidden): ")

    resp = command(dev, "CFG " + json.dumps(payload, separators=(",", ":")), "OK", timeout=30)
    if resp != "OK":
        sys.exit(f"Device didn't accept the settings: {resp}")
    print("\nDone! The Cardputer is restarting and will load your orders.")


if __name__ == "__main__":
    main()
