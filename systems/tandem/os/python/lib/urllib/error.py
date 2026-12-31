class URLError(OSError):
    def __init__(self, reason):
        super().__init__(reason)
        self.reason = reason

    def __str__(self):
        return "<urlopen error %s>" % self.reason


class HTTPError(URLError):
    def __init__(self, url, code, msg, hdrs, fp):
        super().__init__(msg)
        self.url, self.code, self.status, self.msg, self.headers, self.fp = url, code, code, msg, hdrs, fp

    def read(self):
        return self.fp.content

    def __str__(self):
        return "HTTP Error %d: %s" % (self.code, self.msg)
