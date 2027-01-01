# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 3: Easter Island (the game has moai standing on the middle island) and its small neighbours. Crags and stones on the shores,
palms and scrub; lighthouses, fishing hamlets and a mast on the neighbours only. Object 96 is the base AND all moai: nothing in its
rectangle, nor near a moai. Ships 48-50 and 52-54 sail: no rocks in open water, only by the shores."""
exec(open(os.path.join(here, '..', 'worlds', 'city.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'coast.py')).read())
from collections import deque
SHIPS = [(10246, 12746), (10186, 12246), (9446, 12246), (12003, 9430), (11070, 9348), (12753, 8820)]


def water_map(m):
    d = np.fromfile(os.path.join(here, '..', '..', 'textures', 'remaster', 'looks', f'water{m:02}.bin'), np.uint8).reshape(-1, 3).astype(int); return np.repeat(d[:, 0], d[:, 1] + 256 * d[:, 2]).reshape(1280, 1280) > 127


def steps_from(mask, far):
    """for each point (16 m apart) how many steps to the nearest in mask, up to far"""
    out = np.full(mask.shape, far + 1); cur = mask.copy(); out[cur] = 0
    for k in range(1, far + 1): n = cur.copy(); n[1:] |= cur[:-1]; n[:-1] |= cur[1:]; n[:, 1:] |= cur[:, :-1]; n[:, :-1] |= cur[:, 1:]; out[n & ~cur] = k; cur = n
    return out


def build(w):
    rng = np.random.default_rng(303); wet = water_map(3); inland, off = steps_from(wet, 40), steps_from(~wet, 12)
    base = [b for b in w.bodies if b['object'] == 96]; w.feet = [(x, z, r + (30 if b['object'] == 96 else 0)) for (x, z, r), b in zip(w.feet, w.bodies) if r < 120]; middle = lambda x, z: math.hypot(x - 9950, z - 9950) < 1500
    def by_base(x, z): return abs((x - 10133) * .815 + (z - 10240) * .58) < 215 and abs((z - 10240) * .815 - (x - 10133) * .58) < 315
    ships = lambda x, z, r: all(math.hypot(x - a, z - b) > r for a, b in SHIPS); at = lambda v: ((v[1] + .5) * 16, (v[0] + .5) * 16); g = lambda a=.85, b=1.12: (q := rng.uniform(a, b), q, q)
    ok = lambda x, z, r, gap=1.: not by_base(x, z) and ships(x, z, 420) and w.free(x, z, r, gap)
    for j in range(7): w.kind(f'crag{j}', lambda l, j=j: (k := Kit(l), crag(k, np.random.default_rng(900 + j), 1., (.9, 1.5, .7, 1.2, 2.0, .6, 1.0)[j], .5 if j % 2 else .25))[0])
    for j in range(4): w.kind(f'palm{j}', lambda l, j=j: (k := Kit(l), palm(k, np.random.default_rng(930 + j), 9.))[0])
    for j in range(3):
        def scrub(l, j=j):
            k, r = Kit(l), np.random.default_rng(940 + j)
            for i in range((9, 6, 3)[l]): a, d = r.uniform(0, 6.283), r.uniform(0, 7); k.bush(math.cos(a) * d, -.3, math.sin(a) * d, r.uniform(1., 2.4) * (1, 1.15, 1.5)[l], r, (.17, .205, .10))
            return k
        w.kind(f'scrub{j}', scrub)
    w.kind('light', lambda l: (k := Kit(l), lighthouse(k))[0]); w.kind('mast', lambda l: (k := Kit(l), k.block(0, -2, 0, 5, 5, 5, CONCRETE), mast(k, 0, 0, 0, 48., True))[0])
    for j in range(4): w.kind(f'house{j}', lambda l, j=j: (k := Kit(l), gable(k, 0, 0, 0, (11, 9, 13, 8)[j], (6.5, 6, 7, 5.5)[j], (3.2, 3., 3.4, 2.8)[j], (2.8, 2.6, 3.1, 2.4)[j], (WHITEWASH, (.36, .37, .36), WHITEWASH, (.30, .17, .13))[j], (SLATEROOF, REDROOF, REDROOF, SLATEROOF)[j]))[0])
    w.kind('pier', lambda l: (k := Kit(l), pier(k, np.random.default_rng(1), 45.))[0])
    for j, c in enumerate(((.10, .20, .30), (.36, .09, .06), (.42, .41, .38))): w.kind(f'boat{j}', lambda l, c=c: (k := Kit(l), boat(k, c))[0])
    shore = np.argwhere(inland == 1); land = np.argwhere((inland > 2) & (inland < 41)); print('shore', len(shore), 'land', len(land))
    area = np.array([(~wet)[max(v[0] - 25, 0):v[0] + 26, max(v[1] - 25, 0):v[1] + 26].sum() for v in shore])
    # Lighthouses: on the ends of two islands far apart; one mast on the highest ground outside the base.
    lights = []
    for v, n in sorted(zip(map(tuple, shore), area), key=lambda q: q[1]):
        x, z = at(v)
        if n > 60 and not middle(x, z) and w.height(x, z) > 2 and ok(x, z, 20) and all(math.hypot(x - a, z - b) > 5000 for a, b in lights) and len(lights) < 3: lights.append((x, z)); w.place('light', x, z, w.height(x, z), rng.uniform(0, 6.28), ring=24.)
    top = [at(v) for v in sorted(map(tuple, land), key=lambda v: -w.height(*at(v)))]; x, z = next(p for p in top if ok(*p, 12) and not middle(*p)); w.place('mast', x, z, ring=12.)
    # Hamlets: gentle ground by the water, away from each other; houses look to the sea, a pier with boats.
    towns = []; order = rng.permutation(len(shore))
    for i in order:
        x, z = at(shore[i])
        if len(towns) > 3 or area[i] < 500 or not ok(x, z, 60) or any(math.hypot(x - a, z - b) < 2200 for a, b in towns) or middle(x, z): continue
        a = 6.283 * np.arange(32) / 32; wetness = [np.mean([wet[int((z + math.cos(t) * d) / 16), int((x + math.sin(t) * d) / 16)] for d in (20, 40, 60, 80, 110)]) for t in a]; t = a[int(np.argmax(np.convolve(np.r_[wetness[-2:], wetness, wetness[:2]], np.ones(5), 'valid')))]
        if max(wetness) < 1. or w.height(x - math.sin(t) * 60, z - math.cos(t) * 60) > 22: continue
        towns.append((x, z)); sx, sz = math.sin(t), math.cos(t); w.place('pier', x - sx * 6, z - sz * 6, 0., t, ring=5.); w.feet.append((x + sx * 25, z + sz * 25, 16))
        for j in range(4): e = (-1) ** j * rng.uniform(4.5, 8); d = 10 + j * 9; w.place(f'boat{rng.integers(3)}', x + sx * d + sz * e, z + sz * d - sx * e, 0., t + rng.normal(0, .25), ring=None)
        made = 0
        for _ in range(400):
            u, v = rng.normal(0, 55), -rng.uniform(16, 95); hx, hz = x + sz * u + sx * v, z - sx * u + sz * v
            if made < 13 and inland[int(hz / 16), int(hx / 16)] > 1 and w.height(hx, hz) > 1.5 and ok(hx, hz, 11): y = min(w.height(hx + p, hz + q) for p, q in ((6, 0), (-6, 0), (0, 6), (0, -6))); w.place(f'house{rng.integers(4)}', hx, hz, max(y, 1.2) + .3, t + rng.normal(0, .35) + (1.571 if rng.random() < .3 else 0), tint=g(.85, 1.08), ring=9.); made += 1
        print('hamlet', round(x), round(z), 'houses', made)
    # Crags and stones along the shores, some a little way out in the shallows.
    big = small = 0
    for i in rng.permutation(len(shore)):
        x, z = at(shore[i]); x += rng.uniform(-10, 10); z += rng.uniform(-10, 10)
        if rng.random() < .17 and big < 260:
            r = rng.uniform(5, 15) * (1.3 if area[i] > 700 else .85)
            if ok(x, z, r): w.place(f'crag{rng.integers(7)}', x, z, max(w.height(x, z), 0) - r * .12, rng.uniform(0, 6.283), r, rng.uniform(.7, 1.15), g(), ring=r * 1.05); big += 1
        for _ in range(2):
            if rng.random() < .45 and small < 1100:
                p, q = x + rng.normal(0, 14), z + rng.normal(0, 14); r = rng.uniform(1., 3.6)
                if ok(p, q, r): w.place(f'crag{rng.integers(7)}', p, q, max(w.height(p, q), 0) - r * .2, rng.uniform(0, 6.283), r, rng.uniform(.6, 1.), g(), ring=r); small += 1
    # Pines in groups in the hollows, scrub all over.
    trees = bushes = 0
    for _ in range(260):
        cx, cz = at(land[rng.integers(len(land))])
        for _ in range(rng.integers(3, 12)):
            x, z = cx + rng.normal(0, 26), cz + rng.normal(0, 26)
            if trees < 700 and w.height(x, z) < 60 and inland[int(z / 16), int(x / 16)] > 2 and ok(x, z, 2.5): w.place(f'palm{rng.integers(4)}', x, z, None, -.4 + rng.normal(0, .3), rng.uniform(.6, 1.25), rng.uniform(.85, 1.1), g(.8, 1.2), ring=2.); trees += 1
    for _ in range(2600):
        x, z = at(land[rng.integers(len(land))]); x += rng.uniform(-8, 8); z += rng.uniform(-8, 8)
        if bushes < 900 and ok(x, z, 4): w.place(f'scrub{rng.integers(3)}', x, z, None, rng.uniform(0, 6.283), rng.uniform(.6, 1.3), 1., g(.8, 1.25)); bushes += 1
    print('crags', big, 'stones', small, 'palms', trees, 'scrub', bushes, 'lights', lights, 'mast', (round(x), round(z)))
