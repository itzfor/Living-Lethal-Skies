# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Things for coasts and islands: crags, stones, trees, fishing houses, piers, boats, a lighthouse. Used after city.py (its colours and buoy, mast)."""
SLATE, MOSS, PINE, BARK = (.21, .215, .22), (.10, .125, .055), (.045, .075, .040), (.15, .12, .09)
WHITEWASH, SLATEROOF, REDROOF, PLANK = (.56, .55, .52), (.13, .14, .155), (.27, .10, .07), (.24, .20, .15)


def crag(k, rng, r, high, green=.0, rough=.22, seg=11, made=None, foot=0.):
    """a rock that rises from the sea or the ground: rings of corners pushed in and out, layered"""
    seg = max(6, seg - 2 * k.level); rows = (6, 5, 3)[k.level]; a0 = rng.uniform(0, 6.283); lean = rng.normal(0, .16, 2) * high
    base = 1 + rough * (np.sin(np.arange(seg) * 6.283 / seg * 2 + a0) + rng.uniform(-1, 1, seg)); ring = []
    for i in range(rows + 1):
        f = i / rows; y = -high * .25 + f * high * 1.25; w = r * (1 - f ** 1.7 * rng.uniform(.62, .80)) * (1 + .07 * (-1) ** i); jag = 1 + rough * .55 * rng.uniform(-1, 1, seg)
        if foot: w = w / (1 + .07 * (-1) ** i) * (1 + foot * max(1 - f / .55, 0) ** 1.5)  # widest where it goes into the ground: no belly over it, or it seems to float
        ring.append(np.array([(math.cos(j * 6.283 / seg + a0) * w * base[j] * jag[j] + lean[0] * f, y + rng.normal(0, .045) * high * (0 < i), math.sin(j * 6.283 / seg + a0) * w * base[j] * jag[j] + lean[1] * f) for j in range(seg)]))
    top = np.array([lean[0], high * 1.06, lean[1]]); mid = np.array([0, high * .2, 0])
    def face(t):
        n = np.cross(t[1] - t[0], t[2] - t[0]); L = np.linalg.norm(n)
        if L < 1e-6: return
        n /= L; n = -n if np.dot(n, sum(t) / 3 - mid) < 0 else n; flat = max(n[1], 0.); c = np.array(SLATE) * rng.uniform(.78, 1.18) * (1 + .35 * flat)
        if green and flat > .55 and sum(t)[1] / 3 > high * .35: c = c * (1 - green) + np.array(MOSS) * rng.uniform(.8, 1.3) * green
        k.tris([list(t)], n, c, SOLID if made is None else made, 0)
    for lo, up in zip(ring, ring[1:]):
        for j in range(seg):
            q = (j + 1) % seg; face((lo[j], lo[q], up[q])); face((lo[j], up[q], up[j]))
    for j in range(seg): face((ring[-1][j], ring[-1][(j + 1) % seg], top))


def pine(k, rng, high):
    """a pine bent by the wind: trunk and flat tufts on the lee side"""
    bend = high * .22; k.pipe((0, -.5, 0), (bend * .4, high * .55, 0), .035 * high, BARK, 5); k.pipe((bend * .4, high * .55, 0), (bend, high * .92, 0), .022 * high, BARK, 4)
    for j in range((5, 4, 2)[k.level]): f = .48 + .52 * j / 4 if k.level < 2 else .62 + .3 * j; k.bush(bend * f ** 1.5 + rng.uniform(-.05, .14) * high, high * f - .12 * high, rng.uniform(-.09, .09) * high, high * (.30 - .16 * f) * (1.25 if k.level else 1.), rng, PINE)


def palm(k, rng, high):
    """a coconut palm: thin leaning trunk, fronds that droop"""
    b = high * rng.uniform(.10, .28); p = [np.array([b * f * f, -.6 + f * (high + .6), 0.]) for f in (0, .35, .7, 1.)]; n = (10, 7, 5)[k.level]
    for i, (a, c) in enumerate(zip(p, p[1:])): k.pipe(a, c, (.24, .19, .15)[i], np.array(BARK) * 1.5, 5)
    top = p[-1]
    for j in range(n):
        t = j * 6.283 / n + rng.uniform(-.2, .2); d = np.array([math.cos(t), 0, math.sin(t)]); side = np.array([-d[2], 0, d[0]]); L = high * rng.uniform(.36, .46); w_ = L * (.13 if k.level < 2 else .2); up = rng.uniform(.10, .34)
        q = [top, top + d * L * .45 + np.array([0, L * up, 0]), top + d * L + np.array([0, -L * rng.uniform(.25, .6), 0])]; col = np.array((.17, .23, .09)) * rng.uniform(.75, 1.25)
        for a, c, wa, wc in ((q[0], q[1], .15, 1.), (q[1], q[2], 1., .08)):
            for e in (-1, 1): drop = np.array([0, -w_ * .55, 0]); k.sheet([a, c, c + (side * e * w_ + drop) * wc, a + (side * e * w_ + drop) * wa], col * (1. if e > 0 else .85))


def gable(k, x, z, turn, long, deep, wall, rise, colour, cover):
    """a house with a pitched roof"""
    c, s = math.cos(turn), math.sin(turn); at = lambda u, h, v: np.array([x + u * c + v * s, h, z - u * s + v * c]); k.block(x, -2, z, long, wall + 2, deep, colour, turn=turn); e = .45
    for side in (-1, 1):
        q = [at(-long / 2 - e, wall - .25, side * (deep / 2 + e)), at(long / 2 + e, wall - .25, side * (deep / 2 + e)), at(long / 2 + e, wall + rise, 0), at(-long / 2 - e, wall + rise, 0)]; n = np.cross(q[1] - q[0], q[2] - q[0]); n *= np.sign(n[1]) / np.linalg.norm(n)
        k.tris([[q[0], q[1], q[2]], [q[0], q[2], q[3]]], n, cover, SOLID, 0); t = [at(side * long / 2, wall, -deep / 2), at(side * long / 2, wall, deep / 2), at(side * long / 2, wall + rise - .1, 0)]; k.tris([t], at(side, 0, 0) - at(0, 0, 0), colour, SOLID, 0)
    if k.level < 2:
        p = at(long * .3, 0, 0); k.block(p[0], wall + rise - .9, p[2], .9, 2., .9, np.array(SLATE) * 1.2, turn=turn, made=THIN)
        for u in (-.28, .28):
            for side in (-1, 1): p = at(u * long, 0, side * (deep / 2 + .04)); k.block(p[0], 1.1, p[2], 1.1, 1.2, .1, DARK, turn=turn, made=THIN)
        p = at(0, 0, deep / 2 + .05); k.block(p[0], 0, p[2], 1., 2.1, .1, (.10, .16, .20), turn=turn, made=THIN)


def pier(k, rng, long, wide=3.4, high=2.6):
    """runs from z = 0 to the sea at z = long"""
    n = int(long / 5); k.block(0, high - .4, long / 2, wide, .4, long, PLANK, made=THIN)
    for i in range(n + 1):
        for s in (-1, 1): k.pipe((s * wide / 2, -5, i * 5.), (s * wide / 2, high + (1. if i % 2 == 0 else .1), i * 5.), .17, np.array(PLANK) * .7, 5)


def boat(k, colour, long=9.):
    b = long * .16; rows = [(-long / 2, b * .8, .9), (-long * .15, b, .75), (long * .22, b * .85, .95), (long / 2, .06, 1.7)]
    for (z0, w0, h0), (z1, w1, h1) in zip(rows, rows[1:]):
        for s in (-1, 1): q = [np.array(p, float) for p in ((s * w0, h0, z0), (s * w1, h1, z1), (s * w1 * .55, -.6, z1 * .94), (s * w0 * .55, -.6, z0 * .94))]; k.tris([[q[0], q[1], q[2]], [q[0], q[2], q[3]]], (s * .9, .3, 0), colour, THIN, 0)
        k.tris([[np.array((-w0, h0 - .25, z0)), np.array((w0, h0 - .25, z0)), np.array((w1, h1 - .25, z1))], [np.array((-w0, h0 - .25, z0)), np.array((w1, h1 - .25, z1)), np.array((-w1, h1 - .25, z1))]], (0, 1, 0), PLANK, THIN, 0)
    k.tris([[np.array((-b * .8, .9, -long / 2)), np.array((b * .8, .9, -long / 2)), np.array((0, -.6, -long * .47))]], (0, 0, -1), colour, THIN, 0); k.block(0, .5, -long * .18, b * 1.1, 1.9, long * .24, WHITEWASH, made=THIN); k.pipe((0, 1, long * .08), (0, 5., long * .05), .08, STEEL, 4)


def lighthouse(k, high=30.):
    k.drum(0, -4, 0, [(0, 5.2), (5, 4.4), (5.01, 3.6), (4 + high * .33, 3.1)], WHITEWASH, 16); k.drum(0, high * .33, 0, [(0, 3.12), (high * .30, 2.7)], (.36, .07, .05), 16); k.drum(0, high * .63, 0, [(0, 2.7), (high * .25, 2.35)], WHITEWASH, 16)
    k.drum(0, high * .88, 0, [(0, 2.4), (.5, 3.5), (.8, 3.5), (.81, 1.7), (3.4, 1.7)], (.20, .21, .22), 12); k.drum(0, high * .88 + 3.4, 0, [(0, 2.2), (1.7, .2)], (.30, .07, .05), 12); k.lamp(0, high * .88 + 2.2, 0, 1.0, (1., .93, .72), True)
    gable(k, 9, 2, .15, 10, 6.5, 3.1, 2.2, WHITEWASH, SLATEROOF)
