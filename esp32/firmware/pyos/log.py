# SnakeByte OS - error log. Anything unexpected is appended to /snakebyte_errors.log
# (read it with: mpremote cat :snakebyte_errors.log) and echoed over USB serial.
import sys, io

PATH = 'sim/errors.log' if sys.platform == 'linux' else '/snakebyte_errors.log'


def err(e, where=''):
    s = io.StringIO()
    sys.print_exception(e, s)
    txt = '--- %s\n%s' % (where, s.getvalue())
    print(txt)
    try:
        with open(PATH, 'a') as f:
            f.write(txt)
    except Exception:
        pass
