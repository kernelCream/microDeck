import os as _os


def system():
    return "Tandem"


def node():
    return _os.uname()[1]


def release():
    return _os.uname()[2]


def version():
    return _os.uname()[3]


def machine():
    return "xtensa"


def processor():
    return "ESP32-S3"


def platform():
    return "Tandem-%s-xtensa" % release()


def python_version():
    import sys

    return "%d.%d.%d" % tuple(sys.version_info[:3])


def python_implementation():
    return "MicroPython"


def architecture():
    return "32bit", "ELF"


uname = _os.uname
