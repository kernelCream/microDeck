import sys


def _f():
    yield 1


class _C:
    def m(self):
        pass


FunctionType = LambdaType = type(lambda: None)
GeneratorType = type(_f())
MethodType = type(_C().m)
BuiltinFunctionType = BuiltinMethodType = type(len)
ModuleType = type(sys)
NoneType = type(None)


class SimpleNamespace:
    def __init__(self, **k):
        for a, v in k.items():
            setattr(self, a, v)

    def __repr__(self):
        return "namespace(" + ", ".join(["%s=%r" % x for x in self.__dict__.items()]) + ")"

    def __eq__(self, o):
        return self.__dict__ == o.__dict__
