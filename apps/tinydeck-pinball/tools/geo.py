"""TinyDeck Pinball - the table "Nebula": geometry, shared by the art generator and the physics.

World units: 1 unit = 1/10.4167 mm on the device (the ball, 27 units, is 2.6 mm across: a real pinball
ball scaled into the TinyDeck). x right, y down (toward the player). The upper screen (CYD, 57.6 x 43.2 mm)
shows x 0..600, y 0..450; the lower screen (Cardputer, 26.4 x 14.85 mm) shows a 275 x 155 window whose
place is set by the screen gap and offset (calibrated on the device), so the lower table is described in
its own local units and moved into place at run time.
"""
import math

TOP_W, TOP_H = 600, 450
BOT_W, BOT_H = 275, 155
UNITS_PER_MM = 600 / 57.6
TOP_PX = 320 / TOP_W           # CYD pixels per unit
BOT_PX = 240 / BOT_W           # Cardputer pixels per unit
DMD_H = 52.5                   # the score display across the top of the upper screen (28 px)
BALL_R = 13.5
DEF_GAP_MM, DEF_OFF_MM = 20.0, 6.5   # screen gap; lower screen's centre this far left of the upper's
                                     # (the deck's fit, as lined up by eye in Rollaway on 2026-12-12)


def bottom_origin(gap_mm=DEF_GAP_MM, off_mm=DEF_OFF_MM):
    ox = TOP_W / 2 - off_mm * UNITS_PER_MM - BOT_W / 2
    oy = TOP_H + gap_mm * UNITS_PER_MM
    return ox, oy

# materials
RAIL, RUBBER, SLING, BUMPER, DROP, STANDUP, POST, ONEWAY = range(8)
MAT_NAMES = ["RAIL", "RUBBER", "SLING", "BUMPER", "DROP", "STANDUP", "POST", "ONEWAY"]

# switches (sensors and targets report these)
SWITCHES = ["LANE0", "LANE1", "LANE2", "LORB_TOP", "LORB_BOT", "RORB_TOP", "RORB_BOT", "SPINNER",
            "SHOOTER", "GATE", "INLANE_L", "INLANE_R"]
SW = {n: i for i, n in enumerate(SWITCHES)}

# ---------------------------------------------------------------- the upper table
segs = []      # (ax, ay, bx, by, thickness, mat, id)
circs = []     # (x, y, r, mat, id)
sensors = []   # (x0, y0, x1, y1, switch)


def seg(a, b, mat=RAIL, t=3.0, ident=0):
    segs.append((a[0], a[1], b[0], b[1], t, mat, ident))


def poly(pts, mat=RAIL, t=3.0, closed=False):
    for i in range(len(pts) - 1 + (1 if closed else 0)):
        seg(pts[i], pts[(i + 1) % len(pts)], mat, t)


def arc(cx, cy, r, a0, a1, step=6):
    n = max(2, int(abs(a1 - a0) / step) + 1)
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * k / (n - 1))),
             cy + r * math.sin(math.radians(a0 + (a1 - a0) * k / (n - 1)))) for k in range(n)]


TOP_Y = 58
LC = (166, 208, 150)   # left corner arc: centre, radius
RC = (476, 178, 120)

# The gate: where the ball leaves this screen for the Cardputer's. It is exactly the Cardputer screen's width
# (less its side rails), straight above it, so a ball goes down under the bezel in a straight line and comes
# out on the Cardputer screen right below where it went in (as in Rollaway). The lower part of this table
# funnels everything into it.
_BOX, _BOY = bottom_origin()
GATE_L, GATE_R = _BOX + 4, _BOX + BOT_W - 4   # the passage's walls (the Cardputer screen's side rails, run up)
GATE_C = (GATE_L + GATE_R) / 2
L_DIAG = ((16, 380), (GATE_L, TOP_H))         # from the left orbit down into the gate
R_DIAG = ((560, 335), (GATE_R, TOP_H))        # from the right orbit and the shooter lane's wall
OUTER = [L_DIAG[1], L_DIAG[0]] + arc(LC[0], LC[1], LC[2], 180, 270) + arc(RC[0], RC[1], RC[2], 270, 360) + [(596, 470)]
poly(OUTER, RAIL, 4)
seg(R_DIAG[0], R_DIAG[1], RAIL, 4)

# the shooter lane, its gate and the plunger's floor
seg((560, 450), (560, 200), RAIL, 3)
circs.append((560, 200, 4, POST, 0))
seg((596, 200), (560, 200), ONEWAY, 1.5)      # one-way: a ball may leave the lane, not fall back in
seg((560, 462), (596, 462), RAIL, 2)
PLUNGER_X, PLUNGER_Y = 578, 438                # the plunger's tip (the ball sits on it)

# the orbit lanes down both sides
# (they end above the funnel: a ball coming down one rolls down a diagonal into the gate)
ORB_L_END, ORB_R_END = 330, 320
seg((64, 200), (64, ORB_L_END), RAIL, 3)
seg((516, 200), (516, ORB_R_END), RAIL, 3)
circs.append((64, 200, 5, POST, 0))
circs.append((516, 200, 5, POST, 0))
circs.append((64, ORB_L_END, 4, POST, 0))
circs.append((516, ORB_R_END, 4, POST, 0))

# three rollover lanes under the top arch
LANE_X = [240, 290, 340]
for x in (215, 265, 315, 365):
    seg((x, 100), (x, 140), RAIL, 2.5)
    circs.append((x, 100, 4, POST, 0))
    circs.append((x, 140, 4, POST, 0))
for i, x in enumerate(LANE_X):
    sensors.append((x - 18, 108, x + 18, 132, SW["LANE%d" % i]))

# pop bumpers (planets)
BUMPERS = [(240, 196), (340, 196), (290, 262)]
BUMPER_R = 22
for i, (x, y) in enumerate(BUMPERS):
    circs.append((x, y, BUMPER_R, BUMPER, i))

# the drop target bank, on the left
BANK_X0, BANK_X1, BANK_Y0, BANK_Y1 = 64, 104, 192, 308
DROPS = [(200, 228), (236, 264), (272, 300)]
seg((BANK_X0, BANK_Y0), (BANK_X1, BANK_Y0), RAIL, 3)
seg((BANK_X0, BANK_Y1), (BANK_X1, BANK_Y1), RAIL, 3)
seg((92, BANK_Y0), (92, BANK_Y1), RAIL, 3)                  # behind the targets
for y0, y1 in [(BANK_Y0, 200), (228, 236), (264, 272), (300, BANK_Y1)]:
    seg((BANK_X1, y0), (BANK_X1, y1), RAIL, 3)
for i, (y0, y1) in enumerate(DROPS):
    seg((BANK_X1 + 2, y0 + 1), (BANK_X1 + 2, y1 - 1), DROP, 3, i)

# the black hole (a kickout saucer)
SAUCER = (420, 300)

# two standup targets on the right lane's guide
STANDUPS = [(230, 256), (286, 312)]
for i, (y0, y1) in enumerate(STANDUPS):
    seg((511, y0), (511, y1), STANDUP, 2.5, i)

# slingshots, either side of the gate: a rubber kicker face on each, posts at the corners. Between each and
# the gate's wall, an inlane (38 units: the ball is 27) down to the Cardputer's flippers.
_SL, _SR = GATE_L + 38, GATE_R - 38
SLINGS = [((_SL, 336), (_SL, 412), (GATE_L + 70, 432)), ((_SR, 336), (_SR, 412), (GATE_R - 70, 432))]
for i, (a, b, c) in enumerate(SLINGS):
    seg(a, c, SLING, 3, i)
    seg(a, b, RAIL, 3)
    seg(b, c, RAIL, 3)
    circs.append((a[0], a[1], 6, POST, 0))
    circs.append((c[0], c[1], 6, POST, 0))

# sensors along the orbit and the shooter lane
sensors += [(18, 210, 62, 228, SW["LORB_TOP"]), (18, 312, 62, 330, SW["LORB_BOT"]),
            (518, 210, 558, 228, SW["RORB_TOP"]), (518, 296, 558, 314, SW["RORB_BOT"]),
            (18, 292, 62, 308, SW["SPINNER"]), (562, 360, 594, 450, SW["SHOOTER"]),
            (562, 150, 594, 196, SW["GATE"])]
SPINNER_Y = 300

# ---------------------------------------------------------------- the lower table (its own units)
bsegs = []
bcircs = []
bsensors = []


def bseg(a, b, mat=RAIL, t=3.0, ident=0):
    bsegs.append((a[0], a[1], b[0], b[1], t, mat, ident))


# the inlane rails run down onto the flippers' top surfaces (no notch at the pivot for a ball to rest in)
L_WALL = [(4, -2), (4, 26), (33.2, 37.8), (50.5, 47.8)]
R_WALL = [(271, -2), (271, 26), (241.8, 37.8), (224.5, 47.8)]
for w in (L_WALL, R_WALL):
    for i in range(len(w) - 1):
        bseg(w[i], w[i + 1], RAIL, 3)
# flippers: pivot, length, base and tip radius, rest and raised angles (degrees, y down)
FLIPPERS = [dict(px=52, py=64, len=66, r0=11, r1=5.5, rest=30, up=-26),
            dict(px=223, py=64, len=66, r0=11, r1=5.5, rest=150, up=206)]
bsensors += [(6, 4, 38, 26, SW["INLANE_L"]), (237, 4, 269, 26, SW["INLANE_R"])]
DRAIN_Y = BOT_H + 18          # below this (local), the ball is gone

# the walls through the gap between the screens: from the gate's corners (upper table) down to the lower
# table's side rails. Straight down when the screens sit as fitted (DEF_GAP_MM, DEF_OFF_MM).
GAP_LEFT = ((GATE_L, TOP_H), (4, -2))       # (upper point, lower local point)
GAP_RIGHT = ((GATE_R, TOP_H), (271, -2))
