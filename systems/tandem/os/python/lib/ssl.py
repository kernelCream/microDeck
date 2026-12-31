CERT_NONE, CERT_OPTIONAL, CERT_REQUIRED = 0, 1, 2
PROTOCOL_TLS = PROTOCOL_TLS_CLIENT = 0
PROTOCOL_TLS_SERVER = 1
SSLError = SSLCertVerificationError = OSError


class SSLContext:
    def __init__(self, protocol=0):
        if protocol == PROTOCOL_TLS_SERVER:
            raise NotImplementedError("TLS servers")
        self.verify_mode = CERT_REQUIRED
        self.check_hostname = True

    def wrap_socket(self, sock, server_side=False, do_handshake_on_connect=True, server_hostname=None):
        if server_side:
            raise NotImplementedError("TLS servers")
        if self.verify_mode and not server_hostname:
            raise ValueError("check_hostname requires server_hostname")
        return sock.starttls(server_hostname or "", bool(self.verify_mode))

    def load_default_certs(self, *a):
        pass

    def load_verify_locations(self, *a, **k):
        raise NotImplementedError("the system's certificates are used")


def create_default_context(*a, **k):
    return SSLContext()


def _create_unverified_context(*a, **k):
    c = SSLContext()
    c.check_hostname = False
    c.verify_mode = CERT_NONE
    return c


def wrap_socket(sock, server_side=False, server_hostname=None, cert_reqs=CERT_NONE, **k):
    return sock.starttls(server_hostname or "", bool(cert_reqs))
