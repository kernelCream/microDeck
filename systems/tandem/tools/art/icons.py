"""The apps' icons: drawn as SVG on a 96 grid, a rounded square each, with its sign in white or in colours of its own."""
import io, math
import cairosvg
from PIL import Image
N = 96
def squircle(n=4.6, r=46, c=48):
    p = []
    for i in range(120):
        a = i * math.pi / 60; x, y = math.cos(a), math.sin(a)
        p.append('%.2f %.2f' % (c + r * math.copysign(abs(x) ** (2 / n), x), c + r * math.copysign(abs(y) ** (2 / n), y)))
    return 'M' + 'L'.join(p) + 'Z'
def gear(cx, cy, r0, r1, teeth=8, hole=0, top=.36, foot=.56):
    """A solid cog: flat teeth with slanted sides, and round corners from the stroke it's drawn with."""
    p = []; st = 2 * math.pi / teeth
    for i in range(teeth):
        a = i * st - math.pi / 2
        for r, d in ((r0, -foot / 2), (r1, -top / 2), (r1, top / 2), (r0, foot / 2)):
            p.append('%.2f %.2f' % (cx + r * math.cos(a + d * st), cy + r * math.sin(a + d * st)))
    s = 'M' + 'L'.join(p) + 'Z'
    if hole: s += 'M%g %ga%g %g 0 1 0 %g 0a%g %g 0 1 0 %g 0Z' % (cx - hole, cy, hole, hole, 2 * hole, hole, hole, -2 * hole)
    return s
def spark(x, y, r, k=.6):
    f = lambda v: math.copysign(abs(v) ** (2 / k), v)
    return 'M' + 'L'.join('%.2f %.2f' % (x + r * f(math.cos(i * math.pi / 32)), y + r * f(math.sin(i * math.pi / 32))) for i in range(64)) + 'Z'
def g(i, a, b, x2=0, y2=1): return '<linearGradient id="%s" x1="0" y1="0" x2="%g" y2="%g"><stop offset="0" stop-color="%s"/><stop offset="1" stop-color="%s"/></linearGradient>' % (i, x2, y2, a, b)
def icon(a, b, body, defs=''):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 96 96"><defs>' + g('bg', a, b) + '<linearGradient id="hl" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".38"/><stop offset=".12" stop-color="#fff" stop-opacity="0"/></linearGradient>' + defs +
            '<clipPath id="sq"><path d="%s"/></clipPath></defs><path d="%s" fill="url(#bg)"/><g clip-path="url(#sq)">' % (squircle(), squircle()) + body + '<path d="%s" fill="none" stroke="url(#hl)" stroke-width="3"/></g></svg>' % squircle(r=44.6))
W = 'fill="#fff"'
def S(w, c='#fff', o=1): return 'fill="none" stroke="%s" stroke-width="%g" stroke-linecap="round" stroke-linejoin="round" stroke-opacity="%g"' % (c, w, o)
PIN = 'M48 80C40 68 27 56 27 41a21 21 0 0 1 42 0C69 56 56 68 48 80Z'
CAR = 'M22 58c0-6 3-9 7-10l5-13c1.400-4 4-6 8-6h12c4 0 6.600 2 8 6l5 13c4 1 7 4 7 10v9c0 2-1 3-3 3h-46c-2 0-3-1-3-3Z'
ART = {
 'terminal': icon('#3b4664', '#161c30', '<path d="M27 33l17 15-17 15" %s/><path d="M52 64h19" %s/>' % (S(8.5, '#4ef0a0'), S(8.5))),
 'files': icon('#5cc3ff', '#1768f2', '<path d="M18 33c0-4 2-6 6-6h15c2 0 3.500.700 5 2.200l4.500 4.800H72c4 0 6 2 6 6v24H18Z" fill="#bfe4ff"/><path d="M18 43c0-3 2-5 5-5h50c3 0 5 2 5 5v22c0 4-2 6-6 6H24c-4 0-6-2-6-6Z" %s/>' % W),
 'editor': icon('#ffd65a', '#ff9417', '<path d="M25 24c0-3 2-5 5-5h30c3 0 5 2 5 5v48c0 3-2 5-5 5H30c-3 0-5-2-5-5Z" %s/><path d="M34 34h22M34 45h22M34 56h12" %s/><g transform="rotate(42 63 55)"><path d="M57.500 30c0-2.500 2-4 5.500-4s5.500 1.500 5.500 4v6h-11Z" fill="#ff6b7d"/><path d="M57.500 36h11v29l-5.500 11-5.500-11Z" fill="#3a63e8"/><path d="M60.500 70.500h5L63 76Z" fill="#1b2550"/></g>' % (W, S(4.6, '#ffb84a'))),
 'scan': icon('#38e6cf', '#0596a8', '<circle cx="48" cy="48" r="29" %s/><circle cx="48" cy="48" r="16" %s/><path d="M48 48L48 17A31 31 0 0 1 77.500 38.500Z" fill="#fff" fill-opacity=".5"/><path d="M48 48L68.500 27.500" %s/><circle cx="48" cy="48" r="5" %s/><circle cx="33" cy="59" r="5" fill="#ffe14d"/>' % (S(4.6, o=.95), S(4, o=.7), S(5), W)),
 'packets': icon('#8f8bff', '#4a36e0', '<rect x="19" y="24" width="38" height="10" rx="5" %s/><rect x="19" y="42" width="24" height="10" rx="5" fill="#ffd34d"/><rect x="19" y="60" width="16" height="10" rx="5" fill="#fff" fill-opacity=".75"/><circle cx="59" cy="55" r="13.500" fill="#fff" fill-opacity=".22" stroke="#fff" stroke-width="6.500"/><path d="M69.500 65.500L78 74" %s/>' % (W, S(8.5))),
 'map': icon('#b8ec8f', '#62cc6b', '<path d="M-2 66C20 58 28 78 50 74S80 58 100 64V100H-2Z" fill="#46b4ff"/><path d="M-2 40C24 34 34 52 58 40S84 14 100 12" %s/><path d="M30 -2C34 24 26 40 44 100" %s/><path d="M-2 40C24 34 34 52 58 40S84 14 100 12" %s/><path d="M57 72C49 60 39 52 39 40a18 18 0 0 1 36 0C75 52 65 60 57 72Z" fill="#ff4b55"/><circle cx="57" cy="40" r="7" %s/>' % (S(13, '#fff'), S(8, '#fff'), S(7.5, '#ffd04a'), W)),
 'level': icon('#e4f26a', '#8cc21e', '<rect x="13" y="34" width="70" height="28" rx="14" fill="#fff"/><rect x="18" y="39" width="60" height="18" rx="9" fill="#b9e04a"/><ellipse cx="48" cy="47" rx="10" ry="7" fill="#fff"/><path d="M34 37v22M62 37v22" %s/>' % S(3.6, '#4f7a10')),
 'gps': icon('#6df08a', '#12a84f', '<path d="M74 21c2-.800 3 .200 2.200 2.200L56 75c-1 2.600-4 2.500-4.700-.200L46 53 22.200 46.700c-2.700-.700-2.800-3.700-.200-4.700Z" %s/>' % W),
 'groove': icon('#ff8ac4', '#ea2f8d', ''.join('<rect x="%d" y="%d" width="25" height="25" rx="7" fill="%s" fill-opacity="%s"/>' % (x, y, c, o) for x, y, c, o in ((21, 21, '#fff', 1), (50, 21, '#fff', .45), (21, 50, '#fff', .45), (50, 50, '#ffe14d', 1)))),
 'car': icon('#ff6f61', '#d8152f', '<path d="%s" %s/><path d="M35.500 47l3.500-9c.600-1.600 1.600-2.200 3.200-2.200h11.600c1.600 0 2.600.600 3.200 2.200l3.500 9Z" fill="#c81a33"/><rect x="25" y="66" width="11" height="11" rx="3.500" fill="#fff"/><rect x="60" y="66" width="11" height="11" rx="3.500" fill="#fff"/><circle cx="32" cy="58" r="4.200" fill="#ffc93d"/><circle cx="64" cy="58" r="4.200" fill="#ffc93d"/><path d="M42 59h12" %s/>' % (CAR, W, S(4, '#c81a33'))),
 'monitor': icon('#2e3a5c', '#121830', '<path d="M8 52h18l7-22 13 40 9-27 6 9h27" %s/>' % S(7, '#ff5d73')),
 'settings': icon('#c3ccdc', '#75819a', '<path d="%s" fill="#fff" fill-rule="evenodd" stroke="#fff" stroke-width="3.500" stroke-linejoin="round"/>' % gear(48, 48, 22, 29, 8, 11.5)),
 'help': icon('#c08cff', '#7434ee', '<path d="M35 38c0-8 5.500-13 13.500-13S62 30 62 37c0 9.500-13 10.500-13 19.500" %s/><circle cx="49" cy="70" r="5.600" %s/>' % (S(9), W)),
 'academy': icon('#5fa8ff', '#3a4fe0', '<path d="M28 47v17c0 5 9 10 20 10s20-5 20-10V47Z" fill="#cfe0ff"/><path d="M48 23L14 40l34 17 34-17Z" %s stroke="#fff" stroke-width="3" stroke-linejoin="round"/><path d="M48 40L76 46v16" %s/><circle cx="76" cy="66" r="5.500" fill="#ffd34d"/>' % (W, S(4, '#ffd34d'))),
 'spark': icon('#ffb36b', '#e8467c', '<path d="M22 21h52c5 0 9 4 9 9v30c0 5-4 9-9 9H48L33 81c-1.500 1.200-3 .400-3-1.500V69h-8c-5 0-9-4-9-9V30c0-5 4-9 9-9Z" %s/><path d="%s" fill="#f0567a"/><path d="%s" fill="#ffa84a"/>' % (W, spark(43, 46, 18), spark(66, 33, 8.5))),
 'xray': icon('#123a63', '#050d1c', '<path d="M36 30v-9M36 75v-9M48 30v-9M48 75v-9M60 30v-9M60 75v-9M30 36h-9M75 36h-9M30 48h-9M75 48h-9M30 60h-9M75 60h-9" %s/><rect x="29" y="29" width="38" height="38" rx="7" fill="#0c2c4c" stroke="#6fe0ff" stroke-width="4.5"/><rect x="40" y="40" width="16" height="16" rx="3.5" fill="#ffc24d"/><rect x="0" y="44" width="96" height="30" fill="url(#ray)"/><path d="M4 74h88" %s/>' % (S(4.6, '#6fe0ff'), S(4, '#c9fbff')), '<linearGradient id="ray" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#6fe0ff" stop-opacity="0"/><stop offset="1" stop-color="#6fe0ff" stop-opacity=".6"/></linearGradient>'),
 'apps': icon('#4d5a80', '#28304e', ''.join('<circle cx="%d" cy="%d" r="7" fill="%s"/>' % (27 + i % 3 * 21, 27 + i // 3 * 21, c) for i, c in enumerate(('#ff6b6b', '#ffb13d', '#ffe14d', '#5fe08a', '#fff', '#3fd6e8', '#5aa2ff', '#a07bff', '#ff7ac6')))),
}
def render(name, px):
    """Straight alpha, from four times the size."""
    im = Image.open(io.BytesIO(cairosvg.svg2png(ART[name].encode(), output_width=px * 4, output_height=px * 4))).convert('RGBa')
    return im.resize((px, px), Image.LANCZOS if px > 24 else Image.BOX).convert('RGBA')
if __name__ == '__main__':
    import sys
    sh = Image.new('RGB', (7 * 150, 2 * 210), (30, 34, 60))
    for i, n in enumerate(ART):
        x, y = i % 7 * 150, i // 7 * 210
        for px, k, ox, oy in ((40, 3, 8, 4), (32, 2, 8, 130), (18, 3, 80, 134)):
            im = render(n, px).resize((px * k, px * k), Image.NEAREST); sh.paste(im, (x + ox, y + oy), im)
    sh.save(sys.argv[1])
