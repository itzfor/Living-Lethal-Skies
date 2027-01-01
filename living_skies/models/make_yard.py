# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""What stands round a radar base of mission 2 (objects 64-70): fence, bunkers, sandbags round the two guard tanks, cabins, mast.

blender -b --factory-startup -P make_yard.py -- <dishB.npz, for 64-66 big.npz from make_big.py> <land2.bin> <out.npz> <object>

One base in the dish's axes (x as in the game, y up from the dish's foot, z = minus the game's), and the picture of its shadows on the
ground; pack_model.py puts all together. The four sites differ in the game (places and headings of the tanks, height and slope of the
land), so each has its own plan in SITES. THE TANKS ARE ENEMIES: nothing within CLEAR of them but the low sandbags, open behind; guns stay free.
Made of: as in make_dish.py, and 1.5 = cloth and earth, 2.5 = wire mesh.
"""
import sys, math, os
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)) if '__file__' in globals() else '.'
exec(open(os.path.join(here, 'make_dish.py')).read().split('def onto(p)')[0])  # Shape, colours
LAND, OUT, WHO = args[1], args[2], int(args[3])
SITES = {  # at: the dish's foot, metres over the map and height; tanks: x, z, which way they face, from the game's memory (objects.py)
    69: dict(at=(9136.0, 10.0, 14480.0), tanks=[(-71.7, -20.8, (-1.0, 0.0)), (46.3, 5.2, (.7071, .7071))],            # 116, 117
             fence=(-118, -62, 88, 84), gate=(-10, 84, 0), bunkers=[(60, 58, 0.), (-90, 54, .35)], cabins=[(-36, 50, .08, 0), (-37, 57, .08, 1)],
             power=(22, -36, 1), mast=(-20, 68), crates=[(-22, 46), (40, 66)], drums=[(29, -35, 0), (-44, 44, 1)], tents=[], fuel=None),
    67: dict(at=(4312.0, 12.0, 9016.0), tanks=[(-68.5, -20.4, (-.7071, -.7071)), (49.5, 5.6, (.7071, .7071))],         # 112, 113
             fence=(-112, -66, 94, 78), gate=(-112, 34, 1), bunkers=[(72, -44, 3.0), (-62, 52, .15)], cabins=[(8, 56, -.12, 1), (24, 58, .05, 0), (9, 48.5, -.12, 0)],
             power=(-26, 32, -1), mast=(74, 60), crates=[(-2, 44), (-70, 38)], drums=[(-32, 38, 0)], tents=[], fuel=(6, -46, 0.)),
    68: dict(at=(13880.0, 12.0, 9496.0), tanks=[(-33.8, 55.0, (0., 1.)), (26.4, -65.2, (0., -1.))],                     # 114, 115
             fence=(-88, -98, 84, 92), gate=(84, 12, 3), bunkers=[(-66, -8, 1.5), (58, 58, -.5)], cabins=[(46, -20, 1.5, 0)],
             power=(-27, 20, -1), mast=(66, -76), crates=[(38, -10), (12, 66)], drums=[(-20, 26, 1), (52, -28, 0)], tents=[(14, 40, .1), (24, 41, .1), (34, 42, .1)], fuel=None),
    70: dict(at=(14792.0, 12.0, 15392.0), tanks=[(-66.9, 11.8, (0., 1.)), (50.0, -39.7, (0., -1.))],                    # 118, 119
             fence=(-110, -80, 92, 62), gate=(4, -80, 2), bunkers=[(-26, 46, .1), (72, 18, -1.3)], cabins=[(34, 42, -.2, 1), (35.5, 49.5, -.2, 0)],
             power=(24, 25, -1), mast=(-98, 48), crates=[(24, 40), (-8, -60)], drums=[(31, 30, 0), (20, 47, 1)], tents=[(-16, -48, .3), (-27, -51, .3)], fuel=(-88, -46, .2)),
    # The three main bases: one dish and buildings (make_big.py), but tanks up to 15 m apart, other land, so own plans. road: on from the floor's east side.
    64: dict(at=(9232.0, 16.0, 7768.0), tanks=[(-92., -128., (-.7071, -.7071)), (108., -128., (.7071, -.7071)), (-42., 172., (0., 1.)), (38., 172., (0., 1.))],  # 100-103
             fence=(-126, -166, 152, 208), gate=(152, 37, 3), bunkers=[(-102, 30, 1.57), (-2, 142, 0.), (128, -58, -1.5)],
             cabins=[(-82, 88, .1, 0), (-84, 96, .1, 1), (74, 86, 0., 1)], power=(-34, -26, -1), mast=(-104, 150), crates=[(-70, 80), (88, 48), (56, -100)], drums=[(80, 25, 0), (-66, 92, 1)],
             tents=[(-90, -46, .2), (-90, -58, .2), (-91, -70, .2)], fuel=(118, 84, 0.), road=[(100, 37), (152, 37), (215, 40), (290, 58), (360, 92)], lamps=[(97, 20), (97, 54), (-10, -140), (60, -90), (-40, 30)]),
    65: dict(at=(11096.0, 13.0, 10376.0), tanks=[(-91.8, -120.6, (-.7071, -.7071)), (108.2, -120.6, (.7071, -.7071)), (-41.8, 179.4, (0., 1.)), (38.2, 179.4, (0., 1.))],  # 108-111
             fence=(-124, -164, 146, 214), gate=(146, 37, 3), bunkers=[(-100, -34, 1.57), (62, 122, -.3), (126, -30, -1.57)],
             cabins=[(86, -66, 1.5, 0), (94, -66, 1.5, 0), (-76, 66, .8, 1)], power=(36, 38, 1), mast=(122, 170), crates=[(70, 30), (-84, 78), (80, -84)], drums=[(66, 40, 1), (-90, 60, 0)],
             tents=[(-90, 108, 0.), (-79, 108, 0.), (-68, 108, 0.), (-90, 122, 0.), (-79, 122, 0.)], fuel=(-90, 8, 1.57), road=[(100, 37), (146, 37), (200, 34), (270, 14), (350, -22)], lamps=[(97, 20), (97, 54), (-10, -140), (60, -90), (-40, 30)]),
    66: dict(at=(12224.0, 17.0, 14192.0), tanks=[(-92.8, -113.5, (-.7071, -.7071)), (107.2, -113.5, (.7071, -.7071)), (-42.8, 186.5, (0., 1.)), (37.2, 186.5, (0., 1.))],  # 104-107
             fence=(-128, -168, 148, 222), gate=(148, 37, 3), bunkers=[(-98, 62, 1.3), (4, 118, .1), (124, 96, -1.4)],
             cabins=[(-84, -30, 1.57, 1), (-76, -30, 1.57, 0)], power=(44, -70, -1), mast=(-108, 190), crates=[(-70, -44), (76, 26), (24, 74)], drums=[(-88, -44, 1), (52, -86, 0)],
             tents=[(80, 78, 1.4), (80, 92, 1.4)], fuel=(118, -34, 1.57), road=[(100, 37), (148, 37), (210, 38), (280, 50), (350, 52)], lamps=[(97, 20), (97, 54), (-10, -140), (60, -90), (-40, 30)]),
}
BASE = SITES[WHO]; SITE = BASE['at']; BIG = WHO < 67
PAVED, FLOOR_TOP, PAD = .5, .3, None
if BIG: exec(next(v for v in open(os.path.join(here, 'make_big.py')).read().splitlines() if v.startswith('PAD = ')))
HOUSES = [(-29, -37, 29, 17), (-29, 0, 29, 29), (-28, -80, 28, -33), (-2, -146, 30, -78), (34, -146, 62, -126), (59, -41, 83, -13), (-29, 41, -19, 50), (46, 44, 58, 56), (-1, 49, 9, 56), (-53, 5, -47, 13)]  # on the floor
SUN = np.array([0.4866, 0.6444, 0.59]); SUN /= np.linalg.norm(SUN)
TANKS = BASE['tanks']
CLEAR = 25.0
CLOTH, MESH = 1.5, 2.5
SAND, SAND2, OLIVE, TAN = (.47, .38, .27), (.41, .33, .235), (.21, .225, .15), (.43, .36, .26)
P = 18
L = np.fromfile(LAND, '<f4').reshape(321, 321)


def on_floor(x, z):
    inn = np.zeros(np.broadcast(x, z).shape, bool)
    for a, b in zip(PAD, PAD[1:] + PAD[:1]): inn ^= ((a[1] > z) != (b[1] > z)) & (x < a[0] + (b[0] - a[0]) * (z - a[1]) / (b[1] - a[1] + 1e-12))
    return inn


def land(x, z):
    """the land, or the floor of a big base, over the dish's foot"""
    h = bare(x, z)
    return h if not BIG else np.where(on_floor(np.asarray(x, float), np.asarray(z, float)), FLOOR_TOP, h)


def bare(x, z):
    u, v = (SITE[0] + np.asarray(x, float)) / 64, (SITE[2] + np.asarray(z, float)) / 64
    i, j = np.floor(u).astype(int), np.floor(v).astype(int); a, b = u - i, v - j
    return (L[j, i] * (1 - a) + L[j, i + 1] * a) * (1 - b) + (L[j + 1, i] * (1 - a) + L[j + 1, i + 1] * a) * b - SITE[1]


rng = np.random.default_rng(7)
spots = []  # what must keep clear of the tanks


def spot(x, z, r):
    for tx, tz, _ in TANKS: assert math.hypot(x - tx, z - tz) - r > CLEAR, ('too near a tank', x, z)
    x0, z0, x1, z1 = BASE['fence']; assert x0 + r < x < x1 - r and z0 + r < z < z1 - r, ('not inside the fence', x, z)
    if not BIG: assert max(abs(x), abs(z)) - r > 12.5, ('in the dish', x, z)
    else:
        for a, b, c, d in HOUSES: assert math.hypot(max(a - x, 0, x - c), max(b - z, 0, z - d)) > min(r, 3) , ('in a house', x, z)
        for k in range(12):
            q = k * math.pi / 6; assert on_floor(x, z) == on_floor(x + r * .8 * math.cos(q), z + r * .8 * math.sin(q)), ('half on the floor', x, z)
    for a, b, c in spots: assert math.hypot(x - a, z - b) > min(r, c) + .5, ('on something else', x, z, a, b)
    spots.append((x, z, r))


def bag(s, at, way, size, level, colour):
    """one sandbag: a pillow along way"""
    a, h, w = size; way = np.array([way[0], 0, way[1]]); side = np.array([-way[2], 0, way[0]]); at = np.asarray(at, float)
    if level:
        ring = lambda y, k: [at + way * a / 2 * k * sx + side * w / 2 * k * sz + np.array([0, y, 0]) for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        s.hexa(ring(-h / 2, 1.0), ring(h / 2, .86), colour, CLOTH, P); return
    t = np.linspace(0, 2 * math.pi, 9)[None, :, None]; k = np.array([-1, -.72, .72, 1.])[:, None, None]; r = np.array([.35, 1, 1, .35])[:, None, None]
    out = np.cos(t) * side * w / 2 + np.sin(t) * np.array([0, h / 2, 0])
    n = np.cos(t) * side / w + np.sin(t) * np.array([0, 1 / h, 0]) + way * np.array([-1.2, -.3, .3, 1.2])[:, None, None] / a; n = n / np.linalg.norm(n, axis=-1, keepdims=True)
    s.grid(at + way * a / 2 * k + out * r, n, colour, CLOTH, P)


def bags(s, line, high, level, long=1.15, thick=.75):
    """a wall of sandbags along a line of (x, z)"""
    line = np.asarray(line, float); d = np.r_[0, np.cumsum(np.linalg.norm(np.diff(line, axis=0), axis=1))]
    at = lambda q: np.array([np.interp(q, d, line[:, 0]), np.interp(q, d, line[:, 1])])
    rows = int(round(high / .37)); count = max(2, int(d[-1] / long))
    dice = np.random.default_rng(int(abs(line[0, 0] * 10)) + 3)
    if level == 2:
        k = max(2, int(d[-1] / 4)) + 1; q = [at(v) for v in np.linspace(0, d[-1], k)]
        for a, b in zip(q[:-1], q[1:]):
            w = (b - a) / np.linalg.norm(b - a); n = np.array([-w[1], w[0]]) * thick / 2
            ring = lambda y: [np.array([c[0], land(*c) + y, c[1]]) for c in (a - n, b - n, b + n, a + n)]
            s.hexa(ring(-.6), ring(rows * .37), SAND, CLOTH, P, 9)
        return
    for r in range(rows):
        for k in range(count):
            q = (k + (.5 if r % 2 else 0.) + .25) * d[-1] / count
            if q > d[-1]: continue
            c = at(q); w = at(min(q + .3, d[-1])) - at(max(q - .3, 0)); w /= np.linalg.norm(w)
            tint = np.array(SAND if dice.random() < .6 else SAND2) * (.9 + .2 * dice.random())
            bag(s, (c[0], land(*c) + .17 + r * .37, c[1]), w, (long * 1.04, .42, thick * (1 - .06 * r)), level, tint)
        # what is between the bags
    for a, b in zip(line[:-1], line[1:]):
        w = (b - a) / np.linalg.norm(b - a); n = np.array([-w[1], w[0]]) * thick * .3
        ring = lambda y: [np.array([c[0], land(*c) + y, c[1]]) for c in (a - n, b - n, b + n, a + n)]
        s.hexa(ring(-.6), ring(rows * .37 - .12), SAND2, CLOTH, P, 9)


def block(s, x, z, size, colour, made, turn=0., base=0., taper=1.0, sink=0.):
    """standing on the ground: size = x, y, z"""
    c, q = math.cos(turn), math.sin(turn); y = land(x, z) + base
    s.box((x, y + (size[1] - sink) / 2, z), (size[0], size[1] + sink, size[2]), colour, made, P, x=(c, 0, q), taper=taper)


def fence(s, corners, gate, level, high=2.7):
    for (a, b) in zip(corners, corners[1:] + corners[:1]):
        a, b = np.array(a, float), np.array(b, float); long = np.linalg.norm(b - a); n = int(round(long / (4 if level < 2 else 8))); w = (b - a) / long; out = np.array([w[1], -w[0]])
        q = [a + (b - a) * k / n for k in range(n + 1)]
        for k, c in enumerate(q):
            if level < 2 and np.linalg.norm(c - gate) > 6.2:
                y = land(*c); s.box((c[0], y + 1.1, c[1]), (.2, 3.8, .2), CONCRETE, STONE, P, x=(w[0], 0, w[1]), cell=9)
        for c, e in zip(q[:-1], q[1:]):
            if np.linalg.norm((c + e) / 2 - gate) < 6.2: continue
            for lift, y0, y1 in ((0, .05, high), (.5, high, high + .5)):  # upright, and the barbed strip leaning out
                up = lambda v, y, o: np.array([v[0] + out[0] * o, land(*v) + y, v[1] + out[1] * o])
                p = [up(c, y0, 0), up(e, y0, 0), up(e, y1, lift), up(c, y1, lift)]
                s.tris([[p[0], p[1], p[2]], [p[0], p[2], p[3]]], np.array([out[0], 0, out[1]]), (.34, .345, .34), MESH, P)


def bunker(s, x, z, turn, level):
    """half in the ground: sloped walls, a slit, thick roof, earth heaped behind"""
    spot(x, z, 11); c, q = math.cos(turn), math.sin(turn); y = float(land(x, z))
    at = lambda u, h, v: np.array([x + u * c - v * q, y + h, z + u * q + v * c])
    ring = lambda h, a, b, k=0.: [at(sx * a, h, sz * b + k) for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    s.hexa(ring(-1.5, 8, 5.2), ring(1.75, 7.6, 4.8), CONCRETE, STONE, P)
    s.hexa(ring(1.7, 7.1, 4.3), ring(2.35, 7.1, 4.3), DARK, BLACK, P)            # the slit
    for u in (-7.0, -2.4, 2.4, 7.0): s.hexa([at(u + a, 1.7, b) for a, b in ((-.6, -4.7), (.6, -4.7), (.6, 4.7), (-.6, 4.7))], [at(u + a, 2.4, b) for a, b in ((-.6, -4.7), (.6, -4.7), (.6, 4.7), (-.6, 4.7))], CONCRETE, STONE, P)
    s.hexa(ring(2.3, 8.6, 5.8), ring(3.0, 8.4, 5.6), CONCRETE, STONE, P, bottom=True)
    s.hexa(ring(3.0, 8.4, 5.6), ring(3.35, 6.6, 3.9), CONCRETE, STONE, P)
    s.hexa(ring(-.8, 10.4, 3.4, -7.0), ring(2.2, 7.6, .7, -5.4), TAN, CLOTH, P)   # earth behind (-v)
    if level < 2:
        s.box(at(-3.2, 3.8, -1), (1.2, .9, 1.2), STEEL, METAL, P, x=(c, 0, q)); s.tube(at(3.6, 3.2, -1), at(3.6, 5.0, -1), .16, STEEL, METAL, P, 8)
        s.box(at(8.1, .8, 1.2), (.5, 2.2, 1.5), (.17, .2, .19), METAL, P, x=(c, 0, q))
    f = [at(u, 0, 8.2) for u in (-7, -3.5, 0, 3.5, 7)]
    bags(s, [(p[0], p[2]) for p in f], 1.1, level)


def tent(s, x, z, turn, level):
    spot(x, z, 4.6); c, q = math.cos(turn), math.sin(turn); y = float(land(x, z)); at = lambda u, h, v: np.array([x + u * c - v * q, y + h, z + u * q + v * c])
    ring = lambda h, a, b: [at(sx * a, h, sz * b) for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    s.hexa(ring(-.6, 3.1, 4.6), ring(1.5, 3.0, 4.6), OLIVE, CLOTH, P, 9); s.hexa(ring(1.45, 3.2, 4.7), ring(3.0, .12, 4.7), np.array(OLIVE) * 1.12, CLOTH, P, 9)
    if level < 2: s.box(at(0, .85, 4.62), (1.3, 1.9, .1), DARK, BLACK, P, x=(c, 0, q))


def fuel(s, x, z, turn, level):
    """two fuel tanks lying in a low basin"""
    spot(x, z, 8.5); c, q = math.cos(turn), math.sin(turn); y = float(land(x, z)); way, side = np.array([c, 0, q]), np.array([-q, 0, c]); g = (20, 12, 8)[level]
    s.box(np.array([x, y - .35, z]), (13.6, 1.1, 10.4), CONCRETE, STONE, P, x=way)
    for k in (-1, 1):
        s.box(np.array([x, y + .5, z]) + side * k * 5.2, (13.8, 1.6, .35), CONCRETE, STONE, P, x=way); s.box(np.array([x, y + .5, z]) + way * k * 6.8, (.35, 1.6, 10.4), CONCRETE, STONE, P, x=way)
        m = np.array([x, y + 2.05, z]) + side * k * 2.4
        s.turned(m - way * 5, way, [(0, 0), (0, 1.1), (.4, 1.5), (9.6, 1.5), (10, 1.1), (10, 0)], (.52, .52, .49), METAL, P, g)
        for u in (-3, 3): s.box(m + way * u - [0, 1.3, 0], (.5, 1.5, 2.2), CONCRETE, STONE, P, x=way)
        if level < 2: s.turned(m + [0, 1.4, 0], (0, 1, 0), [(0, .35), (.45, .35), (.45, 0)], STEEL, METAL, P, 10); s.tube(m + way * 5 - [0, .9, 0], m + way * 6.3 - [0, .9, 0], .12, STEEL, METAL, P, 6)


def cabin(s, x, z, turn, colour, level):
    spot(x, z, 6.5); c, q = math.cos(turn), math.sin(turn); y = float(land(x, z)); way, side = np.array([c, 0, q]), np.array([-q, 0, c])
    mid = np.array([x, y + 1.75, z]); s.box(mid, (12, 2.6, 2.5), colour, METAL, P, x=way)
    for u in (-5, 0, 5): s.box(mid + way * u - [0, 1.75, 0], (.8, 1.2, 2.5), CONCRETE, STONE, P, x=way)
    if level < 2:
        for sd in (-1, 1):
            if level == 0:
                for u in np.arange(-5.6, 5.7, .56): s.box(mid + way * u + side * sd * 1.27, (.24, 2.3, .09), np.array(colour) * .93, METAL, P, x=way, cell=9)
            s.box(mid + way * -3.4 + side * sd * 1.3 - [0, .2, 0], (1.1, 2.0, .14), np.array(colour) * .6, METAL, P, x=way)
        s.box(mid + way * 3.5 + [0, 1.6, 0], (1.8, .7, 1.4), GREY, METAL, P, x=way)


def road(s, level, wide=9.0):
    """down from the floor, through the gate, out into the desert where it is lost in the sand"""
    line = np.array(BASE['road'], float); d = np.r_[0, np.cumsum(np.linalg.norm(np.diff(line, axis=0), axis=1))]; n = int(d[-1] / (3, 6, 12)[level]); q = np.linspace(0, d[-1], n + 1)
    at = np.stack([np.interp(q, d, line[:, k]) for k in (0, 1)], 1)
    for _ in range((12, 3, 1)[level]): at[1:-1] = (at[:-2] + 2 * at[1:-1] + at[2:]) / 4
    way = np.gradient(at, axis=0); way /= np.linalg.norm(way, axis=1, keepdims=True); side = np.stack([-way[:, 1], way[:, 0]], 1); at[0] = (100.25, 37); side[0] = (0, 1)
    u = np.array([-6.6, -4.5, -2.2, 0, 2.2, 4.5, 6.6]); p = at[:, None] + side[:, None] * u[:, None] * (wide / 9); h = bare(p[..., 0], p[..., 1]); h = np.maximum(h, h[:, 3:4] - .4)
    ramp = np.clip(q / 34, 0, 1); ramp = (ramp * ramp * (3 - 2 * ramp))[:, None]; end = np.clip((d[-1] - q) / 30, 0, 1)[:, None]
    y = FLOOR_TOP * (1 - ramp) + (h + .24 - .7 * (1 - end)) * ramp; y[:, [0, -1]] = np.minimum(h[:, [0, -1]] - .5, y[:, [0, -1]])
    p = np.stack([p[..., 0], y, p[..., 1]], -1); g0, g1 = np.gradient(p, axis=0), np.gradient(p, axis=1); nn = np.cross(g1, g0); nn /= np.linalg.norm(nn, axis=-1, keepdims=True); nn = np.where(nn[..., 1:2] < 0, -nn, nn)
    sand = np.clip((q - 90) / (d[-1] - 120), 0, 1)[:, None]; tint = np.array((.43, .385, .33)) * (1 - sand) + np.array((.50, .375, .285)) * sand
    for k in range(n): s.grid(p[k:k + 2], nn[k:k + 2], tint[k], PAVED, P)


def yard(s, level):
    spots.clear(); g = (16, 10, 6)[level]
    for x, z, (fx, fz) in TANKS:  # a horseshoe, open behind
        a0 = math.atan2(fz, fx); t = np.linspace(a0 - 2.15, a0 + 2.15, 27)
        bags(s, np.c_[x + 11.8 * np.cos(t), z + 11.8 * np.sin(t)], 1.5, level)
    x0, z0, x1, z1 = BASE['fence']; gx_, gz_, side = BASE['gate']
    for x, z, _ in TANKS: assert x0 + 14 < x < x1 - 14 and z0 + 14 < z < z1 - 14, 'a tank too near the fence'
    fence(s, [(x0, z0), (x1, z0), (x1, z1), (x0, z1)], np.array([gx_, gz_], float), level)
    for x, z, turn in BASE['bunkers']: bunker(s, x, z, turn, level)
    for x, z, turn, c in BASE['cabins']: cabin(s, x, z, turn, (OLIVE, TAN)[c], level)
    for x, z, turn in BASE['tents']: tent(s, x, z, turn, level)
    if BASE['fuel']: fuel(s, *BASE['fuel'], level)
    if BIG: road(s, level)
    # generator with its fuel tank on the dish's side, cable trough to the dish
    x, z, to = BASE['power']; spot(x, z, 5); y = float(land(x, z)); block(s, x, z, (6, 2.6, 2.8), OLIVE, METAL, base=.35); block(s, x, z, (7.4, .4, 9.5), CONCRETE, STONE, sink=1.)
    zt = z + 3.4 * to; yt = float(land(x, zt)); s.turned((x - 2.8, yt + 1.7, zt), (1, 0, 0), [(0, 0), (0, .8), (.25, 1.1), (5.4, 1.1), (5.65, .8), (5.65, 0)], (.5, .5, .47), METAL, P, g)
    for u in (-1.6, 1.6): block(s, x + u, zt, (.4, 1.0, 1.8), STEEL, METAL)
    if level < 2:
        s.tube((x + 2, y + 2.9, z), (x + 2, y + 4.6, z), .17, STEEL, METAL, P, 8)
        for k in range(4): block(s, x - 1.0 - k * 1.4, z + 1.43 * to, (1.0, 1.4, .1), DARK, BLACK, base=.9)
    a, b = np.array([x - 6.5 * np.sign(x), z + 5. * to]), np.array([x - 6.5 * np.sign(x), -13. * to]) if abs(z) > 34 else np.array([10. * np.sign(x), -13. * to])
    w = (b - a) / np.linalg.norm(b - a); n = max(2, int(np.linalg.norm(b - a) / 3))
    for k in range(0 if BIG else n):
        c = a + (b - a) * (k + .5) / n; block(s, c[0], c[1], (np.linalg.norm(b - a) / n, .28, .9), CONCRETE, STONE, turn=math.atan2(w[1], w[0]), sink=.6)
    # mast, far from both tanks
    x, z = BASE['mast']; spot(x, z, 2); y = float(land(x, z)); block(s, x, z, (2.6, .7, 2.6), CONCRETE, STONE, sink=1.)
    s.lattice((x, y + .5, z), (x - .01, y + 19, z), .62, .075 if level < 2 else .14, WHITE, P, (12, 7, 3)[level], wide_end=.3)
    if level < 2:
        s.tube((x, y + 19, z), (x, y + 22, z), .05, STEEL, METAL, P, 5)
        for h, a in ((15.5, .4 + WHO), (17.2, 2.6 + WHO)): s.turned((x + .8 * math.cos(a), y + h, z + .8 * math.sin(a)), (math.cos(a), .1, math.sin(a)), [(0, 0), (.1, .5), (.45, .95), (.5, .9), (.2, 0)], WHITE, PANEL, P, g)
    # gate: hut, barrier, bags; side = quarter turns
    c, q = ((1, 0), (0, 1), (-1, 0), (0, -1))[side]; at = lambda u, v: (gx_ + u * c - v * q, gz_ + u * q + v * c); turn = side * math.pi / 2
    x, z = at(8.5, -6); spot(x, z, 3); block(s, x, z, (3, 2.7, 3), TAN, METAL); block(s, x, z, (3.7, .25, 3.7), CONCRETE, STONE, base=2.7)
    if level < 2:
        for du, dv, su, sv in ((0, 1.5, 2.2, .08), (0, -1.5, 2.2, .08), (-1.5, 0, .08, 2.2)): block(s, *at(8.5 + du, -6 + dv), (su, .9, sv), DARK, BLACK, turn=turn, base=1.35)
        y = float(land(gx_, gz_)); p = at(5.8, 0); s.box((p[0], y + .5, p[1]), (.5, 1.6, .5), STEEL, METAL, P)
        for k in range(6): p = at(5.0 - k * 1.8, 0); s.box((p[0], y + 1.05, p[1]), (1.8, .16, .12), RED if k % 2 else WHITE, PANEL, P, x=(c, 0, q), cell=9)
    bags(s, [at(-14, -4), at(-12, -6.5), at(-7.5, -6.5), at(-7.5, -3)], 1.1, level)
    # crates, barrels: no two heaps alike
    dice = np.random.default_rng(WHO)
    for x, z in BASE['crates']:
        spot(x, z, 3); n = 2 + int(dice.integers(0, 3))
        for k in range(n):
            u, v, h = ((0, 0, 0), (1.7, .2, 0), (.8, .1, 1.3), (-.2, 2.1, 0))[k]
            block(s, x + u, z + v, (1.5, 1.3, 1.3), np.array((.36, .30, .19)) * (.85 + .3 * dice.random()), CLOTH, turn=dice.random() * .25, base=h)
    for x, z, c in BASE['drums']:
        spot(x, z, 1.8)
        for k in range(3 + int(dice.integers(0, 4))):
            a, b = x + .8 * (k % 3) + .25 * dice.random(), z + .8 * (k // 3) + .25 * dice.random(); y = float(land(a, b))
            s.turned((a, y - .1, b), (0, 1, 0), [(0, .36), (1.1, .36), (1.1, 0)], (.4, .16, .08) if c else (.22, .27, .2), METAL, P, g)
    # lamps at the corners
    for x, z in [(x0 + 5, z0 + 5), (x1 - 5, z0 + 5), (x1 - 5, z1 - 5), (x0 + 5, z1 - 5)] + BASE.get('lamps', []):
        spot(x, z, 1); y = float(land(x, z)); way = np.array([-np.sign(x), 0, -np.sign(z - 10)]) / 1.4142
        s.tube((x, y - .5, z), (x, y + 8, z), .13 if level < 2 else .2, GREY, METAL, P, (8, 6, 4)[level])
        s.box(np.array([x, y + 8, z]) + way * .5, (1.5, .5, .7), GREY, METAL, P, x=way)


# None of our rocks inside the fence.
ROCKS = os.path.join(here, '..', '..', 'textures', 'remaster', 'models', 'mission2.bin')
_d = open(ROCKS, 'rb').read(); _h = np.frombuffer(_d, '<u4', 7, 4); _o = 48 + int(_h[1] * _h[2]) * 16 + int(_h[3]) * 16 + int(_h[4]) * 2
_r = np.frombuffer(_d, np.dtype([('at', '<f4', 4), ('turn', '<f4', 2), ('kind', '<u4'), ('tint', '<u4')]), int(_h[5]), _o)['at']
_x, _z = _r[:, 0] - SITE[0], _r[:, 2] - SITE[2]; _in = (_x > BASE['fence'][0] - 4) & (_x < BASE['fence'][2] + 4) & (_z > BASE['fence'][1] - 4) & (_z < BASE['fence'][3] + 4)
print('YARD', WHO, 'rocks inside', int(_in.sum()), 'nearest to the dish %.0f m' % np.hypot(_x, _z).min()); assert not _in.any()
if BIG:
    _l = np.array(BASE['road'], float); _q = np.concatenate([a + (b - a) * np.linspace(0, 1, 40)[:, None] for a, b in zip(_l[:-1], _l[1:])])
    _f = np.hypot(_x[:, None] - _q[:, 0], _z[:, None] - _q[:, 1]).min(); print('YARD', WHO, 'nearest rock to the road %.0f m' % _f); assert _f > 25

found = {}; shapes = []
for level in range(3):
    s = Shape(); s.m_ = None; yard(s, level); shapes.append(s.all()); print('YARD level', level, len(shapes[-1][0]), 'triangles', flush=True)

from mathutils import Vector
from mathutils.bvhtree import BVHTree
def tree_of(p): return BVHTree.FromPolygons([tuple(v) for v in p.reshape(-1, 3)], [(k, k + 1, k + 2) for k in range(0, len(p) * 3, 3)])
gx, gz = np.meshgrid(np.arange(BASE['fence'][0] - 20, BASE['fence'][2] + 25, 5.), np.arange(BASE['fence'][1] - 20, BASE['fence'][3] + 25, 5.)); gp = np.stack([gx, land(gx, gz), gz], -1)
ground = np.concatenate([np.stack([gp[:-1, :-1], gp[1:, :-1], gp[1:, 1:]], 2).reshape(-1, 3, 3), np.stack([gp[:-1, :-1], gp[1:, 1:], gp[:-1, 1:]], 2).reshape(-1, 3, 3)])
solid = shapes[1][0][(shapes[1][3] != MESH) & (shapes[1][3] != PAVED)]; tall = np.zeros((0, 3, 3))
if BIG:  # the game's buildings throw shadows too; the bowl's own is made in the game, for it can be shot off
    for k in (10, 11, 12, 14, 15): v, i = game[f'{k}_1_v'], game[f'{k}_1_i'].reshape(-1, 3); i = i[abs(v[i[:, 0], 9] - PAVED) > .1]; tall = np.concatenate([tall, v[i][:, :, :3].astype(float)])
    solid = np.concatenate([solid, tall])
both = tree_of(np.concatenate([solid, ground])); alone = tree_of(solid)
wire = shapes[1][0][shapes[1][3] == MESH]; wires = tree_of(wire)
k = np.arange(20) + .5; up = np.sqrt(1 - k / 20); turn = k * 2.39996; RAYS = np.stack([np.cos(turn) * np.sqrt(1 - up ** 2), np.sin(turn) * np.sqrt(1 - up ** 2), up], 1)
for level, (p, n, c, m, piece) in enumerate(shapes):
    fp, fn = p.reshape(-1, 3), n.reshape(-1, 3); _, first, back = np.unique(np.round(np.concatenate([fp * 20, fn * 8], 1)).astype(np.int64), axis=0, return_index=True, return_inverse=True); back = back.ravel(); o = np.ones(len(first))
    fm = np.repeat(m, 3)
    for j, i in enumerate(first):
        if fm[i] == MESH: continue
        nn = fn[i] / (np.linalg.norm(fn[i]) + 1e-9); u = np.cross(nn, (0, 0, 1) if abs(nn[2]) < .8 else (1, 0, 0)); u /= np.linalg.norm(u); w = np.cross(nn, u); hit = 0.; at = Vector(fp[i] + nn * .12)
        for q in RAYS @ np.stack([u, w, nn]):
            d = both.ray_cast(at, Vector(q), 6.0)[3]
            if d is not None: hit += 1 - d / 6.0
        o[j] = 1 - hit / len(RAYS)
    v = np.concatenate([fp, fn, np.repeat(c, 3, 0), fm[:, None], o[back][:, None]], 1).astype(np.float32)
    u, i = np.unique(np.round(v, 4), axis=0, return_inverse=True); found[f'{P}_{level}_v'], found[f'{P}_{level}_i'] = u, i.ravel().astype(np.uint32)
    print('YARD level', level, 'corners', len(u), flush=True)

# Its shadows on the ground, 0.5 m a point: toward the sun, and how closed in.
N, CELL = 512, .8 if BIG else .5; X0, Z0 = ((BASE['fence'][k] + BASE['fence'][k + 2]) / 2 - N * CELL / 2 - 5. for k in (0, 1))
near = np.zeros((N, N), bool); mids = np.concatenate([shapes[0][0][shapes[0][3] != PAVED].mean(1), tall.mean(1)]); hs = mids[:, 1] - land(mids[:, 0], mids[:, 2])
for r in np.unique(np.round(np.c_[mids[:, [0, 2]], np.maximum(hs, 0)]), axis=0):
    a = np.array([r[0], r[1]]); b = a - SUN[[0, 2]] / SUN[1] * (r[2] + 1); lo, hi = np.minimum(a, b) - 2.5, np.maximum(a, b) + 2.5
    i0, j0, i1, j1 = [int(np.clip(v, 0, N)) for v in ((lo[0] - X0) / CELL, (lo[1] - Z0) / CELL, (hi[0] - X0) / CELL, (hi[1] - Z0) / CELL)]; near[j0:j1, i0:i1] = True
shade = np.zeros((N, N, 2), np.float32); sun = Vector(SUN)
for j, i in zip(*np.nonzero(near)):
    x, z = X0 + (i + .5) * CELL, Z0 + (j + .5) * CELL; at = Vector((x, float(land(x, z)) + .04, z))
    shade[j, i, 0] = 1. if alone.ray_cast(at, sun, 80.)[3] is not None else .25 if wires.ray_cast(at, sun, 20.)[3] is not None else 0.
    hit = 0.
    for q in RAYS[::2]:
        d = alone.ray_cast(at, Vector((q[0], q[2], q[1])), 3.)[3]
        if d is not None: hit += 1 - d / 3.
    shade[j, i, 1] = hit / 10
b = shade.copy()
for ax in (0, 1): b = (np.roll(b, 1, ax) + 2 * b + np.roll(b, -1, ax)) / 4
print('YARD shaded points', int(near.sum()), 'dark', int((b[..., 0] > .5).sum()))
np.savez_compressed(OUT, shade=(np.clip(b, 0, 1) * 255).round().astype(np.uint8), shadeat=np.array([X0, Z0, N * CELL], '<f4'), site=np.array([*SITE, float(land(0, 0))], '<f4'), **found)
