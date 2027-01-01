# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The buildings of the air base of missions 5 and 19, in place of the game's (models/base_mesh.py measured those). exec'd after buildings.py and airfield.py. Same places, same sizes: the game's own crash walls stay."""
APRON = np.load(os.path.join(here, '..', 'worlds', 'apron05.npy'))  # which sheet of the ground is on top, every 2 m from (9800, 7600): models/floor_heights.py measured how high they lie


SHEET_AT = np.load(os.path.join(here, '..', 'worlds', 'sheet05.npy'))  # where the grass lies, 2 m cells from (9800, 7600); beyond it the land is bare
def ground(x, z, r=0.):
    """the base's ground: grass 18.00, taxiways and apron 18.25, runways 18.50 (the land under them: 17.65); r: the lowest within so many metres"""
    cell = lambda q, a, b: q[int((b - 7600) / 2), int((a - 9800) / 2)] if 0 <= (b - 7600) / 2 < q.shape[0] and 0 <= (a - 9800) / 2 < q.shape[1] else 0; at = lambda a, b: (18. if cell(SHEET_AT, a, b) else 17.65, 18.25, 18.5)[cell(APRON, a, b)]; return min(at(x + p * r, z + q * r) for p in (-1, 0, 1) for q in (-1, 0, 1))


def rooted(k, deep=.8):
    """what stands on the ground goes on down into it: through the holes in the grass one sees the land, 17.65"""
    keep = k.all
    def all_(): p, *rest = keep(); p = np.array(p); h = p[..., 1]; p[..., 1] = np.where(h < .03, h - deep, h); return (p, *rest)
    k.all = all_; return k


def arch(n, wide, high): t = np.linspace(0, math.pi, n + 1); return np.stack([-np.cos(t) * wide, np.sin(t) ** .8 * high], 1)  # z, y


def shelter(k, v):
    """a hardened hangar: ribbed concrete vault, open to -x; v: doors 0 open .. 1 shut, number, seed, annex -1 / 1 (side), patched"""
    rng = np.random.default_rng(v['seed']); L, near_ = k.level, k.level == 0; n = (30, 16, 10)[L]; W, H, F, B = 27., 20.6, -28.5, 28.5; out, inn = arch(n, W, H), arch(n, W - 1.5, H - 1.4); base = vary(v['colour'], rng, .05)
    def shell(prof, x0, x1, colour, made, inside=False):
        d = np.gradient(prof, axis=0); nn = np.stack([np.zeros(len(prof)), d[:, 0], -d[:, 1]], 1); nn[:, 1:] /= np.linalg.norm(nn[:, 1:], axis=1)[:, None]; nn = nn[:, [0, 1, 2]] * (-1 if inside else 1)
        e = (x1 - x0) / 2; xs = [x0, x0 + min(e, .6), x0 + min(e, 1.7), x1 - min(e, 1.7), x1 - min(e, .6), x1] if e > 2 and L < 2 else [x0, x1]; k.grid(np.stack([np.stack([np.full(len(prof), x), prof[:, 1], prof[:, 0]], 1) for x in xs]), np.repeat(nn[None], len(xs), 0), colour, made, 0)
    def ring(p0, p1, x, side, colour, made): k.grid(np.stack([np.stack([np.full(n + 1, x), p[:, 1], p[:, 0]], 1) for p in (p0, p1)]), np.array([side, 0, 0.]), colour, made, 0)
    bays = 10; w = (B - F) / bays
    for i in range(bays):  # the vault, poured in lengths, some patched with sheet iron
        patched = L < 2 and v['patched'] and rng.random() < .3; shell(out, F + i * w, F + (i + 1) * w, vary(base, rng, .07), S('boards'))
        if patched:
            a = int(rng.integers(n // 5, n * 3 // 5)); q = out[a:a + max(2, n // 6)] * 1.008; shell(q, F + i * w + .5, F + (i + 1) * w - .5, vary((.33, .27, .22), rng, .15), T('wornribbed'))
    for i in range(bays + 1):  # ribs
        x, r = F + i * w, .45 if 0 < i < bays else .8
        if L < 2 or i in (0, bays): q = out * (1.018 if 0 < i < bays else 1.035); shell(q, x - r, x + r, vary(base, rng, .04) if 0 < i < bays else tuple(np.array(base) * .92), S('smooth')); (i and ring(out, q, x - r, -1, base, S('smooth'))); ring(out, q, x + r, 1, base, S('smooth'))
    shell(inn, F, B - 1.5, (.34, .33, .30), S('ribbed'), True); ring(inn, out * 1.035, F - .8, -1, tuple(np.array(base) * .95), S('smooth')); shell(inn, F - .8, F, base, S('smooth'), True)
    for x, side in ((B - 1.5, -1), (B + .3, 1)):  # the back
        q = inn if side < 0 else out; k.grid(np.array([[(x, h * t, z) for z, h in q] for t in ((0, .06, .3, .55, .8, 1) if L < 2 else (0, 1))]), np.array([side, 0, 0.]), base if side > 0 else (.30, .29, .27), S('panels') if side > 0 else S('ribbed'), 0)
    k.block(-.15, .02, 0, 57.1, .1, 2 * W - 1., vary((.30, .28, .25), rng), made=S('floor'))
    for s in (-1, 1):  # earth and concrete heaped against its feet
        lo, hi = [(F, 0, s * 38.5), (B, 0, s * 38.5), (B, 0, s * 24.), (F, 0, s * 24.)], [(F + 1.5, 8.8, s * 27.), (B - 1.5, 8.8, s * 27.), (B - 1.5, 8.8, s * 24.), (F + 1.5, 8.8, s * 24.)]; c = vary(SANDY, rng, .1); lo, hi = np.array(lo), np.array(hi)
        for e in ((0, 3), (2, 1)) if s > 0 else ((3, 0), (1, 2)): k.quad(lo[e[0]], lo[e[1]], hi[e[1]], hi[e[0]], c, S('panels'), 0, 7.)
        k.grid(np.array([[(lo[0] * (1 - u) + lo[1] * u) * (1 - t) + (hi[0] * (1 - u) + hi[1] * u) * t for u in np.linspace(0, 1, (13, 5, 2)[L])] for t in ((0, .045, .35, .68, .93, 1) if L < 2 else (0, 1))]), np.array([0, .795, s * .607]), c, S('panels'), 0)  # rows of its own by the kerb and the ledge, where it is dark
        k.block(0, 8.7, s * 26.2, 54., .5, 1.8, tuple(np.array(base) * .9), made=S('smooth'))
        for x in (np.arange(12) - 5.5) * 4.62 if near_ else (): k.slab((x, 4.4, s * 32.9), (.35, .3, 14.2), tuple(np.array(base) * .85), y=(0, .795, s * .607), made=T('smooth'))
    for a, b, gap in (((F, 38.5), (B, 38.5), ()), ((B, -38.5), (F, -38.5), ()), ((B + .3, 38.5), (B + .3, -38.5), [(38.5, 7.5)]), ((F, -38.5), (F, -28.8), ()), ((F, 28.8), (F, 38.5), ())): footing(k, a, b, gap, .7)
    # gates: leaves on rails, their tops cut to the vault
    top = lambda z: float(np.interp(z, inn[:, 0], inn[:, 1])) - .25; m = 5; lw = (W - 2.2) / m; gate = vary(v['gate'], rng, .06)
    for s in (-1, 1):
        for i in range(m):
            shut = np.interp(v['doors'], (0, 1), ((m - 1) * lw, i * lw)); z0, z1 = shut + .05, shut + lw - .05; x = F + .9 + .5 * i
            if v['doors'] < 1 and s > 0 and v.get('one'): z0, z1 = i * lw + .05, (i + 1) * lw - .05
            a, b = s * z0, s * z1; h0, h1 = max(top(a), .5), max(top(b), .5); k.hexa([(x, .15, a), (x + .28, .15, a), (x + .28, .15, b), (x, .15, b)], [(x, h0, a), (x + .28, h0, a), (x + .28, h1, b), (x, h1, b)], vary(gate, rng, .04), S('profile'), 0, 9.)
            if near_:
                for y in np.arange(2.5, min(h0, h1), 3.6): k.block(x - .06, y, (a + b) / 2, .12, .22, abs(b - a), tuple(np.array(gate) * .8), made=T('painted'))
    for x in (F + .9, F + 1.9, F + 2.9) if near_ else (): k.block(x, .1, 0, .12, .06, 2 * W - 3, STEEL, made=T('rust'))
    front = Wall(k, (F - .8, 30.), (F - .8, -30.)); front.a[1] = 0
    for s in (-1, 1):  # striped guards at the mouth, lamps, a bollard
        for j in range(6 if L < 2 else 0): k.block(F - 1.6, j * .4, s * (W - .2), 1., .4, 1., HAZARD if j % 2 else BLACK_, made=S('painted') if j == 0 else T('painted'))
        if L < 2: k.block(F - 1.2, 13.2, s * 17.4, .9, .35, .7, BLACK_, made=T('painted')); k.lamp(F - 1.5, 13.1, s * 17.4, .22, (1., .80, .5))
    k.block(F - 1.1, H + .1, 0, .9, 2.6, 8.5, SLATE, made=T('painted')); plate = Wall(k, (F - 1.56, 4.), (F - 1.56, -4.)); L < 2 and number(k, plate, 2.55, H + .45, 1.9, '%02d' % v['number'], (.72, .70, .64))
    for x in rng.uniform(-22, 22, 3 if L < 2 else 0): k.drum(x, H - .1, rng.uniform(-2, 2), [(0, .7), (1.2, .7), (1.2, 1.1), (1.7, .8), (1.9, .05)], vary((.36, .34, .31), rng), 12, T('ribbed'))
    if L < 2: k.pipe((B - 2, H - .5, 0), (B - 2, H + 6.5, 0), .06, STEEL, 4)
    # exhaust louvres and a door behind
    k.block(B + .8, 2., 0, 1.4, 9., 13., vary((.30, .29, .27), rng), made=S('smooth')); back = Wall(k, (B + 1.52, -6.), (B + 1.52, 6.))
    for j in range(9 if near_ else 0): back.put(.6, 11.4, 2.7 + j * .9, 3.2 + j * .9, 0, .25, BLACK_, T('painted'))
    # the crew's house against one side
    s = v['annex']; z = s * 36.; c = vary(v['house'], rng, .06); x0 = F + 3 + rng.uniform(0, 6); x1, za, zb = x0 + rng.uniform(9, 14), min(z, z + s * 7), max(z, z + s * 7); house(k, x0, x1, za, zb, 3.6, 1, rng, c, S(v['wall']), door=(2 if s > 0 else 0, 1), machines=.5)
    # inside: lamps under the vault, benches, crates, a ladder
    for x in np.linspace(F + 6, B - 6, 5) if L < 2 else ():
        for zz in (-9, 9): k.block(x, top(zz) - .5, zz, .5, .2, 3., (.2, .2, .2), made=T('painted')); k.lamp(x, top(zz) - .6, zz, .2, (1., .86, .62))
    for _ in range((9, 4, 0)[L]): x, q = rng.uniform(-12, B - 4), rng.choice((-1, 1)) * rng.uniform(17, 21); e = rng.uniform(.8, 1.9); k.block(x, .1, q, e, e * .8, e * 1.2, vary(OLIVE_ if rng.random() < .6 else TAN, rng, .2), made=T('painted'), turn=rng.uniform(0, 1.5))
    k.block(B - 3.2, .1, 0, 1.2, 1., 9., (.22, .24, .25), made=T('painted')); near_ and [k.drum(B - 4, .1, q, [(0, .3), (.9, .3), (.9, .01)], SIGNAL if i % 2 else (.10, .16, .24), 9, T('painted')) for i, q in enumerate(rng.uniform(7, 14, 4))]


def tower(k):
    """origin: the middle of the shaft; the control room looks out at 52 m; offices at its foot"""
    rng = np.random.default_rng(55); L, near_ = k.level, k.level == 0; seg = 16; stone = (.64, .59, .51); d = lambda rows, c, made, sg=seg: k.drum(0, 0, 0, rows, c, sg, made)
    d([(0, 4.6), (1.2, 4.4), (1.2, 3.6)], WARMGREY, S('smooth')); d([(1.2, 3.55), (44., 3.05)], stone, S('boards'))
    for y in np.arange(6.5, 43, 5.3) if L < 2 else (): d([(y, 3.4), (y, 3.72 - y * .011), (y + .35, 3.72 - y * .011), (y + .35, 3.)], tuple(np.array(stone) * .82), T('smooth')); 
    for i in range(4):  # fins up the shaft, with slits of window between
        a = i * math.pi / 2 + .785; c, s = math.cos(a), math.sin(a); k.block(c * 3.4, 0, s * 3.4, .9, 45., 1.3, tuple(np.array(stone) * .93), turn=a, made=S('smooth'), taper=.86)
        for y in np.arange(5, 42, 5.3) if L < 2 else (): b = a + .785; r = 3.56 - y * .0117; k.block(math.cos(b) * r, y, math.sin(b) * r, .12, 2.4, .8, GLASS_, turn=b, made=PANE)
    if near_:  # cable duct and a caged ladder
        k.pipe((-3.7, 1, .5), (-3.25, 44, .5), .16, (.28, .27, .25), 6); k.pipe((-3.7, 1, 1.), (-3.25, 44, 1.), .1, RUSTY, 5)
        for z in (-.7, -.25): k.pipe((-3.85, 1, z), (-3.4, 44, z), .035, STEEL, 4)
        for y in np.arange(1.5, 44, .8): k.pipe((-3.85 + y * .0103, y, -.7), (-3.85 + y * .0103, y, -.25), .02, STEEL, 3)
    for i in range(8): t0, t1 = -i * .7854, -(i + 1) * .7854; footing(k, (math.cos(t0) * 4.6, math.sin(t0) * 4.6), (math.cos(t1) * 4.6, math.sin(t1) * 4.6))
    # platform of the radio engineers, with dishes
    d([(35.4, 3.2), (36., 5.4), (36.25, 5.4), (36.25, 3.)], (.30, .30, .29), S('chequer'))
    def rail(r, y, m=seg):
        p = [np.array([math.cos(t * 6.2832 / m) * r, y, math.sin(t * 6.2832 / m) * r]) for t in range(m)]
        for i in range(m if L < 2 else 0): k.pipe(p[i], p[i] + (0, 1.1, 0), .035, STEEL, 4); [k.pipe(p[i] + (0, h, 0), p[(i + 1) % m] + (0, h, 0), .03, STEEL, 4) for h in ((.55, 1.1) if near_ else (1.1,))]
    rail(5.25, 36.25)
    for a, y, r in ((.4, 38.2, 1.25), (2.1, 40.6, .9), (3.3, 38., 1.5), (5.2, 40., 1.05)): q = np.array([math.cos(a), 0, math.sin(a)]); k.turned(q * 3.9 + (0, y, 0), q + (0, .12, 0), [(0, .1), (.12 * r, .62 * r), (.38 * r, r), (.42 * r, r), (.2 * r, .6 * r), (.1, .05)], (.60, .58, .54), T('smooth'), 0, 14 if near_ else 8); k.pipe(q * 2.9 + (0, y, 0), q * 4. + (0, y, 0), .12, STEEL, 5)
    # the head: flare, gallery, floor of the machines, the glass room leaning out
    d([(43.5, 3.1), (46.8, 6.9), (47.3, 8.1), (47.6, 8.1), (47.6, 6.)], stone, S('smooth')); rail(7.95, 47.6); d([(47.6, 6.3), (51., 6.3)], (.36, .38, .37), S('profile')); d([(51., 6.75), (51.35, 6.75), (51.35, 5.)], WARMGREY, S('smooth'))
    for i in range(8 if L < 2 else 0): a = (i + .5) * .7854; k.block(math.cos(a) * 6.33, 48.5, math.sin(a) * 6.33, .1, 1.1, 1.8, GLASS_, turn=a, made=PANE)
    m = 12; lo, hi = 6.0, 7.15; P = lambda r, y, t: np.array([math.cos(t * 6.2832 / m) * r, y, math.sin(t * 6.2832 / m) * r])
    d([(51.35, 5.98), (52.2, 6.12)], (.28, .29, .29), S('painted'), 12)
    for t in range(m):
        a, b, c, e = P(lo + .12, 52.2, t), P(lo + .12, 52.2, t + 1), P(hi, 55.4, t + 1), P(hi, 55.4, t); q = (a + b) / 2; n = np.array([q[0], -2., q[2]]); k.tris([[a, b, c], [a, c, e]], n / np.linalg.norm(n), (.04, .075, .08), PANE, 0); k.pipe(a, e, .11, (.16, .17, .17), 5)
        near_ and k.pipe((a + b) / 2, (c + e) / 2, .05, (.16, .17, .17), 4)
    d([(55.4, 7.2), (55.4, 8.0), (56.0, 8.0), (56.25, 7.6), (56.25, .1)], (.42, .41, .38), S('smooth')); rail(7.3, 56.25, 12)
    k.drum(1.6, 56.2, 1.2, [(0, 1.5), (.7, 1.6), (1.7, 1.45), (2.5, .95), (2.9, .05)], (.62, .61, .58), 14, T('smooth')); k.block(-2.2, 56.2, -1., 2., 1.3, 1.5, (.40, .39, .37), made=T('painted'))
    for x, z, h in ((-3.9, 2.4, 6.), (3.8, -2.9, 8.), (-1., -4.4, 5.), (0, 4.8, 4.2)): k.pipe((x, 56.2, z), (x, 56.2 + h, z), .06, (.45, .1, .07) if h > 7 else STEEL, 4); near_ and [k.pipe((x - w_, 56.2 + h * q, z), (x + w_, 56.2 + h * q, z), .025, STEEL, 3) for q, w_ in ((.6, .7), (.75, .5), (.9, .35))]
    k.lamp(3.8, 64.4, -2.9, .3, (1., .12, .06), True); k.lamp(-3.9, 62.4, 2.4, .2, (1., .12, .06), True)


def offices(k):
    """at the tower's foot, same origin"""
    rng = np.random.default_rng(56); L = k.level
    # the wing by the shaft and the long operations block with its rooftop room
    house(k, 5.7, 22.4, -24.9, .4, 10.8, 3, rng, CREAM, door=(3, 3), foot=(.34, .31, .27))
    house(k, -4., 15.6, 15.4, 74.2, 12.2, 3, rng, (.43, .36, .30), S('brick'), door=(3, 8), foot=(.40, .37, .33), bay=3.9, wide=2.3); house(k, .2, 11.2, 22.5, 36.5, 12.2 + 3.8, 1, np.random.default_rng(8), PALE, bay=2.8, first=13.2, machines=0) if L < 2 else k.block(5.7, 12.2, 29.5, 11., 3.8, 14., PALE, made=S('plaster'))
    k.block(3., 3.4, 7.9, 3.2, 3.2, 16., (.36, .37, .37), made=S('painted')); w_ = Wall(k, (4.62, 0.), (4.62, 15.4)); [w_.plate(1. + i * 2.4, 2.9 + i * 2.4, 4.3, 5.7, .02, GLASS_, PANE) for i in range(6)]; [k.block(3., 0, z, .5, 3.4, .5, WARMGREY, made=S('smooth')) for z in (4.5, 11.5)]


def airbase(w):
    w.sun = (.62, .34, .71); y = 18.25; west = 1.571; kinds = [
        dict(number=1, seed=1, doors=0., annex=1, patched=True, colour=(.62, .55, .45), gate=(.24, .27, .22), house=CREAM, wall='plaster'),
        dict(number=2, seed=2, doors=.45, annex=-1, patched=False, colour=(.57, .53, .47), gate=(.36, .31, .23), house=(.36, .25, .20), wall='brick'),
        dict(number=3, seed=3, doors=1., annex=1, patched=True, colour=(.64, .56, .45), gate=(.27, .26, .24), house=PALE, wall='plaster'),
        dict(number=4, seed=4, doors=0., one=True, annex=-1, patched=True, colour=(.56, .51, .43), gate=(.22, .25, .27), house=CREAM, wall='panels'),
        dict(number=5, seed=5, doors=0., annex=-1, patched=False, colour=(.62, .57, .49), gate=(.33, .20, .15), house=(.38, .28, .22), wall='brick')]
    for v, (x, z), guest in zip(kinds, ((10817., 9115.), (10829., 9371.), (10829., 9553.), (10829., 9653.), (10829., 9758.)), ('F15E', 'F16C', None, 'fuel', 'F16C')):
        n = f"own_shelter{v['number']}"; w.kind(n, lambda l, v=v: (k := Kit(l), shelter(k, v), rooted(k))[0]); w.place(n, x, z, y); w.gone.append((x - 34, x + 34, z - 40.5, z + 40.5, 19.5, 44, (8832, 8896, 9728, 10752))); guest and w.place(guest, x + 3, z - (4 if guest == 'fuel' else 0), y + .12, west)
    two = [(k := Kit(1), f(k), rooted(k))[0].data()[0] for f in (offices, tower)]  # each stands in the other's shade
    for n, f, other in (('own_tower', tower, two[0]), ('own_offices', offices, two[1])): w.kind(n, lambda l, f=f: (k := Kit(l), f(k), rooted(k))[0], other); w.place(n, 10255.5, 9238.7, 18.)
    w.gone.append((10243, 10283, 9209, 9317, 19.5, 82, (9184, 9872, 9968, 9984, 10432, 10640, 10720)))  # with the textures the old one wears (PS2X_GONE_LOG=1, base_mesh.py); print('airbase', len(kinds), 'shelters and the tower')
