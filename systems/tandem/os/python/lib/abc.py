class ABC:
    pass


class ABCMeta(type):
    pass


def abstractmethod(f):
    return f


abstractproperty = property
