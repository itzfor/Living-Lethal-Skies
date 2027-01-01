# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""World 11: the white city on the sea (11:00, teal, closed sky). In the original the water round it is empty. Here: a wind farm off the shore, freighters at
anchor, a gas platform, sailing boats, a buoyed channel. Nothing near the city's own buildings, its bridges and piers, or the targets (they are all in houses.npz)."""
exec(open(os.path.join(here, '..', 'worlds', 'city.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'coast.py')).read())
PAINT, SEAGREEN, RUST, SAFETY = (.60, .62, .62), (.10, .24, .22), (.30, .12, .06), (.60, .34, .03)

def turbine(k, turn0):
    """92 m to the hub, 118 m across: tower on a yellow foot in the water, three blades (faces -z)"""
    k.drum(0, -6., 0, [(0, 3.4), (14, 3.4), (14.2, 4.6), (15., 4.6)], SAFETY, 12); k.drum(0, 9., 0, [(0, 2.7), (40, 2.3), (82, 1.6)], PAINT, 14)
    k.block(0, 91., 1.6, 3.6, 3.8, 11., PAINT, cell=3.); k.turned((0, 92.8, -4.2), (0, 0, -1), [(0, 1.9), (1.8, 1.5), (3., .1)], PAINT, SOLID, 0, 10 if k.level == 0 else 6)
    for j in range(3):
        a = turn0 + j * 2.0944; d = np.array([math.cos(a), math.sin(a), 0.]); s = np.array([-d[1], d[0], 0.]); hub = np.array([0, 92.8, -5.6]); rows = [(1.5, .9), (9., 2.3), (30., 1.6), (59., .35)]
        for (r0, w0), (r1, w1) in zip(rows, rows[1:]):
            q = [hub + d * r0 - s * w0 * .35, hub + d * r0 + s * w0 * .65, hub + d * r1 + s * w1 * .65, hub + d * r1 - s * w1 * .35]
            for off, n in ((-.16, (0, 0, -1)), (.16, (0, 0, 1))):
                p = [v + np.array([0, 0, off]) for v in q]; k.tris([[p[0], p[1], p[2]], [p[0], p[2], p[3]]], np.array(n, float), PAINT, THIN, 0)
    k.lamp(0, 95.6, 3.4, .5, (1., .12, .06), True)

def substation(k):
    for x in (-13, 13):
        for z in (-9, 9): k.pipe((x, -6, z), (x * .92, 17, z * .92), 1.1, SAFETY, 8)
    for z in (-9, 9): k.pipe((-13, 2, z), (12.2, 15, z), .4, SAFETY); k.pipe((13, 2, z), (-12.2, 15, z), .4, SAFETY)
    k.block(0, 17, 0, 34, 1., 25, GREY); k.block(-3, 18, 0, 24, 9, 19, PAINT); k.block(11.5, 18, -5, 6, 5, 8, STEEL); k.block(0, 27, 0, 20, .8, 14, GREY)
    for x in (-8, 0, 8): k.block(x, 27.8, 0, 3.4, 2., 5., STEEL)
    k.drum(12, 23, 6, [(0, 5.5), (.5, 5.5)], SEAGREEN, 12); mast(k, -10, 27.8, 6, 14., True)

def platform(k):
    """a gas platform: four legs, two decks, derrick, crane, flare boom, helicopter deck"""
    for x in (-24, 24):
        for z in (-18, 18): k.drum(x, -8, z, [(0, 4.2), (32, 3.6)], SAFETY, 12)
    for z in (-18, 18): k.pipe((-24, 3, z), (24, 20, z), .8, SAFETY); k.pipe((24, 3, z), (-24, 20, z), .8, SAFETY)
    for x in (-24, 24): k.pipe((x, 3, -18), (x, 20, 18), .8, SAFETY); k.pipe((x, 3, 18), (x, 20, -18), .8, SAFETY)
    k.block(0, 24, 0, 66, 2.4, 50, STEEL); k.block(0, 35, -3, 60, 1.6, 40, GREY); rng = np.random.default_rng(77)
    for x in (-28, -10, 10, 28):
        for z in (-19, 14): k.pipe((x, 26, z), (x, 35, z), .7, STEEL)
    k.block(-20, 26.4, -8, 18, 8.4, 24, PAINT, cell=4.); k.block(-20, 36.6, -8, 16, 9., 20, PAINT, cell=4.); k.block(20, 26.4, 8, 16, 6, 16, GREY)
    for i in range(4): k.drum(4 + i * 6, 26.4, -17, [(0, .1), (.1, 2.2), (6.5, 2.2), (7.3, .2)], PAINT if i % 2 else SEAGREEN, 10)
    for i in range((14, 8, 3)[k.level]): k.block(rng.uniform(-6, 27), 36.6, rng.uniform(-19, 14), rng.uniform(2, 6), rng.uniform(1.5, 4), rng.uniform(2, 6), (GREY, STEEL, RUST, SAFETY)[int(rng.integers(4))])
    top = [(10 + a * 1.6, 82, 2 + b * 1.6) for a in (-1, 1) for b in (-1, 1)]; foot = [(10 + a * 6, 36.6, 2 + b * 6) for a in (-1, 1) for b in (-1, 1)]
    for a, b in zip(foot, top): k.pipe(a, b, .45, RED, 5)
    F = [np.array(v, float) for v in foot]; T = [np.array(v, float) for v in top]
    for n in range((8, 5, 3)[k.level]):
        f, g = n / (8, 5, 3)[k.level], (n + 1) / (8, 5, 3)[k.level]
        for i, j in ((0, 1), (1, 3), (3, 2), (2, 0)): k.pipe(F[i] + (T[i] - F[i]) * f, F[j] + (T[j] - F[j]) * g, .2, WHITE if n % 2 else RED); k.pipe(F[i] + (T[i] - F[i]) * g, F[j] + (T[j] - F[j]) * g, .2, WHITE if n % 2 else RED)
    k.pipe((-31, 36, 18), (-62, 60, 34), .8, STEEL, 6); k.pipe((-31, 31, 14), (-60, 58, 33), .35, STEEL); k.lamp(-62.5, 61.5, 34.3, 1.6, (1., .62, .22))  # the flare
    k.drum(26, 45, -20, [(-9, .8), (0, .8), (.1, 11.), (.8, 11.)], SEAGREEN, 14); k.drum(-4, 36.6, 16, [(0, 1.8), (7, 1.6)], SAFETY, 10); k.pipe((-4, 43, 16), (24, 58, 30), .7, SAFETY, 6)
    k.lamp(10, 83, 2, .7, (1., .12, .06), True)

def freighter(k, rng, hull, cargo):
    """150 m, at anchor. bow to -z"""
    out = [(0, -78), (7, -68), (11, -52), (12, -30), (12, 62), (10, 74), (0, 76)]; ring = [(x, z) for x, z in out] + [(-x, z) for x, z in reversed(out[1:-1])]; n = len(ring)
    for (y0, s0, c), (y1, s1, _) in (((-3., .93, RUST), (1.2, .96, RUST)), ((1.2, .96, hull), (10.5, 1., hull)), ((10.5, 1., hull), (12., 1.01, hull))):
        for i in range(n):
            a, b = ring[i], ring[(i + 1) % n]; lift = lambda z, y: y + (3.5 * max(0, (-z - 50) / 28) if y > 5 else 0)
            p = [np.array(v) for v in ((a[0] * s0, lift(a[1], y0), a[1] * s0), (b[0] * s0, lift(b[1], y0), b[1] * s0), (b[0] * s1, lift(b[1], y1), b[1] * s1), (a[0] * s1, lift(a[1], y1), a[1] * s1))]
            m = np.cross(p[1] - p[0], p[2] - p[0]); m = m / (np.linalg.norm(m) + 1e-9); m = -m if m @ np.array([p[0][0], 0, p[0][2] * .1]) < 0 else m; k.tris([[p[0], p[1], p[2]], [p[0], p[2], p[3]]], m, c, SOLID, 0)
    k.tris([[np.array([0, 10.6, 0.]), np.array([a[0], 10.6 + 3.5 * max(0, (-a[1] - 50) / 28), a[1]]), np.array([b[0], 10.6 + 3.5 * max(0, (-b[1] - 50) / 28), b[1]])] for a, b in zip(ring, ring[1:] + ring[:1])], (0, 1, 0), (.22, .13, .10), SOLID, 0)
    k.block(0, 10.6, 60, 20, 13, 12, WHITE, cell=4.); k.block(0, 23.6, 58, 23, 3.2, 8, WHITE); k.block(0, 24.4, 53.9, 21, 1.3, .3, DARK, made=THIN); k.block(0, 23.6, 67, 5, 8, 5, hull); mast(k, 0, 26.8, 60, 9., False)
    if cargo == 'boxes':
        for i in range(8):
            for j in range(4):
                for h in range(int(rng.integers(1, 4))): k.block(-7.8 + j * 5.2, 11. + h * 2.7, 42 - i * 12.5, 4.9, 2.6, 12., ((.33, .09, .06), (.08, .16, .28), (.38, .36, .32), (.12, .25, .16), (.45, .25, .06))[int(rng.integers(5))])
    else:
        for i in range(5): k.block(0, 11., 40 - i * 21, 16, 1.8, 16, (.26, .30, .27))
        for z in (29, -13, -55): k.pipe((0, 11, z), (0, 26, z), .7, SAFETY, 6); k.pipe((0, 24, z), (6, 20, z + 15), .35, SAFETY)
    k.lamp(0, 15.4, -76, .35, (1., .9, .7))

def yacht(k, sail):
    boat(k, WHITE, 11.); k.pipe((0, 1, -.6), (0, 16, -.6), .10, STEEL); k.pipe((0, 2.2, -.6), (0, 2.2, 4.6), .07, STEEL); k.sheet([(0.02, 2.4, -.4), (.6, 2.4, 4.5), (0.02, 15.6, -.5)], sail); k.sheet([(0, 1.8, -5.), (.5, 2., -1.), (0, 13.5, -.8)], WHITE)

def build(w):
    rng = np.random.default_rng(1111); pts = np.concatenate([w.tris_on_map(b).reshape(-1, 3)[:, [0, 2]] for b in w.bodies]) if w.bodies else np.zeros((1, 2)); tris = np.concatenate([w.tris_on_map(b) for b in w.bodies])
    mids = np.concatenate([(tris[:, i] * (1 - f) + tris[:, (i + 1) % 3] * f)[:, [0, 2]] for i in range(3) for f in np.linspace(0, 1, 9)[:-1]]); busy = np.zeros((640, 640), bool); q = np.clip(mids // 32, 0, 639).astype(int); busy[q[:, 1], q[:, 0]] = True
    from numpy import argwhere
    B = argwhere(busy) * 32. + 16; taken = []
    def free(x, z, r):
        if not (300 < x < 20180 and 300 < z < 20180) or w.height(x, z) > .5: return False
        if r > 20 and (math.hypot(x - 10240, z - 8192) < 4900 or abs(x - 10840) < 420 and 8800 < z < 15600): return False  # big things not inside the ring of bridges, nor in the way of the take-off
        return (not len(B) or np.hypot(B[:, 1] - x, B[:, 0] - z).min() > r + 45) and all(math.hypot(x - a, z - b) > r + c for a, b, c in taken)
    for i in range(3): w.kind(f'turbine{i}', lambda l, i=i: (k := Kit(l), turbine(k, .3 + i * .7))[0])
    w.kind('substation', lambda l: (k := Kit(l), substation(k))[0]); w.kind('platform', lambda l: (k := Kit(l), platform(k))[0])
    for i, (c, g) in enumerate((((.05, .09, .15), 'boxes'), ((.23, .06, .04), 'bulk'), ((.07, .14, .11), 'boxes'))): w.kind(f'freighter{i}', lambda l, i=i, c=c, g=g: (k := Kit(l), freighter(k, np.random.default_rng(40 + i), c, g))[0])
    for i, c in enumerate((WHITE, (.55, .20, .08), (.12, .24, .36))): w.kind(f'yacht{i}', lambda l, c=c: (k := Kit(l), yacht(k, c))[0])
    for n, c, g in (('buoy_red', (.55, .07, .04), (1., .15, .08)), ('buoy_green', (.05, .32, .12), (.1, 1., .3))): w.kind(n, lambda l, c=c, g=g: (k := Kit(l), buoy(k, c, g))[0])
    made = dict(turbine=0, ships=0, yachts=0)
    for cx, cz, nx, nz in ((13900, 5200, 7, 5), (4300, 13300, 6, 5)):  # wind farms: rows, a little askew
        for i in range(nx):
            for j in range(nz):
                x, z = cx + i * 430 + j * 90, cz + j * 470 - i * 60
                if free(x, z, 130): w.place(f'turbine{(i * 2 + j) % 3}', x, z, 0., .35, ring=5.); taken.append((x, z, 130)); made['turbine'] += 1
        x, z = cx - 330, cz + 900
        if free(x, z, 60): w.place('substation', x, z, 0., .35, ring=16.); taken.append((x, z, 60))
    for x, z in ((15600, 12600), (3200, 9300)):
        if free(x, z, 150): w.place('platform', x, z, 0., rng.uniform(0, 6.28), ring=32.); taken.append((x, z, 200))
    for _ in range(4000):
        if made['ships'] >= 16: break
        a = rng.uniform(0, 6.283); r = rng.uniform(5000, 8500); x, z = 9000 + math.cos(a) * r, 8200 + math.sin(a) * r
        if free(x, z, 220): w.place(f'freighter{made["ships"] % 3}', x, z, 0., .9 + rng.normal(0, .12), ring=30.); taken.append((x, z, 220)); made['ships'] += 1  # all swing into the wind
    for _ in range(6000):
        if made['yachts'] >= 46: break
        b = B[int(rng.integers(len(B)))] if len(B) else (8000, 8000); a = rng.uniform(0, 6.283); r = rng.uniform(120, 1100); x, z = b[1] + math.cos(a) * r, b[0] + math.sin(a) * r
        if free(x, z, 18): w.place(f'yacht{int(rng.integers(3))}', x, z, 0., rng.uniform(0, 6.28), rng.uniform(.9, 1.3), ring=4.); taken.append((x, z, 40)); made['yachts'] += 1
    for i in range(16):
        x, z = 11200 + i * 420, 10900 + i * 140
        for n, s in (('buoy_red', -150), ('buoy_green', 150)):
            if free(x, z + s, 8): w.place(n, x, z + s, 0., ring=1.)
    print('world 11', made, len(w.places), 'places')
