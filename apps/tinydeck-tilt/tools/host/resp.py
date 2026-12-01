# how the curve answers a tilt (degrees), at the default strength
import math
for deg in (1, 2, 3, 5, 8, 12, 20, 30):
    v = math.sin(math.radians(deg)); a = max(0, v - 0.006)
    g = min(0.8, a ** 0.72 * 0.82 * 1.2) if a > 0 else 0
    print('%2d deg -> %.3f g  -> %4.0f px/s^2 (old: %4.0f)' % (deg, g, g * 1500 - 11, max(0, (v - 0.012) * 1350 - 26)))
