# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Wild land for any world: wild(w, mission, climate). Uses the map's own picture (where it is dark or green), its slope and its water.
Keeps clear of all that the game has put there: the whole ground plan of its buildings and bases, and 55 m round every tank and vehicle."""
import json
exec(open(os.path.join(here, '..', 'worlds', 'city.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'coast.py')).read())
WILD = dict(  # rock colour, moss on it, tree (fir, snowfir, dead, birch, none), how many of each
    snow=dict(rock=(.20, .205, .215), moss=0., tree='snowfir', trees=8000, crags=420, stones=900, scrub=0, huts=3, ruins=0, high=.62),
    green=dict(rock=(.20, .205, .195), moss=.5, tree='fir', trees=8000, crags=380, stones=900, scrub=700, huts=4, ruins=0, high=.70),
    tundra=dict(rock=(.21, .205, .195), moss=.35, tree='birch', trees=2500, crags=140, stones=1500, scrub=1500, huts=5, ruins=0, high=1.),
    burnt=dict(rock=(.115, .095, .085), moss=0., tree='dead', trees=3000, crags=480, stones=1500, scrub=0, huts=0, ruins=120, high=1.),
    city=dict(rock=(.26, .25, .235), moss=0., tree='dead', trees=1800, crags=0, stones=0, scrub=350, huts=0, ruins=320, high=1.),
    canyon=dict(rock=(.135, .125, .110), moss=.35, tree='fir', trees=19000, crags=1300, stones=2600, scrub=1500, huts=0, ruins=0, high=1.),
    ice=dict(rock=(.50, .57, .62), moss=0., tree='none', trees=0, crags=520, stones=1700, scrub=0, huts=0, ruins=0, high=1.))


def fir(k, rng, high, snow):
    """a conifer: trunk and ragged skirts of branches, snow on what faces up"""
    n, seg = ((6, 9), (4, 7), (3, 5))[k.level]; k.pipe((0, -.6, 0), (0, high * .5, 0), .018 * high, BARK, 5); wide = high * rng.uniform(.19, .27); lean = rng.normal(0, .015, 2) * high
    for i in range(n):
        f = i / n; y0, y1 = high * (.10 + .80 * f), high * min(.10 + .80 * f + 1.55 / n * .62 + .10, 1.02); r = wide * (1 - f) ** .8 + .02 * high; a0 = rng.uniform(0, 6.283); c0 = np.array([lean[0] * f, 0, lean[1] * f])
        ring = [c0 + np.array([math.cos(j * 6.283 / seg + a0) * (q := r * rng.uniform(.72, 1.18)), y0 - rng.uniform(0, .05) * high, math.sin(j * 6.283 / seg + a0) * q]) for j in range(seg)]; top = c0 + np.array([0, y1, 0]); green = np.array((.040, .066, .040) if snow else (.066, .105, .050)) * rng.uniform(.8, 1.25)
        for j in range(seg):
            a, b = ring[j], ring[(j + 1) % seg]; m = (a + b) / 2 + np.array([0, .035 * high, 0]); m = c0 + (m - c0) * np.array([.72, 1, .72])
            for t in ((a, m, top), (m, b, top)):
                nn = sum(t) / 3 - c0 - np.array([0, y0 - r * .5, 0]); white = snow and rng.random() < .40; k.tris([list(t)], nn / np.linalg.norm(nn), (.56, .59, .62) if white else green * rng.uniform(.8, 1.2), THIN, 0)


def dead(k, rng, high, colour=(.045, .038, .034)):
    """a burnt or bare tree"""
    p = np.array([0, -.5, 0]); d = np.array([rng.normal(0, .07), 1, rng.normal(0, .07)]); pts = [p]
    for i in range(4): p = p + d * high * .27; d = d + np.array([rng.normal(0, .13), 0, rng.normal(0, .13)]); pts.append(p)
    for i, (a, b) in enumerate(zip(pts, pts[1:])): k.pipe(a, b, high * (.024, .018, .012, .006)[i], colour, 5)
    for j in range((9, 5, 2)[k.level]): i = int(rng.integers(1, 4)); a = pts[i] + (pts[i + 1] - pts[i]) * rng.random(); t = rng.uniform(0, 6.283); L = high * rng.uniform(.14, .32) * (1.15 - i * .2); b = a + np.array([math.cos(t) * L, L * rng.uniform(.25, .9), math.sin(t) * L]); k.pipe(a, b, high * .007, colour, 4)


def birch(k, rng, high):
    k.pipe((0, -.4, 0), (rng.normal(0, .06) * high, high * .8, 0), .02 * high, (.42, .41, .37), 5)
    for j in range((5, 3, 2)[k.level]): k.bush(rng.normal(0, .12) * high, high * rng.uniform(.38, .72), rng.normal(0, .12) * high, high * rng.uniform(.22, .32), rng, (.19, .175, .075))


def ruin(k, rng, style):
    """what is left of a house: its walls, broken down toward one corner, with window holes, a piece of floor, a heap inside"""
    a, b = rng.uniform(7, 11), rng.uniform(5.5, 8); wall = np.array((.46, .43, .38) if style == 'city' else (.27, .235, .215)); full = 3.2 * int(rng.integers(2, 5 if style == 'city' else 3)); fallen = rng.uniform(0, 6.283); gone = int(rng.integers(5))
    def left(x, z): return full * np.clip(.62 - .75 * math.cos(math.atan2(z / b, x / a) - fallen) + rng.normal(0, .05), .12, 1.)
    for side, (x, z, turn, long) in enumerate(((0, -b, 0, a), (a, 0, 1.571, b), (0, b, 0, a), (-a, 0, 1.571, b))):
        if side == gone: continue
        n = max(3, int(round(long * 2 / 1.7))) | 1
        for i in range(n):
            u = ((i + .5) / n - .5) * 2 * long; px, pz = x + math.cos(turn) * u, z - math.sin(turn) * u; w_ = 2 * long / n + .02; h = left(px, pz)
            if i % 2 == 0 or k.level == 2: k.block(px, -1, pz, w_, h + 1, .5, wall, turn=turn); continue
            for floor in range(int(full / 3.2) + 1):  # under each window, and over it
                y = floor * 3.2; lo, hi = (y - (1.0 if not floor else 1.0)), min(h, y + 1.0)
                if hi > lo and h > y - 1.: k.block(px, lo, pz, w_, hi - lo, .5, wall * .97, turn=turn)
    if full > 6: t = fallen + math.pi; k.block(math.cos(t) * a * .55, 3.1, math.sin(t) * b * .5, a * .8, .3, b * .9, wall * .8)
    for _ in range((22, 10, 4)[k.level]): t, r = fallen + rng.normal(0, .8), rng.uniform(.2, 1.1); s = rng.uniform(.6, 2.2); k.block(math.cos(t) * a * r, -.5, math.sin(t) * b * r, s * 1.5, s * rng.uniform(.5, .9), s, wall * rng.uniform(.65, 1.), turn=rng.uniform(0, 3))


def floes(k, rng, r):
    """a pressure ridge: slabs of ice pushed over each other"""
    for _ in range((9, 6, 4)[k.level]):
        a, d = rng.uniform(0, 6.283), rng.uniform(0, r * .7); s = r * rng.uniform(.3, .62); t = rng.uniform(.2, .65); u = np.array([math.cos(a), 0, math.sin(a)]); up = np.array([-u[0] * math.sin(t), math.cos(t), -u[2] * math.sin(t)]); x = np.array([u[0] * math.cos(t), math.sin(t), u[2] * math.cos(t)])
        k.box((math.cos(a) * d * .6 + rng.normal(0, r * .2), s * .25, math.sin(a) * d * .6 + rng.normal(0, r * .2)), (s * 1.7, s * .32, s * 1.3), np.array((.52, .60, .66)) * rng.uniform(.88, 1.15), SOLID, 0, x=x, y=up, cell=14.)


def spread(mask, steps):
    m = mask.copy()
    for _ in range(steps): n = m.copy(); n[1:] |= m[:-1]; n[:-1] |= m[1:]; n[:, 1:] |= m[:, :-1]; n[:, :-1] |= m[:, 1:]; m = n
    return m


def wild(w, mission, climate, seed=None, **more):
    global SLATE
    q = dict(WILD[climate], **more); SLATE = q['rock']; rng = np.random.default_rng(seed or 7000 + mission); d = np.load(os.path.join(os.path.dirname(HOUSES), 'photo.npz')); pic = d['pic'].astype(float); N = 1280; at = lambda v: ((v[1] + rng.random()) * 16, (v[0] + rng.random()) * 16)
    f = os.path.join(here, '..', '..', 'textures', 'remaster', 'looks', f'water{mission:02}.bin'); wet = np.zeros((N, N), bool)
    if os.path.exists(f) and q.get('water', True): b = np.fromfile(f, np.uint8).reshape(-1, 3).astype(int); wet = np.repeat(b[:, 0], b[:, 1] + 256 * b[:, 2]).reshape(N, N) > 100
    g = (np.arange(N) + .5) / 4; i = np.clip(g.astype(int), 0, 319); fr = g - i; L = w.land; up = (L[i][:, i] * (1 - fr)[None] + L[i][:, i + 1] * fr[None]) * (1 - fr)[:, None] + (L[i + 1][:, i] * (1 - fr)[None] + L[i + 1][:, i + 1] * fr[None]) * fr[:, None]
    gy, gx = np.gradient(up, 16.); steep = np.hypot(gx, gy); light = pic.mean(2); mid = np.median(light); soft = lambda a, n: a if not n else soft((a + np.roll(a, 1, 0) + np.roll(a, -1, 0) + np.roll(a, 1, 1) + np.roll(a, -1, 1)) / 5, n - 1); light = soft(light, 3)
    # The game's own: every triangle of its buildings by its ground plan, vehicles by a circle.
    busy = np.zeros((N, N), bool)
    for body in w.bodies:
        for t in w.tris_on_map(body)[:, :, [0, 2]] / 16:
            lo, hi = np.floor(t.min(0)).astype(int), np.ceil(t.max(0)).astype(int); lo, hi = np.clip(lo, 0, N - 1), np.clip(hi, 1, N)
            if (hi - lo).max() < 3: busy[lo[1]:hi[1], lo[0]:hi[0]] = True; continue
            X, Z = np.meshgrid(np.arange(lo[0], hi[0]) + .5, np.arange(lo[1], hi[1]) + .5); a, b, c = t; D = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
            if abs(D) < 1e-6: continue
            u = ((X - a[0]) * (c[1] - a[1]) - (Z - a[1]) * (c[0] - a[0])) / D; v = ((b[0] - a[0]) * (Z - a[1]) - (b[1] - a[1]) * (X - a[0])) / D; busy[lo[1]:hi[1], lo[0]:hi[0]] |= (u >= -.05) & (v >= -.05) & (u + v <= 1.1)
    near_ = busy.copy(); busy = spread(busy, 2 if climate != 'city' else 1); yy, xx = np.mgrid[0:N, 0:N]
    for x, z, _, h in d['at']:
        if not (0 <= x < 20480 and 0 <= z < 20480): continue
        a, b = int(z / 16), int(x / 16); s = slice(max(a - 5, 0), a + 6), slice(max(b - 5, 0), b + 6); busy[s] |= np.hypot((xx[s] + .5) * 16 - x, (yy[s] + .5) * 16 - z) < 55
    edge = np.zeros((N, N), bool); edge[2:-2, 2:-2] = True; dry = ~spread(wet, 1) & ~busy & edge; print('busy %.1f%% wet %.1f%% steep>.7 %.1f%%' % (busy.mean() * 100, wet.mean() * 100, (steep > .7).mean() * 100))
    wave = lambda s: sum(np.sin(xx * math.cos(a) * s + yy * math.sin(a) * s + p) for a, p in rng.uniform(0, 6.283, (6, 2))) / 2.4
    if climate == 'canyon':
        # One flies along the bottom: what counts is the foot of the walls and the rim above them, not the high land behind. The middle of the bottom stays empty.
        floor = up < 6; foot = spread(~floor, 3) & (up < 70); rim = spread(up < 200, 16) & (up > 230); near_way = foot * 1. + rim * .6 + .002; dry &= (up > q.get('shore', 1.5)) & (steep < 1.1)  # nothing stuck to the walls
        if q.get('river'):  # a river over the whole bottom, up to this height: only the rim, and only where it is level all round, never at the very edge
            near_way = rim * 1.; dry &= (up > q['river'] + 25) & ~spread(steep > .5, 2)
        else: dry &= ~(spread(steep > .5, 1) & (up > 150))  # dry bottom (12): the foot of the walls too, but nothing on the very edge of the rim
    else: near_way = 1.
    def drawn(x, z):
        """the ground as the game draws it: each square of 64 m is cut from its corner (1, 0) to (0, 1), all 3196 triangles seen in mission 12 (tests/tris.py)"""
        a, b = np.clip(np.asarray(z) / 64, 0, 319.999), np.clip(np.asarray(x) / 64, 0, 319.999); i, j = a.astype(int), b.astype(int); a, b = a - i, b - j; p, q_, s_, t_ = L[i, j], L[i, j + 1], L[i + 1, j], L[i + 1, j + 1]
        return np.where(a + b < 1, p + (q_ - p) * b + (s_ - p) * a, t_ + (s_ - t_) * (1 - b) + (q_ - t_) * (1 - a))
    def low(x, z, r=0.):
        """the lowest ground under a thing of that radius"""
        t = np.arange(16) * .3927; return float(min(drawn(x + np.cos(t) * r, z + np.sin(t) * r).min(), drawn(x, z)))
    feet_ = {}
    def crag_on(x, z, r):
        """a rock on a slope: so deep that its whole foot, as wide as it really is, is in the ground; none where little of it would be left to see"""
        j = int(rng.integers(7)); yaw, squash = rng.uniform(0, 6.283), rng.uniform(.65, 1.15)
        if j not in feet_:
            k = Kit(0); crag(k, np.random.default_rng(900 + j), 1., (.9, 1.4, .7, 1.1, 1.8, .6, 1.0)[j], 0., foot=.45); v = np.concatenate([q.reshape(-1, 3) for q in k.p]); feet_[j] = v[v[:, 1] < v[:, 1].min() + .12 * np.ptp(v[:, 1])], v[:, 1].max()
        v, top = feet_[j]; c, s = math.cos(yaw), math.sin(yaw); y = float((drawn(x + (v[:, 0] * c + v[:, 2] * s) * r, z + (v[:, 2] * c - v[:, 0] * s) * r) - v[:, 1] * squash * r).min()) - .04 * r
        if y + top * squash * r > float(drawn(x, z)) + .35 * top * squash * r: 
            w.place(f'crag{j}', x, z, y, yaw, r, squash, tint(), ring=r * 1.65)
            if r > 4:  # what broke off it lies round its foot
                for a in rng.uniform(0, 6.283, int(rng.integers(3, 6))): crag_on(x + math.cos(a) * r * 1.5, z + math.sin(a) * r * 1.5, r * rng.uniform(.10, .26))
    river = climate == 'canyon'  # walls: by the lowest ground under the whole thing, or it hangs in the air
    groves = wave(.045) + .8 * wave(.13); taken = set(); w.feet = []
    def take(x, z, r):  # squares of 4 m: no two things in one another
        c = [(int(x // 4) + a, int(z // 4) + b) for a in range(-int(r // 4), int(r // 4) + 1) for b in range(-int(r // 4), int(r // 4) + 1)]
        if any(v in taken for v in c): return False
        taken.update(c); return True
    tint = lambda a=.85, b=1.12: (v := rng.uniform(a, b), v, v)
    def fill(want, chance, one, r):
        cells = np.argwhere(chance > 0); p = chance[chance > 0].astype(float); made = 0
        if not len(cells): return 0
        for v in cells[rng.choice(len(cells), min(len(cells), want * 2), replace=False, p=p / p.sum())]:
            if made >= want: break
            x, z = at(v); rr = r() if callable(r) else r
            if take(x, z, rr): one(x, z, rr); made += 1
        return made
    J = lambda name, n: f'{name}{rng.integers(n)}'
    if q['crags'] or q['stones']:
        for j in range(7): w.kind(f'crag{j}', lambda l, j=j: (k := Kit(l), crag(k, np.random.default_rng(900 + j), 1., (.9, 1.4, .7, 1.1, 1.8, .6, 1.0)[j], q['moss'] * (1. if j % 2 else .5), made=q.get('made'), foot=.45 if climate == 'canyon' else 0.))[0])
    if climate == 'ice':
        for j in range(5): w.kind(f'floe{j}', lambda l, j=j: (k := Kit(l), floes(k, np.random.default_rng(960 + j), 1.))[0])
    T = q['tree']
    if T != 'none':
        for j in range(5): w.kind(f'tree{j}', lambda l, j=j: (k := Kit(l), dict(fir=lambda r: fir(k, r, 14., False), snowfir=lambda r: fir(k, r, 14., True), dead=lambda r: dead(k, r, 10.), birch=lambda r: birch(k, r, 4.5))[T](np.random.default_rng(930 + j)))[0])
    if q['scrub']:
        for j in range(3):
            def scrub(l, j=j):
                k, r = Kit(l), np.random.default_rng(940 + j)
                for _ in range((9, 6, 3)[l]): a, e = r.uniform(0, 6.283), r.uniform(0, 7); k.bush(math.cos(a) * e, -.3, math.sin(a) * e, r.uniform(.8, 2.) * (1, 1.15, 1.5)[l], r, (.13, .125, .06) if climate == 'tundra' else (.10, .10, .055) if climate == 'city' else (.075, .10, .045))
                return k
            w.kind(f'scrub{j}', scrub)
    # Houses first: gentle ground by the edge of a wood; then ruins; rocks on the slopes, stones below them; woods; scrub.
    if q['huts']:
        for j in range(3): w.kind(f'house{j}', lambda l, j=j: (k := Kit(l), gable(k, 0, 0, 0, (10, 8, 12)[j], (6.5, 6, 7)[j], (3., 2.8, 3.2)[j], (3., 2.8, 3.3)[j], ((.22, .15, .10), (.30, .285, .255), (.20, .07, .05))[j], ((.64, .67, .70) if climate == 'snow' else SLATEROOF)))[0])
        good = np.argwhere(dry & (steep < .14) & ~spread(near_, 40)); towns = []
        for v in good[rng.permutation(len(good))] if len(good) else []:
            x, z = at(v)
            if len(towns) >= q['huts']: break
            if any(math.hypot(x - a, z - b) < 2600 for a, b in towns) or not (1200 < x < 19200 and 1200 < z < 19200): continue
            t, made = rng.uniform(0, 6.283), 0
            for _ in range(120):
                hx, hz = x + rng.normal(0, 45), z + rng.normal(0, 45); a, b = int(hz / 16), int(hx / 16)
                if made < 8 and dry[a, b] and steep[a, b] < .22 and take(hx, hz, 16): w.place(J('house', 3), hx, hz, min(w.height(hx + p, hz + s) for p, s in ((6, 0), (-6, 0), (0, 6), (0, -6))) + .2, t + rng.normal(0, .3) + (1.571 if rng.random() < .35 else 0), tint=tint(), ring=9.); made += 1
            if made > 2: towns.append((x, z)); print('hamlet', round(x), round(z), made)
    if q['ruins']:
        for j in range(6): w.kind(f'ruin{j}', lambda l, j=j: (k := Kit(l), ruin(k, np.random.default_rng(970 + j), climate))[0])
        base = dry & (steep < .25); chance = base * (spread(near_, 9) * 6. + .15) if climate == 'city' else base * np.clip(groves - .4, 0, 9)
        made = groups = 0; cells = np.argwhere(chance > 0); p = chance[chance > 0].astype(float); mids = []
        for v in cells[rng.choice(len(cells), min(len(cells), 400), replace=False, p=p / p.sum())]:  # quarters and villages: both sides of two or three streets
            if made >= q['ruins']: break
            x0, z0 = at(v)
            if any(math.hypot(x0 - a, z0 - b) < 500 for a, b in mids): continue
            t = rng.uniform(0, 6.283); u, v_ = np.array([math.cos(t), math.sin(t)]), np.array([-math.sin(t), math.cos(t)]); here_ = 0
            for row in range(int(rng.integers(2, 5))):
                for i in range(int(rng.integers(5, 9))):
                    if rng.random() < .2: continue
                    x, z = np.array([x0, z0]) + u * (i * 31 + rng.normal(0, 2)) + v_ * (row // 2 * 78 + row % 2 * 30 + rng.normal(0, 2)); a, b = int(z / 16), int(x / 16)
                    if 2 < a < N - 2 and 2 < b < N - 2 and dry[a, b] and steep[a, b] < .25 and take(x, z, 12): w.place(J('ruin', 6), x, z, min(w.height(x + p_, z + s_) for p_, s_ in ((8, 0), (-8, 0), (0, 8), (0, -8))), math.pi * int(rng.integers(2)) - t + rng.normal(0, .04), rng.uniform(.8, 1.15), tint=tint(), ring=11.); made += 1; here_ += 1
            if here_: mids.append((x0, z0))
        print('ruins', made, 'in', len(mids), 'places'); json.dump(mids, open(os.path.join(os.path.dirname(HOUSES), 'ruins.json'), 'w'))
    if climate == 'ice':
        near_water = spread(wet, 4) & ~wet; chance = dry * (steep < .5) * (near_water * 1.5 + np.clip(groves, 0, 9) * .6 + .02)
        print('ridges', fill(q['crags'], chance, lambda x, z, r: w.place(J('floe', 5), x, z, None, rng.uniform(0, 6.283), r, rng.uniform(.6, 1.1), tint(.9, 1.), ring=r), lambda: rng.uniform(4, 13)), 'blocks', fill(q['stones'], chance, lambda x, z, r: w.place(J('floe', 5) if rng.random() < .6 else J('crag', 7), x, z, None, rng.uniform(0, 6.283), r, rng.uniform(.6, 1.), tint(.9, 1.), ring=r), lambda: rng.uniform(1., 3.4)))
    else:
        rocky = dry * (np.clip((steep - .18) * 3, 0, 1.5) + np.clip(groves - 1., 0, 1) * .35 + .01) * near_way
        put = crag_on if river else lambda x, z, r: w.place(J('crag', 7), x, z, w.height(x, z) - r * (.12 + .5 * min(steep[int(z / 16), int(x / 16)], .6)), rng.uniform(0, 6.283), r, rng.uniform(.65, 1.15), tint(), ring=r * 1.05)
        if q['crags']: print('crags', fill(q['crags'], rocky, put, lambda: (4 + 13 * rng.random() ** 2.2) * (1.5 if climate == 'canyon' else 1.)), 'stones', fill(q['stones'], rocky + dry * .05 * near_way, put, lambda: rng.uniform(.9, 3.4)))
    if q['trees']:
        line = np.quantile(up[dry], q['high']) if q['high'] < 1 else 1e9
        wood = dry * (steep < .75) * (up < line) * np.clip(groves + (.7 if climate == 'city' else .2) + np.clip((mid - light) / 30, -1., 1.) * (climate in ('snow', 'green')), 0, 3) ** 2 * near_way
        # Woods: groves of 30 to 120 round chosen middles, most of them where one flies: near the game's objects and the hamlets.
        high = dict(fir=(.6, 1.35), snowfir=(.6, 1.35), dead=(.5, 1.2), birch=(.6, 1.2))[T]; made = 0; seen = np.full((N, N), 1e9)
        for x, z in [(p[0], p[1]) for p in d['at'] if 0 <= p[0] < 20480 and 0 <= p[1] < 20480] + (towns if q['huts'] else []): seen = np.minimum(seen, np.hypot((xx + .5) * 16 - x, (yy + .5) * 16 - z))
        p = (wood * (1. if climate == 'canyon' else .12 + np.exp(-seen / 1900.))).ravel(); mids = rng.choice(N * N, 500, replace=False, p=p / p.sum()) if (p > 0).sum() > 500 else []
        for v in mids:
            x0, z0 = at(divmod(int(v), N)); n = int(rng.integers(30, 120)); wide = 4.6 * math.sqrt(n) * (1.5 if T in ('birch', 'dead') else 1.)
            for _ in range(n):
                x, z = x0 + rng.normal(0, wide), z0 + rng.normal(0, wide * .7); a, b = int(z / 16), int(x / 16)
                if made < q['trees'] and 0 <= a < N and 0 <= b < N and dry[a, b] and steep[a, b] < .8 and up[a, b] < line and take(x, z, 3): w.place(J('tree', 5), x, z, low(x, z, 1.) if river else None, rng.uniform(0, 6.283), rng.uniform(*high), rng.uniform(.85, 1.15), tint(.8, 1.), ring=2.); made += 1
        print('trees', made)
    if q['scrub']: print('scrub', fill(q['scrub'], dry * (steep < .6) * np.clip(groves + 1., 0, 2) * near_way, lambda x, z, r: w.place(J('scrub', 3), x, z, low(x, z, 6.) if river else None, rng.uniform(0, 6.283), rng.uniform(.6, 1.3), 1., tint(.8, 1.)), 5))
