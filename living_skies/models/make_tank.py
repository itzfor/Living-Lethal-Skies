# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The guard tank of mission 2 (the game's objects 100-119, true duplicates: duplicates.py): an anti-aircraft Gepard, piece by piece.

blender -b --factory-startup -P make_tank.py -- <tankA.npz from read_model.py> <out.npz> [picture.png]     (QUICK=1: only the picture)

Rules, axes and file as in make_dish.py, whose tools it uses. The game's pieces, sizes kept: 1 hull, 2 fenders and skirts, 4 running gear,
5 turret with its radars (turns), 6 both guns (go up and down in the turret); 0, 3, 7, 8 are empty. As big as the game's: twice a real one.
Front = minus z here; written with f = metres forward. Material 0 = painted (the shader adds the camouflage), 2 = steel, 3 = dark.
"""
import os
here = os.path.dirname(os.path.abspath(__file__))
SOURCE = open(os.path.join(here, 'make_dish.py')).read()
exec(SOURCE.split('def onto(p)')[0])
AX, SIDE, MID, RIM, DEEP = np.array([0, 1., 0]), np.array([1., 0, 0]), np.zeros(3), 0., 0.

OLIVE, PALE, TRACK, RUBBER, IRON = (.205, .225, .145), (.25, .27, .18), (.17, .15, .13), (.085, .083, .08), (.20, .20, .19)
LENS = (.05, .09, .11)
P = lambda x, y, f: np.array([x, y, -f], float)
HULL, SKIRT, GEAR, TURRET, GUNS = 1, 2, 4, 5, 6


def block(s, x0, x1, y0, y1, f0, f1, colour, made, piece, cell=1.6, bottom=True):
    s.box(((x0 + x1) / 2, (y0 + y1) / 2, -(f0 + f1) / 2), (x1 - x0, y1 - y0, f1 - f0), colour, made, piece, cell=cell, bottom=bottom)


def prism(s, line, x0, x1, colour, made, piece, cell=1.2, x0b=None, x1b=None):
    """a shape seen from the side: line = (f, y) going round, convex; x0b, x1b: narrower toward the top of the line's box"""
    line = np.asarray(line, float); lo, hi = line[:, 1].min(), line[:, 1].max(); mid = line.mean(0)
    wide = lambda y: ((x0 + ((x0 if x0b is None else x0b) - x0) * (y - lo) / (hi - lo)), (x1 + ((x1 if x1b is None else x1b) - x1) * (y - lo) / (hi - lo)))
    L, R = [P(wide(y)[0], y, f) for f, y in line], [P(wide(y)[1], y, f) for f, y in line]; c = P((x0 + x1) / 2, mid[1], mid[0])
    for k in range(len(line)):
        j = (k + 1) % len(line); q = [L[k], L[j], R[j], R[k]]; n = np.cross(q[1] - q[0], q[3] - q[0])
        s.quad(*(q if n @ (sum(q) / 4 - c) > 0 else q[::-1]), colour, made, piece, cell)
    for ring, way in ((L, -1), (R, 1)):
        m = sum(ring) / len(ring)
        for k in range(len(ring)):
            t = np.array([m, ring[k], ring[(k + 1) % len(ring)]]); n = np.cross(t[1] - t[0], t[2] - t[0]); n = n / (np.linalg.norm(n) + 1e-12)
            s.tris(t[None], n if n[0] * way > 0 else -n, colour, made, piece)


def wheel(s, side, f, y, r, x, wide, level, colour, hub=True):
    g = (22, 14, 8)[level]
    s.turned(P(side * x, y, f), (side, 0, 0), [(-wide / 2, 0), (-wide / 2, r), (wide / 2, r), (wide / 2, r * .80)], RUBBER, METAL, GEAR, g)
    s.turned(P(side * x, y, f), (side, 0, 0), [(wide / 2, r * .80), (wide / 2 - .10, r * .72), (wide / 2 - .10, r * .34), (wide / 2 + .04, r * .28), (wide / 2 + .04, 0)] if level < 2 else [(wide / 2, r * .8), (wide / 2, 0)], colour, PANEL, GEAR, g)
    if level == 0 and hub:
        for k in range(8):
            a = k * math.pi / 4; s.turned(P(side * (x + wide / 2 - .1), y + math.sin(a) * r * .52, f + math.cos(a) * r * .52), (side, 0, 0), [(0, .05), (.05, .05), (.05, 0)], IRON, METAL, GEAR, 5)


def gear(s, level):
    # The track's way round, seen from the side.
    front, back = (5.75, 1.18, .70), (-5.80, 1.12, .74)
    way = []
    for (f, y, r), a0, a1 in ((front, 90, -58), (back, 238, 90)):
        for a in np.linspace(math.radians(a0), math.radians(a1), (9, 6, 4)[level]): way.append((f + (r + .12) * math.cos(a), y + (r + .12) * math.sin(a)))
    k = next(i for i, v in enumerate(way) if v[0] < 0)
    low = [(4.75, .10), (-4.75, .10)]
    way = way[:k] + low + way[k:]
    way = np.array(way); way = np.concatenate([way, way[:1]])
    for side in (-1, 1):
        x0, x1 = 2.02, 3.22
        mid = np.array([0, 1.])
        for a, b in zip(way[:-1], way[1:]):
            d = (b - a) / (np.linalg.norm(b - a) + 1e-9); n = np.array([d[1], -d[0]]); n = n if n @ ((a + b) / 2 - mid) > 0 or abs((a + b)[0] / 2) < 4 and (n[1] > 0) == ((a + b)[1] / 2 > 1) else -n
            for off, out in ((.10, 1), (0, -1)):
                q = [P(side * x0, a[1] + n[1] * off, a[0] + n[0] * off), P(side * x1, a[1] + n[1] * off, a[0] + n[0] * off), P(side * x1, b[1] + n[1] * off, b[0] + n[0] * off), P(side * x0, b[1] + n[1] * off, b[0] + n[0] * off)]
                w = P(0, n[1] * out, n[0] * out) ; m = np.cross(q[1] - q[0], q[3] - q[0]); s.quad(*(q if m @ w > 0 else q[::-1]), TRACK, METAL, GEAR, 1.2)
            for x, o in ((x0, -side), (x1, side)):
                q = [P(side * x, a[1], a[0]), P(side * x, b[1], b[0]), P(side * x, b[1] + n[1] * .1, b[0] + n[0] * .1), P(side * x, a[1] + n[1] * .1, a[0] + n[0] * .1)]; m = np.cross(q[1] - q[0], q[3] - q[0]); s.quad(*(q if m[0] * o > 0 else q[::-1]), TRACK, METAL, GEAR, 1.2)
        if level == 0:  # the links' bars
            length = np.r_[0, np.cumsum(np.linalg.norm(np.diff(way, axis=0), axis=1))]
            for at in np.arange(.15, length[-1], .34):
                i = min(np.searchsorted(length, at, side='right') - 1, len(way) - 2); t = (at - length[i]) / (length[i + 1] - length[i]); p = way[i] + (way[i + 1] - way[i]) * t; d = (way[i + 1] - way[i]) / (length[i + 1] - length[i])
                n = np.array([d[1], -d[0]]); n = n if n @ (p - mid) > 0 or abs(p[0]) < 4 and (n[1] > 0) == (p[1] > 1) else -n
                if p[1] < .3 and abs(p[0]) < 4.6: continue  # on the ground: never seen
                c = p + n * .13; s.box(P(side * (x0 + x1) / 2, c[1], c[0]), (1.22, .08, .15), TRACK, METAL, GEAR, x=(1, 0, 0), y=P(0, n[1], n[0]), cell=3)
        for f in np.linspace(4.35, -4.35, 7): wheel(s, side, f, .86, .74, 2.80, .72, level, OLIVE)
        wheel(s, side, front[0], front[1], front[2], 2.78, .66, level, OLIVE); wheel(s, side, back[0], back[1], back[2] - .06, 2.78, .7, level, IRON)
        if level == 0:
            for k in range(11):
                a = 2 * math.pi * k / 11; s.box(P(side * 2.78, back[1] + math.sin(a) * .74, back[0] + math.cos(a) * .74), (.8, .16, .16), IRON, METAL, GEAR, y=P(0, math.sin(a), math.cos(a)))
        if level < 2:
            for f in (3.2, 1.1, -1.1, -3.2): s.turned(P(side * 2.3, 1.72, f), (side, 0, 0), [(0, .17), (.7, .17), (.7, 0)], RUBBER, METAL, GEAR, 8)


def hull(s, level):
    prism(s, [(6.1, 2.24), (4.9, .85), (-6.3, .85), (-7.0, 1.6), (-7.0, 2.3)], -2.0, 2.0, OLIVE, PANEL, HULL)                      # lower, between the tracks
    prism(s, [(6.40, 2.34), (6.1, 2.22), (-7.0, 2.26), (-7.55, 2.50), (-7.35, 3.18), (-1.6, 3.42), (2.6, 3.42), (3.3, 3.30)], -3.0, 3.0, OLIVE, PANEL, HULL, 1.2, -2.65, 2.65)
    if level == 2: return
    # Front: towing eyes, lamps, the driver's hatch with its glasses, a wave board, spare links.
    for x in (-1.5, 1.5):
        s.turned(P(x - .09, 1.75, 5.95), (1, 0, 0), [(0, .20), (.18, .20)], IRON, METAL, HULL, 10); s.box(P(x * 1.45, 2.78, 5.15), (.5, .34, .3), OLIVE, PANEL, HULL)
        s.turned(P(x * 1.45, 2.8, 5.30), (0, .1, -1), [(0, .15), (.06, .14), (.06, 0)], (.30, .30, .27), BLACK, HULL, 10)
    slope = P(0, 1.95, 0) * 0 + np.array([0, math.cos(.36), -math.sin(.36)]); along = np.array([0, -math.sin(.36), -math.cos(.36)])
    top = lambda x, t, up=0.: P(x, 3.30, 3.3) + along * t + slope * up
    s.box(top(0, 1.15, .05), (4.4, .16, .10), OLIVE, PANEL, HULL, y=slope)
    if level == 0:
        for k in range(5): s.box(top(-1.2 + k * .6, 2.1, .06), (.52, .12, .42), TRACK, METAL, HULL, y=slope)
        for x in (-1.9, 1.9): s.tube(top(x, .5, .08), top(x * .8, 2.6, .08), .045, IRON, METAL, HULL, 6)
    s.turned(P(1.25, 3.38, 2.75), (0, 1, 0), [(0, .52), (.14, .50), (.19, .40), (.19, 0)], PALE, PANEL, HULL, (20, 12)[level])
    for k in (-1, 0, 1): s.box(P(1.25 + k * .36, 3.50, 3.32 - abs(k) * .12), (.28, .16, .15), LENS, BLACK, HULL, x=(1, 0, .35 * k))
    s.box(P(-1.35, 3.50, 2.55), (1.2, .22, .9), OLIVE, PANEL, HULL)                                                               # the small motor that feeds the radars
    # Behind: grilles over the motor, exhausts, boxes, tow rope, tools.
    for x in (-1.45, 1.45):
        block(s, x - .95, x + .95, 3.2, 3.42, -6.3, -4.2, IRON, METAL, HULL)
        block(s, x - .85, x + .85, 3.40, 3.44, -6.2, -4.3, RUBBER, BLACK, HULL)
        for k in range((11, 6)[level]): s.box(P(x, 3.47, -4.42 - k * (1.68 / (10, 5)[level])), (1.72, .10, (.08, .14)[level]), PALE, PANEL, HULL, y=(0, 1, .5))
    s.turned(P(0, 3.38, -5.2), (0, 1, 0), [(0, .42), (.08, .42), (.08, 0)], OLIVE, PANEL, HULL, 14)
    for x in (-2.35, 2.35):
        block(s, x - .32, x + .32, 2.55, 3.05, -7.75, -7.35, IRON, METAL, HULL)
        for k in range(4): block(s, x - .27, x + .27, 2.60 + k * .11, 2.65 + k * .11, -7.80, -7.72, RUBBER, BLACK, HULL)
    for x in (-1.2, 1.2): s.turned(P(x - .09, 1.95, -7.1), (1, 0, 0), [(0, .20), (.18, .20)], IRON, METAL, HULL, 10)
    block(s, -.75, .75, 2.45, 3.0, -7.95, -7.45, OLIVE, PANEL, HULL)
    if level == 0:
        rope = [P(-2.45, 3.32, 1.6), P(-2.5, 3.32, -1.5), P(-2.45, 3.30, -3.6), P(-2.2, 3.28, -4.0)]
        for a, b in zip(rope[:-1], rope[1:]): s.tube(a, b, .055, IRON, METAL, HULL, 6)
        s.tube(P(2.45, 3.34, 1.4), P(2.45, 3.34, -1.0), .035, (.22, .15, .08), METAL, HULL, 5); s.box(P(2.45, 3.34, 1.55), (.3, .05, .4), IRON, METAL, HULL)
        s.tube(P(2.25, 3.34, .4), P(2.25, 3.34, -2.6), .045, IRON, METAL, HULL, 5)
        for x in (-2.55, 2.55): s.box(P(x, 2.5, -7.55), (.24, .16, .08), (.35, .03, .02), BLACK, HULL)


def skirts(s, level):
    for side in (-1, 1):
        x = lambda a, b: (min(side * a, side * b), max(side * a, side * b))
        block(s, *x(2.0, 3.55), 2.52, 2.64, -6.75, 5.6, OLIVE, PANEL, SKIRT)
        prism(s, [(5.6, 2.64), (5.6, 2.52), (6.75, 1.95), (6.85, 2.03)], *x(2.0, 3.55), OLIVE, PANEL, SKIRT)                       # mudguards
        prism(s, [(-6.75, 2.52), (-6.75, 2.64), (-7.0, 2.1), (-6.92, 2.05)], *x(2.0, 3.55), OLIVE, PANEL, SKIRT)
        n = (6, 6, 1)[level]; long = 11.9 / n
        for k in range(n):
            f0 = -6.4 + k * long; gap = .035 if n > 1 else 0
            block(s, *x(3.50, 3.60), 1.60 + (.10 if k in (0, n - 1) and n > 1 else 0), 2.60, f0 + gap, f0 + long - gap, OLIVE, PANEL, SKIRT)
            if level == 0:
                for f in (f0 + .3, f0 + long - .3): s.turned(P(side * 3.60, 2.42, f), (side, 0, 0), [(0, .06), (.04, .06), (.04, 0)], IRON, METAL, SKIRT, 6)
        if level < 2:
            for f0, f1 in ((-5.9, -3.9), (-3.6, -2.0), (2.7, 4.3)): block(s, *x(2.75, 3.45), 2.64, 3.02, f0, f1, PALE if f0 < -5 else OLIVE, PANEL, SKIRT)


def turret(s, level):
    g = (32, 20, 10)[level]
    s.turned(P(0, 3.1, -.1), (0, 1, 0), [(0, 1.95), (.42, 1.95), (.42, 0)], OLIVE, PANEL, TURRET, g)
    prism(s, [(3.0, 3.50), (3.35, 4.25), (2.55, 5.45), (.9, 5.85), (-2.7, 5.85), (-3.55, 5.35), (-3.75, 4.1), (-3.3, 3.50)], -1.62, 1.62, OLIVE, PANEL, TURRET, 1.0, -1.38, 1.38)
    for side in (-1, 1): s.turned(P(side * 1.3, 4.8, -.6), (side, 0, 0), [(0, .72), (.40, .72), (.46, .62), (.46, 0)], IRON, METAL, TURRET, g)  # the guns hang here
    # Tracking radar in front: a round drum with a pale cover, in its fork.
    s.turned(P(0, 4.75, 3.0), (0, .05, -1), [(-.4, .80), (.55, .95), (1.15, .95), (1.30, .88)], OLIVE, PANEL, TURRET, g)
    s.turned(P(0, 4.75, 3.0), (0, .05, -1), [(1.30, .88), (1.62, .72), (1.86, .42), (1.95, 0)], (.33, .34, .27), PANEL, TURRET, g)
    if level < 2:
        for side in (-1, 1): s.box(P(side * 1.08, 4.72, 3.25), (.22, 1.2, 1.5), OLIVE, PANEL, TURRET, cell=1)
    # Search radar behind: mast, drive, and the wide antenna with its slots.
    s.turned(P(0, 5.8, -2.9), (0, 1, 0), [(0, .62), (.28, .58), (.34, .34), (1.0, .28), (1.0, 0)], OLIVE, PANEL, TURRET, (16, 12, 6)[level])
    if level < 2:
        for side in (-1, 1): s.tube(P(side * .45, 6.0, -2.6), P(side * .9, 6.95, -2.95), .07, IRON, METAL, TURRET, 6)
    prism(s, [(-2.62, 6.72), (-2.50, 7.45), (-2.62, 8.18), (-3.15, 8.10), (-3.35, 7.45), (-3.15, 6.80)], -2.3, 2.3, PALE, PANEL, TURRET, 1.0)
    if level < 2:
        for side in (-1, 1): block(s, side * 2.36 - .06, side * 2.36 + .06, 6.64, 8.24, -3.40, -2.46, IRON, METAL, TURRET)
        for y in np.linspace(6.98, 7.92, (5, 3)[level]): s.box(P(0, y, -2.50 - abs(y - 7.45) * .16), (4.4, .07, .10), IRON, METAL, TURRET)
        if level == 0:
            for x in np.linspace(-1.9, 1.9, 9): s.box(P(x, 7.45, -2.53), (.06, 1.25, .12), IRON, METAL, TURRET)
        # Roof: two hatches with glasses round them, the sights, smoke throwers, boxes at the sides, aerials.
        for x, f in ((.62, -.35), (-.62, -.35)):
            s.turned(P(x, 5.85, f), (0, 1, 0), [(0, .52), (.20, .48), (.26, .40), (.26, 0)], PALE, PANEL, TURRET, (18, 12)[level])
            if level == 0:
                for k in range(7):
                    a = k * 2 * math.pi / 7; s.box(P(x + math.cos(a) * .56, 5.95, f + math.sin(a) * .56), (.18, .16, .12), LENS, BLACK, TURRET, x=(-math.sin(a), 0, -math.cos(a)))
        for x in (-.62, .62):
            s.turned(P(x, 5.75, .95), (0, 1, 0), [(0, .27), (.62, .27), (.70, .2), (.70, 0)], OLIVE, PANEL, TURRET, 12); s.box(P(x, 6.18, 1.2), (.30, .26, .10), LENS, BLACK, TURRET)
        for side in (-1, 1):
            for k in range(4): s.tube(P(side * (1.40 + .05 * k), 5.30 - .02 * k, 1.9 - k * .32), P(side * (1.85 + .05 * k), 5.68, 2.12 - k * .32), .095, IRON, METAL, TURRET, 7)
            block(s, min(side * 1.5, side * 2.1), max(side * 1.5, side * 2.1), 4.0, 5.1, -3.5, -2.2, OLIVE, PANEL, TURRET)
        block(s, -1.1, 1.1, 4.0, 5.0, -4.05, -3.6, PALE, PANEL, TURRET)
        if level == 0:
            for x in (-1.25, 1.25): s.tube(P(x, 5.7, -2.0), P(x * 1.12, 8.15, -2.35), .03, RUBBER, METAL, TURRET, 5)
            for x in (-.55, .55): s.tube(P(x, 5.85, -1.4), P(x, 6.02, -1.4), .05, IRON, METAL, TURRET, 5); s.tube(P(x, 6.02, -1.4), P(x, 6.02, -1.9), .05, IRON, METAL, TURRET, 5)


def guns(s, level):
    for side in (-1, 1):
        x0, x1 = sorted((side * 1.78, side * 2.58)); c = side * 2.18
        prism(s, [(1.7, 4.45), (2.55, 4.62), (2.55, 5.05), (1.5, 5.45), (-1.35, 5.55), (-1.9, 5.15), (-1.9, 4.35), (-1.1, 4.05), (.8, 4.08)], x0, x1, OLIVE, PANEL, GUNS, .9)
        g = (14, 10, 6)[level]; fat = (1, 1, 1.25)[level]
        rows = [(2.4, .24), (3.0, .22), (3.05, .16), (5.4, .135), (7.0, .12), (7.0, .20), (7.12, .22), (7.95, .22), (8.05, .17), (8.05, .10)] if level < 2 else [(2.4, .2), (8.05, .14), (8.05, 0)]
        s.turned(P(c, 4.84, 0), (0, 0, -1), [(h, r * fat) for h, r in rows], IRON, METAL, GUNS, g)
        if level < 2:
            s.turned(P(c, 4.84, 7.9), (0, 0, -1), [(0, .1), (0, 0)], RUBBER, BLACK, GUNS, g)
            block(s, c - .3, c + .3, 5.45, 5.70, -1.0, .5, OLIVE, PANEL, GUNS)                                                    # belt cover
            s.turned(P(side * 2.58, 4.8, -.6), (side, 0, 0), [(0, .50), (.05, .50), (.05, 0)], PALE, PANEL, GUNS, (18, 12)[level])
            if level == 0:
                for f in (3.6, 4.5): s.turned(P(c, 4.84, f), (0, 0, -1), [(0, .14), (0, .185), (.12, .185), (.12, .14)], IRON, METAL, GUNS, 12)
                for k in range(5): s.box(P(side * 2.60, 4.95, .5 + k * .24), (.05, .42, .10), RUBBER, BLACK, GUNS)
                for a in range(6):
                    t = a * math.pi / 3; s.box(P(c + math.cos(t) * .2, 4.84 + math.sin(t) * .2, 7.55), (.07, .07, .5), RUBBER, BLACK, GUNS, x=(math.cos(t), math.sin(t), 0))


def dish(s, level): pass
def feed(s, level): pass
def pedestal(s, level): hull(s, level); skirts(s, level); gear(s, level); turret(s, level); guns(s, level)


rest = SOURCE[SOURCE.index('def dirty('):]
for a, b in (('flatp * 20', 'flatp * 100'), ('nn * .22', 'nn * .035'), ('ray_cast(at, Vector(q), 26.0)', 'ray_cast(at, Vector(q), 4.5)'), ('d / 26.0', 'd / 4.5'), ('eye.location = (95, -215, 42)', 'eye.location = (11, -31, 9.5)'),
             ('math.radians(90), 0, 0); eye.data.lens = 38', 'math.radians(78), 0, 0); eye.data.lens = 32'), ('((0, 0), (0, 95), (2, 190))', '((0, 0), (0, 13), (2, 26))'), ('shift == 95', 'shift == 13'),
             ("q = p.reshape(-1, 3)\n", "q = p.reshape(-1, 3); t_ = math.radians(35); q = q @ np.array([[math.cos(t_), 0, math.sin(t_)], [0, 1, 0], [-math.sin(t_), 0, math.cos(t_)]])\n"), ('sun.data.energy = 3.5', 'sun.data.energy = 5')):
    assert rest.count(a) == 1, a
    rest = rest.replace(a, b)
if os.environ.get('QUICK'):
    a, b = rest.index('# How open each corner is'), rest.index('if PIC:'); rest = rest[:a] + 'import bpy\n' + rest[b:]
exec(rest)
