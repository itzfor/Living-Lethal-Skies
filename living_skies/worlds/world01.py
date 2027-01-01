# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 1 (and what mission 11 can use): Manhattan, drowned. The game's box houses get roofs and ledges; between them the roofs of
lower houses just clear the water; two bridges; rubble; buoys on the way from the carrier. Ships 56 and 57 are targets: nothing near them."""
exec(open(os.path.join(here, '..', 'worlds', 'city.py')).read())
SHIPS = [(9731, 14162, 420), (11348, 10227, 420), (1240, 14240, 700), (9763, 10351, 170), (10464, 13140, 170), (9476, 15239, 230), (9284, 15276, 230)]


def build(w):
    rng = np.random.default_rng(101)
    for b in w.bodies:
        if b['model'] in (371, 373, 375, 377, 383, 385, 387, 389, 391): w.shadows.append(b)
    # Roofs: each house of the four blocks in two versions, given out by turns.
    turn = {}
    for who in (385, 387, 389, 391):
        for body in sorted({b['body'] for b in w.bodies if b['model'] == who}):
            b = next(q for q in w.bodies if q['model'] == who and q['body'] == body); mid = b['foot_box'][:2]; box = [b['box'][0] - mid[0], b['box'][1] - mid[1], *b['box'][2:]]; t = w.shape[f'{who}_{body}'] - np.array([mid[0], 0, mid[1]])
            for v in range(2):
                seed = who * 1000 + body * 10 + v
                def shape(level, seed=seed, box=box, top=b['top']): k = Kit(level); roof(k, np.random.default_rng(seed), box, top, old=.75, low=0.); return k
                w.kind(f'roof{who}_{body}_{v}', shape, t)
            for q in w.bodies:
                if q['model'] == who and q['body'] == body: n = turn[(who, body)] = turn.get((who, body), 0) + 1; x, z = w.on_map(q, mid); g = rng.uniform(.82, 1.08); w.place(f'roof{who}_{body}_{n % 2}', x, z, q['foot'], q['yaw'], tint=(g, g * rng.uniform(.94, 1.), g * rng.uniform(.86, 1.)))
    # Lamps on the highest towers.
    def lone(level): k = Kit(level); mast(k, 0, 0, 0, 26., True); return k
    w.kind('mast', lone)
    for who in (375, 377, 383):
        tops = sorted((b for b in w.bodies if b['model'] == who), key=lambda b: -b['top']); done = []
        for b in tops:
            x, z = w.on_map(b, b['box'][:2])
            if b['top'] > 190 and not any(b['lean']) and all(math.hypot(x - p, z - q) > 70 for p, q in done) and len(done) < 4: done.append((x, z)); w.place('mast', x, z, b['foot'] + b['top'] - .5)
    # Low houses: their roofs just over the water.
    for j in range(8):
        def low(level, j=j):
            k, r = Kit(level), np.random.default_rng(700 + j); a, b = r.uniform(11, 19), r.uniform(9, 14); y = r.uniform(2.2, 9.); box = (0, 0, a, b, 0.); k.block(0, -6, 0, 2 * a, y + 6, 2 * b, np.array([BRICK, PALE, CONCRETE][j % 3]) * .8)
            if j % 4 == 3:  # fallen in: only walls
                k = Kit(level)
                for s in (-1, 1): k.block(0, -6, s * b, 2 * a, y + 6 + r.uniform(-1, 3), .9, np.array(BRICK) * .8); k.block(s * a, -6, 0, .9, y + 6 + r.uniform(-2, 2), 2 * b, np.array(BRICK) * .75)
                rubble(k, r, min(a, b) * .9, 10, .3)
            else: roof(k, r, box, y, old=.9, low=0., busy=1.2, pilasters=False)
            return k
        w.kind(f'low{j}', low)
    for j in range(4):
        def reef(level, j=j): k = Kit(level); rubble(k, np.random.default_rng(800 + j), 17. + 4 * j, 22 + 5 * j, -.6, [CONCRETE, BRICK, PALE, CONCRETE][j], .9); return k
        w.kind(f'reef{j}', reef)
    ok = lambda x, z, r: all(math.hypot(x - a, z - b) > q + r for a, b, q in SHIPS) and w.free(x, z, r, 1.02)
    town = [f for f, b in zip(list(w.feet), w.bodies) if b['model'] in (385, 387, 389, 391)]; made = 0
    for _ in range(9000):
        f = town[rng.integers(len(town))]; a, d = rng.uniform(0, 6.283), rng.uniform(45, 330); x, z = f[0] + math.cos(a) * d, f[1] + math.sin(a) * d
        if made < 430 and ok(x, z, 24): w.place(f'low{rng.integers(8)}', x, z, 0., rng.choice([0, 1.571, 3.142, 4.712]) + rng.normal(0, .03), tint=(g := rng.uniform(.8, 1.05), g * .97, g * .93), ring=22.); made += 1
        elif made < 430 and rng.random() < .25 and ok(x, z, 20): w.place(f'reef{rng.integers(4)}', x, z, 0., rng.uniform(0, 6.283), rng.uniform(.6, 1.), ring=14.)
    print('low houses', made)
    # The bridges: one of stone over the east river, broken in the middle; one of steel over the wide water to the west.
    w.kind('stone_tower', lambda l: (k := Kit(l), stone_tower(k))[0]); w.kind('steel_tower', lambda l: (k := Kit(l), steel_tower(k))[0])
    w.kind('stone_span', lambda l: (k := Kit(l), span(k, 460, 83, 38, 36, 14, .34, np.random.default_rng(5)))[0]); w.kind('steel_span', lambda l: (k := Kit(l), span(k, 900, 158, 95, 50, 15, .22, np.random.default_rng(6), (.27, .33, .36)))[0])
    def bridge(kind, x0, z0, yaw, long, n=2):
        dx, dz = math.sin(yaw), math.cos(yaw)
        for i in range(n): w.place(kind + '_tower', x0 + dx * long * i, z0 + dz * long * i, 0., yaw, ring=30.)
        for i in range(n - 1): w.place(kind + '_span', x0 + dx * long * (i + .5), z0 + dz * long * (i + .5), 0., yaw)
    bridge('stone', 11960, 14330, 1.25, 460); bridge('steel', 8760, 10480, -1.45, 900)
    for name, col, lamp in (('buoy_red', (.55, .07, .04), (1., .15, .08)), ('buoy_green', (.05, .32, .12), (.1, 1., .3))):
        w.kind(name, lambda l, c=col, q=lamp: (k := Kit(l), buoy(k, c, q))[0])
    for i in range(14): x = 2300 + i * 480; w.place('buoy_red', x, 14240 - 170, 0., ring=1.); w.place('buoy_green', x, 14240 + 170, 0., ring=1.)
