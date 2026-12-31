class Fore:
    BLACK, RED, GREEN, YELLOW, BLUE, MAGENTA, CYAN, WHITE, RESET = ["\x1b[%dm" % n for n in (30, 31, 32, 33, 34, 35, 36, 37, 39)]
    LIGHTBLACK_EX, LIGHTRED_EX, LIGHTGREEN_EX, LIGHTYELLOW_EX, LIGHTBLUE_EX, LIGHTMAGENTA_EX, LIGHTCYAN_EX, LIGHTWHITE_EX = ["\x1b[%dm" % n for n in range(90, 98)]


class Back:
    BLACK, RED, GREEN, YELLOW, BLUE, MAGENTA, CYAN, WHITE, RESET = ["\x1b[%dm" % n for n in (40, 41, 42, 43, 44, 45, 46, 47, 49)]
    LIGHTBLACK_EX, LIGHTRED_EX, LIGHTGREEN_EX, LIGHTYELLOW_EX, LIGHTBLUE_EX, LIGHTMAGENTA_EX, LIGHTCYAN_EX, LIGHTWHITE_EX = ["\x1b[%dm" % n for n in range(100, 108)]


class Style:
    BRIGHT, DIM, NORMAL, RESET_ALL = "\x1b[1m", "\x1b[2m", "\x1b[22m", "\x1b[0m"


class Cursor:
    UP = staticmethod(lambda n=1: "\x1b[%dA" % n)
    DOWN = staticmethod(lambda n=1: "\x1b[%dB" % n)
    FORWARD = staticmethod(lambda n=1: "\x1b[%dC" % n)
    BACK = staticmethod(lambda n=1: "\x1b[%dD" % n)
    POS = staticmethod(lambda x=1, y=1: "\x1b[%d;%dH" % (y, x))


def init(*a, **k):
    pass


deinit = reinit = just_fix_windows_console = init
