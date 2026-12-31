import math


class StatisticsError(ValueError):
    pass


def _l(v):
    v = list(v)
    if not v:
        raise StatisticsError("no data points")
    return v


def mean(v):
    v = _l(v)
    return sum(v) / len(v)


fmean = mean


def median(v):
    v = sorted(_l(v))
    n = len(v)
    return v[n // 2] if n % 2 else (v[n // 2 - 1] + v[n // 2]) / 2


def mode(v):
    v = _l(v)
    return max(v, key=v.count)


def pvariance(v):
    v = _l(v)
    m = mean(v)
    return sum([(x - m) ** 2 for x in v]) / len(v)


def variance(v):
    v = _l(v)
    if len(v) < 2:
        raise StatisticsError("variance requires at least two data points")
    return pvariance(v) * len(v) / (len(v) - 1)


def stdev(v):
    return math.sqrt(variance(v))


def pstdev(v):
    return math.sqrt(pvariance(v))
