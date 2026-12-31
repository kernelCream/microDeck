import sys


def warn(m, category=None, stacklevel=1):
    sys.stderr.write("%s: %s\n" % (category.__name__ if category else "UserWarning", m))


def filterwarnings(*a, **k):
    pass


simplefilter = resetwarnings = filterwarnings
