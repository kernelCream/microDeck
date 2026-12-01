from PIL import Image, ImageDraw
import geo, math
S = 1.2
ox, oy = geo.bottom_origin()
W, H = int(660 * S), int((oy + geo.BOT_H + 40) * S)
im = Image.new("RGB", (W, H), (20, 20, 30)); d = ImageDraw.Draw(im)
T = lambda x, y: ((x + 30) * S, (y + 10) * S)
d.rectangle([T(0, 0), T(600, 450)], outline=(60, 60, 90))
d.rectangle([T(ox, oy), T(ox + 275, oy + 155)], outline=(60, 60, 90))
d.rectangle([T(0, 0), T(600, geo.DMD_H)], fill=(40, 20, 0))
col = {geo.RAIL: (200, 200, 210), geo.RUBBER: (90, 90, 90), geo.SLING: (255, 80, 80), geo.DROP: (255, 160, 0),
       geo.STANDUP: (255, 230, 0), geo.ONEWAY: (0, 200, 255), geo.POST: (150, 150, 150), geo.BUMPER: (200, 60, 255)}
for ax, ay, bx, by, t, m, i in geo.segs:
    d.line([T(ax, ay), T(bx, by)], fill=col[m], width=max(1, int(2 * t * S)))
for x, y, r, m, i in geo.circs:
    d.ellipse([T(x - r, y - r), T(x + r, y + r)], outline=col[m], width=2)
for x0, y0, x1, y1, s in geo.sensors:
    d.rectangle([T(x0, y0), T(x1, y1)], outline=(0, 120, 60))
for ax, ay, bx, by, t, m, i in geo.bsegs:
    d.line([T(ax + ox, ay + oy), T(bx + ox, by + oy)], fill=col[m], width=max(1, int(2 * t * S)))
for (u, l) in (geo.GAP_LEFT, geo.GAP_RIGHT):
    d.line([T(*u), T(l[0] + ox, l[1] + oy)], fill=(120, 120, 120), width=2)
for f in geo.FLIPPERS:
    for a, c in ((f["rest"], (255, 255, 255)), (f["up"], (90, 90, 120))):
        px, py = f["px"] + ox, f["py"] + oy
        tx, ty = px + f["len"] * math.cos(math.radians(a)), py + f["len"] * math.sin(math.radians(a))
        d.line([T(px, py), T(tx, ty)], fill=c, width=int(2 * f["r1"] * S))
        d.ellipse([T(px - f["r0"], py - f["r0"]), T(px + f["r0"], py + f["r0"])], outline=c)
x, y = geo.SAUCER; d.ellipse([T(x - 12, y - 12), T(x + 12, y + 12)], outline=(255, 120, 0), width=2)
d.ellipse([T(geo.PLUNGER_X - 13.5, geo.PLUNGER_Y - 27), T(geo.PLUNGER_X + 13.5, geo.PLUNGER_Y)], outline=(220, 220, 255), width=2)
im.save("../preview/wire.png")
print(W, H, ox, oy)
