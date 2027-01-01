# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Building kit: photographed materials (models/pack_materials.py) and parts that make a house: walls with real windows, doors, roofs with machinery. exec'd by a plan; metres, y up.
A colour is the mean colour of the thing: the photograph brings only its own pattern. S(name): solid, T(name): thin (one flies through)."""
_M = {n: k for k, n in enumerate('boards panels floor ribbed wornribbed profile painted chequer rust brick plaster stained smooth rough'.split())}
S, T, PANE = (lambda n: 32 + _M[n]), (lambda n: 80 + _M[n]), 48
CREAM, PALE, SANDY, WARMGREY, COOL, OLIVE_, TAN, SLATE = (.62, .56, .46), (.66, .62, .56), (.55, .46, .35), (.47, .44, .40), (.33, .35, .36), (.20, .22, .16), (.40, .33, .24), (.16, .18, .20)
GLASS_, BLACK_, RUSTY, SIGNAL, HAZARD = (.05, .07, .08), (.05, .05, .052), (.30, .17, .10), (.45, .08, .05), (.62, .43, .06)
vary = lambda c, rng, a=.08: tuple(np.clip(np.array(c) * rng.uniform(1 - a, 1 + a) * rng.uniform(1 - a / 3, 1 + a / 3, 3), 0, 1))


class Wall:
    """a straight wall: from a to b along the ground (x, z), foot y; its outside is to the right of the way a -> b"""
    def __init__(s, k, a, b, y=0.):
        s.k, s.a = k, np.array([a[0], y, a[1]], float); d = np.array([b[0] - a[0], 0, b[1] - a[1]], float); s.wide = np.linalg.norm(d); s.u = d / s.wide; s.o = np.array([-s.u[2], 0, s.u[0]])
    def put(s, u0, u1, y0, y1, out0, out1, colour, made):
        """a box: along the wall, up, and out of it"""
        if u1 - u0 < .02 or y1 - y0 < .02: return
        s.k.box(s.a + s.u * (u0 + u1) / 2 + s.o * (out0 + out1) / 2 + np.array([0, (y0 + y1) / 2, 0]), (u1 - u0, y1 - y0, abs(out1 - out0)), colour, made, 0, x=s.u, cell=9.)
    def plate(s, u0, u1, y0, y1, out, colour, made):
        p = lambda u, y: s.a + s.u * u + s.o * out + np.array([0, y, 0]); s.k.tris([[p(u0, y0), p(u1, y0), p(u1, y1)], [p(u0, y0), p(u1, y1), p(u0, y1)]], s.o, colour, made, 0)

    def windows(s, rng, high, floors, colour, made, bay=3.4, frame=PALE, first=1.1, tall=1.55, wide=2., door=None, thick=.4, machines=.25, foot=None):
        """storeys of windows set into the wall; door: number of the bay with the entrance"""
        k, n = s.k, max(1, int(s.wide / bay)); bay = s.wide / n; storey = high / floors; near_ = k.level == 0
        if k.level == 2: s.put(0, s.wide, 0, high, -thick, 0, colour, made); [s.plate(.8, s.wide - .8, f * storey + first, f * storey + first + tall, .03, GLASS_, PANE) for f in range(floors)]; return
        s.put(0, s.wide, 0, high, -thick - .1, -thick, colour, made)  # the back of the recesses
        for f in range(floors):
            y = f * storey; w0, w1 = (bay - wide) / 2, (bay + wide) / 2; s.put(0, s.wide, y, y + first, -thick, 0, foot if foot and f == 0 else colour, made); s.put(0, s.wide, y + first + tall, y + storey, -thick, 0, colour, made)
            for i in range(n):
                u = i * bay; s.put(u, u + w0, y + first, y + first + tall, -thick, 0, colour, made); s.put(u + w1, u + bay, y + first, y + first + tall, -thick, 0, colour, made)
                if door == i and f == 0: continue
                lit = rng.random(); s.plate(u + w0, u + w1, y + first, y + first + tall, -thick * .7, (.50, .36, .18) if lit < .10 else vary(GLASS_, rng, .3), PANE)
                if .10 < lit < .4: s.plate(u + w0, u + w1, y + first + tall * rng.uniform(.3, .8), y + first + tall, -thick * .65, vary((.42, .40, .35), rng), T('smooth'))  # a blind
                if near_:
                    s.put(u + w0 - .08, u + w1 + .08, y + first - .1, y + first, -.05, .14, frame, T('smooth')); s.put(u + (w0 + w1) / 2 - .04, u + (w0 + w1) / 2 + .04, y + first, y + first + tall, -thick * .7, -thick * .45, frame, T('smooth'))
                    s.put(u + w0, u + w1, y + first + tall * .68, y + first + tall * .68 + .07, -thick * .7, -thick * .45, frame, T('smooth'))
                if rng.random() < machines: c = u + w0 + rng.uniform(0, wide - .9); s.put(c, c + .9, y + first - .85, y + first - .2, .02, .42, vary((.46, .45, .42), rng), T('smooth')); near_ and s.plate(c + .1, c + .8, y + first - .8, y + first - .25, .43, BLACK_, T('smooth'))
            if f: s.put(0, s.wide, y - .12, y + .12, 0, .1, vary(colour, rng, .05), made)
        if door is not None: s.door(door * bay + bay / 2, 1.9, 2.5, rng)
        for u in np.arange(.25, s.wide, 11.) if near_ else ():
            p = s.a + s.u * u + s.o * .14; k.pipe(p, p + np.array([0, high, 0]), .07, vary((.30, .29, .27), rng), 5)
    def door(s, u, wide, high, rng, colour=SLATE):
        s.put(u - wide / 2 - .15, u + wide / 2 + .15, 0, high + .2, 0, .08, PALE, T('smooth')); s.put(u - wide / 2, u + wide / 2, 0, high, .08, .14, colour, T('painted')); s.put(u - wide / 2 - .7, u + wide / 2 + .7, high + .35, high + .5, 0, 1.5, WARMGREY, T('smooth')); s.put(u - wide, u + wide, 0, .16, 0, 1.6, WARMGREY, S('floor'))
        if s.k.level == 0: q = s.a + s.u * u + s.o * .5 + np.array([0, high + .25, 0]); s.k.lamp(*q, .09, (1., .8, .5))
    def shutter(s, u, wide, high, colour, up=0.):
        """a rolling gate, open by the share `up`"""
        s.put(u - wide / 2 - .3, u - wide / 2, 0, high + .3, 0, .25, WARMGREY, T('smooth')); s.put(u + wide / 2, u + wide / 2 + .3, 0, high + .3, 0, .25, WARMGREY, T('smooth')); s.put(u - wide / 2 - .3, u + wide / 2 + .3, high, high + .7, 0, .5, vary(colour, np.random.default_rng(int(u * 9)), .1), T('smooth'))
        s.plate(u - wide / 2, u + wide / 2, 0, high, .04, BLACK_, T('smooth')); s.put(u - wide / 2, u + wide / 2, high * up, high, .06, .14, colour, T('profile'))


def footing(k, a, b, gaps=(), out=.5, high=.28):
    """the concrete kerb a wall stands in, from a to b (x, z; its outside to the right of a -> b), poured in lengths; gaps: (u, half width) left open, for doors"""
    w = Wall(k, a, b); at = 0.; rng = np.random.default_rng(int(abs(a[0] * 7 + a[1] * 3 + b[0])))
    for u0, u1 in [(g - h, g + h) for g, h in sorted(gaps)] + [(w.wide + out, None)]:
        n = max(1, round((u0 - at) / 6.)) if k.level == 0 else 1
        for i in range(n if u0 > at else 0): w.put(at + (u0 - at) * i / n + .015, at + (u0 - at) * (i + 1) / n - .015, 0, high, -.1, out, vary((.40, .375, .34), rng, .08), T('floor'))
        at = u1


def machinery(k, x0, x1, z0, z1, y, rng, busy=1.):
    """what stands on a flat roof"""
    near_, a = k.level == 0, (x1 - x0) * (z1 - z0); u = lambda m: (rng.uniform(x0 + m, x1 - m), rng.uniform(z0 + m, z1 - m)); spots = []
    def free(r):
        for _ in range(12):
            x, z = u(min(r + .6, (x1 - x0) / 2 - .1, (z1 - z0) / 2 - .1))
            if all(math.hypot(x - a_, z - b_) > r + q for a_, b_, q in spots): spots.append((x, z, r)); return x, z
    for _ in range(int(max(1, a / 130 * busy))):  # air conditioning with its fans
        q = free(1.9)
        if q: x, z = q; c = vary((.44, .43, .40), rng); k.block(x, y + .25, z, 2.9, 1.3, 1.7, c, made=S('painted')); k.block(x, y, z, 2.6, .25, .3, BLACK_, made=T('smooth')); [k.drum(x + d, y + 1.55, z, [(0, .55), (.2, .55), (.2, .05)], BLACK_ if d > 0 else (.12, .12, .12), 10, T('smooth')) for d in ((-.7, .7) if near_ else ())]
    for _ in range(int(a / 90 * busy) if k.level < 2 else 0):  # vents
        q = free(.6)
        if q: h = rng.uniform(.6, 1.3); k.drum(q[0], y, q[1], [(0, .22), (h, .22), (h, .42), (h + .22, .3), (h + .3, .02)], vary((.42, .41, .38), rng), 8, T('ribbed'))
    if a > 150:  # the head of the stairs
        q = free(2.6)
        if q: x, z = q; k.block(x, y, z, 3.4, 2.7, 4.2, vary(WARMGREY, rng), made=S('plaster')); k.block(x, y + 2.7, z, 3.8, .18, 4.6, WARMGREY, made=S('smooth')); k.block(x - 1.73, y, z, .06, 2.1, 1., SLATE, made=T('painted'))
    if near_ and a > 80:  # a duct
        x, z = u(2.); l = rng.uniform(3, min(9, z1 - z0 - 2)); z = min(max(z, z0 + l / 2 + .5), z1 - l / 2 - .5); k.block(x, y + .35, z, .7, .6, l, (.46, .46, .44), made=T('ribbed')); [k.block(x, y, z + d, .8, .35, .12, BLACK_, made=T('smooth')) for d in (-l / 3, l / 3)]
    if k.level < 2 and rng.random() < .6: x, z = u(1.); k.pipe((x, y, z), (x, y + rng.uniform(3, 6), z), .05, STEEL, 4)


def house(k, x0, x1, z0, z1, high, floors, rng, colour=CREAM, made=None, door=None, roof=(.40, .38, .35), foot=None, **more):
    """a flat-roofed block; door: (side 0..3, bay); sides: 0 = -z, 1 = +x, 2 = +z, 3 = -x"""
    made = S('plaster') if made is None else made; c = [(x0, z0), (x1, z0), (x1, z1), (x0, z1)]
    for i in range(4): Wall(k, c[(i + 1) % 4], c[i]).windows(rng, high, floors, colour, made, door=door[1] if door and door[0] == i else None, foot=foot, **more)
    if 'first' not in more:  # not the rooms on a roof
        for i in range(4): long = math.dist(c[i], c[(i + 1) % 4]); n_ = max(1, int(long / more.get('bay', 3.4))); footing(k, c[(i + 1) % 4], c[i], [((door[1] + .5) * long / n_, 1.7)] if door and door[0] == i else ())
    k.block((x0 + x1) / 2, high - .3, (z0 + z1) / 2, x1 - x0 - .6, .28, z1 - z0 - .6, roof, made=S('floor')); p = .28; xs, zs = ([a + .05, a + 1.2, b - 1.2, b - .05] for a, b in ((x0, x1), (z0, z1)))
    k.grid(np.array([[(x, high + .02, z) for z in zs] for x in xs]), np.array([0, 1., 0]), roof, S('floor'), 0)  # its own rows by the edge, where it is darker
    for a, b, sx, sz in ((x0 + p / 2, (z0 + z1) / 2, p, z1 - z0), (x1 - p / 2, (z0 + z1) / 2, p, z1 - z0), ((x0 + x1) / 2, z0 + p / 2, x1 - x0, p), ((x0 + x1) / 2, z1 - p / 2, x1 - x0, p)):
        k.block(a, high, b, sx, .75, sz, colour, made=made); k.block(a, high + .75, b, sx + .18, .1, sz + .18, WARMGREY, made=T('smooth'))
    machinery(k, x0 + .6, x1 - .6, z0 + .6, z1 - .6, high + .02, rng)


DIGITS = {0: 'abcdef', 1: 'bc', 2: 'abged', 3: 'abgcd', 4: 'fgbc', 5: 'afgcd', 6: 'afgedc', 7: 'abc', 8: 'abcdefg', 9: 'abcdfg'}
def number(k, wall, u, y, size, digits, colour):
    for i, d in enumerate(digits):
        o, w, t = u + i * size * .8, size * .5, size * .11
        for q in DIGITS[int(d)]:
            a = {'a': (0, w, size - t, size), 'd': (0, w, 0, t), 'g': (0, w, size / 2 - t / 2, size / 2 + t / 2), 'f': (0, t, size / 2, size), 'e': (0, t, 0, size / 2), 'b': (w - t, w, size / 2, size), 'c': (w - t, w, 0, size / 2)}[q]; wall.plate(o + a[0], o + a[1], y + a[2], y + a[3], .04, colour, T('smooth'))
