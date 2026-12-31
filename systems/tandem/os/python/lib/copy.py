class Error(Exception):
    pass


def _new(x):
    c = type(x)
    if not hasattr(x, "__dict__"):
        return None
    return object.__new__(c)


def copy(x):
    if hasattr(x, "__copy__"):
        return x.__copy__()
    if isinstance(x, (list, dict, set, bytearray)):
        return x.copy() if type(x) in (list, dict, set) else type(x)(x)
    r = _new(x)
    if r is None:
        return x
    for k, v in x.__dict__.items():
        setattr(r, k, v)
    return r


def deepcopy(x, memo=None):
    if x is None or isinstance(x, (int, float, str, bytes, bool, type)):
        return x
    memo = {} if memo is None else memo
    if id(x) in memo:
        return memo[id(x)][0]
    if hasattr(x, "__deepcopy__"):
        r = x.__deepcopy__(memo)
        memo[id(x)] = (r, x)
        return r
    t = type(x)
    if t is list:
        r = []
        memo[id(x)] = (r, x)
        for v in x:
            r.append(deepcopy(v, memo))
        return r
    if isinstance(x, dict):
        r = t()
        memo[id(x)] = (r, x)
        for k, v in x.items():
            r[deepcopy(k, memo)] = deepcopy(v, memo)
        return r
    if t is tuple:
        r = tuple([deepcopy(v, memo) for v in x])
    elif isinstance(x, tuple):
        r = t(*[deepcopy(v, memo) for v in x])
    elif isinstance(x, (set, bytearray)):
        r = t(x)
    else:
        r = _new(x)
        if r is None:
            r = x   # a function, a module, a file
        else:
            memo[id(x)] = (r, x)
            for k, v in x.__dict__.items():
                setattr(r, k, deepcopy(v, memo))
    memo[id(x)] = (r, x)
    return r
