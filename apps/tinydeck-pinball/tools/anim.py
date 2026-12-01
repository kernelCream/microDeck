import csv, math, sys
from PIL import Image, ImageDraw
import geo
ox, oy = geo.bottom_origin()
top = Image.open("../preview/top_off.png").convert("RGB")
bot = Image.open("../preview/bot_off.png").convert("RGB")
S = 2   # upper-screen pixels x2
gap = (oy - 450) * geo.TOP_PX * S
H = int(240 * S + gap + 155 * geo.TOP_PX * S + 10)
bw, bh = int(275 * geo.TOP_PX * S), int(155 * geo.TOP_PX * S)
base = Image.new("RGB", (320 * S, H), (22, 22, 26))
base.paste(top.resize((320 * S, 240 * S), Image.LANCZOS), (0, 0))
base.paste(bot.resize((bw, bh), Image.LANCZOS), (int(ox * geo.TOP_PX * S), int(240 * S + gap)))
k = geo.TOP_PX * S
def P(x, y): return (x * k, y * k)
rows = [r for r in csv.reader(open("host/traj.csv")) if r[0] == sys.argv[1]]
frames = []
for r in rows[::4]:   # 16 ms frames
    n, t, x, y, a0, a1, py = r[0], float(r[1]), float(r[2]), float(r[3]), float(r[4]), float(r[5]), float(r[6])
    im = base.copy(); d = ImageDraw.Draw(im)
    for f, a in zip(geo.FLIPPERS, (a0, a1)):
        px, py2 = f["px"] + ox, f["py"] + oy
        tx, ty = px + f["len"] * math.cos(a), py2 + f["len"] * math.sin(a)
        d.line([P(px, py2), P(tx, ty)], fill=(240, 240, 250), width=int(2 * f["r1"] * k + 2))
        d.ellipse([P(px - f["r0"], py2 - f["r0"]), P(px + f["r0"], py2 + f["r0"])], fill=(240, 240, 250))
    vis = y < 450 or (oy <= y <= oy + 155 and ox <= x <= ox + 275)
    c = (230, 230, 240) if vis else (90, 90, 100)
    d.ellipse([P(x - 13.5, y - 13.5), P(x + 13.5, y + 13.5)], fill=c)
    d.text((4, H - 14), "t %.2f" % t, fill=(200, 200, 200))
    frames.append(im)
frames[0].save("../preview/anim%s.gif" % sys.argv[1], save_all=True, append_images=frames[1:600], duration=16, loop=0)
# a strip of stills for a quick look
strip = Image.new("RGB", (320 * S * 4 // 2, H // 2 * 2), (0, 0, 0))
for i, fi in enumerate([10, 60, 120, 200, 300, 400, 500, 590][:8]):
    if fi < len(frames):
        strip.paste(frames[fi].resize((320 * S // 2, H // 2)), ((i % 4) * 320 * S // 2, (i // 4) * H // 2))
strip.save("../preview/strip%s.png" % sys.argv[1])
print(len(frames), "frames")
