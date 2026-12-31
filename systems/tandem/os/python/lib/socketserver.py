import socket


class BaseServer:
    allow_reuse_address = False
    timeout = None

    def __init__(self, server_address, RequestHandlerClass):
        self.server_address, self.RequestHandlerClass, self._on = server_address, RequestHandlerClass, False

    def serve_forever(self, poll_interval=0.5):
        self._on = True
        while self._on:
            self.handle_request()

    def shutdown(self):
        self._on = False

    def handle_request(self):
        try:
            r, a = self.get_request()
        except (TimeoutError, BlockingIOError):
            return
        if self.verify_request(r, a):
            try:
                self.process_request(r, a)
            except Exception:
                self.handle_error(r, a)
                self.shutdown_request(r)

    def verify_request(self, r, a):
        return True

    def process_request(self, r, a):
        self.finish_request(r, a)
        self.shutdown_request(r)

    def finish_request(self, r, a):
        self.RequestHandlerClass(r, a, self)

    def handle_error(self, r, a):
        import sys
        import traceback

        print("Exception occurred during processing of request from", a, file=sys.stderr)
        traceback.print_exc()

    def shutdown_request(self, r):
        pass

    def server_close(self):
        self.socket.close()

    def fileno(self):
        return self.socket.fileno()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.server_close()


class TCPServer(BaseServer):
    request_queue_size = 5

    def __init__(self, server_address, RequestHandlerClass, bind_and_activate=True):
        super().__init__(server_address, RequestHandlerClass)
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        if bind_and_activate:
            self.server_bind()
            self.server_activate()

    def server_bind(self):
        self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.socket.bind(self.server_address)
        self.server_address = self.socket.getsockname()

    def server_activate(self):
        self.socket.listen(self.request_queue_size)

    def get_request(self):
        return self.socket.accept()

    def shutdown_request(self, r):
        r.close()


class UDPServer(BaseServer):
    max_packet_size = 8192

    def __init__(self, server_address, RequestHandlerClass, bind_and_activate=True):
        super().__init__(server_address, RequestHandlerClass)
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind(server_address)
        self.server_address = self.socket.getsockname()

    def get_request(self):
        d, a = self.socket.recvfrom(self.max_packet_size)
        return (d, self.socket), a


class ThreadingMixIn:   # one after another here
    daemon_threads = True


class ThreadingTCPServer(ThreadingMixIn, TCPServer):
    pass


class ThreadingUDPServer(ThreadingMixIn, UDPServer):
    pass


class BaseRequestHandler:
    def __init__(self, request, client_address, server):
        self.request, self.client_address, self.server = request, client_address, server
        self.setup()
        try:
            self.handle()
        finally:
            self.finish()

    def setup(self):
        pass

    def handle(self):
        pass

    def finish(self):
        pass


class StreamRequestHandler(BaseRequestHandler):
    timeout = None

    def setup(self):
        if self.timeout:
            self.request.settimeout(self.timeout)
        self.connection = self.rfile = self.wfile = self.request

    def finish(self):
        pass
