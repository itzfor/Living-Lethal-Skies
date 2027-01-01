# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The rest of the air base of missions 5 and 19 in place of the game's: four hangar halls, five workshops, the headquarters, two office blocks, the radar. exec'd after airbase.py.
Measured with models/base_list.py. Local axes: what faces the apron looks to -x (halls) or to -z (workshops)."""
SHEET, BLUEGREY, GREENISH, DULLRED, SANDSHEET = (.42, .43, .42), (.27, .31, .34), (.28, .31, .25), (.36, .17, .12), (.52, .45, .35)


def slope(k, x0, x1, za, ya, zb, yb, rng, colour, cols, made='ribbed', patched=.1, clear=()):
    """a roof's side from the ridge (za, ya) to the eave (zb, yb), laid in sheets of slightly different age; clear: numbers of the sheets that let light in"""
    n = np.array([0, abs(zb - za), (ya - yb) * np.sign(zb - za)]); n = n / np.linalg.norm(n); w = (x1 - x0) / cols; rows = 2 if k.level < 2 else 1
    for i in range(cols):
        for r in range(rows):
            t0, t1 = r / rows, (r + 1) / rows; lit = i in clear and (r == 0 or rows == 1); old = rng.random() < patched; c = tuple(np.array(colour) * .6 + np.array((.56, .58, .56)) * .4) if lit else vary(np.array(colour) * .62 + np.array((.33, .22, .15)) * .38, rng, .08) if old else vary(colour, rng, .03)
            k.grid(np.array([[(x, ya + (yb - ya) * t, za + (zb - za) * t) for t in (t0, t1)] for x in (x0 + i * w, x0 + (i + 1) * w)]), n, c, S('smooth') if lit else S('wornribbed') if old else S(made), 0)
        if k.level == 0: q = lambda t, up: np.array([x0 + i * w, ya + (yb - ya) * t + up, za + (zb - za) * t]); m = (q(0, 0) + q(1, 0)) / 2 + n * .04; k.slab(m, (.16, .09, math.hypot(zb - za, yb - ya)), tuple(np.array(colour) * .8), y=n, made=T('smooth'))  # a seam
    k.grid(np.array([[(x, yb - h, zb) for h in (0, .35)] for x in (x0, x1)]), np.array([0, 0, np.sign(zb - za)]), tuple(np.array(colour) * .7), T('smooth'), 0)
    k.grid(np.array([[(x, ya + (yb - ya) * t - .12, za + (zb - za) * t) for t in (0, 1)] for x in (x0, x1)]), -n, tuple(np.array(colour) * .45), S('smooth'), 0)  # its underside


def end(k, x, side, half, eave, ridge, colour, made, z0=None, z1=None, foot=0.):
    """the wall under a gable, looking to side (-1: -x); from z0 to z1, from foot up"""
    z0, z1 = -half if z0 is None else z0, half if z1 is None else z1; top = lambda z: ridge - (ridge - eave) * abs(z) / half; zs = sorted({z0, z1, *([0.] if z0 < 0 < z1 else []), *np.linspace(z0, z1, max(2, int((z1 - z0) / (6 if k.level < 2 else 20)) + 1)).tolist()}); hs = (0, .06, .5, 1) if foot == 0 and k.level < 2 else (0, .5, 1) if k.level < 2 else (0, 1)
    k.grid(np.array([[(x, foot + (top(z) - foot) * t, z) for z in zs] for t in hs]), np.array([side, 0, 0.]), colour, made, 0)


def hall(k, v):
    """a hangar hall for big planes: gable to -x with sliding doors across almost all of it; 62 x 63 m, eave 19, ridge 26"""
    rng = np.random.default_rng(300 + v['seed']); L, near_ = k.level, k.level == 0; F, B, W, H, R = -31., 31., v.get('half', 31.4), 19., 26.2; skin, roof, foot = v['skin'], v['roof'], v['foot']; door_w, door_h = W - 4.6, 15.2
    cols = 18; clear = [int(q) for q in rng.choice(np.arange(1, cols - 1), v['clear'], replace=False)]
    for s in (-1, 1): slope(k, F - .9, B + .7, 0, R + .25, s * (W + .8), H + .1, rng, roof, cols, patched=v['worn'] * .6, clear=clear)
    k.block(0, R + .12, 0, 63.2, .3, 1.3, tuple(np.array(roof) * .75), made=T('smooth'))
    # what sits on the ridge: a raised strip of windows, or a row of ventilators
    if v.get('lantern'):
        k.block(0, R - .3, 0, 44., 2.6, 5., skin, made=S('profile')); [slope(k, -22.4, 22.4, 0, R + 3.1, s * 3., R + 2.3, rng, roof, 6, patched=0.) for s in (-1, 1)]
        for s in (-1, 1): w_ = Wall(k, (22 * s, 2.5 * s), (-22 * s, 2.5 * s)) if s < 0 else Wall(k, (-22, 2.5), (22, 2.5)); [w_.plate(1.2 + i * 6., 6. + i * 6., R + .7, R + 1.9, .05, GLASS_, PANE) for i in range(7)]
    else:
        for x in np.linspace(-24, 24, v['fans']) if L < 2 else (): k.drum(x, R + .3, 0, [(0, .8), (.8, .8), (.8, 1.35), (1.5, 1.2), (1.75, .05)], vary((.45, .45, .43), rng), 10, S('ribbed'))
    # the front: piers, the beam over the doors with the rails, doors in leaves on three tracks
    for s in (-1, 1): k.block(F + .5, 0, s * (door_w + (W - door_w) / 2), 1.6, H + .6, W - door_w, vary(foot, rng, .04), made=S('panels'))
    end(k, F, -1, W, H, R, skin, S('profile'), -door_w - .1, door_w + .1, door_h); k.block(F - .5, door_h - .2, 0, 1.5, 1.5, 2 * door_w + 2., tuple(np.array(skin) * .62), made=S('smooth'))
    leaves = 8; lw = 2 * door_w / leaves; openish = v['open']
    for i in range(leaves):
        s = -1 if i < leaves / 2 else 1; order = i if s < 0 else leaves - 1 - i  # 0: the outermost, which stays
        z = s * (door_w - lw / 2 - order * lw * (1 - openish)); x = F + .15 + .42 * order; c = vary(v['gate'], rng, .05); k.block(x, .12, z, .3, door_h - .1, lw - .06, c, made=S('profile'))
        w_ = Wall(k, (x - .15, z + lw / 2), (x - .15, z - lw / 2)); w_.a[1] = 0; [w_.plate(.5 + j * (lw - .7) / 3, .2 + (j + 1) * (lw - .7) / 3, 9.4, 11.2, .04, GLASS_, PANE) for j in range(3)] if L < 2 else w_.plate(.5, lw - .5, 9.4, 11.2, .04, GLASS_, PANE)
        if near_:
            for y in (.5, 5., 8.6, 12.4): w_.put(.05, lw - .05, y, y + .22, 0, .09, tuple(np.array(c) * .75), T('painted'))
    if openish > 0:  # one looks in: dark walls, trusses, the floor
        dark = (.20, .20, .19); k.grid(np.array([[(x, y, z) for y in (.3, 9, H)] for x in (F + 2.6, 0, B - .6) for z in (-W + .7,)]), np.array([0, 0, 1.]), dark, S('profile'), 0); k.grid(np.array([[(x, y, W - .7) for y in (.3, 9, H)] for x in (F + 2.6, 0, B - .6)]), np.array([0, 0, -1.]), dark, S('profile'), 0)
        end(k, B - .6, -1, W, H, R, dark, S('profile'), foot=.3); k.block(0, .02, 0, 61.5, .14, 2 * W - 1.6, (.30, .285, .26), made=S('floor'))
        for x in np.arange(-24, 30, 9.) if L < 2 else (): [k.pipe((x, H - .6, s * (W - .8)), (x, R - 1.2, 0), .16, STEEL, 4) for s in (-1, 1)]; k.pipe((x, H - .6, -W + .8), (x, H - .6, W - .8), .13, STEEL, 4)
    else: k.block(0, .02, 0, 61.5, .1, 2 * W - 1.6, (.30, .285, .26), made=S('floor'))
    # the long sides: a brick or concrete foot, steel posts, a band of windows, sheet above
    for s in (-1, 1):
        w_ = Wall(k, (F, W), (B, W)) if s > 0 else Wall(k, (B, -W), (F, -W)); wide = w_.wide; bays = 9; b_ = wide / bays
        w_.put(0, wide, 0, 3.2, -.5, .12, foot, S(v['wall'])); w_.put(0, wide, 3.2, H + .1, -.5, 0, skin, S('profile')); w_.put(0, wide, 3.2, 3.42, 0, .25, WARMGREY, T('smooth'))
        for i in range(bays + 1 if L < 2 else 0): u = min(max(i * b_, .3), wide - .3); w_.put(u - .22, u + .22, 0, H - .1, 0, .38, tuple(np.array(skin) * .8), T('smooth'))
        for i in range(bays):
            if rng.random() < .12: continue
            u0, u1 = i * b_ + .7, (i + 1) * b_ - .7; w_.plate(u0, u1, 11., 14.2, .03, vary(GLASS_, rng, .3), PANE)
            if near_: w_.put(u0 - .1, u1 + .1, 10.85, 11., 0, .16, PALE, T('smooth')); w_.put(u0, u1, 12.55, 12.65, .02, .09, SHEET, T('smooth')); [w_.put(u - .05, u + .05, 11., 14.2, .02, .09, SHEET, T('smooth')) for u in np.linspace(u0, u1, 5)[1:-1]]
        for i in range(bays) if L < 2 else (): rng.random() < .22 and w_.put(i * b_ + .3, (i + 1) * b_ - .3, *sorted(rng.choice([3.45, 7.2, 10.7], 2, replace=False)), .01, .07, vary((.36, .28, .21), rng, .15), T('wornribbed'))  # a new or a rusty sheet
        if near_: [k.pipe(w_.a + w_.u * u + w_.o * .55 + (0, 0, 0), w_.a + w_.u * u + w_.o * .55 + (0, H, 0), .11, (.30, .30, .29), 6) for u in (b_ * 2 + .6, b_ * 7 - .6)]
        w_.door(b_ * 4.5, 2.1, 2.6, rng, v['gate']); footing(k, *(((F, W), (B, W)) if s > 0 else ((B, -W), (F, -W))), [(b_ * 4.5, 2.2)], .6)
    # the back: sheet over a foot, a gate for lorries, louvres
    end(k, B, 1, W, H, R, skin, S('profile')); w_ = Wall(k, (B, W), (B, -W)); w_.put(0, 2 * W, 0, 3.2, 0, .12, foot, S(v['wall'])); g = W + v['side'] * 12.; w_.shutter(g, 7., 6.2, v['gate']); footing(k, (B, W), (B, -W), [(g, 4.)], .6)
    for u in (W - 9, W + 9) if L < 2 else (): w_.put(u - 2.2, u + 2.2, 13., 16., .02, .3, (.22, .22, .21), T('smooth')); [w_.put(u - 2., u + 2., 13.2 + j * .55, 13.4 + j * .55, .3, .42, (.40, .40, .38), T('smooth')) for j in range(5 if near_ else 0)]
    if v.get('annex'):  # workshops leaning on the side
        s = v['annex']; z0, z1 = sorted((s * (W + .1), s * (W + 7.))); house(k, -14., 16., z0, z1, 4.4, 1, rng, v['annexc'], S('plaster'), door=(2 if s > 0 else 0, 3), foot=foot, bay=4.2, machines=.5)
    for z in np.linspace(-door_w + 5, door_w - 5, 4) if L < 2 else (): k.block(F - 1.5, door_h + 2., z, .9, .3, 1.1, BLACK_, made=T('smooth')); k.lamp(F - 1.6, door_h + 1.9, z, .16, (1., .82, .55))
    front = Wall(k, (F, W), (F, -W)); number(k, front, W - 2.2, 18.8, 3.6, str(v['number']), PALE)


def workshop(k, v):
    """a long low workshop: 34.6 x 9.8 m, a ribbed roof that hangs far over; -z is the side with the gates"""
    rng = np.random.default_rng(400 + v['seed']); L, near_ = k.level, k.level == 0; X, Z, H, R = 17.3, 4.95, 7.3, 10.9; c, made = v['colour'], S(v['wall']); foot = tuple(np.array(c) * .62); bays = v['bays']; b_ = 2 * X / len(bays)
    for s in (-1, 1): slope(k, -X - .8, X + .8, 0, R, s * (Z + 2.1), H + .2 - .9, rng, v['roof'], 12, patched=v['worn'] * .7, clear=v['clear'])
    k.block(0, R - .1, 0, 2 * X + 1.8, .25, .9, tuple(np.array(v['roof']) * .7), made=T('smooth'))
    for x in v['fans'] if L < 2 else (): k.drum(x, R, 0, [(0, .5), (.6, .5), (.6, .85), (1.05, .75), (1.2, .04)], vary((.46, .45, .42), rng), 9, T('ribbed'))
    for s in (-1, 1):
        end(k, s * X, s, Z, H, R, c, made); w_ = Wall(k, (X * s, Z * s), (X * s, -Z * s)); w_.put(0, 2 * Z, 0, 1., 0, .07, foot, T('smooth')); near_ and [w_.put(Z - .9, Z + .9, 7.6 + j * .28, 7.72 + j * .28, 0, .12, (.25, .25, .24), T('smooth')) for j in range(5)]
        if s == v['side']: w_.door(Z, 1.3, 2.3, rng, v['gate']); footing(k, (X * s, Z * s), (X * s, -Z * s), [(Z, 1.6)])
        else: w_.plate(1.8, 4.2, 1.8, 3.4, .03, GLASS_, PANE); w_.plate(5.7, 8.1, 1.8, 3.4, .03, GLASS_, PANE); footing(k, (X * s, Z * s), (X * s, -Z * s))
    Wall(k, (-X, Z), (X, Z)).windows(rng, 3.65 * 2, 2, c, made, bay=b_ * .98, wide=b_ * .56, first=1.5, tall=1.3, foot=foot, machines=.3); footing(k, (-X, Z), (X, Z))
    gaps = []
    for i, what in enumerate(bays):  # the front, bay by bay: G gate, g gate half up, W window over a bench, D door, _ blank
        a, b = X - i * b_, X - (i + 1) * b_; w_ = Wall(k, (a, -Z), (b, -Z)); low = 4.5 if what in 'Gg' else 0
        if what == 'W': w_.windows(rng, H, 2, c, made, bay=b_, wide=b_ * .66, first=1.2, tall=1.6, foot=foot, machines=.5)
        else: w_.put(0, b_, 0, H, -.4, 0, c, made); w_.put(0, b_, 0, 1., 0, .07, foot, T('smooth'))
        if low: w_.shutter(b_ / 2, b_ * .74, low, vary(v['gate'], rng, .1), .55 if what == 'g' else 0.); w_.plate(b_ * .2, b_ * .8, 5.5, 6.5, .03, GLASS_, PANE); gaps.append(((i + .5) * b_, b_ * .42))
        if what == 'D': w_.door(b_ / 2, 1.2, 2.3, rng, v['gate']); gaps.append(((i + .5) * b_, 1.6))
        w_.put(-.2, .2, 0, H - .3, 0, .22, tuple(np.array(c) * .85), T('smooth'))
    footing(k, (X, -Z), (-X, -Z), gaps)
    for x in np.linspace(-X + .3, X - .3, 6) if L < 2 else (): k.block(x, 0, -Z - 1.7, .22, H - .9, .22, STEEL, made=T('painted')); near_ and k.pipe((x, H - 2.2, -Z - 1.7), (x, H - .8, -Z - .1), .06, STEEL, 4); near_ and k.block(x, 0, -Z - 1.7, .5, .3, .5, WARMGREY, made=T('floor'))
    if v.get('tank'): x = v['tank']; k.drum(x, .6, Z + 1.6, [(0, .05), (0, .85), (2.6, .85), (2.9, .05)], vary((.45, .43, .38), rng), 12, T('painted')); [k.block(x + a, 0, Z + 1.6 + b, .12, .7, .12, STEEL, made=T('painted')) for a in (-.6, .6) for b in (-.6, .6)]
    if v.get('chimney'): x = v['chimney']; k.pipe((x, 0, Z + .5), (x, R + 2.6, Z + .5), .2, (.27, .2, .16), 8); k.drum(x, R + 2.6, Z + .5, [(0, .34), (.3, .34), (.5, .03)], (.2, .16, .14), 8, T('smooth'))


def headquarters(k, part):
    """origin (10470.5, 8465.5): two blocks and between them the slab with the operations room, joined by lower wings; part 0..2: one shape may have 65,535 corners"""
    rng = np.random.default_rng(500); L = k.level; cr, br = (.60, .54, .45), (.40, .29, .23)
    if part == 0:
        house(k, -12.9, 17.2, -42., -20.4, 16.6, 5, rng, cr, S('plaster'), door=(3, 3), foot=(.36, .32, .28))
        house(k, -7.4, 10.8, -20.35, -4.75, 13.2, 4, np.random.default_rng(501), PALE, S('panels'), bay=3.0, wide=2.3, machines=.1)
        return
    if part == 1: house(k, -13.4, 17.2, -4.7, 3.5, 23.6, 7, np.random.default_rng(502), (.47, .43, .37), S('panels'), door=(3, 1), foot=(.31, .29, .26), bay=2.8, wide=2.0, machines=.15)
    if part == 2:
        house(k, -7.2, 11.8, 3.55, 17.5, 13.2, 4, np.random.default_rng(503), PALE, S('panels'), bay=3.2, wide=2.4, machines=.1)
        house(k, -12.6, 17.4, 17.55, 41., 16.6, 5, np.random.default_rng(504), br, S('brick'), door=(3, 4), foot=(.42, .39, .35), bay=3.7, wide=2.1)
        if L < 2: house(k, -3., 6.5, 20.2, 33.2, 16.6 + 5.6, 1, np.random.default_rng(505), PALE, bay=2.6, first=18.2, tall=2., machines=0)
        else: k.block(1.7, 16.6, 26.7, 9.5, 5.6, 13., PALE, made=S('plaster'))
        return
    x, z, y = 9., -.6, 23.6  # masts, dishes and a dome over the operations room
    if L < 2:
        for a, b in ((-.7, -.7), (.7, -.7), (.7, .7), (-.7, .7)): k.pipe((x + a, y, z + b), (x + a * .25, y + 13, z + b * .25), .06, (.42, .12, .08), 4)
        for i in range(9 if L == 0 else 4): h = i * (1.45 if L == 0 else 3.2); q = 1 - .75 * h / 13; c_ = [(x + a * q, y + h, z + b * q) for a, b in ((-.7, -.7), (.7, -.7), (.7, .7), (-.7, .7))]; [k.pipe(c_[j], c_[(j + 1) % 4], .03, (.55, .53, .5) if i % 2 else (.42, .12, .08), 3) for j in range(4)]
    k.lamp(x, y + 13.4, z, .26, (1., .12, .06), True); k.drum(-8.5, y + .4, -.6, [(0, 1.7), (.9, 1.9), (2.2, 1.6), (3.1, .9), (3.4, .05)], (.62, .61, .58), 14 if L == 0 else 9, T('smooth'))
    for x_, r in ((-3.4, 1.1), (1.6, .8)): k.turned((x_, y + 1.9, -2.9), (.15, .55, -1.), [(0, .1), (.12 * r, .62 * r), (.38 * r, r), (.42 * r, r), (.2 * r, .6 * r), (.1, .05)], (.60, .58, .54), T('smooth'), 0, 14 if L == 0 else 8); k.pipe((x_, y, -2.4), (x_, y + 1.9, -2.7), .1, STEEL, 5)


def small_office(k, seed, colour, made, foot, bay):
    """11.8 x 24.6 m, two storeys: the guard's and the fire brigade's"""
    rng = np.random.default_rng(seed); house(k, -5.9, 5.9, -12.3, 12.3, 6.6, 2, rng, colour, S(made), door=(3, 2 if seed % 2 else 4), foot=foot, bay=bay, wide=1.8, tall=1.4)
    if seed % 2: w_ = Wall(k, (5.9, 12.3), (5.9, -12.3)); [w_.shutter(4.2 + i * 5.2, 4.2, 4.2, DULLRED, .5 if i == 1 else 0.) for i in range(3)]  # the fire engines
    else: k.pipe((4.6, 6.6, 10.8), (4.6, 17., 10.8), .09, (.5, .5, .48), 6); k.lamp(4.6, 17.1, 10.8, .2, (1., .12, .06), True)


def radar(k):
    """between the runways: a hut, a braced frame 7 m high, on it the aerial"""
    rng = np.random.default_rng(600); L = k.level; k.block(0, 0, 0, 8.4, .5, 8.4, (.42, .39, .35), made=S('floor')); k.block(-.6, .5, .4, 3.6, 2.9, 5., vary((.56, .52, .44), rng), made=S('plaster')); k.block(-.6, 3.4, .4, 4., .2, 5.4, WARMGREY, made=S('smooth')); k.block(-2.44, .5, .4, .08, 2.1, 1., SLATE, made=T('painted'))
    legs = [(-3.2, -3.2), (3.2, -3.2), (3.2, 3.2), (-3.2, 3.2)]; P = lambda i, h: np.array([legs[i % 4][0] * (1 - h * .045), .5 + h, legs[i % 4][1] * (1 - h * .045)])
    for i in range(4):
        k.tube(P(i, 0), P(i, 7.), .16, SIGNAL, S('painted'), 0, 6 if L == 0 else 4)
        if L < 2: [k.pipe(P(i, a), P(i + 1, b), .06, PALE, 4) for a, b in ((0, 3.5), (3.5, 0), (3.5, 7.), (7., 3.5), (3.5, 3.5))]
    k.block(0, 7.5, 0, 5.4, .22, 5.4, STEEL, made=S('chequer')); k.drum(0, 7.7, 0, [(0, .9), (1.1, .7), (1.5, .4)], (.40, .41, .39), 10, S('painted'))
    if L < 2:
        for i in range(4): a, b = np.array([2.65 * (1 if i in (0, 3) else -1), 7.7, 2.65 * (1 if i < 2 else -1)]), np.array([2.65 * (1 if i in (0, 1) else -1), 7.7, 2.65 * (1 if i in (0, 3) else -1)]); [k.pipe(a + (0, h, 0), b + (0, h, 0), .03, STEEL, 3) for h in (.5, 1.)]; k.pipe(a, a + (0, 1., 0), .035, STEEL, 4)
    n = 9; q = lambda i, j: np.array([(-1. + .22 * (i / (n - 1) * 2 - 1) ** 2 * 3) * 1., 10.9 + (j - .5) * 2.6, (i / (n - 1) - .5) * 7.6]); g = np.array([[q(i, j) for j in (0, 1)] for i in range(n)]); k.grid(g, np.array([-1., 0, 0]), (.52, .30, .20), T('ribbed'), 0); k.grid(g + (.12, 0, 0), np.array([1., 0, 0]), (.40, .38, .35), T('ribbed'), 0); k.pipe((0, 9.2, 0), (-.9, 10.9, 0), .16, STEEL, 6); k.pipe((-.9, 9.8, 0), (-2.8, 10.4, 0), .06, STEEL, 4)
    k.lamp(0, 12.6, 0, .22, (1., .12, .06), True)


def airbase2(w):
    def put(name, f, x, z, y, turn, box, textures, most):
        w.kind('own_' + name, lambda l: (k := Kit(l), f(k), rooted(k))[0], turn=turn); w.place('own_' + name, x, z, y, turn); w.gone.append((*box, 19.4, most, textures))
    halls = [dict(number=6, seed=1, skin=SANDSHEET, roof=(.44, .41, .36), foot=(.44, .40, .35), wall='panels', gate=GREENISH, open=0., clear=2, worn=.12, fans=5, side=1, annex=-1, annexc=CREAM), dict(number=7, seed=2, skin=(.38, .40, .40), roof=(.36, .33, .29), foot=(.40, .29, .23), wall='brick', gate=BLUEGREY, open=.75, clear=3, worn=.22, fans=0, side=-1, lantern=True),
             dict(number=8, seed=3, skin=(.47, .43, .35), roof=(.47, .45, .41), foot=(.42, .39, .34), wall='panels', gate=(.38, .32, .22), open=.3, clear=2, worn=.08, fans=7, side=1, annex=1, annexc=PALE)]
    for v, z in zip(halls, (7754.4, 7818., 7882.)): put(f"hall{v['number']}", lambda k, v=v: hall(k, v), 10312.5, z, 18.25, 0., (10276, 10348, z - 33, z + 33), (8832, 8896), 48)
    v = dict(number=9, seed=4, half=29.5, skin=(.33, .36, .33), roof=(.42, .38, .33), foot=(.45, .41, .36), wall='brick', gate=DULLRED, open=.5, clear=3, worn=.16, fans=4, side=-1, lantern=False, annex=-1, annexc=(.55, .47, .37)); put('hall9', lambda k: hall(k, v), 10319.3, 8393.5, 18.25, 1.0995, (10272, 10366, 8346, 8441), (8832, 8896), 48)
    shops = [dict(seed=1, colour=CREAM, wall='plaster', roof=(.40, .33, .27), gate=GREENISH, bays='GGDWGW', worn=.2, clear=(2, 5), fans=(-9, 0, 9), side=1, tank=8.), dict(seed=2, colour=(.40, .29, .23), wall='brick', roof=(.41, .40, .37), gate=BLUEGREY, bays='WWGDG', worn=.1, clear=(3,), fans=(-6, 6), side=-1, chimney=-9.),
             dict(seed=3, colour=PALE, wall='panels', roof=(.34, .22, .17), gate=(.38, .32, .22), bays='GgGGDW', worn=.25, clear=(1, 4, 6), fans=(-12, -4, 4, 12), side=1), dict(seed=4, colour=(.53, .45, .35), wall='plaster', roof=(.45, .43, .39), gate=DULLRED, bays='DWGGWD', worn=.12, clear=(2,), fans=(2,), side=-1, chimney=6., tank=-10.),
             dict(seed=5, colour=(.45, .42, .37), wall='panels', roof=(.31, .34, .33), gate=(.24, .27, .22), bays='gGWDGG', worn=.15, clear=(3, 4), fans=(-10, 10), side=1, tank=0.)]
    for i, (v, x, z, turn) in enumerate(zip(shops, (10197.2, 10238.9, 10197.2, 10238.9, 10288.2), (8016.6, 8016.6, 8103.6, 8103.6, 8076.2), (math.pi, math.pi, 0., 0., 0.))): put(f'shop{i + 1}', lambda k, v=v: workshop(k, v), x, z, 18., turn, (x - 20, x + 20, z - 9, z + 9), (10624,), 34)
    for q in range(3): put(f'hq{q}', lambda k, q=q: headquarters(k, q), 10470.5, 8465.5, 18., .1229, (10444, 10500, 8415, 8515), (10640,), 50)
    put('guard', lambda k: small_office(k, 700, CREAM, 'plaster', (.33, .30, .27), 3.5), 10382.9, 8408.5, 18., -.4636, (10368, 10398, 8391, 8427), (10640,), 30); put('fire', lambda k: small_office(k, 701, (.41, .27, .21), 'brick', (.44, .41, .37), 3.1), 10516.2, 8414.8, 18., 0., (10506, 10526, 8398, 8432), (10640,), 30)
    put('radar', radar, 9933.7, 9243.7, 18., 0., (9926, 9942, 9236, 9252), (8848,), 34); print('airbase2', len(w.gone), 'boxes')
