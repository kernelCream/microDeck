import os
import sys
import time
from html import escape
from socketserver import TCPServer, ThreadingMixIn, StreamRequestHandler
from urllib.parse import quote, unquote
from . import _WORDS

__version__ = "0.6"


class HTTPServer(TCPServer):
    allow_reuse_address = True


class ThreadingHTTPServer(ThreadingMixIn, HTTPServer):
    pass


class _Headers:
    def __init__(self):
        self._v = []

    def get(self, k, d=None):
        k = k.lower()
        for a, v in self._v:
            if a.lower() == k:
                return v
        return d

    __getitem__ = get

    def get_all(self, k, d=None):
        return [v for a, v in self._v if a.lower() == k.lower()] or d

    def __contains__(self, k):
        return self.get(k) is not None

    def items(self):
        return list(self._v)

    def keys(self):
        return [a for a, v in self._v]

    def __iter__(self):
        return iter(self.keys())

    def __str__(self):
        return "".join(["%s: %s\n" % x for x in self._v]) + "\n"


class BaseHTTPRequestHandler(StreamRequestHandler):
    server_version, sys_version, protocol_version = "BaseHTTP/" + __version__, "Python/3.9", "HTTP/1.0"
    timeout = 20

    def handle(self):
        self.close_connection = True
        self._out = []
        try:
            line = self.rfile.readline()
            if not line:
                return
            self.requestline = line.decode("latin-1").rstrip("\r\n")
            w = self.requestline.split()
            if len(w) != 3:
                self.command = self.path = ""
                return self.send_error(400, "Bad request syntax (%r)" % self.requestline)
            self.command, self.path, self.request_version = w
            self.headers = _Headers()
            while True:
                line = self.rfile.readline().decode("latin-1").strip()
                if not line:
                    break
                k, _, v = line.partition(":")
                self.headers._v.append((k.strip(), v.strip()))
                if len(self.headers._v) > 100:
                    return self.send_error(400, "Too many headers")
            f = getattr(self, "do_" + self.command, None)
            if f:
                f()
            else:
                self.send_error(501, "Unsupported method (%r)" % self.command)
        except (TimeoutError, ConnectionError) as e:
            self.log_error("Request ended: %s", e)

    def send_response(self, code, message=None):
        self.log_request(code)
        self.send_response_only(code, message)
        self.send_header("Server", self.version_string())
        self.send_header("Date", self.date_time_string())

    def send_response_only(self, code, message=None):
        code = int(code)
        self._out.append("%s %d %s\r\n" % (self.protocol_version, code, _WORDS.get(code, "") if message is None else message))

    def send_header(self, k, v):
        self._out.append("%s: %s\r\n" % (k, v))

    def end_headers(self):
        self._out.append("\r\n")
        self.flush_headers()

    def flush_headers(self):
        b, self._out = "".join(self._out).encode("latin-1"), []
        self.wfile.write(b)

    def send_error(self, code, message=None, explain=None):
        code = int(code)
        message = message or _WORDS.get(code, "???")
        self.log_error("code %d, message %s", code, message)
        b = ("<!DOCTYPE HTML>\n<html lang=\"en\"><head><meta charset=\"utf-8\"><title>Error response</title></head>\n<body><h1>Error response</h1>"
             "<p>Error code: %d</p><p>Message: %s.</p></body></html>\n" % (code, escape(message))).encode()
        self.send_response(code, message)
        self.send_header("Connection", "close")
        self.send_header("Content-Type", "text/html;charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(b)

    def log_request(self, code="-", size="-"):
        self.log_message('"%s" %s %s', self.requestline, str(code), str(size))

    def log_error(self, f, *a):
        self.log_message(f, *a)

    def log_message(self, f, *a):
        sys.stderr.write("%s - - [%s] %s\n" % (self.address_string(), time.strftime("%d/%b/%Y %H:%M:%S"), f % a))

    def version_string(self):
        return self.server_version + " " + self.sys_version

    def date_time_string(self, t=None):
        return time.strftime("%a, %d %b %Y %H:%M:%S GMT", time.gmtime(t))

    def address_string(self):
        return self.client_address[0]


_TYPES = {
    "html": "text/html", "htm": "text/html", "txt": "text/plain", "md": "text/plain", "py": "text/x-python", "css": "text/css", "js": "text/javascript", "json": "application/json",
    "png": "image/png", "jpg": "image/jpeg", "jpeg": "image/jpeg", "gif": "image/gif", "svg": "image/svg+xml", "ico": "image/x-icon", "pdf": "application/pdf",
    "wav": "audio/x-wav", "mp3": "audio/mpeg", "mp4": "video/mp4", "gz": "application/gzip", "zip": "application/zip", "sh": "text/plain", "csv": "text/csv", "log": "text/plain",
}


class SimpleHTTPRequestHandler(BaseHTTPRequestHandler):
    server_version = "SimpleHTTP/" + __version__

    def __init__(self, *a, directory=None, **k):
        self.directory = directory or os.getcwd()
        super().__init__(*a, **k)

    def do_GET(self):
        f = self.send_head()
        if f:
            with f:
                while True:
                    b = f.read(4096)
                    if not b:
                        break
                    self.wfile.write(b)

    def do_HEAD(self):
        f = self.send_head()
        if f:
            f.close()

    def translate_path(self, path):
        p = self.directory
        for w in unquote(path.split("?", 1)[0].split("#", 1)[0]).split("/"):
            if w and w not in (".", ".."):   # never above the folder that's shown
                p = os.path.join(p, w)
        return p

    def guess_type(self, path):
        return _TYPES.get(path.rsplit(".", 1)[-1].lower(), "application/octet-stream")

    def send_head(self):
        p = self.translate_path(self.path)
        if os.path.isdir(p):
            if not self.path.split("?", 1)[0].endswith("/"):
                self.send_response(301)
                self.send_header("Location", "/" + self.path.split("?", 1)[0].strip("/") + "/")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return None
            for i in ("index.html", "index.htm"):
                if os.path.isfile(os.path.join(p, i)):
                    p = os.path.join(p, i)
                    break
            else:
                return self.list_directory(p)
        try:
            f = open(p, "rb")
        except OSError:
            self.send_error(404, "File not found")
            return None
        s = os.stat(p)
        self.send_response(200)
        self.send_header("Content-type", self.guess_type(p))
        self.send_header("Content-Length", str(s.st_size))
        self.send_header("Last-Modified", self.date_time_string(s.st_mtime))
        self.end_headers()
        return f

    def list_directory(self, p):
        from io import BytesIO

        try:
            v = sorted(os.listdir(p), key=str.lower)
        except OSError:
            self.send_error(404, "No permission to list directory")
            return None
        t = "Directory listing for " + escape(unquote(self.path))
        o = ["<!DOCTYPE HTML>\n<html lang=\"en\"><head><meta charset=\"utf-8\"><title>%s</title></head>\n<body><h1>%s</h1>\n<hr>\n<ul>\n" % (t, t)]
        for n in v:
            if os.path.isdir(os.path.join(p, n)):
                n += "/"
            o.append("<li><a href=\"%s\">%s</a></li>\n" % (quote(n), escape(n)))
        o.append("</ul>\n<hr>\n</body>\n</html>\n")
        b = "".join(o).encode()
        self.send_response(200)
        self.send_header("Content-type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        return BytesIO(b)


def test(port=8000, bind="", directory=None):
    if directory:
        os.chdir(directory)
    with ThreadingHTTPServer((bind, port), SimpleHTTPRequestHandler) as s:
        print("Serving HTTP on %s port %d (http://%s:%d/) ..." % (s.server_address[0], port, _own() if not bind else bind, port), flush=True)
        try:
            s.serve_forever()
        except KeyboardInterrupt:
            print("\nKeyboard interrupt received, exiting.")


def _own():
    import socket

    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.0.2.1", 9))
        return s.getsockname()[0]
    except OSError:
        return "0.0.0.0"
    finally:
        s.close()


if __name__ == "__main__":
    import argparse

    P = argparse.ArgumentParser(prog="http.server")
    P.add_argument("port", nargs="?", type=int, default=8000, help="which port (default: %(default)s)")
    P.add_argument("-b", "--bind", metavar="ADDRESS", default="", help="only on this address")
    P.add_argument("-d", "--directory", help="show this folder instead of the one you're in")
    A = P.parse_args()
    test(A.port, A.bind, A.directory)
