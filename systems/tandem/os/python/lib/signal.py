SIGHUP, SIGINT, SIGQUIT, SIGKILL, SIGTERM, SIGCONT, SIGSTOP = 1, 2, 3, 9, 15, 18, 19
SIG_DFL, SIG_IGN = 0, 1


def signal(sig, handler):
    raise NotImplementedError("handlers: catch KeyboardInterrupt instead")
