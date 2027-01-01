# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 4: the round fortress in the canyon. Its middle (pieces 44..47: the tower, the pipes and the tanks) is the main target; the game takes it
away whole and leaves flat stumps of one colour, so there is a wreck that is seen from then on."""
MARK = '3d3daeb8e7'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
MIDDLE = (44, 45, 46, 47); SOOT, CHAR, BURNT, RUST = (.035, .032, .03), (.075, .066, .058), (.15, .125, .105), (.23, .115, .055)
def mix(a, b, k): return tuple(np.array(a) * (1 - k) + np.array(b) * k)
def torn(s, rng, x, up, ahead, r, n, high, thick, lean):
    """what is left of a round steel wall: plates of uneven height, ragged on top, some bent outward"""
    h = [high(k / n) for k in range(n + 1)]; h[n] = h[0]; out = rng.uniform(-.2, 1., n + 1) * lean; out[n] = out[0]
    at = lambda k, y, q: f(x + math.cos(k / n * 6.2832) * q, up + y, ahead + math.sin(k / n * 6.2832) * q)
    for k in range(n):
        a, b = h[k] * rng.uniform(.75, 1.1), h[k + 1] * rng.uniform(.75, 1.1)
        if max(a, b) < thick * 2: continue
        s.hexa([at(k, -1., r - thick), at(k + 1, -1., r - thick), at(k + 1, -1., r), at(k, -1., r)], [at(k, a, r - thick + out[k] * a), at(k + 1, b, r - thick + out[k + 1] * b), at(k + 1, b, r + out[k + 1] * b), at(k, a, r + out[k] * a)],
               mix(CHAR, RUST, rng.uniform(0, .75) ** 1.5), SOLID, 0, 3.)
def floor(s, rng, x, up, ahead, rows, n, rough, colour):
    """burnt ground, uneven: rows of (radius, height), from the rim (which hangs over the edge of what is below) to the middle"""
    p = []
    for i, (r, y) in enumerate(rows):
        a = np.arange(n) / n * 6.2832; e = rng.uniform(0, 1, n) * (rough if 1 < i < len(rows) - 1 else 0.); ring = np.stack([x + np.cos(a) * r, up + y + e, -(ahead + np.sin(a) * r)], -1); p.append(np.concatenate([ring, ring[:1]]))
    for a, b in zip(p[:-1], p[1:]):
        for k in range(n):
            for t in ((a[k], a[k + 1], b[k + 1]), (a[k], b[k + 1], b[k])):
                c = np.cross(t[1] - t[0], t[2] - t[0]); l = np.linalg.norm(c)
                if l < 1e-6: continue
                c /= l; c = -c if c @ (sum(t) / 3 - np.array([x, up - 40., -ahead])) < 0 else c; s.tris([t], c, mix(SOOT, colour, rng.uniform(0, 1)), SOLID, 0)
def wreck(level):
    s = Kit(level); rng = np.random.default_rng(4); X, UP, AHEAD = 0., 22.8, 32.; few = (1, 2, 4)[level]
    floor(s, rng, X, UP, AHEAD, [(32.8, -1.8), (32.8, 1.9), (30., 2.1), (24., 1.9), (18., 2.1), (12., 2.6), (6., 3.2), (.01, 3.6)], (36, 18, 12)[level], 1.1, BURNT)
    wave = rng.uniform(0, 6.28, 4); high = lambda q: max(0., 5. + 4. * math.sin(6.2832 * 2 * q + wave[0]) + 2.6 * math.sin(6.2832 * 5 * q + wave[1]) + 1.8 * math.sin(6.2832 * 9 * q + wave[2]))
    torn(s, rng, X, UP, AHEAD, 29.5, (40, 20, 10)[level], high, .6, .22)
    for k in range(0, 11, few):  # girders of the shell, bent inward and broken off
        a = k / 11 * 6.2832 + rng.uniform(-.2, .2); l = rng.uniform(7, 17); d = np.array([math.cos(a), math.sin(a)]); q = [f(X + d[0] * r, UP + y, AHEAD + d[1] * r) for r, y in ((28.6, 0), (27.6, l * .6), (24.5, l * .95), (20.5, l * rng.uniform(.75, 1.)))]
        for u, v in zip(q[:-1], q[1:]): s.pipe(u, v, .42, mix(CHAR, RUST, rng.uniform(.1, .8)), 6, METAL)
    for k in range(0, 60, few):  # slabs and plates on the heap
        a, r = rng.uniform(0, 6.2832), 27 * math.sqrt(rng.uniform(.03, 1.)); b = rng.uniform(1.6, 5.5); t = rng.uniform(-.5, .5, 2)
        s.slab(f(X + math.cos(a) * r, UP + 2.4 + (1 - r / 27) * 1.4, AHEAD + math.sin(a) * r), (b, rng.uniform(.4, 1.3), b * rng.uniform(.4, 1.)), mix(CHAR, (BURNT, RUST, CONCRETE)[k % 3], rng.uniform(.1, .8)), x=(math.cos(a * 7), t[0], math.sin(a * 7)), y=(t[1], 1, t[0]))
    for a, r, l, tilt, w in ((.7, 17, 13, .9, 2.6), (2.5, 19, 10, 1.15, 3.), (4.2, 16, 15, .8, 2.2), (5.5, 21, 8, .5, 2.8)):  # the pipes, broken off
        way = f(math.cos(a) * math.sin(tilt), math.cos(tilt), math.sin(a) * math.sin(tilt)); s.turned(f(X + math.cos(a) * r, UP - 1., AHEAD + math.sin(a) * r), way, [(0, w), (l, w * 1.04), (l, w * .86), (1.6, w * .84)], mix(CHAR, RUST, .45), SOLID, 0, (14, 8, 6)[level])
    for x, ahead, up in [(e * 39.45, z, 36.2) for e in (-1, 1) for z in (9.5, 24.7, 39.6, 55.2)] + [(e * 31.45, z, 19.5) for e in (-1, 1) for z in (14., 50.)]:  # the stumps of the tanks
        floor(s, rng, x, up, ahead, [(5.7, -1.6), (5.7, 1.7), (4.6, 1.9), (2.4, 1.7), (.01, 2.)], (14, 10, 8)[level], .3, CHAR); q = rng.uniform(0, 6.28, 2)
        torn(s, rng, x, up, ahead, 5.35, (14, 10, 6)[level], lambda t: max(2., 3.8 + 1.7 * math.sin(6.2832 * 2 * t + q[0]) + 1. * math.sin(6.2832 * 5 * t + q[1])), .3, .16)
        for k in range(0, 4, few):
            a = rng.uniform(0, 6.28); s.slab(f(x + math.cos(a) * 2.6, up + 2.2, ahead + math.sin(a) * 2.6), (rng.uniform(1.2, 3), .5, rng.uniform(1, 2)), mix(CHAR, RUST, rng.uniform(0, .7)), x=(math.cos(a), .35, math.sin(a)))
    return s
def build(t):
    for p in t.face: print('PIECE', p, dress(t, p, 'army', tone=((.50, .40, .32), (.40, .31, .25))))
    print('TOPS', [t.top(x, z, [48]) for x, z in ((1, 32), (20, 32), (39, 10), (-39, 40), (31, 14.5))]); t.part(48, wreck, MIDDLE)
