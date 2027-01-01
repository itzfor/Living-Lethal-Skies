# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Life on the air base of missions 5 and 19: fuel, repair, stores, power, water, floodlights, wall with a gate, wind socks, vehicles. exec'd after airbase2.py.
Kept off the paving and at least 75 m from where mission 19's five tanks stand (9704,8962 10444,9142 10120,9934 10444,8942 10212,9442)."""
WHITE_, ARMY, ARMY2, YELLOW_ = (.60, .58, .53), (.19, .21, .14), (.31, .28, .20), (.55, .38, .08)


def lying(k, x, y, z, long, r, colour, made='painted', seg=18):
    """a tank lying along x on two saddles, a manhole on top"""
    k.turned((x - long / 2, y + r, z), (1, 0, 0), [(-.45 * r, .05), (-.3 * r, .62 * r), (0, r), (long, r), (long + .3 * r, .62 * r), (long + .45 * r, .05)], colour, S(made), 0, max(7, seg >> k.level))
    for s in (-.3, .3): k.block(x + s * long, y - .9, z, .5, .9 + r * .35, r * 1.5, WARMGREY, made=S('smooth'))
    if k.level < 2: k.drum(x, y + 2 * r - .06, z, [(0, .4), (.35, .4), (.4, .05)], tuple(np.array(colour) * .8), 9, T('painted')); [k.turned((x + s * long * .36, y + r, z), (1, 0, 0), [(0, r * .99), (.01, r + .03), (.16, r + .03), (.17, r * .99)], tuple(np.array(colour) * .72), T('painted'), 0, max(7, seg >> k.level)) for s in (-1, 1)]


def standing(k, x, z, r, high, colour, rng, y=.2):
    """a round tank with a flat cone on it, a stair winding up"""
    seg = 28 if k.level == 0 else 16 if k.level == 1 else 10; k.turned((x, y, z), (0, 1, 0), [(0, r + .25), (.25, r + .25), (.26, r), (high * .33, r), (high * .66, r), (high, r)], vary(colour, rng, .04), S('stained'), 0, seg); k.turned((x, y + high, z), (0, 1, 0), [(0, r + .12), (.12, r + .12), (.9, .5), (.95, .04)], vary(colour, rng, .04), S('painted'), 0, seg)
    if k.level == 0:
        a0 = rng.uniform(0, 6); n = int(high / .42)
        for i in range(n): a = a0 + i * .75 / r; k.block(x + math.cos(a) * (r + .5), y + .3 + i * .42, z + math.sin(a) * (r + .5), .95, .06, .4, STEEL, turn=a, made=T('chequer'))
        for i in range(0, n - 3, 3): a, b = a0 + i * .75 / r, a0 + (i + 3) * .75 / r; k.pipe((x + math.cos(a) * (r + .95), y + 1.3 + i * .42, z + math.sin(a) * (r + .95)), (x + math.cos(b) * (r + .95), y + 1.3 + (i + 3) * .42, z + math.sin(b) * (r + .95)), .035, PALE, 3)
        for i in range(18): a, b = i * .349, (i + 1) * .349; p = lambda t, h: (x + math.cos(t) * (r - .1), y + high + h, z + math.sin(t) * (r - .1)); k.pipe(p(a, 1.05), p(b, 1.05), .03, PALE, 3); k.pipe(p(a, .1), p(a, 1.05), .03, PALE, 3)


def basin(k, x, z, w, d, high=.9):
    """a low wall round, a concrete floor in it"""
    k.block(x, 0, z, w, .2, d, (.35, .33, .30), made=S('floor')); c = (.47, .44, .39)
    for s in (-1, 1): k.block(x, 0, z + s * (d / 2 + .2), w + .8, high, .4, c, made=S('panels')); k.block(x + s * (w / 2 + .2), 0, z, .4, high - .012, d, c, made=S('panels'))


def fuel_farm(k):
    rng = np.random.default_rng(800); basin(k, -5, 0, 40, 27)
    standing(k, -16, -4.5, 6.2, 9.5, CREAM, rng); standing(k, -1.5, 5, 5.2, 8., (.54, .53, .48), rng); standing(k, 9, -5.5, 4.3, 10.5, (.50, .44, .36), rng)
    for a, b in (((-9.6, .7, -4.5), (4.6, .7, -4.5)), ((-1.5, .7, -.2), (-1.5, .7, -10)), ((-1.5, .7, -10), (19., .7, -10)), ((19., .7, -10), (19., .7, 3))): k.pipe(a, b, .16, (.42, .13, .08) if a[0] > 0 else PALE, 7)
    k.block(20.5, 0, 6, 6.5, 3.2, 5.5, (.40, .29, .23), made=S('brick')); k.block(20.5, 3.2, 6, 7.1, .25, 6.1, WARMGREY, made=S('smooth')); w_ = Wall(k, (23.75, 8.75), (23.75, 3.25)); w_.door(1.6, 1.1, 2.2, rng, GREENISH); w_.plate(3.2, 4.8, 1.2, 2.3, .03, GLASS_, PANE)
    if k.level < 2:
        for x in (16.8, 18.2): k.drum(x, .1, 4.5, [(0, .35), (1., .35), (1.15, .2), (1.5, .2)], DULLRED, 8, T('painted'))
        k.block(19, 0, -13, 9, .25, 1.4, WARMGREY, made=S('floor')); [(k.block(x, .25, -13, .9, 1.7, .7, (.50, .16, .09), made=T('painted')), k.pipe((x + .5, 1.4, -13), (x + .9, .5, -13.6), .05, BLACK_, 4)) for x in (16.5, 19., 21.5)]


def white_tanks(k):
    """long white tanks in a kerbed oval"""
    rng = np.random.default_rng(810); n = 28 if k.level == 0 else 14; ring = []
    for i in range(n): a = i * 6.2832 / n; ring.append((math.copysign(11, math.cos(a)) + math.cos(a) * 8.5, math.sin(a) * 11.5))
    for i in range(n):
        (a, b), (c, d) = ring[i], ring[(i + 1) % n]; L = math.hypot(c - a, d - b); k.block((a + c) / 2, 0, (b + d) / 2, L + .12, .55, .5, vary((.50, .47, .42), rng, .05), turn=math.atan2(d - b, c - a), made=S('floor'))
    k.block(0, 0, 0, 30, .12, 19, (.37, .35, .31), made=S('floor'))
    for i, z in enumerate((-6.6, -2.2, 2.2, 6.6)): lying(k, (-.5, .6, -.4, .3)[i], 1.2, z, 19 if i != 2 else 16, 1.55, vary(WHITE_, rng, .04))
    if k.level < 2:
        k.pipe((-12.2, .5, -8), (-12.2, .5, 8), .14, PALE, 6); [k.pipe((-12.2, .5, z), (-10, 1.6, z), .1, PALE, 5) for z in (-6.6, -2.2, 2.2, 6.6)]; [k.block(-12.2, .5, z, .35, .5, .35, DULLRED, made=T('painted')) for z in (-4.4, 0, 4.4)]
        k.block(0, 2.95 + 1.4, 0, 1.1, .08, 15, STEEL, made=T('chequer')); [k.pipe((s * .55, 5.4, -7.5), (s * .55, 5.4, 7.5), .035, YELLOW_, 4) for s in (-1, 1)]; [k.pipe((s * .55, 4.4, z), (s * .55, 5.4, z), .035, YELLOW_, 4) for s in (-1, 1) for z in np.linspace(-7.5, 7.5, 6)]


def engine(k, x, y, z):
    """a jet engine on its cradle"""
    k.turned((x - 2.2, y + 1.15, z), (1, 0, 0), [(0, .1), (.03, .48), (.5, .52), (1.3, .44), (2.6, .46), (3.4, .5), (4.3, .36), (4.2, .3), (3.6, .1)], (.36, .34, .31), T('painted'), 0, max(7, 14 >> k.level)); k.block(x, y + .1, z, 4.2, .14, 1.1, YELLOW_, made=T('painted'))
    if k.level < 2: [k.pipe((x + a, y + .2, z + s * .5), (x + a, y + 1.1, z + s * .42), .05, YELLOW_, 4) for a in (-1.4, 1.2) for s in (-1, 1)]; [k.drum(x + a, y, z + s * .5, [(0, .13), (.2, .13)], BLACK_, 6, T('smooth')) for a in (-1.8, 1.8) for s in (-1, 1)]


def repair(k):
    """an open canopy: engines, benches, a crane; at its side a cabin and boxes. Open to -z"""
    rng = np.random.default_rng(820); X, Z, H = 13., 8., 6.4; k.block(0, 0, 0, 2 * X + 2, .16, 2 * Z + 2, (.34, .32, .29), made=S('floor'))
    for s in (-1, 1): slope(k, -X - .7, X + .7, 0, H + 2.2, s * (Z + .9), H - .1, rng, (.40, .38, .33), 9, patched=.12, clear=(3, 6))
    k.block(0, H + 2.1, 0, 2 * X + 1.6, .22, .8, (.30, .28, .25), made=T('smooth'))
    for x in np.linspace(-X, X, 5):
        for s in (-1, 1): k.block(x, .16, s * Z, .3, H - .25, .3, STEEL, made=T('painted')); k.block(x, .16, s * Z, .7, .35, .7, WARMGREY, made=T('floor'))
        if k.level < 2: k.pipe((x, H - .3, -Z), (x, H - .3, Z), .09, STEEL, 4); [(k.pipe((x, H - .3, s * Z * .5), (x, H + 1., s * Z * .5), .06, STEEL, 4), k.pipe((x, H - .3, s * Z), (x, H + 2., 0), .08, STEEL, 4)) for s in (-1, 1)]
    k.grid(np.array([[(x, y, Z - .16) for y in (.16, 3, H - .3)] for x in np.linspace(-X, X, 7)]), np.array([0, 0, -1.]), (.36, .37, .33), S('profile'), 0); k.grid(np.array([[(x, y, Z - .1) for y in (.16, 3, H - .3)] for x in np.linspace(-X, X, 7)]), np.array([0, 0, 1.]), (.36, .37, .33), S('profile'), 0)
    engine(k, -7, .16, -2.5); engine(k, .5, .16, -4); engine(k, 7.5, .16, .5)
    if k.level < 2:
        for x in (-9.5, -5, 3, 8.5): k.block(x, .16, 6.6, 3.2, .95, 1., vary(GREENISH, rng, .1), made=T('painted')); k.block(x + .5, 1.12, 6.6, .8, .35, .6, DULLRED, made=T('painted'))
        for a, b in ((-1, -5.5), (1.6, -5.5)): k.pipe((a - 1.2, .16, b), (a, 4.4, b), .08, YELLOW_, 5); k.pipe((a + 1.2, .16, b), (a, 4.4, b), .08, YELLOW_, 5)
        k.pipe((-1.3, 4.4, -5.5), (1.9, 4.4, -5.5), .1, YELLOW_, 5); k.pipe((.3, 4.4, -5.5), (.3, 2., -5.5), .03, BLACK_, 3); [k.lamp(x, H - .5, -Z + .3, .13, (1., .82, .55)) for x in (-6.5, 6.5)]
    box(k, 18.6, 0, 2, 0., (.24, .29, .33), rng); box(k, 18.6, 0, -2.4, 0., (.42, .33, .20), rng); [k.drum(16.6 + (i % 4) * .65, 0, 5.6 + i // 4 * .65, [(0, .29), (.88, .29), (.9, .05)], (DULLRED, BLUEGREY, YELLOW_)[int(rng.integers(3))], 9, T('painted')) for i in range(8 if k.level < 2 else 0)]


def box(k, x, y, z, turn, colour, rng, long=6.06):
    """a container: ribbed sides, a frame, doors at one end"""
    c = vary(colour, rng, .07); e = tuple(np.array(c) * .8); u, v = np.array([math.cos(turn), 0, math.sin(turn)]), np.array([-math.sin(turn), 0, math.cos(turn)]); at = lambda a, b, h: tuple(np.array([x, y + h, z]) + u * a + v * b)
    k.block(x, y + .1, z, long - .1, 2.4, 2.34, c, turn=turn, made=S('profile'))
    if k.level == 0:
        for a in (-1, 1):
            for b in (-1, 1): k.block(*at(a * (long / 2 - .08), b * 1.14, 0), .16, 2.6, .16, e, turn=turn, made=T('painted'))
            k.block(*at(0, a * 1.14, 0), long, .14, .15, e, turn=turn, made=T('painted')); k.block(*at(0, a * 1.14, 2.46), long, .13, .15, e, turn=turn, made=T('painted'))
        for b in (-.8, -.3, .3, .8): k.pipe(at(long / 2, b, .25), at(long / 2, b, 2.4), .03, PALE, 3)


def store(k, seed, rows, more):
    """containers in rows, some two high, crates and barrels between; a kerbed place"""
    rng = np.random.default_rng(seed); cs = [ARMY, ARMY2, (.24, .29, .33), DULLRED, (.42, .33, .20), (.33, .35, .34)]; w, d = rows * 9.4, 21
    k.block(0, 0, 0, w + 4, .15, d + 3, (.36, .34, .30), made=S('floor'))
    for i in range(rows):
        x = (i - (rows - 1) / 2) * 9.4
        for j in range(6):
            z = -8.4 + j * 3.1
            if rng.random() < .2: more and [k.block(x + rng.uniform(-2.4, 2.4), .15, z + rng.uniform(-.9, .9), *(np.array([1, .8, 1.]) * rng.uniform(.8, 1.5)), vary(WOOD, rng, .12), turn=rng.uniform(-.3, .3), made=T('boards')) for _ in range((4, 2, 0)[k.level])]; continue
            t = rng.normal(0, .02); c = cs[int(rng.integers(6))]; box(k, x + rng.normal(0, .15), .15, z, t, c, rng); rng.random() < .3 and box(k, x + rng.normal(0, .1), 2.75, z, t, cs[int(rng.integers(6))], rng)
    if k.level < 2:
        for i in range(more * 7): x, z = w / 2 + .8, -8 + i * .66; k.drum(x, .15, z, [(0, .29), (.88, .29), (.9, .05)], vary((DULLRED, BLUEGREY, ARMY)[int(rng.integers(3))], rng, .1), 9, T('painted'))


def power(k):
    """three generators, a switch house, a transformer behind mesh posts"""
    rng = np.random.default_rng(840); k.block(0, 0, 0, 24, .16, 13, (.36, .34, .31), made=S('floor'))
    for i, x in enumerate((-8, -2.5, 3)):
        c = vary((GREENISH, (.42, .38, .28), GREENISH)[i], rng, .05); k.block(x, .16, 1, 3., 2.5, 7.6, c, made=S('painted')); k.block(x, 2.66, 1, 2.6, .12, 7., tuple(np.array(c) * .8), made=T('painted')); k.pipe((x + .7, 2.7, 2.5), (x + .7, 4.4, 2.5), .16, RUSTY, 7)
        if k.level < 2: k.block(x, .5, -2.83, 2.4, 1.9, .06, BLACK_, made=T('smooth')); [k.block(x, .6 + j * .3, -2.9, 2.4, .1, .1, PALE, made=T('smooth')) for j in range(6 if k.level == 0 else 0)]; [k.block(x + s * 1.52, .5, z, .05, 1.6, 1.5, tuple(np.array(c) * .85), made=T('painted')) for s in (-1, 1) for z in (0., 2.6)]
        k.pipe((x, .35, 5), (x, .35, 6), .09, BLACK_, 5)
    k.block(9, .16, 1.5, 4.4, 3.1, 7, (.58, .53, .45), made=S('plaster')); k.block(9, 3.26, 1.5, 5, .22, 7.6, WARMGREY, made=S('smooth')); w_ = Wall(k, (11.2, 5), (11.2, -2)); w_.door(2, 1.2, 2.2, rng, GREENISH); w_.door(5, 1.2, 2.2, rng, GREENISH)
    k.block(9, .16, -4.2, 2.4, 2.2, 1.7, (.30, .33, .31), made=S('ribbed')); [k.drum(9 + a, 2.36, -4.2, [(0, .14), (.2, .2), (.4, .13), (.6, .2), (.85, .06)], (.36, .20, .14), 7, T('smooth')) for a in (-.75, 0, .75)]


def water_tower(k):
    rng = np.random.default_rng(850); legs, R, H = 6, 4.6, 19.; c = (.52, .50, .45); p = lambda i, h: np.array([math.cos(i * 6.2832 / legs) * (R - h * .07), h, math.sin(i * 6.2832 / legs) * (R - h * .07)])
    for i in range(legs):
        q = p(i, 0); k.block(q[0], 0, q[2], 1.3, .6, 1.3, WARMGREY, made=S('floor')); k.tube(p(i, .5), p(i, H), .24, STEEL, S('painted'), 0, 8 if k.level == 0 else 5)
        for h0, h1 in ((.8, 6.5), (6.5, 12.5), (12.5, 18.5)): k.pipe(p(i, h1), p(i + 1, h1), .1, STEEL, 5); k.level < 2 and [k.pipe(p(i, a), p(i + 1, b), .055, STEEL, 4) for a, b in ((h0, h1), (h1, h0))]
    seg = 26 if k.level == 0 else 14 if k.level == 1 else 9
    k.turned((0, H - .2, 0), (0, 1, 0), [(-2., .5), (-1.1, 3.2), (0, 5.), (.4, 5.2), (5.6, 5.2), (5.7, 5.5), (5.8, 5.45), (7.6, .8), (7.9, .05)], c, S('stained'), 0, seg); k.pipe((0, 0, 0), (0, H - 1.5, 0), .4, c, 9); k.drum(0, 0, 0, [(0, 1.5), (2.6, 1.5), (2.9, .4)], (.45, .41, .35), 10, S('plaster'))
    k.turned((0, H + 2.6, 0), (0, 1, 0), [(0, 5.21), (.01, 5.24), (1.1, 5.24), (1.11, 5.21)], (.40, .15, .10), T('painted'), 0, seg); k.lamp(0, H + 8.1, 0, .24, (1., .12, .06), True)
    if k.level == 0:
        for i in range(24): a, b = i * .2618, (i + 1) * .2618; q = lambda t, h: (math.cos(t) * 5.95, H + h, math.sin(t) * 5.95); k.pipe(q(a, 1.15), q(b, 1.15), .035, STEEL, 3); k.pipe(q(a, .1), q(a, 1.15), .03, STEEL, 3)
        k.turned((0, H + .02, 0), (0, 1, 0), [(0, 5.1), (.01, 6.), (.1, 6.), (.11, 5.1)], STEEL, T('chequer'), 0, seg)
        for s in (-.22, .22): k.pipe((R + .35, 0, s), (R - .95, H, s), .035, STEEL, 3)
        for i in range(38): h = .4 + i * .5; k.pipe((R + .35 - h * .068, h, -.22), (R + .35 - h * .068, h, .22), .02, STEEL, 3)


def flood(k):
    """a tall lamp mast with a ring of lamps"""
    k.block(0, -.12, 0, 1.8, .72, 1.8, WARMGREY); k.turned((0, .5, 0), (0, 1, 0), [(0, .42), (12, .32), (24, .22)], (.42, .42, .40), THIN, 0, 9 if k.level == 0 else 5); k.turned((0, 24, 0), (0, 1, 0), [(0, .3), (.05, 1.3), (.3, 1.3), (.35, .3)], STEEL, THIN, 0, 10 if k.level == 0 else 6)
    for i in range(6): a = i * 1.047; x, z = math.cos(a) * 1.5, math.sin(a) * 1.5; k.block(x, 23.6, z, .7, .75, .7, DARK, turn=a, made=THIN); k.lamp(x * 1.2, 23.75, z * 1.2, .24, (1., .84, .6))


def sock(k):
    """a wind sock on its mast, five rings, a little slack"""
    k.block(0, -.12, 0, 1.2, .42, 1.2, WARMGREY); k.pipe((0, 0, 0), (0, 6.8, 0), .11, PALE, 7); n = 5; at = np.array([.2, 6.5, 0]); way = np.array([.97, -.1, .2])
    for i in range(n):
        w = way + (0, -.09 * i, 0); w = w / np.linalg.norm(w); k.turned(tuple(at), tuple(w), [(0, .52 - i * .065), (.82, .52 - (i + 1) * .065)], (.62, .20, .04) if i % 2 == 0 else (.62, .60, .56), THIN, 0, 12 if k.level == 0 else 7); k.turned(tuple(at + w * .82), tuple(-w), [(0, .515 - (i + 1) * .065), (.82, .515 - i * .065)], (.30, .12, .04) if i % 2 == 0 else (.33, .32, .30), THIN, 0, 12 if k.level == 0 else 7); at = at + w * .82
    k.lamp(0, 7., 0, .16, (1., .12, .06))


def lorry(k, kind):
    """nose toward -z; 0 with a hood of canvas, 1 open with a load, 2 a small car"""
    c = (ARMY, ARMY2, (.27, .27, .20))[kind]; wheels = lambda zs, r, w: [k.turned((s * w - .16, r, z), (1, 0, 0), [(0, .1), (.02, r), (.3, r), (.32, .1)], (.055, .055, .055), THIN, 0, 12 if k.level == 0 else 7) for z in zs for s in (-1, 1)]
    if kind == 2:
        k.block(0, .45, 0, 1.75, .6, 4.1, c); k.block(0, 1.05, .45, 1.65, .75, 2.5, c, taper=.86); k.block(0, 1.15, -.82, 1.4, .5, .1, JETGLASS, made=THIN); wheels((-1.3, 1.3), .38, .82); return
    k.block(0, .8, -.2, 1., .3, 7.2, DARK, made=THIN); k.block(0, .95, -2.6, 2.3, 1.45, 1.9, c); k.block(0, 1.75, -2.45, 2.2, .75, 1.5, c, taper=.88) if k.level == 9 else None; k.block(0, 1.65, -3.57, 2., .6, .06, JETGLASS, made=THIN); k.block(0, .65, -3.6, 2.3, .35, .25, DARK, made=THIN)
    [k.block(s * 1.16, 1.6, -2.8, .05, .6, .8, JETGLASS, made=THIN) for s in (-1, 1)]; [k.block(s * .85, 1.1, -3.58, .28, .28, .06, (.6, .58, .5), made=THIN) for s in (-1, 1)]; k.block(0, 1.1, 1.1, 2.4, .5, 5., tuple(np.array(c) * .85)); wheels((-2.7, 1.1, 2.5), .52, 1.)
    if kind == 0:
        n = 7; arch = [(1.2 * math.cos(math.pi * i / (n - 1)), 2. + 1.05 * math.sin(math.pi * i / (n - 1)) ** .7) for i in range(n)]; arch = [(1.2, 1.6)] + arch + [(-1.2, 1.6)]
        for i in range(len(arch) - 1): (a, b), (c_, d) = arch[i], arch[i + 1]; m = np.array([a + c_, b + d - 3.6, 0]); k.grid(np.array([[(a, b, z), (c_, d, z)] for z in (-1.35, 1.1, 3.55)]), m / np.linalg.norm(m), (.25, .25, .17), SOLID, 0)
        for z, s in ((-1.35, -1.), (3.55, 1.)): k.grid(np.array([[(x, 1.6, z), (x, y, z)] for x, y in arch[1:-1]]), np.array([0, 0, s]), (.20, .20, .14), SOLID, 0)
    else: k.block(.1, 1.6, .2, 1.7, 1.1, 1.8, WOOD); k.block(-.2, 1.6, 2.4, 1.5, .8, 1.5, (.24, .29, .33), turn=.1)


def wall_run(k, seed, long):
    """a length of the wall round the base along x: concrete panels between posts, wire on arms; a few panels are newer, one leans"""
    rng = np.random.default_rng(seed); n = round(long / 3.2); w = long / n; k.block(0, 0, 0, long, .35, .55, (.38, .35, .31), made=S('floor'))
    for i in range(n):
        x = -long / 2 + (i + .5) * w; c = vary((.50, .47, .41) if rng.random() < .8 else (.40, .38, .35), rng, .05); k.block(x, .35, 0, w - .2, 2.3, .16, c, made=S('panels'))
        if k.level < 2: k.block(x - w / 2, .3, 0, .3, 2.6, .34, (.42, .39, .35), made=S('smooth'))
        if k.level == 0: k.block(x, .75, .1, w - .8, .1, .06, tuple(np.array(c) * .85), made=T('smooth')); k.block(x, 2.2, .1, w - .8, .1, .06, tuple(np.array(c) * .85), made=T('smooth')); k.block(x, .75, -.1, w - .8, .1, .06, tuple(np.array(c) * .85), made=T('smooth')); k.block(x, 2.2, -.1, w - .8, .1, .06, tuple(np.array(c) * .85), made=T('smooth'))


def gate(k):
    """a gate in the wall, which runs along z here: hut, two barriers, blocks to drive round, a shelter on posts. +x is outside"""
    rng = np.random.default_rng(870); k.block(0, 0, 0, 22, .14, 16, (.35, .33, .30), made=S('floor')); k.block(0, .14, 0, 3., 2.9, 4.6, CREAM, made=S('plaster')); k.block(0, 3.04, 0, 3.8, .22, 5.4, WARMGREY, made=S('smooth'))
    for a, b in (((1.5, 2.3), (1.5, -2.3)), ((-1.5, -2.3), (-1.5, 2.3)), ((-1.5, 2.3), (1.5, 2.3))): w_ = Wall(k, a, b); w_.plate(.5, w_.wide - .5, 1.3, 2.4, .03, GLASS_, PANE); w_.put(0, w_.wide, .14, 1., 0, .05, GREENISH, T('smooth'))
    Wall(k, (1.5, -2.3), (-1.5, -2.3)).door(1.5, 1., 2.2, rng, GREENISH)
    for s in (-1, 1):
        k.block(-1.5 + 3 * (s > 0), .14, s * 3., .4, 1.1, .4, YELLOW_, made=T('painted')); [k.pipe((-1.5 + 3 * (s > 0), 1.1, s * (3. + j * .62)), (-1.5 + 3 * (s > 0), 1.1, s * (3.62 + j * .62)), .06, (.55, .09, .06) if j % 2 else (.62, .60, .56), 5) for j in range(7)]; k.block(0, 0, s * 7.8, .7, 3.1, .7, WARMGREY, made=S('smooth'))
        for j in range(3): k.block(6. + j * 2.2, .14, s * (4. + (j % 2) * 1.6), .9, .9, 1.9, vary((.48, .45, .40), rng, .06), taper=.7, made=S('floor'))
    k.lamp(1.2, 3.4, 2.2, .16, (1., .82, .55))


def airbase3(w):
    global SOLID
    w.places = [p for p in w.places if not (math.hypot(p[1] - 10085, p[3] - 8802) < 60 and p[0] == w.names.get('crag1'))]  # a rock of the wild between two runways
    # Only as deep in the ground as it needs: grass and land are drawn a little farther away than they are (floorSink), so what is buried would show.
    deep = lambda y: .02 if y < 17.7 else .2 if y < 18.1 else .8
    def put(name, f, x, z, turn=0.): y = ground(x, z, 4.); w.kind('own_' + name, lambda l: (k := Kit(l), f(k), rooted(k, deep(y)))[0], turn=turn); w.place('own_' + name, x, z, y, turn)
    put('fuelfarm', fuel_farm, 10428, 8052); put('whitetanks', white_tanks, 10946, 9330, 1.5708); put('repair', repair, 10402, 7944, 1.5708); put('store1', lambda k: store(k, 830, 4, 1), 10440, 7815); put('store2', lambda k: store(k, 831, 3, 2), 10942, 9150, 1.5708); put('power', power, 10545, 8478, 1.5708); put('water', water_tower, 10352, 8232)
    corners = [(10366, 7692), (10620, 7692), (10620, 8400), (11008, 8750), (11008, 9222), (11008, 9238), (11008, 9790), (10700, 9962)]
    for i, (a, b) in enumerate(zip(corners, corners[1:])):
        if i == 4: put('gate', gate, 11008, 9230); continue
        L = math.dist(a, b); n = round(L / 48); t = -math.atan2(b[1] - a[1], b[0] - a[0])
        for v in range(2): w.kind(f'own_bare_wall{i}{v}', lambda l, v=v: (k := Kit(l), wall_run(k, 860 + i * 2 + v, L / n), rooted(k, .02))[0], turn=t)
        for j in range(n): f = (j + .5) / n; x, z = a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f; w.place(f'own_bare_wall{i}{(j * 7 // 3) % 2}', x, z, 17.65, t)
    keep, SOLID = SOLID, THIN
    try: w.kind('flood', lambda l: (k := Kit(l), flood(k))[0]); w.kind('sock', lambda l: (k := Kit(l), sock(k))[0]); [w.kind(f'lorry{j}', lambda l, j=j: (k := Kit(l), lorry(k, j))[0]) for j in range(3)]
    finally: SOLID = keep
    put2 = lambda n, x, z, turn=0.: w.place(n, x, z, ground(x, z, 2.), turn, 1., 1., (1., 1., 1.), ring=2.)
    for x, z in ((10521, 9225), (10521, 9390), (10521, 9560), (10192, 7770), (10192, 7885), (10380, 8010), (10395, 7770), (10560, 8440), (10900, 9235), (10900, 9420)): put2('flood', x, z)
    for x, z in ((9942, 7940), (9942, 9560), (10090, 8420)): put2('sock', x, z, .4)
    for n, x, z, t in (('lorry0', 10186, 8036, 1.55), ('lorry0', 10196.5, 8036.5, 1.6), ('lorry1', 10238, 8034, -1.5), ('lorry2', 10262, 8046, .3), ('lorry1', 10226, 8084, 1.7), ('lorry0', 10186, 8085, -1.57), ('lorry2', 10296, 8056, 1.5), ('lorry1', 10309, 8096, 0.), ('fuel', 10466, 8036, 0.), ('fuel', 10471, 8042, .05), ('lorry2', 10447, 8410, 1.7), ('lorry2', 10443, 8416, 1.72),
                       ('lorry2', 10433, 8470, .1), ('lorry0', 10428, 8478, .12), ('lorry2', 10534, 8420, 1.6), ('lorry0', 10470, 7815, 0.), ('lorry1', 10471, 7829, .1), ('tow', 10380, 7925, 1.2), ('fuel', 10923, 9312, 0.), ('fuel', 10923, 9326, .06), ('lorry0', 10921, 9140, 3.1), ('lorry1', 10920, 9158, 0.), ('lorry0', 11026, 9227, 1.57), ('lorry2', 10990, 9216, -1.5), ('lorry0', 10988, 9246, .1)): put2(n, x, z, t)
    print('airbase3', len(w.kinds), 'kinds')
