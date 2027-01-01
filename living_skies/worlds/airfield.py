# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Things for an air base's apron: the game's own planes parked (models/planes.py), fuel trucks, tow tractors, lamp masts, containers. exec'd after wild.py."""
GLASS = SOLID
exec(open(os.path.join(here, '..', 'worlds', 'targets', 'jets.py')).read())
OLIVE, SAND_ = (.17, .19, .13), (.36, .33, .27)
sys.path.insert(0, os.path.join(here, '..', 'models')); import planes


def plane(k, name):
    """one of the game's own, on its wheels, nose toward -z"""
    planes.put(k, name)
    if name == 'C130':  # flown only in the game: no wheels, and its propellers are a blur
        for s in (-1, 1):
            for z in (-.8, 1.1): k.turned((s * 1.95 - .3, .62, z), (1, 0, 0), [(0, .2), (.02, .62), (.6, .62), (.62, .2)], DARK, THIN, 0, 12 if k.level == 0 else 7)
            k.turned((s * .28 - .13, .45, -10.6), (1, 0, 0), [(0, .1), (.02, .45), (.26, .45), (.28, .1)], DARK, THIN, 0, 10 if k.level == 0 else 6)
            for x, y, z in ((4.92, 4.57, -5.75), (10.15, 4.73, -5.9)):
                k.turned((s * x, y, z + .1), (0, 0, -1), [(0, .36), (.45, .3), (.8, .05)], (.13, .13, .135), THIN, 0, 10 if k.level == 0 else 6)
                for t in range(4):
                    a = t * 1.5708 + x + s; u, v = np.array([math.cos(a), math.sin(a), 0]), np.array([-math.sin(a), math.cos(a), 0]); o = np.array([s * x, y, z - .25]); w = np.array([0, 0, .12])
                    k.sheet([o + u * .25 - v * .11 - w, o + u * .25 + v * .11 + w, o + u * 1.2 + v * .2 + w, o + u * 2.05 + v * .17 + w * .5, o + u * 2.05 - v * .17 - w * .5, o + u * 1.2 - v * .2 - w], (.055, .055, .06))
        k.pipe((0, .5, -10.6), (0, 1.6, -10.6), .09, GREY, 6)
    return planes.corners(k)


def fuel_truck(k):
    k.block(0, .75, -3.1, 2.4, 2.0, 2.2, OLIVE); k.block(0, 1.75, -4.23, 2.1, .8, .08, JETGLASS, made=THIN); k.block(0, .7, 1., 2.3, .35, 6.4, DARK, made=THIN)
    k.turned((0, 2.05, -1.8), (0, 0, 1), [(0, .1), (.15, 1.12), (5.8, 1.12), (5.95, .1)], OLIVE, SOLID, 0, 12 if k.level == 0 else 7)
    for z in (-3., .9, 2.4, 3.6):
        for s in (-1, 1): k.block(s * 1.0, 0, z, .4, 1., 1., DARK, made=THIN)
    if k.level < 2: k.block(0, 3.1, 1.2, .5, .12, 5., GREY, made=THIN)


def lamp_mast(k, high=17.):
    k.block(0, -.5, 0, 1.4, 1., 1.4, CONCRETE); k.pipe((0, 0, 0), (0, high, 0), .22, STEEL, 6); k.block(0, high, 0, 4.4, .3, .4, STEEL, made=THIN)
    for x in (-1.8, -.6, .6, 1.8): k.block(x, high - .55, -.25, .8, .55, .5, DARK, made=THIN); k.lamp(x, high - .3, -.55, .28, (1., .82, .55))


def boxes(k, rng):
    """containers and crates by a hangar's side"""
    for i in range(5):
        c = ((.17, .19, .13), (.30, .28, .22), (.13, .17, .22))[int(rng.integers(3))]; z = i * 3.1 - 6.; k.block(0, 0, z, 6.1, 2.6, 2.45, c)
        if rng.random() < .4: k.block(.2, 2.6, z, 6.1, 2.6, 2.45, tuple(np.array(c) * 1.15))
    for _ in range((9, 5, 2)[k.level]): s = rng.uniform(.8, 1.6); k.block(5.5 + rng.uniform(0, 2.5), 0, rng.uniform(-7, 7), s, s * .8, s, WOOD, turn=rng.uniform(0, .3))


def airfield(w, stands, x_jets, x_lamps, x_boxes, y=None):
    """stands: the z of each painted stand; jets on either side of it, noses west"""
    rng = np.random.default_rng(505)
    def K(name, f):  # painted metal: without the grain of stone and plaster
        global SOLID
        keep, SOLID = SOLID, THIN; w.kind(name, lambda l: (k := Kit(l), f(k, l))[0]); SOLID = keep
    [K(n, lambda k, l, n=n: plane(k, n)) for n in ('F16C', 'F15E', 'C130')]; K('fuel', lambda k, l: fuel_truck(k)); K('tow', lambda k, l: tractor(k, l, 0, 0, 0)); K('lampmast', lambda k, l: lamp_mast(k))
    for j in range(2): K(f'boxes{j}', lambda k, l, j=j: boxes(k, np.random.default_rng(60 + j)))
    west = 1.571; put = lambda n, x, z, turn, r, t=1.: w.place(n, x, z, y(x, z, 1.5 if n in ('tow', 'lampmast') else 3.) if callable(y) else y if y is not None else w.height(x, z), turn, 1., 1., (t, t, t), ring=r)
    for i, z in enumerate(stands):
        if i == 2: put('C130', x_jets - 6, z - 34, west, 16.); put('C130', x_jets - 6, z + 34, west, 16.); put('fuel', x_jets + 24, z - 12, .1, 4.); continue
        for s in (-54, -31, 31, 54):
            if rng.random() < .85: put('F16C' if i % 3 == 0 else 'F15E', x_jets + rng.normal(0, .4), z + s, west + rng.normal(0, .02), 8., rng.uniform(.93, 1.04))
        put('fuel', x_jets + 19, z - 42, west, 4.); put('tow', x_jets - 13, z + 31, west, 2.); put('tow', x_jets + 16, z + 44 + rng.uniform(-4, 4), rng.uniform(0, 6), 2.)
    for z in np.arange(min(stands) - 68, max(stands) + 69, 136.): put('lampmast', x_lamps, z, west, .7)
    for j, z in enumerate(x_boxes[1]): put(f'boxes{j % 2}', x_boxes[0], z, 0., 8.)
    print('airfield', len(stands), 'stands')
