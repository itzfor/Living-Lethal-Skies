# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The big radar dish of mission 2's three main bases (the game's objects 64-66, true duplicates: duplicates.py), piece by piece.

blender -b --factory-startup -P make_big.py -- <dishA.npz from read_model.py> <out.npz> [picture.png]

Rules, axes and file as in make_dish.py, whose tools it uses. The game's pieces: 2-6, 8, 9 rim of the bowl, 18 its middle with all that
carries it, 7 second mirror, 13 16 17 19 legs, 15 tower, 11 house in the tower, 10 control room, 12 annexe, 14 floor and buildings.
The game's floor hangs 1-3.5 m over the land; here it has foundations. Material 0.5 = paved: takes its shadows from the base's picture.
"""
import os
here = os.path.dirname(os.path.abspath(__file__))
SOURCE = open(os.path.join(here, 'make_dish.py')).read()
exec(SOURCE.split('def onto(p)')[0])

E = math.radians(35.0)
AX, SIDE, UP = np.array([0, math.sin(E), math.cos(E)]), np.array([1., 0, 0]), np.array([0, math.cos(E), -math.sin(E)])
RIM, DEEP = 50.0, 21.2
MID = np.array([.3, 52.02, 13.15]) + AX * DEEP
bowl = lambda r: -DEEP + DEEP * (r / RIM) ** 2
PAVED = .5
PALE, WALL, WALL2, FLOOR = (.60, .59, .56), (.47, .44, .39), (.41, .39, .36), (.43, .41, .375)
FACE, BACK = (.72, .71, .68), (.66, .665, .66)
GREEN = (.23, .27, .24)
SHARDS = [2, 3, 4, 5, 6, 8, 9]
CORE = 18
# The floor, going round. To the east a yard for lorries; the road from there on belongs to each base's own plan (make_yard.py).
PAD = [(-52, -12), (-52, 12), (-45, 35), (-28, 51), (-1, 56), (100, 56), (100, 18), (84, -8), (84, -42), (64, -62), (64, -148), (-16, -148), (-47, -28)]
TOP = .3


def onto(p):
    r = p - MID
    return np.stack([r @ SIDE, r @ UP, r @ AX], -1)


rims = [(k, onto(ORIG[k])[..., :2]) for k in SHARDS]


def shard(p):
    q = onto(p)[:, :2]; best = np.full(len(q), CORE); far = np.full(len(q), 1e9)
    a = np.arctan2(q[:, 1], q[:, 0])
    line = 33.5 + 3.4 * np.sin(a * 4 + 1.0) + 2.4 * np.sin(a * 9 + 0.4) + 1.6 * np.sin(a * 21 + 2.0)  # where the metal tears
    for k, t in rims:
        for a, b, c in t:
            d = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])
            if abs(d) < 1e-3: continue
            u = ((q[:, 0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (q[:, 1] - a[1])) / d; v = ((b[0] - a[0]) * (q[:, 1] - a[1]) - (q[:, 0] - a[0]) * (b[1] - a[1])) / d
            out = np.maximum(np.maximum(-u, -v), u + v - 1); better = out < far - 1e-3
            best[better], far[better] = k, np.maximum(out, 0)[better]
    best[np.linalg.norm(q, axis=1) < line] = CORE
    return best


def on_dish(r, a, h=None):
    a, r = np.asarray(a, float)[..., None], np.asarray(r, float)[..., None]
    return MID + (np.cos(a) * SIDE + np.sin(a) * UP) * r + AX * (bowl(r) if h is None else np.asarray(h, float)[..., None])


def dish(s, level):
    seg, rings = ((128, 14), (64, 8), (32, 5))[level]
    a = np.linspace(0, 2 * math.pi, seg + 1)[:, None]; r = np.concatenate([[3.2], np.linspace(6.0, RIM, rings)])[None]
    way = np.cos(a)[..., None] * SIDE + np.sin(a)[..., None] * UP
    n = AX - way * (2 * DEEP * r / RIM ** 2)[..., None]; n /= np.linalg.norm(n, axis=-1, keepdims=True)
    one = Shape(); p = on_dish(np.broadcast_to(r, (seg + 1, rings + 1)), np.broadcast_to(a, (seg + 1, rings + 1)))
    one.grid(p, n, FACE, PANEL, 0); one.grid(p - n * .35, -n, BACK, PANEL, 0)
    edge = np.stack([p[:, -1] + n[:, -1] * .25, p[:, -1] - n[:, -1] * .8], 1); one.grid(edge + way * .02, np.broadcast_to(way, edge.shape), WHITE, PANEL, 0)
    # Trusses behind it, deep at the hub, thin at the rim; hoops between.
    ribs = (32, 32, 16)[level]; spots = np.linspace(8, RIM - .6, (8, 5, 3)[level]); thick = (.19, .22, .34)[level]
    low = np.array([bowl(q) - .9 - 5.6 * (1 - (q - 8) / (RIM - 8)) ** 1.1 for q in spots]); high = np.array([bowl(q) - .5 for q in spots])
    for k in range(ribs):
        t, t2 = 2 * math.pi * k / ribs, 2 * math.pi * (k + 1) / ribs
        for i in range(len(spots) - 1):
            a0, a1, b0, b1 = on_dish(spots[i], t, low[i]), on_dish(spots[i + 1], t, low[i + 1]), on_dish(spots[i], t, high[i]), on_dish(spots[i + 1], t, high[i + 1])
            one.tube(a0, a1, thick, BACK, METAL, 0, 5 if level == 0 else 4)
            if level < 2: one.tube(b1, a1, thick * .7, BACK, METAL, 0, 4); one.tube(b1, a0, thick * .7, BACK, METAL, 0, 4)
            one.tube(a1, on_dish(spots[i + 1], t2, low[i + 1]), thick * .8, BACK, METAL, 0, 4)
            if level == 0: one.tube(a0, on_dish(spots[i + 1], t2, low[i + 1]), thick * .55, BACK, METAL, 0, 4)
    p, n, c, m, _ = one.all(); s.tris(p, n, (0, 0, 0), 0, shard(p.mean(1))); s.c[-1], s.m[-1] = c, m
    # Hub, machine room on the axis, the beam it tips on and the two bearing houses beside it.
    g = (40, 24, 12)[level]; v = -DEEP
    s.turned(MID, AX, [(v - .6, 7.4), (v - 1.8, 8.6), (v - 7.4, 8.6), (v - 8.4, 7.4), (v - 8.4, 0)], GREY, METAL, CORE, g)
    s.turned(MID, AX, [(v - 8.4, 5.8), (v - 14.5, 5.8), (v - 16.0, 4.6), (v - 16.0, 0)], PALE, PANEL, CORE, g)
    T = MID + AX * (v - 11.5)
    s.turned(T, (1, 0, 0), [(-20.4, 0), (-20.4, 1.9), (20.4, 1.9), (20.4, 0)], STEEL, METAL, CORE, g)
    if level < 2:
        for h in (v - 3.4, v - 6.4): s.turned(MID, AX, [(h - .2, 8.6), (h - .2, 8.95), (h + .2, 8.95), (h + .2, 8.6)], STEEL, METAL, CORE, g)
        for k in range(10):
            t = 2 * math.pi * k / 10 + .15; o = on_dish(1, t, 0) - MID; s.box(on_dish(8.7, t, v - 4.9), (2.0, .3, 1.7), DARK, BLACK, CORE, x=np.cross(AX, o), y=o)
    for sx in (-1, 1):
        mid = np.array([.3 + sx * 17.6, 45.6, 4.1])
        s.box(mid, (5.0, 14.6, 16.6), PALE, PANEL, CORE); s.box(mid + [0, 7.6, 0], (5.6, .6, 17.2), STEEL, METAL, CORE)
        s.turned(T + [sx * 20.1, 0, 0], (sx, 0, 0), [(0, 3.6), (.6, 3.6), (1.1, 2.8), (1.1, 0)], STEEL, METAL, CORE, g)
        if level < 2:
            for y in (-4.5, 4.2):
                for z in (-5, 0, 5): s.box(mid + [sx * 2.5, y, z], (.3, 1.6, 2.6), DARK, BLACK, CORE)
            c = [mid + np.array([x, 7.9, z]) for x, z in ((-2.6, -8.4), (2.6, -8.4), (2.6, 8.4), (-2.6, 8.4), (-2.6, -8.4))]
            if level == 0: s.rail(c, YELLOW, CORE)
        # toothed quarter wheels that tip it, below the hub
        t = np.linspace(math.radians(-68), math.radians(62), (25, 13, 7)[level]); x0 = .3 + sx * 3.4
        ring = lambda q, r, x: np.array([x, T[1], T[2]]) - (AX * math.cos(q) + UP * math.sin(q)) * r * [0, 1, 1]
        for q0, q1 in zip(t[:-1], t[1:]):
            s.hexa([ring(q0, 13.2, x0 - .5), ring(q1, 13.2, x0 - .5), ring(q1, 13.2, x0 + .5), ring(q0, 13.2, x0 + .5)], [ring(q0, 14.6, x0 - .5), ring(q1, 14.6, x0 - .5), ring(q1, 14.6, x0 + .5), ring(q0, 14.6, x0 + .5)], STEEL, METAL, CORE, 9, True)
        for q in np.linspace(t[0], t[-1], (7, 5, 3)[level]): s.tube(ring(q, 4, x0), ring(q, 13.4, x0), .3, GREY, METAL, CORE, 6 if level < 2 else 4)


def feed(s, level):
    g = (28, 18, 8)[level]; v = -DEEP
    s.turned(MID, AX, [(v - .5, 6.4), (v + 1.2, 6.2), (v + 2.0, 4.8), (v + 13.5, 3.2), (v + 13.5, 3.6), (v + 14.4, 3.6), (v + 14.4, 3.0), (v + 16.3, 2.6), (v + 16.3, 2.1), (v + 15.2, 1.4), (v + 15.0, 0)], PALE, PANEL, CORE, g)
    if level < 2:
        for h in (5.5, 9.5): r = 4.8 - 1.6 * (h - 2) / 11.5; s.turned(MID, AX, [(v + h, r), (v + h, r + .4), (v + h + .4, r + .4), (v + h + .4, r)], GREY, METAL, CORE, g)
    m = v + 61.5  # second mirror, its cabin and gangway: piece 7
    s.turned(MID, AX, [(m, 0), (m + .5, 2.2), (m + 1.9, 4.7), (m + 2.3, 5.2), (m + 2.8, 5.1), (m + 3.0, 3.2)], WHITE, PANEL, 7, g)
    s.turned(MID, AX, [(m + 2.8, 3.2), (m + 7.0, 3.0), (m + 7.6, 2.2), (m + 7.6, 0)], GREY, METAL, 7, g)
    s.turned(MID, AX, [(m + 4.6, 5.3), (m + 4.6, 5.8), (m + 5.4, 5.8), (m + 5.4, 5.3), (m + 4.6, 5.3)], STEEL, METAL, 7, g)
    for k in range(8 if level < 2 else 4): s.tube(on_dish(3.0, k * math.pi / 4, m + 6.4), on_dish(5.5, k * math.pi / 4, m + 5.0), .2, STEEL, METAL, 7, 4)
    if level < 2: s.tube(MID + AX * (m + 7), MID + AX * (m + 11), .11, STEEL, METAL, 7, 4)
    for piece, t in ((13, -math.pi / 2), (16, 0), (19, math.pi / 2), (17, math.pi)):
        a, b = on_dish(30.9, t, v + 8.0), on_dish(4.2, t, m + 4.9)
        if level == 2: s.tube(a, b, .75, WHITE, METAL, piece, 6)
        else: s.lattice(a, b, 1.45, .22, WHITE, piece, (18, 10)[level], wide_end=.8); s.box(a, (3.2, .7, 3.2), STEEL, METAL, piece, x=SIDE, y=AX)


def tower(s, level):
    """piece 15: six legs, rings and crosses"""
    g = (14, 9, 6)[level]; P = 15; row = lambda y: [np.array(v) for v in legs(y)]
    def legs(y):
        k = np.interp(y, (.3, 33.8, 49.2), (0, 1, 2)); lo = lambda a, b, c: a + (b - a) * min(k, 1) + (c - b) * max(k - 1, 0)
        x = lo(28.2, 18.8, 14.5); z = lo(26.4, 13.9, 8.2); return [(x + .3, y, 0), (9.3, y, z), (-8.7, y, z), (-x + .3, y, 0), (-8.7, y, -z), (9.3, y, -z)]
    floors = (.3, 11.5, 22.8, 33.8, 48.4)
    for y0, y1 in zip(floors[:-1], floors[1:]):
        a, b = row(y0), row(y1)
        for k in range(6):
            j = (k + 1) % 6; s.tube(a[k], b[k], 1.05, PALE, METAL, P, g); s.tube(b[k], b[j], .55, PALE, METAL, P, max(4, g - 4))
            s.tube(a[k], b[j], .3, GREY, METAL, P, 5 if level == 0 else 4); s.tube(a[j], b[k], .3, GREY, METAL, P, 5 if level == 0 else 4)
            if level < 2: s.turned(b[k], (0, 1, 0), [(-.7, 1.05), (-.7, 1.45), (.7, 1.45), (.7, 1.05)], STEEL, METAL, P, g)
    for v in row(.3): s.hexa([v + np.array([x, -.5, z]) for x, z in ((-2.4, -2.4), (2.4, -2.4), (2.4, 2.4), (-2.4, 2.4))], [v + np.array([x, 1.5, z]) for x, z in ((-1.9, -1.9), (1.9, -1.9), (1.9, 1.9), (-1.9, 1.9))], CONCRETE, STONE, P)
    c = row(33.8); q = [np.array([v[0] * 1.09, 34.4, v[2] * 1.12]) for v in c]; w = [np.array([v[0] * .93, 34.4, v[2] * .88]) for v in c]  # a gangway round it
    for k in range(6):
        j = (k + 1) % 6; s.hexa([w[k] - [0, .3, 0], q[k] - [0, .3, 0], q[j] - [0, .3, 0], w[j] - [0, .3, 0]], [w[k], q[k], q[j], w[j]], STEEL, METAL, P, 6, True)
    if level == 0: s.rail(q + [q[0]], YELLOW, P)


def house(s, piece, x0, x1, y0, y1, z0, z1, level, colour=WALL, floors=1, doors=(), parapet=True, blind=(), low=None):
    """walls to the foundation, bands of windows between piers, a rim round the roof. doors: (side, place along it, width, height); sides 0 -z, 1 +x, 2 +z, 3 -x"""
    mid, size = np.array([(x0 + x1) / 2, 0, (z0 + z1) / 2]), (x1 - x0, z1 - z0); low = y0 - .3 if low is None else low
    s.hexa([(x0, low, z0), (x1, low, z0), (x1, low, z1), (x0, low, z1)], [(x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1)], colour, STONE, piece, 4.0)
    if parapet:
        for a, b in (((x0 - .25, z0 - .25), (x1 + .25, z0 + .3)), ((x0 - .25, z1 - .3), (x1 + .25, z1 + .25)), ((x0 - .25, z0 + .3), (x0 + .3, z1 - .3)), ((x1 - .3, z0 + .3), (x1 + .25, z1 - .3))):
            s.hexa([(a[0], y1 - .55, a[1]), (b[0], y1 - .55, a[1]), (b[0], y1 - .55, b[1]), (a[0], y1 - .55, b[1])], [(a[0], y1 + .7, a[1]), (b[0], y1 + .7, a[1]), (b[0], y1 + .7, b[1]), (a[0], y1 + .7, b[1])], WALL2, STONE, piece, 6, True)
    tall = (y1 - y0 - .6) / floors
    for side in range(4):
        out = np.array(((0, 0, -1), (1, 0, 0), (0, 0, 1), (-1, 0, 0))[side], float); along = np.array((abs(out[2]), 0, abs(out[0]))); long = size[0] if side % 2 == 0 else size[1]
        face = mid + out * (size[1] if side % 2 == 0 else size[0]) / 2; at = lambda u, y, o: face + along * u + out * o + np.array([0, y, 0])
        box = lambda u, y, o, a, h, d, c, m: s.box(at(u, y, o), (a, h, d), c, m, piece, x=along, y=(0, 1, 0), cell=6)
        mine = [d for d in doors if d[0] == side]
        if side not in blind and long > 6:
            for f in range(floors):
                y = y0 + tall * (f + .58)
                n = max(1, int(round((long - 2.4) / 3.4))); w = (long - 2.4) / n; free = [not (f * tall < d[3] and abs((k + .5) * w - (long - 2.4) / 2 - d[1]) < d[2] / 2 + w / 2) for d in mine for k in range(n)]
                free = np.array(free).reshape(-1, n).all(0) if mine else np.ones(n, bool); k = 0
                while k < n:
                    if not free[k]: k += 1; continue
                    e = k
                    while e < n and free[e]: e += 1
                    u0, u1 = k * w - (long - 2.4) / 2, e * w - (long - 2.4) / 2
                    box((u0 + u1) / 2, y, .02, u1 - u0 - .3, tall * .40, .16, (.075, .085, .095), BLACK)
                    if level < 2:
                        box((u0 + u1) / 2, y - tall * .20 - .12, .16, u1 - u0, .24, .5, WALL2, STONE); box((u0 + u1) / 2, y + tall * .20 + .12, .2, u1 - u0, .22, .6, WALL2, STONE)
                        for j in range(k, e + 1): box(j * w - (long - 2.4) / 2, y, .1, .42, tall * .40, .34, colour, STONE)
                    k = e
        for _, u, w, h in mine:
            box(u, y0 + h / 2, .08, w, h, .3, GREEN, METAL)
            if level < 2:
                box(u, y0 + h + .25, .5, w + 1, .3, 1.4, WALL2, STONE)
                for e in (-1, 1): box(u + e * (w / 2 + .2), y0 + h / 2, .14, .4, h, .5, WALL2, STONE)
                if level == 0 and w > 3:
                    for y in np.arange(.5, h, .5): box(u, y0 + y, .24, w - .1, .08, .1, np.array(GREEN) * .8, METAL)


def fan(s, piece, x, y, z, level, r=1.1):
    s.box((x, y + .7, z), (r * 2.5, 1.4, r * 2.5), GREY, METAL, piece); s.turned((x, y + 1.4, z), (0, 1, 0), [(0, r), (.35, r), (.35, r * .85), (.1, r * .8), (.1, 0)], STEEL, METAL, piece, (18, 12, 6)[level])


def buildings(s, level):
    # 11: the house in the tower
    house(s, 11, -8.6, 9.2, TOP, 27.4, -15.7, 4.4, level, WALL, 5, doors=((3, -4, 2.4, 3.2), (1, 2, 4.4, 4.4)), blind=(2,))
    if level < 2:
        for x in (-7.2, 7.8): s.tube((x, .3, 4.75), (x, 27, 4.75), .28, STEEL, METAL, 11, 8)
        fan(s, 11, -5, 27.4, -11, level, .9); fan(s, 11, 5.5, 27.4, -11, level, .9)
    # 10: control room on posts before it, glass all round
    s.box((.35, 12.1, 9.7), (26.0, 9.0, 10.2), PALE, STONE, 10, cell=4); s.box((.35, 16.9, 9.7), (27.4, .6, 11.6), WALL2, STONE, 10, cell=5); s.box((.35, 7.5, 9.7), (26.8, .5, 11.0), WALL2, STONE, 10, cell=5)
    for a, z in (((25.0, 2.6, .2), 14.85),): s.box((.35, 13.4, z), a, (.075, .085, .095), BLACK, 10, cell=5)
    for x in (-12.75, 13.45): s.box((x, 13.4, 9.7), (.2, 2.6, 9.2), (.075, .085, .095), BLACK, 10, cell=5)
    if level < 2:
        for x in np.linspace(-11.5, 12.2, 10): s.box((x, 13.4, 14.95), (.28, 2.7, .3), PALE, STONE, 10)
        for x in (-10, 10.7): s.lattice((x, 17.2, 9.7), (x + .01, 24, 9.7), .3, .07, WHITE, 10, 5)
    for x in (-10.5, .35, 11.2): s.box((x, 3.7, 12.2), (1.3, 7.4, 1.3), CONCRETE, STONE, 10)
    # 12: loading annexe
    house(s, 12, 26.7, 29.3, TOP, 4.0, -88.9, -80.2, level, WALL2, 1, doors=((1, 0, 5.5, 3.0),), parapet=False)
    # 14: floor with foundations, main building, wing, sheds, plant rooms
    from mathutils import Vector
    from mathutils.geometry import delaunay_2d_cdt
    cell = (5., 8., 16.)[level]; poly = np.array(PAD, float); xs, zs = np.meshgrid(np.arange(-50, 100, cell), np.arange(-146, 56, cell)); inner = np.c_[xs.ravel(), zs.ravel()]
    inside = np.zeros(len(inner), bool)
    for a, b in zip(poly, np.roll(poly, -1, 0)): c = (a[1] > inner[:, 1]) != (b[1] > inner[:, 1]); inside ^= c & (inner[:, 0] < a[0] + (b[0] - a[0]) * (inner[:, 1] - a[1]) / (b[1] - a[1] + 1e-12))
    for a, b in zip(poly, np.roll(poly, -1, 0)): w = (b - a) / np.linalg.norm(b - a); t = np.clip((inner - a) @ w, 0, np.linalg.norm(b - a)); inside &= np.linalg.norm(inner - a - t[:, None] * w, axis=1) > cell * .3
    vs, _, fs, *_ = delaunay_2d_cdt([Vector(v) for v in np.concatenate([poly, inner[inside]])], [(k, (k + 1) % len(poly)) for k in range(len(poly))], [], 1, 1e-4)
    vs = np.array([(v[0], TOP, v[1]) for v in vs]); s.tris(vs[np.array([f[:3] for f in fs])], (0, 1, 0), FLOOR, PAVED, 14)
    middle = np.array([15., 0, -40.])
    for a, b in zip(poly, np.roll(poly, -1, 0)):
        a, b = np.array([a[0], 0, a[1]]), np.array([b[0], 0, b[1]]); o = np.cross(b - a, [0, 1, 0]); o /= np.linalg.norm(o); m = (a + b) / 2; probe = m + o * .5
        inn = False
        for c, d in zip(poly, np.roll(poly, -1, 0)):
            if (c[1] > probe[2]) != (d[1] > probe[2]) and probe[0] < c[0] + (d[0] - c[0]) * (probe[2] - c[1]) / (d[1] - c[1]): inn = not inn
        if inn: o = -o
        y = lambda v, h, k=0.: v + np.array([0, h, 0]) + o * k
        for (h0, k0), (h1, k1) in (((-7, .5), (TOP - .5, 0)), ((TOP - .5, .25), (TOP, .25))):
            q = [y(a, h0, k0), y(b, h0, k0), y(b, h1, k1), y(a, h1, k1)]; n = o; s.quad(*(q if np.cross(q[1] - q[0], q[3] - q[0]) @ n > 0 else q[::-1]), WALL2, STONE, 14, 7)
        s.tris([[y(a, TOP), y(b, TOP), y(b, TOP, .25)], [y(a, TOP), y(b, TOP, .25), y(a, TOP, .25)]], (0, 1, 0), WALL2, STONE, 14)
    house(s, 14, 0, 26.6, TOP, 15.7, -127, -35.2, level, WALL, 3, doors=((1, -20, 2.4, 3.0), (1, 24, 5.0, 4.4), (2, 4, 3.4, 3.4)))
    house(s, 14, -26, .2, TOP, 15.2, -54, -35.4, level, WALL, 3, doors=((2, -4, 2.4, 3.0), (3, 0, 5.0, 4.4)), blind=(1,))
    house(s, 14, -13.8, .2, TOP, 7.8, -80, -53.8, level, WALL2, 1, doors=((3, -4, 6, 5),), blind=(1, 2))
    house(s, 14, 9.2, 26.8, TOP, 15.2, -144.4, -126.8, level, WALL2, 3, doors=((3, 0, 2.4, 3.0),), blind=(2,))
    house(s, 14, 36, 60, TOP, 7.6, -144.6, -128.5, level, WALL2, 1, doors=((2, -7, 6, 5.4), (2, 1, 6, 5.4), (2, 8.6, 5, 5.4)), blind=(2,))
    house(s, 14, 61, 81, TOP, 4.0, -38.8, -15.7, level, WALL, 1, doors=((3, 0, 2.2, 2.7), (2, 0, 5, 3.2)))
    for z0, z1 in ((-105.9, -89.2), (-54.1, -37.5)):
        house(s, 14, 11, 21.7, 15.7, 22.6, z0, z1, level, WALL2, 1, doors=((3, 0, 1.6, 2.4),), blind=(0, 2))
        if level < 2:
            for z in (z0 + 4, z1 - 4): fan(s, 14, 16.3, 22.6, z, level)
    for x, z in ((6, -70), (6, -76), (6, -112), (20, -66), (20, -72), (-18, -44), (-10, -44)): fan(s, 14, x, 15.6 if x > 0 else 15.1, z, level)
    if level < 2:
        s.tube((4, 16.3, -60), (4, 16.3, -120), .4, GREY, METAL, 14, 8); s.tube((24, 16.2, -60), (24, 16.2, -84), .3, GREY, METAL, 14, 8)
        s.lattice((20, 15.6, -119), (20.01, 33, -119), .7, .1, WHITE, 14, 10, wide_end=.35)
        for h, a in ((27, .5), (29.5, 2.7)): s.turned((20 + math.cos(a), h, -119 + math.sin(a)), (math.cos(a), .1, math.sin(a)), [(0, 0), (.15, .7), (.6, 1.3), (.66, 1.24), (.25, 0)], WHITE, PANEL, 14, 14)
        for z in (-62, -94, -110): s.tube((27, .3, z), (27, 15.2, z), .2, STEEL, METAL, 14, 6)
    # sheds and transformers by the edge
    house(s, 14, -27.3, -21.4, TOP, 3.9, 43, 48.2, level, WALL, 1, doors=((0, 0, 2.2, 2.6),), blind=(0, 1, 2, 3)); house(s, 14, 48, 55.8, TOP, 3.9, 45.7, 54.6, level, WALL2, 1, doors=((3, 0, 3.6, 3.0),), blind=(3,))
    for x, z, a, b in ((3.9, 52.4, 6.4, 3.2), (-49.8, 9, 3.2, 5.0)):
        s.box((x, .7, z), (a, .9, b), CONCRETE, STONE, 14); s.box((x, 2.3, z), (a * .8, 2.6, b * .8), GREEN, METAL, 14)
        if level < 2:
            for k in (-1, 0, 1): s.turned((x + (k * a * .25 if a > b else 0), 3.6, z + (k * b * .25 if b > a else 0)), (0, 1, 0), [(0, .22), (.5, .22), (.5, .34), (.65, .34), (.65, .16), (1.0, .16), (1.0, 0)], WHITE, PANEL, 14, 8)
            for e in (-1, 1): s.box((x + e * a * .42, 2.2, z) if a > b else (x, 2.2, z + e * b * .42), (.5, 2.0, b * .7) if a > b else (a * .7, 2.0, .5), STEEL, METAL, 14)


def pedestal(s, level):
    tower(s, level); buildings(s, level)


rest = SOURCE[SOURCE.index('def dirty('):]
rest = rest.replace('eye.location = (95, -215, 42)', 'eye.location = (170, -430, 62)').replace("((0, 0), (0, 95), (2, 190))", "((0, 0), (0, 290), (2, 440))").replace('shift == 95', 'shift == 290')
if os.environ.get('QUICK'):  # only the picture: without the slow look at how open each corner is
    a, b = rest.index('# How open each corner is'), rest.index('if PIC:'); rest = rest[:a] + 'import bpy\n' + rest[b:]
exec(rest)
