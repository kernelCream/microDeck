import io
import sys


def _text(e):
    f = io.StringIO()
    sys.print_exception(e, f)
    return f.getvalue()


def format_exception_only(e, value=None):
    return [_text(e if value is None else value).strip().split("\n")[-1] + "\n"]


def format_exception(e, value=None, tb=None, limit=None, chain=True):
    return [l + "\n" for l in _text(e if value is None else value).strip().split("\n")]


def print_exception(e, value=None, tb=None, limit=None, file=None, chain=True):
    (file or sys.stderr).write(_text(e if value is None else value))


def format_exc(limit=None, chain=True):
    e = sys.exc_info()[1]
    return _text(e) if e else "NoneType: None\n"


def print_exc(limit=None, file=None, chain=True):
    (file or sys.stderr).write(format_exc())
