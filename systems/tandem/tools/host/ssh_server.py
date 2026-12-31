"""An SSH server that takes a password (needs paramiko): OpenSSH's own can't without being root. For tests.sh.
   ssh_server.py PORT KEYFILE MODE     MODE: password, or ask (keyboard-interactive, two questions)"""
import socket
import sys
import threading

import paramiko

MODE = sys.argv[3]


class S(paramiko.ServerInterface):
    def __init__(self):
        self.go = threading.Event()

    def get_allowed_auths(self, user):
        return "password" if MODE == "password" else "keyboard-interactive"

    def check_auth_password(self, user, pw):
        return paramiko.AUTH_SUCCESSFUL if (user, pw) == ("ada", "Pa ss\u00e9") else paramiko.AUTH_FAILED

    def check_auth_interactive(self, user, sub):
        return paramiko.InteractiveQuery("Two \x1b[2Jsteps", "Have your phone at hand.", ("Password: ", False), ("Code: ", True))

    def check_auth_interactive_response(self, r):
        return paramiko.AUTH_SUCCESSFUL if r == ["pw", "123456"] else paramiko.AUTH_FAILED

    def check_channel_request(self, kind, n):
        return paramiko.OPEN_SUCCEEDED

    def check_channel_pty_request(self, *a):
        return True

    def check_channel_shell_request(self, c):
        self.go.set()
        return True

    def check_channel_exec_request(self, c, cmd):
        self.go.set()
        return True


def one(c, key):
    try:
        t = paramiko.Transport(c)
        t.add_server_key(key)
        s = S()
        t.start_server(server=s)
        ch = t.accept(20)
        if ch:
            s.go.wait(10)
            ch.send("welcome to the server\r\n")
            ch.send_exit_status(0)
            ch.close()
            threading.Event().wait(0.5)
        t.close()
    except Exception as e:
        print(repr(e), file=sys.stderr)


l = socket.socket()
l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
l.bind(("127.0.0.1", int(sys.argv[1])))
l.listen(5)
KEY = paramiko.RSAKey(filename=sys.argv[2])
while True:
    threading.Thread(target=one, args=(l.accept()[0], KEY), daemon=True).start()
