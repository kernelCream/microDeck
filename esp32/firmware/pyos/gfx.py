# SnakeByte OS - graphics core: framebuffer, colours, bitmap fonts, primitives, effects.
# Hot paths use @micropython.viper so they run at native speed on the ESP32-S3.
import framebuf, micropython, array
from pyos.hal import W, H

buf = bytearray(W * H * 2)
fb = framebuf.FrameBuffer(buf, W, H, framebuf.RGB565)
_DIR = __file__.rsplit('/', 1)[0] + '/fonts/' if '/' in __file__ else 'pyos/fonts/'


def rgb(r, g, b):
    """24-bit colour -> byte-swapped RGB565 (what the ST7789 wants on the wire)."""
    c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    return ((c & 0xFF) << 8) | (c >> 8)


def unrgb(c):
    c = ((c & 0xFF) << 8) | (c >> 8)
    return ((c >> 11) & 31) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3


def mix(c1, c2, t):
    """Blend two (swapped) colours, t in 0..1."""
    a, b = unrgb(c1), unrgb(c2)
    return rgb(int(a[0] + (b[0] - a[0]) * t), int(a[1] + (b[1] - a[1]) * t),
               int(a[2] + (b[2] - a[2]) * t))


def hexc(h):
    return rgb((h >> 16) & 255, (h >> 8) & 255, h & 255)


# ---------------------------------------------------------------- bitmap fonts
class Font:
    def __init__(self, data):
        self.d = data
        self.w, self.h, self.first, self.count, self.bpr = data[1], data[2], data[3], data[4], data[5]


try:
    from pyos import fontdata as _fd    # frozen firmware: the fonts live in flash, not RAM
except ImportError:
    _fd = None


def _load(name):
    if _fd:
        return Font(getattr(_fd, name))
    with open(_DIR + name + '.fnt', 'rb') as f:
        return Font(f.read())


TINY = _load('tiny')    # 4x6
SMALL = _load('small')  # 6x10
BOLD = _load('bold')    # 7x13
BIG = _load('big')      # 9x15

_P = array.array('i', [0] * 16)
_clip = [0, 0, W, H]
_main = (buf, fb)
_stride = W


def target(b=None, f=None, w=W, h=H):
    """Point the drawing functions at another RGB565 buffer (b, its FrameBuffer f, w x h), or
    back at the screen with no arguments. The CYD second screen draws its bands this way."""
    global buf, fb, _stride
    if b is None:
        b, f = _main
    buf, fb, _stride = b, f, w
    _clip[0] = _clip[1] = 0
    _clip[2], _clip[3] = w, h


def clip(x=0, y=0, w=W, h=H):
    _clip[0], _clip[1] = max(0, x), max(0, y)
    _clip[2], _clip[3] = min(W, x + w), min(H, y + h)


@micropython.viper
def _vtext(dst: ptr16, s: ptr8, fd: ptr8, p: ptr32):
    x = p[0]
    y0 = p[1]
    color = p[2]
    sc = p[3]
    cx0 = p[4]
    cy0 = p[5]
    cx1 = p[6]
    cy1 = p[7]
    fw = p[8]
    fh = p[9]
    bpr = p[10]
    first = p[11]
    count = p[12]
    n = p[13]
    stride = p[14]
    o = p[15] * stride + p[15]      # coordinates arrive biased by p[15] so they're never negative
    top = bpr * 8 - 1
    step = fw * sc
    i = 0
    while i < n:
        if x >= cx1:
            break
        if x + step > cx0:
            c = int(s[i]) - first
            if c < 0 or c >= count:
                c = 31
            g = 6 + c * fh * bpr
            r = 0
            while r < fh:
                bits = 0
                b = 0
                while b < bpr:
                    bits = (bits << 8) | int(fd[g + r * bpr + b])
                    b += 1
                if bits:
                    py = y0 + r * sc
                    col = 0
                    while col < fw:
                        if (bits >> (top - col)) & 1:
                            px = x + col * sc
                            yy = 0
                            while yy < sc:
                                ty = py + yy
                                if ty >= cy0 and ty < cy1:
                                    xx = 0
                                    while xx < sc:
                                        tx = px + xx
                                        if tx >= cx0 and tx < cx1:
                                            dst[ty * stride + tx - o] = color
                                        xx += 1
                                yy += 1
                        col += 1
                r += 1
        x += step
        i += 1


def text(s, x, y, color, font=SMALL, scale=1):
    """Draw a single line of text. Returns the x just after the text."""
    if not s:
        return x
    b = s.encode() if isinstance(s, str) else s
    if len(b) != len(s):   # non-ascii -> '?'
        b = bytes(c if 32 <= c < 127 else 63 for c in b)
    p = _P
    # viper reads these as unsigned, so shift everything by a bias to keep text that starts
    # off the top or left edge (a CYD band, a scrolling list) drawing its visible part
    B = 4096
    p[0] = x + B; p[1] = y + B; p[2] = color; p[3] = scale
    p[4] = _clip[0] + B; p[5] = _clip[1] + B; p[6] = _clip[2] + B; p[7] = _clip[3] + B
    p[8] = font.w; p[9] = font.h; p[10] = font.bpr; p[11] = font.first
    p[12] = font.count; p[13] = len(b); p[14] = _stride; p[15] = B
    _vtext(buf, b, font.d, p)
    return x + len(b) * font.w * scale


def tw(s, font=SMALL, scale=1):
    return len(s) * font.w * scale


def textc(s, cx, y, color, font=SMALL, scale=1):
    return text(s, cx - tw(s, font, scale) // 2, y, color, font, scale)


def textr(s, rx, y, color, font=SMALL, scale=1):
    return text(s, rx - tw(s, font, scale), y, color, font, scale)


def shadow(s, x, y, color, sh, font=SMALL, scale=1):
    text(s, x + 1, y + 1, sh, font, scale)
    return text(s, x, y, color, font, scale)


def wrap(s, width, font=SMALL):
    """Word-wrap text to a pixel width. Honours \\n. Returns list of lines."""
    cols = max(1, width // font.w)
    out = []
    for para in s.split('\n'):
        if not para:
            out.append('')
            continue
        line = ''
        for word in para.split(' '):
            while len(word) > cols:
                if line:
                    out.append(line)
                    line = ''
                out.append(word[:cols])
                word = word[cols:]
            if not line:
                line = word
            elif len(line) + 1 + len(word) <= cols:
                line += ' ' + word
            else:
                out.append(line)
                line = word
        out.append(line)
    return out


# ------------------------------------------------------------------ primitives
def fill(c):
    fb.fill(c)


def rect(x, y, w, h, c, f=True):
    if f:
        fb.fill_rect(x, y, w, h, c)
    else:
        fb.rect(x, y, w, h, c)


def rrect(x, y, w, h, r, c, f=True):
    """Rounded rectangle."""
    if r < 1 or w < 2 * r or h < 2 * r:
        return rect(x, y, w, h, c, f)
    if f:
        fb.fill_rect(x + r, y, w - 2 * r, h, c)
        fb.fill_rect(x, y + r, r, h - 2 * r, c)
        fb.fill_rect(x + w - r, y + r, r, h - 2 * r, c)
    else:
        fb.hline(x + r, y, w - 2 * r, c)
        fb.hline(x + r, y + h - 1, w - 2 * r, c)
        fb.vline(x, y + r, h - 2 * r, c)
        fb.vline(x + w - 1, y + r, h - 2 * r, c)
    r1 = r - 1
    fb.ellipse(x + w - r, y + r1, r1, r1, c, f, 1)
    fb.ellipse(x + r1, y + r1, r1, r1, c, f, 2)
    fb.ellipse(x + r1, y + h - r, r1, r1, c, f, 4)
    fb.ellipse(x + w - r, y + h - r, r1, r1, c, f, 8)


def line(x0, y0, x1, y1, c):
    fb.line(x0, y0, x1, y1, c)


def hline(x, y, w, c):
    fb.hline(x, y, w, c)


def vline(x, y, h, c):
    fb.vline(x, y, h, c)


def circle(x, y, r, c, f=True):
    fb.ellipse(x, y, r, r, c, f)


def ellipse(x, y, rx, ry, c, f=True, m=15):
    fb.ellipse(x, y, rx, ry, c, f, m)


def pixel(x, y, c):
    fb.pixel(x, y, c)


def vgrad(x, y, w, h, c1, c2):
    """Vertical gradient from c1 (top) to c2 (bottom)."""
    a, b = unrgb(c1), unrgb(c2)
    n = max(1, h - 1)
    for i in range(h):
        t = i / n
        fb.fill_rect(x, y + i, w, 1, rgb(int(a[0] + (b[0] - a[0]) * t),
                                         int(a[1] + (b[1] - a[1]) * t),
                                         int(a[2] + (b[2] - a[2]) * t)))


def bar(x, y, w, h, frac, c, bg, r=None):
    """Rounded progress bar."""
    r = h // 2 if r is None else r
    rrect(x, y, w, h, r, bg)
    fw = int(w * max(0.0, min(1.0, frac)))
    if fw >= 2 * r:
        rrect(x, y, fw, h, r, c)
    elif fw > 0:
        rect(x + 1, y + 1, max(1, fw - 1), h - 2, c)


@micropython.viper
def _vdim(dst: ptr16, p: ptr32):
    x0 = p[0]
    y0 = p[1]
    x1 = p[2]
    y1 = p[3]
    k = p[4]
    tint = p[5]
    t = ((tint & 0xFF) << 8) | ((tint >> 8) & 0xFF)
    t = (t >> 1) & 0x7BEF
    y = y0
    while y < y1:
        i = y * 240 + x0
        e = y * 240 + x1
        while i < e:
            v = dst[i]
            c = ((v & 0xFF) << 8) | ((v >> 8) & 0xFF)
            if k == 1:
                c = (c >> 1) & 0x7BEF
            elif k == 2:
                c = (c >> 2) & 0x39E7
            else:
                c = ((c >> 2) & 0x39E7) + ((c >> 3) & 0x18E3)
            if tint:
                c = ((c >> 1) & 0x7BEF) + t
            dst[i] = ((c & 0xFF) << 8) | ((c >> 8) & 0xFF)
            i += 1
        y += 1


def dim(x=0, y=0, w=W, h=H, k=1, tint=0):
    """Darken a region (k=1 half, k=2 quarter, k=3 ~3/8), optionally tinted."""
    x0, y0 = max(0, x), max(0, y)
    x1, y1 = min(W, x + w), min(H, y + h)
    if x1 <= x0 or y1 <= y0:
        return
    p = _P
    p[0] = x0; p[1] = y0; p[2] = x1; p[3] = y1; p[4] = k; p[5] = tint
    _vdim(buf, p)


# ---------------------------------------------------------------------- icons
_ICONS = {
    'learn': (
        "............",
        ".###....###.",
        "#...#..#...#",
        "#.#..##..#.#",
        "#..#.##.#..#",
        "#.#..##..#.#",
        "#..#.##.#..#",
        "#....##....#",
        ".####..####.",
        "....#..#....",
        ".....##.....",
        "............"),
    'console': (
        "############",
        "#..........#",
        "############",
        "#..........#",
        "#.#........#",
        "#..#.......#",
        "#...#......#",
        "#..#.......#",
        "#.#..####..#",
        "#..........#",
        "############",
        "............"),
    'arcade': (
        "............",
        "............",
        "..########..",
        ".#........#.",
        "#..#....#..#",
        "#.###..#.#.#",
        "#..#....#..#",
        "#..........#",
        "#...####...#",
        ".#.#....#.#.",
        "..#......#..",
        "............"),
    'profile': (
        ".....##.....",
        ".....##.....",
        "....####....",
        "############",
        ".##########.",
        "..########..",
        "...######...",
        "..########..",
        "..###..###..",
        ".###....###.",
        ".##......##.",
        "............"),
    'settings': (
        ".....##.....",
        "..#.####.#..",
        ".##########.",
        "..###..###..",
        ".###....###.",
        "####....####",
        "####....####",
        ".###....###.",
        "..###..###..",
        ".##########.",
        "..#.####.#..",
        ".....##....."),
    'lock': (
        "....####....",
        "...#....#...",
        "..#......#..",
        "..#......#..",
        ".##########.",
        ".##########.",
        ".#####.####.",
        ".####...###.",
        ".#####.####.",
        ".#####.####.",
        ".##########.",
        "............"),
    'check': (
        "............",
        "..........##",
        ".........###",
        "........###.",
        ".......###..",
        "##....###...",
        "###..###....",
        ".######.....",
        "..####......",
        "...##.......",
        "............",
        "............"),
    'star': (
        ".....##.....",
        ".....##.....",
        "....####....",
        "....####....",
        "############",
        ".##########.",
        "...######...",
        "...######...",
        "..###..###..",
        "..##....##..",
        ".##......##.",
        "............"),
    'bolt': (
        ".......##...",
        "......##....",
        ".....##.....",
        "....###.....",
        "...#######..",
        "..#######...",
        ".....###....",
        ".....##.....",
        "....##......",
        "...##.......",
        "..#.........",
        "............"),
    'trophy': (
        "############",
        "##.######.##",
        "#..######..#",
        "#..######..#",
        ".#.######.#.",
        "...######...",
        "....####....",
        ".....##.....",
        ".....##.....",
        "....####....",
        "...######...",
        "............"),
    'heart': (
        "............",
        ".###....###.",
        "#####..#####",
        "############",
        "############",
        "############",
        ".##########.",
        "..########..",
        "...######...",
        "....####....",
        ".....##.....",
        "............"),
    'chip': (
        "..#.#..#.#..",
        "..#.#..#.#..",
        ".##########.",
        "##........##",
        ".#.######.#.",
        "##.#....#.##",
        ".#.#....#.#.",
        "##.######.##",
        ".#........#.",
        ".##########.",
        "..#.#..#.#..",
        "..#.#..#.#.."),
    'wifi': (
        "............",
        "...######...",
        ".##......##.",
        "#..######..#",
        ".##......##.",
        "#..######..#",
        "..#......#..",
        "....####....",
        "...#....#...",
        ".....##.....",
        ".....##.....",
        "............"),
    'key': (
        "............",
        "..####......",
        ".#....#.....",
        "#..##..#....",
        "#..##..#####",
        "#......#####",
        ".#....#..#.#",
        "..####...#.#",
        "............",
        "............",
        "............",
        "............"),
    'flag': (
        ".#..........",
        ".#########..",
        ".##########.",
        ".#########..",
        ".########...",
        ".#########..",
        ".#..........",
        ".#..........",
        ".#..........",
        ".#..........",
        "###.........",
        "............"),
    'bug': (
        "..#......#..",
        "...#....#...",
        "....####....",
        "#..######..#",
        ".#.##..##.#.",
        "..########..",
        "###.####.###",
        "..########..",
        ".#.######.#.",
        "#..######..#",
        "....####....",
        "............"),
    'shield': (
        ".....##.....",
        "..########..",
        ".##########.",
        ".####..####.",
        ".###....###.",
        ".####..####.",
        ".####..####.",
        "..###..###..",
        "..########..",
        "...######...",
        ".....##.....",
        "............"),
    'mail': (
        "............",
        "############",
        "##........##",
        "#.#......#.#",
        "#..#....#..#",
        "#...#..#...#",
        "#....##....#",
        "#..........#",
        "#..........#",
        "############",
        "............",
        "............"),
    'skull': (
        "...######...",
        "..########..",
        ".##########.",
        ".#..####..#.",
        ".#..####..#.",
        ".##########.",
        "..###..###..",
        "...######...",
        "...#.##.#...",
        "...######...",
        "............",
        "............"),
}
_INAMES = list(_ICONS)


def _build_icons():
    d = bytearray([ord('F'), 12, 12, 32, len(_INAMES), 2])
    for name in _INAMES:
        for row in _ICONS[name]:
            v = 0
            for i, ch in enumerate(row):
                if ch == '#':
                    v |= 1 << (15 - i)
            d += bytes((v >> 8, v & 255))
    return Font(bytes(d))


ICONS = _build_icons()
del _ICONS


def icon(name, x, y, c, scale=1):
    try:
        i = _INAMES.index(name)
    except ValueError:
        return
    text(chr(32 + i), x, y, c, ICONS, scale)
