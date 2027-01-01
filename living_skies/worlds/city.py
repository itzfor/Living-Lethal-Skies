# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Pieces for towns, used by the plans of the worlds: roofs of the game's box houses and what stands in and on the sea. Needs make_world.py's names."""
GREEN = (.085, .12, .045); RUST = (.30, .16, .085); WOOD = (.25, .17, .11); BRICK = (.36, .21, .15); PALE = (.52, .49, .43)


def frame(box):
    """turns places in the rectangle's own axes (u along the first side, v along the other) into x, z"""
    x, z, a, b, t = box; c, s = math.cos(t), math.sin(t); return (lambda u, v: (x + c * u - s * v, z + s * u + c * v)), a, b, t


def tank(k, x, y, z, r=2.3):  # the wooden water tanks of New York
    if k.level < 2:
        for a in range(4): k.pipe((x + math.cos(a * 1.571 + .8) * r * .75, y, z + math.sin(a * 1.571 + .8) * r * .75), (x + math.cos(a * 1.571 + .8) * r * .75, y + 3.2, z + math.sin(a * 1.571 + .8) * r * .75), .16, RUST, 4)
    k.drum(x, y + 3.1, z, [(0, .1), (0, r), (4.4, r * .95)], WOOD, 14); k.drum(x, y + 7.5, z, [(0, r * 1.08), (1.7, .05)], STEEL, 14)


def cooler(k, x, y, z, t, s=1.):
    k.block(x, y + .3, z, 3.4 * s, 2.1 * s, 2.4 * s, GREY, t)
    if k.level == 0:
        c, q = math.cos(t), math.sin(t)
        for d in (-.8, .8): k.drum(x + c * d * s, y + .3 + 2.1 * s, z + q * d * s, [(0, .72 * s), (.25, .72 * s), (.18, .6 * s), (.1, .02)], DARK, 10, THIN)


def mast(k, x, y, z, high, lamp=True, thick=.22):
    if k.level == 2: k.pipe((x, y, z), (x, y + high, z), thick * 1.6, STEEL)
    elif high > 16: k.lattice((x, y, z), (x, y + high * .8, z), 1.0, .11, (.42, .10, .06), 0, max(3, int(high / (3 if k.level == 0 else 7))), 3 if k.level else 4, .35); k.pipe((x, y + high * .78, z), (x, y + high, z), .1, WHITE)
    else:
        k.pipe((x, y, z), (x, y + high, z), thick, GREY)
        if k.level == 0:
            for h in (.55, .72, .9): k.pipe((x - 1.1, y + high * h, z), (x + 1.1, y + high * h, z), .06, GREY, 3)
    if lamp: k.lamp(x, y + high + .3, z, .42, (1., .10, .05), True)


def roof(k, rng, box, y, old=.6, low=None, busy=1., wall=PALE, pilasters=True):
    """box: the roof's rectangle, y its height; old: how overgrown; low: height of the ground or sea at the house"""
    at, a, b, t = frame(box); L = k.level; g = lambda u, v, h, su, sv, sy, col, **q: k.block(*(lambda p: (p[0], h, p[1]))(at(u, v)), su, sy, sv, col, t, **q)
    edge = np.array(wall) * rng.uniform(.75, 1.05); small = min(a, b)
    for s in (-1, 1):  # parapet, a little proud of the wall
        g(0, s * (b + .05), y - .9, 2 * a + 1.0, .8, 2.3, edge); g(s * (a + .05), 0, y - .9, .8, 2 * b - .7, 2.3, edge)
        if L < 2: g(0, s * (b + .22), y - 4.6, 2 * a + .9, .5, .9, edge * .85); g(s * (a + .22), 0, y - 4.6, .5, 2 * b, .9, edge * .85)
    if low is not None and pilasters:
        for su in (-1, 1):
            for sv in (-1, 1): g(su * (a - .55), sv * (b - .55), low - 3, 1.7, 1.7, y - low + 2.2, edge * .92, cell=40.)
        if L < 2:
            for h in np.arange(low + 26, y - 14, 31.):
                for s in (-1, 1): g(0, s * (b + .12), h, 2 * a + .5, .45, .8, edge * .8); g(s * (a + .12), 0, h, .45, 2 * b, .8, edge * .8)
    # the lift's house
    hu, hv, hh = small * rng.uniform(.5, .8), small * rng.uniform(.4, .6), rng.uniform(3.6, 6.5); pu, pv = rng.uniform(-.3, .3) * a, rng.uniform(-.25, .25) * b; col = np.array([CONCRETE, PALE, BRICK][rng.integers(3)]) * rng.uniform(.75, 1.)
    g(pu, pv, y - .2, hu, hv, hh + .2, col)
    if L < 2: g(pu, pv, y + hh, hu + .6, hv + .6, .35, edge * .7); g(pu + hu * .3, pv + hv / 2 + .06, y, 1.2, .16, 2.3, DARK, made=THIN)
    spots = [(su * a * rng.uniform(.5, .72), sv * b * rng.uniform(.5, .72)) for su in (-1, 1) for sv in (-1, 1)]; order = rng.permutation(4); kinds = rng.random(4); high = rng.uniform(7, 24)
    if kinds[0] < .62 * busy and small > 9: p = at(*spots[order[0]]); tank(k, p[0], y, p[1], min(2.6, small * .16))
    if kinds[1] < .8 * busy and L < 2:
        for j in range(rng.integers(2, 4)): p = at(spots[order[1]][0] + (j - 1) * 4.2, spots[order[1]][1]) if a > 14 else at(*spots[order[1]]); cooler(k, p[0], y, p[1], t)
    if kinds[2] < .45 * busy: p = at(pu, pv); mast(k, p[0], y + hh, p[1], high, high > 14)
    if L == 0:
        q = spots[order[2]]; p = at(*q); k.drum(p[0], y, p[1], [(0, .5), (1.4, .5), (1.4, .9), (1.9, .9), (2.1, .05)], STEEL, 8, THIN)
        g(q[0], q[1] * .3, y + .5, .9, b * .8, .8, GREY, made=THIN)
        for j in range(int(old * 9)):  # what grows up there
            s = rng.choice([-1, 1]); u, v = (rng.uniform(-.9, .9) * a, s * (b - 1.6)) if rng.random() < .5 else (s * (a - 1.6), rng.uniform(-.9, .9) * b); p = at(u, v); k.bush(p[0], y, p[1], rng.uniform(.9, 2.2), rng)
    # No ivy down the walls: flat strips look like black spikes in the shade (tried in mission 1).


def rubble(k, rng, r, n, y=0., colour=CONCRETE, high=1.):
    """fallen slabs, girders between them"""
    for j in range(max(3, n >> k.level)):
        a, d = rng.uniform(0, 6.283), r * math.sqrt(rng.random()) * .85; s = r * rng.uniform(.18, .42) * (1.25 - d / r); up = np.array([rng.normal(0, .35), 1., rng.normal(0, .35)]); w_ = rng.uniform(0, 6.283)
        k.slab((math.cos(a) * d, y + high * (1 - d / r) * r * .16 * rng.uniform(.4, 1.2), math.sin(a) * d), (s * 1.5, max(s * rng.uniform(.10, .5), .5), s), np.array(colour) * rng.uniform(.65, 1.1), x=(math.cos(w_), rng.normal(0, .25), math.sin(w_)), y=up)
        if k.level == 0 and j % 3 == 0: q = np.array([math.cos(a) * d, y + .1 * r, math.sin(a) * d]); k.pipe(q, q + np.array([rng.normal(0, 3), rng.uniform(2, 6), rng.normal(0, 3)]), .12, RUST, 3)


def buoy(k, colour, lamp):
    k.drum(0, -1.5, 0, [(0, .1), (0, 1.5), (2.4, 1.5), (2.6, .5)], colour, 12); k.drum(0, 1.1, 0, [(0, .9), (3.6, .35)], colour, 8, THIN); k.lamp(0, 5.2, 0, .4, lamp, True)
    if k.level == 0: k.sheet([(-.7, 3., 0), (.7, 3., 0), (.7, 4.2, 0), (-.7, 4.2, 0)], colour); k.sheet([(0, 3., -.7), (0, 3., .7), (0, 4.2, .7), (0, 4.2, -.7)], colour)


def stone_tower(k, high=84., half=20.):
    """a tower of the Brooklyn bridge: two pointed arches; the plane fits through, so what lies over them is not solid"""
    S = (.42, .36, .29); road = 38.
    for x in (-half, 0, half): k.block(x, -6, 0, 8.5 if x else 7, high + 2, 13, np.array(S) * (.95 if x else .88), taper=.93, cell=12.)
    k.block(0, high - 8, 0, 2 * half + 9, 8, 13.5, S, made=THIN); k.block(0, high, 0, 2 * half + 11, 2.2, 15.5, np.array(S) * .85, made=THIN); k.block(0, road - 4, 0, 2 * half + 6, 3., 11, np.array(S) * .8, made=THIN); k.block(0, -6, 0, 2 * half + 14, 11, 19, np.array(S) * .9)
    n = (8, 5, 3)[k.level]
    for c in (-half / 2, half / 2):
        w_ = half / 2 - 3.6; base = high - 24
        for s in (-1, 1):
            f = [(c + s * w_ * (1 - (i / n) ** 1.7), base + 16.5 * (i / n) ** .8) for i in range(n + 1)]
            for (x0, y0), (x1, y1) in zip(f[:-1], f[1:]):
                for z in (-5.8, 5.8): k.sheet([(x0, y0, z), (x1, y1, z), (c + s * w_ * 1.12, y1, z), (c + s * w_ * 1.12, y0, z)], S)
                k.sheet([(x0, y0, -5.8), (x0, y0, 5.8), (x1, y1, 5.8), (x1, y1, -5.8)], np.array(S) * .7)
    k.lamp(0, high + 3, 0, .5, (1., .1, .05), True)


def steel_tower(k, high=160., half=16.):
    C = (.27, .33, .36)
    for x in (-half, half):
        for z in (-5, 5): k.block(x, -8, z, 3.4, high + 8, 3.4, C, cell=60., taper=.8)
        k.block(x, -8, 0, 9, 12, 20, CONCRETE)
        if k.level < 2:
            m = 14 >> k.level
            for i in range(m):
                y0, y1 = 6 + (high - 8) * i / m, 6 + (high - 8) * (i + 1) / m; s = 1 if i % 2 else -1; k.pipe((x, y0, -5 * s), (x, y1, 5 * s), .45, C, 4)
    for h in (high * .28, high * .62, high - 5): k.block(0, h, 0, 2 * half, 5, 9, C, made=THIN)
    if k.level < 2:
        for lo, hi in ((.32, .60), (.65, .95)):
            for s in (-1, 1): k.pipe((-half * s, high * lo, 0), (half * s, high * hi, 0), .9, C, 4)
    for x in (-half, half): k.lamp(x, high + 1, 0, .7, (1., .1, .05), True)


def span(k, long, top, sag, road, half, broken=.0, rng=None, colour=STEEL):
    """between two towers along z: two main cables, hangers, the road where it is not fallen (broken: from the middle)"""
    n = (40, 20, 10)[k.level]; f = lambda s: top - sag * (1 - (2 * s - 1) ** 2)
    for x in (-half, half):
        for i in range(n): k.pipe((x, f(i / n), long * (i / n - .5)), (x, f((i + 1) / n), long * ((i + 1) / n - .5)), .55, colour, 4)
        if k.level < 2:
            for i in range(1, n):
                s = i / n; gone = abs(s - .5) < broken / 2; k.pipe((x, f(s), long * (s - .5)), (x, road + (rng.uniform(3, 12) if gone else 0), long * (s - .5) + (rng.uniform(-2, 2) if gone else 0)), .12, colour, 3)
    for s in (-1, 1):
        m = long * (1 - broken) / 2; z = s * (long / 2 - m / 2); k.block(0, road - 1, z, 2 * half - 1, 1.6, m, CONCRETE, made=THIN)
        for x in (-half + .6, half - .6): k.block(x, road + .4, z, .5, 3.2, m, colour, made=THIN)
        if broken > 0:  # the end hangs down
            e = s * (long / 2 - m); d = 16.; k.slab((0, road - 5, e - s * 5), (2 * half - 2, 1.4, d), CONCRETE, y=(0, .82, s * -.57) , made=THIN)
