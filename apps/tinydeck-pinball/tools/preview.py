import numpy as np, time
from PIL import Image
import geo, art
t = time.time()
cvt, litt, ownt = art.paint_top()
ox, oy = geo.bottom_origin()
cvb, litb, ownb = art.paint_bottom(ox, oy)
print("painted in %.1f s" % (time.time() - t))
def img(cv, a): return Image.fromarray((np.clip(cv.out(a), 0, 1) * 255).astype(np.uint8))
for name, cv, lit in (("top", cvt, litt), ("bot", cvb, litb)):
    img(cv, cv.img).save("../preview/%s_off.png" % name)
    img(cv, lit).save("../preview/%s_lit.png" % name)
# the device: both screens at true physical size and place (scale: pixels of the upper screen)
def mock(top, bot, path):
    s = 3
    W = 320 * s; gap = (oy - 450) * geo.TOP_PX * s
    bh = 155 * geo.TOP_PX * s; bw = 275 * geo.TOP_PX * s
    H = int(240 * s + gap + bh + 20)
    m = Image.new("RGB", (W + 40, H), (24, 24, 28))
    m.paste(top.resize((320 * s, 240 * s), Image.LANCZOS), (20, 0))
    m.paste(bot.resize((int(bw), int(bh)), Image.LANCZOS), (20 + int(ox * geo.TOP_PX * s), int(240 * s + gap)))
    m.save(path)
mock(img(cvt, cvt.img), img(cvb, cvb.img), "../preview/device_off.png")
mock(img(cvt, litt), img(cvb, litb), "../preview/device_lit.png")
