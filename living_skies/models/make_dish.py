# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The radar dish of mission 2's bases (the game's objects 67-70), piece by piece, for Living Skies.

blender -b --factory-startup -P make_dish.py -- <dishB.npz from read_model.py> <out.npz> [picture.png]

Same pieces, places and sizes as the game's own, so that turning, being hit and falling apart stay the game's. Axes: metres, the
object's own: x as in the game, y up, z = minus the game's (a turn about x by 180 degrees). Every corner: place, normal, colour,
what it is made of (0 painted panel, 1 concrete, 2 steel, 3 dark), how open it is. Three levels of detail.
"""
import sys, math
import numpy as np

args = sys.argv[sys.argv.index('--') + 1:]
SRC, OUT, PIC = args[0], args[1], args[2] if len(args) > 2 else None
game = np.load(SRC)
FLIP = np.array([1., -1., -1.])
ORIG = {int(k[1:]): game[k][:, :, :3].astype(float) * FLIP for k in game.files if k[0] == 'p' and len(game[k])}

# The dish: middle of the rim, its axis (outward), radius; fitted to the game's corners.
MID, AX, RIM = np.array([-6.986, 59.017, -10.899]), np.array([-0.20953, 0.84031, -0.49997]), 32.36
AX /= np.linalg.norm(AX)
SIDE = np.cross(AX, [0, 0, 1.]); SIDE /= np.linalg.norm(SIDE)
UP = np.cross(AX, SIDE)
DEEP = 11.6
bowl = lambda r: -DEEP + DEEP * (r / RIM) ** 2

WHITE, GREY, STEEL, DARK, CONCRETE, RED, YELLOW = (.62, .61, .58), (.40, .41, .41), (.25, .26, .27), (.06, .06, .065), (.40, .37, .33), (.42, .07, .04), (.55, .38, .06)
PANEL, STONE, METAL, BLACK = 0, 1, 2, 3


class Shape:
    def __init__(self):
        self.p, self.n, self.c, self.m, self.piece = [], [], [], [], []

    def tris(self, p, n, colour, made, piece):
        """p, n: (k, 3, 3)"""
        p = np.asarray(p, float).reshape(-1, 3, 3); n = np.broadcast_to(np.asarray(n, float), p.shape)
        face = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0])
        keep = np.linalg.norm(face, axis=1) > 1e-7
        p, n, face = p[keep], n[keep], face[keep]
        turn = (face * n.mean(1)).sum(1) < 0
        p = np.where(turn[:, None, None], p[:, ::-1], p); n = np.where(turn[:, None, None], n[:, ::-1], n)
        self.p.append(p); self.n.append(n); self.c.append(np.broadcast_to(colour, (len(p), 3))); self.m.append(np.full(len(p), made))
        self.piece.append(np.full(len(p), piece) if np.isscalar(piece) else np.asarray(piece)[keep])

    def grid(self, p, n, colour, made, piece):
        """a sheet of corners (a, b, 3)"""
        q = lambda v: np.concatenate([np.stack([v[:-1, :-1], v[1:, :-1], v[1:, 1:]], 2).reshape(-1, 3, 3), np.stack([v[:-1, :-1], v[1:, 1:], v[:-1, 1:]], 2).reshape(-1, 3, 3)])
        self.tris(q(p), q(np.broadcast_to(n, p.shape)), colour, made, piece)

    def quad(self, a, b, c, d, colour, made, piece, cell=3.0):
        a, b, c, d = (np.asarray(v, float) for v in (a, b, c, d))
        n = np.cross(b - a, d - a) + np.cross(c - b, a - b)*0; n /= np.linalg.norm(n) + 1e-12
        k = lambda u, v: int(min(12, max(1, round(np.linalg.norm(u - v) / cell))))
        s, t = np.linspace(0, 1, k(a, b) + 1)[:, None, None], np.linspace(0, 1, k(a, d) + 1)[None, :, None]
        self.grid((a * (1 - s) + b * s) * (1 - t) + (d * (1 - s) + c * s) * t, n, colour, made, piece)

    def hexa(self, low, high, colour, made, piece, cell=3.0, bottom=False):
        """low, high: four corners each, going round; faces outward"""
        low, high = np.asarray(low, float), np.asarray(high, float); mid = (low.mean(0) + high.mean(0)) / 2
        faces = [(low[k], low[(k + 1) % 4], high[(k + 1) % 4], high[k]) for k in range(4)] + [tuple(high)] + ([tuple(low)] if bottom else [])
        for f in faces:
            n = np.cross(f[1] - f[0], f[3] - f[0])
            self.quad(*(f if n @ (sum(f) / 4 - mid) > 0 else f[::-1]), colour, made, piece, cell)

    def box(self, at, size, colour, made, piece, x=(1, 0, 0), y=(0, 1, 0), cell=3.0, taper=1.0, bottom=True):
        """at: middle; size: whole width along x, y, z"""
        x, y = np.asarray(x, float), np.asarray(y, float); x = x / np.linalg.norm(x); y = y - x * (x @ y); y /= np.linalg.norm(y); z = np.cross(x, y)
        a, b, c = np.asarray(size, float) / 2; at = np.asarray(at, float)
        ring = lambda h, k: [at + x * a * sx * k + z * c * sz * k + y * h for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        self.hexa(ring(-b, 1), ring(b, taper), colour, made, piece, cell, bottom)

    def turned(self, at, axis, rows, colour, made, piece, seg=24, sharp=True):
        """rows of (height along the axis, radius) going round; sharp: each row's face has its own slope"""
        axis = np.asarray(axis, float) / np.linalg.norm(axis); u = np.cross(axis, [0.3, 0.1, 1.]); u /= np.linalg.norm(u); w = np.cross(axis, u)
        a = np.linspace(0, 2 * math.pi, seg + 1)[:, None]; out = np.cos(a) * u + np.sin(a) * w; at = np.asarray(at, float)
        for (h0, r0), (h1, r1) in zip(rows[:-1], rows[1:]):
            n = out * (h1 - h0) - axis * (r1 - r0); size = np.linalg.norm(n[0]); n = n / (size + 1e-12)
            cut = max(1, min(8, int(round(math.hypot(h1 - h0, r1 - r0) / 3.0))))
            s = np.linspace(0, 1, cut + 1)[:, None, None]
            self.grid(at + axis * (h0 + (h1 - h0) * s) + out[None] * (r0 + (r1 - r0) * s), n[None], colour, made, piece)

    def tube(self, a, b, r, colour, made, piece, seg=6):
        a, b = np.asarray(a, float), np.asarray(b, float); d = b - a; long = np.linalg.norm(d)
        if long < 1e-6: return
        d /= long; u = np.cross(d, [0.31, 0.12, 0.94] if abs(d[2]) < .9 else [1., 0, 0]); u /= np.linalg.norm(u); w = np.cross(d, u)
        t = np.linspace(0, 2 * math.pi, seg + 1)[None, :, None]; out = np.cos(t) * u + np.sin(t) * w
        cuts = max(1, min(6, int(long / 5)))
        s = np.linspace(0, 1, cuts + 1)[:, None, None]
        self.grid(a + (b - a) * s + out * r, np.broadcast_to(out, (cuts + 1, seg + 1, 3)), colour, made, piece)

    def lattice(self, a, b, wide, r, colour, piece, bays, seg=5, wide_end=None):
        """three chords and zigzag between"""
        a, b = np.asarray(a, float), np.asarray(b, float); d = (b - a) / np.linalg.norm(b - a); u = np.cross(d, [0, 0, 1.]); u /= np.linalg.norm(u); w = np.cross(d, u)
        foot = [np.cos(t) * u + np.sin(t) * w for t in (0.5, 2.594, 4.689)]
        at = lambda k, s: a + (b - a) * s + foot[k % 3] * (wide + ((wide_end or wide) - wide) * s)
        for k in range(3):
            self.tube(at(k, 0), at(k, 1), r, colour, METAL, piece, seg)
            for j in range(bays):
                self.tube(at(k, j / bays), at(k + 1, (j + 1) / bays), r * .6, colour, METAL, piece, 4)

    def rail(self, points, colour, piece, high=1.1, r=.055):
        points = [np.asarray(p, float) for p in points]; up = np.array([0, high, 0])
        for a, b in zip(points[:-1], points[1:]):
            for h in (1.0, .5): self.tube(a + up * h, b + up * h, r, colour, METAL, piece, 4)
            for s in np.linspace(0, 1, max(2, int(np.linalg.norm(b - a) / 2.2) + 1)): self.tube(a + (b - a) * s, a + (b - a) * s + up, r, colour, METAL, piece, 4)

    def all(self):
        return np.concatenate(self.p), np.concatenate(self.n), np.concatenate(self.c), np.concatenate(self.m), np.concatenate(self.piece)


def onto(p):
    """in the dish's own axes: right, up in the plane; height"""
    r = p - MID
    return np.stack([r @ SIDE, r @ UP, r @ AX], -1)


SHARDS = [6, 7, 8, 9, 10, 11, 12, 13, 15]
flat = [(k, onto(ORIG[k])[..., :2], onto(ORIG[k])[..., 2].mean(1)) for k in SHARDS]


def shard(p):
    """which of the game's pieces lies there on the dish: the rim's chunks outside a ragged line, the middle inside it"""
    q = onto(p)[:, :2]; best = np.full(len(q), 15); far = np.full(len(q), 1e9)
    a = np.arctan2(q[:, 1], q[:, 0]) % (2 * math.pi)
    line = 21.5 + 3.2 * np.sin(a * 3 + 1.0) + 2.4 * np.sin(a * 7 + 0.4) + 1.6 * np.sin(a * 17 + 2.0)  # where the metal tears
    for k, t, h in flat:
        if k == 15: continue
        for a, b, c in t:
            d = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1])
            if abs(d) < 1e-3: continue
            u = ((q[:, 0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (q[:, 1] - a[1])) / d; v = ((b[0] - a[0]) * (q[:, 1] - a[1]) - (q[:, 0] - a[0]) * (b[1] - a[1])) / d
            out = np.maximum(np.maximum(-u, -v), u + v - 1)
            better = out < far - 1e-3
            best[better], far[better] = k, np.maximum(out, 0)[better]
    best[np.linalg.norm(q, axis=1) < line] = 15
    return best


def on_dish(r, a, h=None):
    a, r = np.asarray(a, float)[..., None], np.asarray(r, float)[..., None]
    return MID + (np.cos(a) * SIDE + np.sin(a) * UP) * r + AX * (bowl(r) if h is None else np.asarray(h, float)[..., None])


def dish(s, level):
    seg, rings = ((96, 13), (48, 7), (24, 4))[level]
    a = np.linspace(0, 2 * math.pi, seg + 1)[:, None]
    r = np.concatenate([[2.6], np.linspace(5.0, RIM, rings)])[None]
    way = np.cos(a)[..., None] * SIDE + np.sin(a)[..., None] * UP
    n = AX - way * (2 * DEEP * r / RIM ** 2)[..., None]; n /= np.linalg.norm(n, axis=-1, keepdims=True)
    one = Shape()
    p = on_dish(np.broadcast_to(r, (seg + 1, rings + 1)), np.broadcast_to(a, (seg + 1, rings + 1)))
    one.grid(p, n, WHITE, PANEL, 0)
    one.grid(p - n * .28, -n, GREY, PANEL, 0)
    edge = np.stack([p[:, -1] + n[:, -1] * .18, p[:, -1] - n[:, -1] * .55], 1)
    one.grid(edge + way * .02, np.broadcast_to(way, edge.shape), WHITE, PANEL, 0)
    # Behind: ribs from the hub to the rim, hoops, bracing.
    ribs = (24, 24, 12)[level]
    back = lambda q: -.35 - 4.4 * (1 - (q - 6) / (RIM - 6)) ** 1.15 - .35
    spots = np.linspace(6, RIM - .4, (7, 4, 3)[level])
    low = np.array([bowl(q) + back(q) for q in spots]); high = np.array([bowl(q) - .4 for q in spots])
    thick = (.13, .15, .22)[level]
    for k in range(ribs):
        t = 2 * math.pi * k / ribs
        for i in range(len(spots) - 1):
            a0, a1, b0, b1 = on_dish(spots[i], t, low[i]), on_dish(spots[i + 1], t, low[i + 1]), on_dish(spots[i], t, high[i]), on_dish(spots[i + 1], t, high[i + 1])
            one.tube(a0, a1, thick, GREY, METAL, 0, 5 if level == 0 else 4)
            if level < 2:
                one.tube(b1, a1, thick * .7, GREY, METAL, 0, 4)
                one.tube(b1, a0, thick * .7, GREY, METAL, 0, 4)
            if level < 2 or i % 2 == 0:
                t2 = 2 * math.pi * (k + 1) / ribs
                one.tube(a0, on_dish(spots[i], t2, low[i]), thick * .8, GREY, METAL, 0, 4)
                if level == 0: one.tube(a0, on_dish(spots[i + 1], t2, low[i + 1]), thick * .55, GREY, METAL, 0, 4)
    p, n, c, m, _ = one.all()
    s.tris(p, n, (0, 0, 0), 0, shard(p.mean(1)))
    s.c[-1], s.m[-1] = c, m
    # Hub: the ring that carries the ribs, a machine room, the arms down to the trunnion.
    g = (32, 20, 12)[level]
    s.turned(MID, AX, [(-11.1, 5.2), (-12.6, 6.4), (-16.9, 6.4), (-17.5, 5.6), (-17.5, 0)], GREY, METAL, 15, g)
    s.turned(MID, AX, [(-17.5, 4.6), (-22.8, 3.9), (-24.6, 3.0), (-25.2, 0)], WHITE, PANEL, 15, g)
    if level < 2:
        for h in (-13.4, -16.0): s.turned(MID, AX, [(h - .16, 6.4), (h - .16, 6.62), (h + .16, 6.62), (h + .16, 6.4)], STEEL, METAL, 15, g)
        for k in range(8):
            t = 2 * math.pi * k / 8 + .2
            s.box(on_dish(6.5, t, -14.7), (1.5, .22, 1.9), STEEL, METAL, 15, x=np.cross(AX, on_dish(1, t, 0) - MID), y=on_dish(1, t, 0) - MID)
    s.turned((0, 37.0, 0), (0, 0, 1), [(-8.9, 0), (-8.9, 1.7), (-8.3, 2.2), (8.3, 2.2), (8.9, 1.7), (8.9, 0)], STEEL, METAL, 15, g)


def feed(s, level):
    g = (24, 16, 8)[level]
    s.turned(MID, AX, [(-11.6, 4.6), (-10.2, 4.4), (-9.6, 3.3), (1.0, 2.5), (1.0, 2.8), (1.7, 2.8), (1.7, 2.3), (7.2, 1.5), (9.0, 1.9), (9.2, 1.7), (8.0, 1.1), (7.6, 0)], WHITE, PANEL, 5, g)
    if level == 0:
        for h in (-6.5, -3.5): s.turned(MID, AX, [(h, 2.9), (h, 3.3), (h + .35, 3.3), (h + .35, 2.9)], GREY, METAL, 5, g)
        for k in range(4): s.tube(on_dish(3.5, k * 1.571, -9.8), on_dish(2.62, k * 1.571, .9), .12, STEEL, METAL, 5)
    # Second mirror and its cabin, where the legs meet.
    s.turned(MID, AX, [(30.4, 0), (30.9, 2.0), (32.3, 4.6), (32.8, 4.7), (33.1, 4.2), (33.4, 2.3)], WHITE, PANEL, 4, g)
    s.turned(MID, AX, [(33.1, 2.3), (36.6, 2.1), (37.1, 1.5), (37.2, 0)], GREY, METAL, 4, g)
    s.turned(MID, AX, [(34.0, 4.9), (34.0, 5.5), (34.7, 5.5), (34.7, 4.9), (34.0, 4.9)], STEEL, METAL, 4, g)
    for k in range(6 if level < 2 else 3): s.tube(on_dish(2.1, k * 1.047, 35.4), on_dish(5.2, k * 1.047, 34.4), .16, STEEL, METAL, 4, 4)
    if level < 2: s.tube(MID + AX * 37, MID + AX * 40.2, .09, STEEL, METAL, 4, 4)
    for piece in (14, 16, 17):
        v = ORIG[piece].reshape(-1, 3); h = (v - MID) @ AX
        a, b = v[h < h.min() + 1].mean(0), v[h > h.max() - 1].mean(0)
        if level == 2: s.tube(a, b, .5, WHITE, METAL, piece, 6)
        else: s.lattice(a, b, .95, .15, WHITE, piece, (16, 9)[level], wide_end=.55)
        if level < 2: s.box(a, (2.2, .5, 2.2), STEEL, METAL, piece, x=SIDE, y=AX)


def pedestal(s, level):
    """piece 1, concrete, and piece 2, the turning head"""
    side = lambda y, k=1.0: ((9.4 + (12.0 - 9.4) * (22.1 - y) / 21.1) * k, (10.5 + (11.2 - 10.5) * (22.1 - y) / 21.1) * k)
    ring = lambda y, more=0.0: [np.array([sx * (side(y)[0] + more), y, sz * (side(y)[1] + more)]) for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    s.hexa(ring(-6), ring(21.2), CONCRETE, STONE, 1, 2.5)
    s.hexa(ring(-6, 1.0), ring(1.6, .9), CONCRETE, STONE, 1)          # footing
    s.hexa(ring(20.6, .55), ring(22.1, .55), CONCRETE, STONE, 1, bottom=True)  # slab on top
    if level < 2:
        for sx in (-1, 1):
            for sz in (-1, 1):
                foot, top = (np.array([sx * (side(y)[0] - .5), y, sz * (side(y)[1] - .5)]) for y in (1.0, 20.7))
                a = [foot + np.array([x, 0, z]) * .95 for x, z in ((-1, -1), (1, -1), (1, 1), (-1, 1))]; b = [top + np.array([x, 0, z]) * .95 for x, z in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
                s.hexa(a, b, CONCRETE, STONE, 1)
        # doors, louvres, pipes
        for sz in (-1, 1):
            z = lambda y, out=.06: sz * (side(y)[1] + out)
            s.box((2.0, 3.4, z(3.4, .1)), (4.4, 4.6, .5), CONCRETE, STONE, 1)
            s.box((2.0, 3.2, z(3.4, .28)), (3.4, 3.8, .3), (.17, .2, .19), METAL, 1)
            s.box((2.0, 6.3, z(6.3, .9)), (5.0, .25, 2.0), CONCRETE, STONE, 1)
            for y in (9.0, 14.5):
                for x in (-4.6, 4.6):
                    s.box((x, y, z(y, .05)), (2.6, 1.7, .4), STEEL, METAL, 1)
                    s.box((x, y, z(y, .18)), (2.1, 1.2, .3), DARK, BLACK, 1)
        for k in (0, 1):
            s.tube((-6.8 - k, 1, side(1)[1] + .5), (-6.8 - k, 20.6, side(20.6)[1] + .5), .22, STEEL, METAL, 1)
    if level == 0:
        # A caged ladder and a stair landing on the east side, boxes at the foot.
        x = lambda y, out: side(y)[0] + out
        for dz in (-.45, .45): s.tube((x(1.6, .55), 1.6, 3 + dz), (x(22, 1.2), 23.4, 3 + dz), .07, YELLOW, METAL, 1, 4)
        for y in np.arange(2, 23, .6): s.tube((x(y, .58 + (y - 1.6) * .03), y, 2.55), (x(y, .58 + (y - 1.6) * .03), y, 3.45), .045, YELLOW, METAL, 1, 4)
        for y in np.arange(5, 22, 2.4):
            o = x(y, .58 + (y - 1.6) * .03); c = [(o, y, 2.4), (o + .9, y, 2.5), (o + 1.2, y, 3), (o + .9, y, 3.5), (o, y, 3.6)]
            for a, b in zip(c[:-1], c[1:]): s.tube(a, b, .05, YELLOW, METAL, 1, 4)
        for z0 in (-6.5, -3.0): s.box((x(2.5, 1.5), 1.9, z0), (2.0, 2.6, 2.6), (.33, .35, .33), METAL, 1)
        t = [np.array(v) for v in ring(22.1, .35)]
        s.rail(t + [t[0]], YELLOW, 1)
    # The head: turntable, two arms, motors, platform.
    g = (40, 24, 12)[level]
    s.turned((0, 0, 0), (0, 1, 0), [(22.0, 8.9), (23.0, 8.9), (23.0, 8.2), (24.6, 8.2), (24.6, 0)], STEEL, METAL, 2, g)
    if level < 2: s.turned((0, 0, 0), (0, 1, 0), [(23.3, 8.2), (23.3, 8.6), (23.8, 8.6), (23.8, 8.2)], DARK, BLACK, 2, g)
    for sz in (-1, 1):
        z0, z1 = 5.3 * sz, 7.9 * sz
        t = np.linspace(math.radians(-20), math.radians(200), (15, 9, 5)[level])
        line = np.array([(7.6, 24.6)] + [(4.6 * math.cos(q), 37.2 + 4.6 * math.sin(q)) for q in t] + [(-7.6, 24.6)])
        for z in (z0, z1):
            mid = np.array([0, 31., z]); pts = np.c_[line, np.full(len(line), z)]
            n = np.array([0, 0, 1.]) * np.sign(z - (z0 + z1) / 2)
            s.tris(np.stack([np.broadcast_to(mid, pts[1:].shape), pts[:-1], pts[1:]], 1), n, WHITE, PANEL, 2)
            s.tris(np.stack([mid, pts[-1], pts[0]])[None], n, WHITE, PANEL, 2)
        for a, b in zip(line[:-1], line[1:]):
            q = [np.array([*a, z0]), np.array([*b, z0]), np.array([*b, z1]), np.array([*a, z1])]; n = np.cross(q[1] - q[0], q[3] - q[0])
            s.quad(*(q if n @ (np.array([*(a + b) / 2, 0]) - [0, 31, 0]) > 0 else q[::-1]), WHITE, PANEL, 2)
        s.turned((0, 37.2, sz * 7.9), (0, 0, sz), [(0, 3.1), (.5, 3.1), (.9, 2.6), (.9, 0)], STEEL, METAL, 2, g)
        if level < 2:
            s.box((5.0, 26.2, sz * 9.0), (3.4, 2.6, 2.0), (.30, .33, .31), METAL, 2)
            s.turned((-4.6, 27.2, sz * 8.0), (0, 0, sz), [(0, 1.2), (2.4, 1.2), (2.7, .8), (2.7, 0)], STEEL, METAL, 2, 16)
            for y in (28.5, 32.0): s.box((0, y, sz * 7.95), (9.0 - (y - 28.5) * .5, .3, .3), GREY, METAL, 2)
    s.box((0, 27.0, 0), (9.5, 4.8, 10.6), GREY, METAL, 2)
    if level == 0:
        c = [np.array([8.0 * math.cos(q), 24.6, 8.0 * math.sin(q)]) for q in np.linspace(0, 2 * math.pi, 17)]
        s.rail(c, YELLOW, 2)


def dirty(p, n, tri_c, made):
    """corner colours: a little different from part to part"""
    return np.repeat(tri_c[:, None], 3, 1)


found = {}
shapes = []
for level in range(3):
    s = Shape(); dish(s, level); feed(s, level); pedestal(s, level)
    shapes.append(s.all())
    print('DISH level', level, len(shapes[-1][0]), 'triangles')

# How open each corner is: rays against the middle level (with the ground), by Blender's tree.
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree
p = np.concatenate([shapes[1][0].reshape(-1, 3), np.array([(-400, 0, -400), (400, 0, -400), (400, 0, 400), (-400, 0, -400), (400, 0, 400), (-400, 0, 400)], float)])
tree = BVHTree.FromPolygons([tuple(v) for v in p], [(k, k + 1, k + 2) for k in range(0, len(p), 3)])
rng = np.random.default_rng(3)
k = np.arange(40) + .5; up = np.sqrt(1 - k / 40); turn = k * 2.39996
RAYS = np.stack([np.cos(turn) * np.sqrt(1 - up ** 2), np.sin(turn) * np.sqrt(1 - up ** 2), up], 1)  # as many as light from there counts
seen = {}
for level, (p, n, c, m, piece) in enumerate(shapes):
    flatp, flatn = p.reshape(-1, 3), n.reshape(-1, 3)
    both = np.round(np.concatenate([flatp * 20, flatn * 20], 1)).astype(np.int64)
    _, first, back = np.unique(both, axis=0, return_index=True, return_inverse=True); back = back.ravel()
    open_ = np.empty(len(first))
    for j, i in enumerate(first):
        nn = flatn[i] / (np.linalg.norm(flatn[i]) + 1e-9); u = np.cross(nn, (0, 0, 1) if abs(nn[2]) < .8 else (1, 0, 0)); u /= np.linalg.norm(u); w = np.cross(nn, u)
        at = Vector(flatp[i] + nn * .22); hit = 0.
        for q in RAYS @ np.stack([u, w, nn]):
            d = tree.ray_cast(at, Vector(q), 26.0)[3]
            if d is not None: hit += 1 - d / 26.0
        open_[j] = 1 - hit / len(RAYS)
    v = np.concatenate([flatp, flatn, np.repeat(c, 3, 0), np.repeat(m, 3)[:, None], open_[back][:, None]], 1).astype(np.float32)
    for k in range(20):
        t = v[np.repeat(piece == k, 3)]
        if not len(t): continue
        u, i = np.unique(np.round(t, 4), axis=0, return_inverse=True)
        found[f'{k}_{level}_v'], found[f'{k}_{level}_i'] = u, i.ravel().astype(np.uint32)
    print('DISH level', level, 'corners', len(first), 'open %.2f..%.2f' % (open_.min(), open_.max()), 'by piece', {int(k): int((piece == k).sum()) for k in np.unique(piece)}, flush=True)
np.savez_compressed(OUT, mid=MID, ax=AX, side=SIDE, rim=RIM, deep=DEEP, **found)

if PIC:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene; scene.render.engine = 'CYCLES'; scene.cycles.samples = 24
    for level, shift in ((0, 0), (0, 95), (2, 190)):
        p, n, c, m, piece = shapes[level]; q = p.reshape(-1, 3)
        if shift == 95: q = (q - [0, 0, 0]) @ np.array([[-1, 0, 0], [0, 1, 0], [0, 0, -1.]])
        me = bpy.data.meshes.new('d'); me.from_pydata([(v[0] + shift, -v[2], v[1]) for v in q], [], [(k, k + 1, k + 2) for k in range(0, len(q), 3)])
        a = me.color_attributes.new('c', 'FLOAT_COLOR', 'POINT'); a.data.foreach_set('color', np.c_[np.repeat(c, 3, 0), np.ones(len(q))].astype(np.float32).ravel())
        mat = bpy.data.materials.new('m'); mat.use_nodes = True; bs = next(x for x in mat.node_tree.nodes if x.type == 'BSDF_PRINCIPLED'); at = mat.node_tree.nodes.new('ShaderNodeAttribute'); at.attribute_name = 'c'; mat.node_tree.links.new(at.outputs['Color'], bs.inputs['Base Color'])
        me.materials.append(mat); scene.collection.objects.link(bpy.data.objects.new('d', me))
    bpy.ops.mesh.primitive_plane_add(size=2000); g = bpy.context.object; gm = bpy.data.materials.new('g'); gm.use_nodes = True; next(x for x in gm.node_tree.nodes if x.type == 'BSDF_PRINCIPLED').inputs['Base Color'].default_value = (.25, .15, .1, 1); g.data.materials.append(gm)
    sun = bpy.data.objects.new('sun', bpy.data.lights.new('sun', 'SUN')); sun.data.energy = 3.5; sun.rotation_euler = (math.radians(50), 0, math.radians(-40)); scene.collection.objects.link(sun)
    w = bpy.data.worlds.new('w'); scene.world = w; w.use_nodes = True; w.node_tree.nodes['Background'].inputs[0].default_value = (.5, .6, .8, 1)
    eye = bpy.data.objects.new('eye', bpy.data.cameras.new('eye')); eye.location = (95, -215, 42); eye.rotation_euler = (math.radians(90), 0, 0); eye.data.lens = 38; eye.data.clip_end = 5000; scene.collection.objects.link(eye); scene.camera = eye
    scene.render.resolution_x, scene.render.resolution_y = 1900, 900; scene.render.filepath = PIC
    bpy.ops.render.render(write_still=True)
