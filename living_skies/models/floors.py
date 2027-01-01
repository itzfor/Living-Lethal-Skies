# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""floors.py: the shadows of what we put on a floor of the game's own (apron, deck) -> textures/remaster/models/floor<mission>.bin (loadFloor, gs_hw_rocks.inl).
The game's shader darkens and dusts its floor by it, so nothing lies on the floor that could flicker. Pictures in one: r in the shadow, g close under something;
with buildings of our own (feet) also b the dust and dirt round them, and a = 1 - their concrete yard."""
import math, os, struct
import numpy as np
from PIL import Image, ImageDraw
from scipy.ndimage import gaussian_filter as soft
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'); CELL = .35


def noise(h, w, metres, rng):
    """0..1, soft, its spots about so many metres wide"""
    from scipy.ndimage import zoom
    n = max(metres / CELL, 1); a = rng.random((int(h / n) + 5, int(w / n) + 5)); return zoom(a, n * 1.02, order=3)[int(n):int(n) + h, int(n):int(n) + w].clip(0, 1).astype('f4')


def around(foot, turned, seed=5):
    """foot: where buildings stand (h, w), turned: the angle of what stands there -> dust, yard, dark. The yard: concrete poured in slabs of 5 m, square to each building, two rows wide; of the outer row some are gone.
    dust: against the wall, in from the yard's edge, in the joints; dark: joints, and each slab a little lighter or darker than the next"""
    from scipy.ndimage import distance_transform_edt as far, label, find_objects
    rng = np.random.default_rng(seed); h, w = foot.shape; yard, dark = np.zeros((h, w), 'f4'), np.zeros((h, w), 'f4'); d = far(~foot).astype('f4') * CELL
    groups, _ = label(d < 2.4); more = int(18 / CELL)
    for k, at in enumerate(find_objects(groups)):
        at = tuple(slice(max(q.start - more, 1), min(q.stop + more, m - 1)) for q, m in zip(at, (h, w))); own = (groups[at] == k + 1) & foot[at]
        if own.sum() * CELL ** 2 < 12: continue
        a = float(np.median(turned[at][own])); y, x = np.mgrid[at]; u, v = (x * np.cos(a) - y * np.sin(a)) * CELL, (x * np.sin(a) + y * np.cos(a)) * CELL
        def cells(q):
            q0, q1 = q[own].min(), q[own].max(); n = max(1, round((q1 - q0) / 5)); e = np.r_[q0 - 10, q0 - 5, np.linspace(q0, q1, n + 1), q1 + 5, q1 + 10]; i = np.clip(np.searchsorted(e, q.ravel()).reshape(q.shape), 1, len(e) - 1); return i - 1, len(e) - 1, (q >= e[0]) & (q < e[-1]), np.minimum(q - e[i - 1], e[i] - q)
        i, n, on_i, near_i = cells(u); j, m, on_j, near_j = cells(v); gone = np.zeros((n, m), bool); gone[[0, -1]] = rng.random((2, m)) < .22; gone[:, [0, -1]] |= rng.random((n, 2)) < .22
        for a_ in (0, -1): gone[a_, [0, -1]] = rng.random(2) < .75
        on = on_i & on_j & ~gone[i, j] & (d[at] < 15); yard[at][on] = 1; tone = rng.uniform(0, .3, (n, m)); joint = np.clip(1.25 - np.minimum(near_i, near_j) / (CELL * (.9 if abs(np.sin(2 * a)) < .01 else 1.3)), 0, 1); dark[at][on] = np.maximum(tone[i, j], joint * .55)[on]
    big, fine = noise(h, w, 18, rng), noise(h, w, 1.2, rng); inside = far(yard > 0).astype('f4') * CELL; reach = 1.2 + 3.2 * big
    edge = np.clip(1 - inside / reach, 0, 1) * (.75 + .5 * (fine - .5)); wall = .8 * np.exp(-d / (.8 + 1.6 * big)); beyond = .8 * np.clip(1 - far(yard == 0).astype('f4') * CELL / (3 + 5 * big), 0, 1) ** 1.5
    dust = np.where(yard > 0, np.maximum(edge, wall), beyond); return dust.clip(0, 1), soft(yard, .8), soft(dark, .35)


def worn(h, w, lo, busy, seed=11):
    """what years of use left on the paving (worlds/apron05.npy: where it lies), 0..1 dark: cracks sealed with tar, repaired squares, oil, tyre marks. busy: (x, z) where planes stand.
    Drawn into the picture the floor is darkened by, so nothing of it lies on the floor"""
    from scipy.ndimage import distance_transform_edt as far, zoom
    rng = np.random.default_rng(seed); a = np.load(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'worlds', 'apron05.npy')); d = far(a > 0) * 2.; gz, gx = np.gradient(soft(d, 2.)); C = CELL / 2
    def paved(x, z): i, j = int((z - 7600) / 2), int((x - 9800) / 2); return d[i, j] if 0 <= i < a.shape[0] and 0 <= j < a.shape[1] else 0.
    def along(x, z): i, j = int((z - 7600) / 2), int((x - 9800) / 2); return math.atan2(gx[i, j], -gz[i, j]) if math.hypot(gx[i, j], gz[i, j]) > .3 else 0.  # the way the nearest edge runs
    P = lambda q: [((x - lo[0]) / C, (z - lo[1]) / C) for x, z in q]; new = lambda: Image.new('L', (w * 2, h * 2)); half = lambda im, blur: soft(np.asarray(im.resize((w, h), Image.BOX), np.float32) / 255, blur)
    good = np.argwhere(d > 5); spots = [(9800 + j * 2 + rng.uniform(0, 2), 7600 + i * 2 + rng.uniform(0, 2)) for i, j in good[rng.permutation(len(good))[:9000]]]; take = iter(spots)
    # repaired squares: along the edge's way, each its own tone, with a seam of tar
    squares = new(); pen = ImageDraw.Draw(squares)
    for _ in range(420):
        x, z = next(take); t = along(x, z) + (math.pi / 2 if rng.random() < .3 else 0); L, B = rng.uniform(4, 26), rng.uniform(2.5, 8); u, v = np.array([math.cos(t), math.sin(t)]), np.array([-math.sin(t), math.cos(t)])
        q = [np.array([x, z]) + u * p * L / 2 + v * s_ * B / 2 for p, s_ in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        if min(paved(*c) for c in q) > 3: pen.polygon(P(q), int(rng.uniform(25, 110)), None); pen.line(P(q + q[:1]), int(rng.uniform(120, 170)), 2)
    # cracks: they wander, most of them along or across, some fork; tar runs along them
    cracks = new(); pen = ImageDraw.Draw(cracks)
    def crack(x, z, t, n, wide, deep):
        q, t0 = [(x, z)], t
        for _ in range(n):
            t = t0 + (t - t0) * .8 + rng.normal(0, .32); x, z = x + math.cos(t) * 1.6, z + math.sin(t) * 1.6
            if paved(x, z) < 2: break
            q.append((x, z))
            if deep and rng.random() < .05: crack(x, z, t0 + rng.choice([-1, 1]) * rng.uniform(.6, 1.5), int(n * rng.uniform(.2, .5)), max(wide - 1, 1), deep - 1)
        if len(q) > 3: pen.line(P(q), int(rng.uniform(130, 235)), wide)
    for _ in range(1500): x, z = next(take); crack(x, z, along(x, z) + (math.pi / 2 if rng.random() < .6 else 0) + rng.normal(0, .15), int(rng.uniform(8, 42)), int(rng.choice([1, 2, 2, 3])), 2)
    # tyre marks: pairs of wheels, over and over along the same way, never quite the same
    tyres = np.zeros((h, w), np.float32)
    ways = [([(10132, 7760), (10132, 8440), (10134, 8800), (10133, 9780)], 9, .30), ([(10240, 7735), (10240, 7900), (10140, 7922), (10132, 7990)], 6, .3), ([(10610, 8900), (10610, 9010), (10590, 9200), (10580, 9600), (10560, 9760)], 10, .32), ([(10610, 8930), (10620, 8820), (10500, 8750), (10340, 8640), (10150, 8500)], 6, .3),
            ([(10860, 8900), (10862, 9400), (10862, 9760), (10700, 9900)], 8, .3), ([(10820, 8760), (10780, 8880), (10620, 8900)], 4, .25), ([(10140, 8830), (10250, 8760), (10400, 8560), (10420, 8440)], 6, .28), ([(10640, 9100), (10700, 9110), (10800, 9110)], 3, .25), ([(10640, 9330), (10720, 9340), (10800, 9335)], 3, .25), ([(10640, 9560), (10700, 9550), (10800, 9550)], 3, .25)]
    for way, n, deep in ways:
        way = np.array(way, float); s_ = np.r_[0, np.cumsum(np.hypot(*np.diff(way, axis=0).T))]; e = np.arange(0, s_[-1], 6.); m = np.stack([np.interp(e, s_, way[:, k]) for k in (0, 1)], -1); pad = np.pad(m, ((6, 6), (0, 0)), 'edge'); m = np.stack([np.convolve(pad[:, k], np.ones(13) / 13, 'valid') for k in (0, 1)], -1)
        side = np.gradient(m, axis=0); side = np.stack([-side[:, 1], side[:, 0]], -1) / np.maximum(np.hypot(*side.T)[:, None], 1e-6)
        for _ in range(n):
            im = new(); pen = ImageDraw.Draw(im); off = rng.normal(0, 1.6) + np.convolve(rng.normal(0, 5, len(m) + 14), np.ones(15) / 15, 'valid'); gear = rng.choice([2.5, 3.6, 5.]); i0, i1 = sorted(rng.integers(0, len(m), 2)); i1 = max(i1, min(i0 + 25, len(m)))
            for g in (-gear / 2, gear / 2): len(m[i0:i1]) > 1 and pen.line(P(m[i0:i1] + side[i0:i1] * (off[i0:i1, None] + g)), 255, 3)
            tyres = 1 - (1 - tyres) * (1 - half(im, .4) * deep * rng.uniform(.5, 1.))
    # rubber where planes touch down, streak on streak
    im = new(); layer = np.zeros((h, w), np.float32)
    for x0, z0, z1 in ((9836, 7960, 8420), (10034, 7960, 8420)):
        for _ in range(4):
            im = new(); pen = ImageDraw.Draw(im)
            for _ in range(70): z = z0 + abs(rng.normal(0, .42)) * (z1 - z0); x = x0 + rng.choice([-1, 1]) * rng.normal(3.2, 1.8); L = rng.uniform(25, 130); dx = rng.normal(0, .6); pen.line(P([(x, z), (x + dx, z + L)]), int(rng.uniform(40, 150)), int(rng.choice([2, 3, 4])))
            layer = 1 - (1 - layer) * (1 - half(im, .6) * .5)
    # oil: under the planes, before the halls, some anywhere on the apron
    oil = new(); pen = ImageDraw.Draw(oil); places = [(x + rng.normal(0, 3), z + rng.normal(0, 3)) for x, z in busy for _ in range(4)] + [p for p in spots[-900:] if p[0] > 10530 and p[1] > 9040][:150] + [(10262 + rng.normal(0, 9), z + rng.normal(0, 14)) for z in (7754, 7818, 7882) for _ in range(9)]
    for x, z in places:
        if paved(x, z) < 3: continue
        for _ in range(int(rng.integers(1, 6))):
            r = abs(rng.normal(.2, .75)) + .25; cx, cz = x + rng.normal(0, 1.8), z + rng.normal(0, 1.8); f = rng.uniform(0, 6.283, 3); pen.polygon(P([(cx + math.cos(t) * r * (1 + .2 * math.sin(2 * t + f[0]) + .12 * math.sin(5 * t + f[1])), cz + math.sin(t) * r * (1 + .2 * math.sin(3 * t + f[2]))) for t in np.linspace(0, 6.283, 22)]), int(rng.uniform(70, 230)))
    keep = np.zeros((h, w), np.float32); i = ((np.arange(h) + .5) * CELL + lo[1] - 7600) / 2; j = ((np.arange(w) + .5) * CELL + lo[0] - 9800) / 2; ok_i, ok_j = (i >= 0) & (i < a.shape[0]), (j >= 0) & (j < a.shape[1])
    keep[np.ix_(ok_i, ok_j)] = np.clip((d[np.ix_(i[ok_i].astype(int), j[ok_j].astype(int))] - 1) / 3, 0, 1); keep *= np.clip(np.minimum(np.arange(h), np.arange(h)[::-1])[:, None] * CELL / 60, 0, 1) * np.clip(np.minimum(np.arange(w), np.arange(w)[::-1])[None] * CELL / 4, 0, 1)
    out = 1 - (1 - .55 * half(squares, .5)) * (1 - .8 * half(cracks, .35)) * (1 - .85 * tyres) * (1 - layer) * (1 - .8 * half(oil, .8)); return out * soft(keep, 2.)


def write(mission, t, y, sun, feet=None, turns=(), busy=()):
    """t: triangles on the map (n, 3, 3), y up; y: height of the floor; sun: toward it; turns: (triangles, angle) of each building"""
    up = np.maximum(t[..., 1] - y, 0); q = np.stack([t[..., 0] - sun[0] / sun[1] * up, t[..., 2] - sun[2] / sun[1] * up], -1); under = t[..., [0, 2]][up.min(1) < 3.]
    lo = np.floor(np.minimum(q.reshape(-1, 2).min(0), t[..., [0, 2]].reshape(-1, 2).min(0))) - (4 if feet is None else 28); hi = np.maximum(q.reshape(-1, 2).max(0), t[..., [0, 2]].reshape(-1, 2).max(0)) + (4 if feet is None else 28); w, h = (int(np.ceil(v / CELL / 64)) * 64 for v in hi - lo)
    if feet is not None: x1 = lo[0] + w * CELL; lo[0] = min(lo[0], 9801); w = int(np.ceil((x1 - lo[0]) / CELL / 64)) * 64  # as far as the runways
    def drawn(shapes, blur):
        im = Image.new('L', (w * 2, h * 2)); pen = ImageDraw.Draw(im)
        for s in ((shapes - lo) / CELL * 2).reshape(-1, 6).tolist(): pen.polygon(s, 255)
        return soft(np.asarray(im.resize((w, h), Image.BOX), np.float32), blur)
    pic = np.stack([drawn(q, .8), drawn(under, 3.)], -1)
    if feet is not None:
        low = drawn(feet[..., [0, 2]][(feet[..., 1] - y).min(1) < 1.5], 0) > 100; wide = soft(low.astype('f4') * 255, 13.); pic[..., 1] = np.maximum(pic[..., 1], np.minimum(wide * .8, 200)); turned = np.zeros((h, w), 'f4'); im = Image.new('F', (w, h)); pen = ImageDraw.Draw(im); [pen.rectangle([((q[..., i_].min() if s_ < 0 else q[..., i_].max()) - lo[i_ // 2]) / CELL + s_ * 6 for s_ in (-1, 1) for i_ in (0, 2)], fill=float(a_)) for q, a_ in turns]; turned = np.asarray(im); dust, yard, dark = around(low, turned); pic[..., 1] = np.maximum(pic[..., 1], dark * 255); pic = np.concatenate([pic, np.stack([dust * 255, 255 - yard * 255], -1)], -1)
        pic[..., 1] = 255 - (255 - pic[..., 1].clip(0, 255)) * (1 - worn(h, w, lo, busy) * (1 - yard * .8))
    pic = pic.clip(0, 255).astype('u1'); edge = [0, 0, 0, 255][:pic.shape[2]]; pic[[0, -1]] = edge; pic[:, [0, -1]] = edge
    with open(os.path.join(ROOT, 'textures', 'remaster', 'models', f'floor{mission}.bin'), 'wb') as f: f.write((b'LSF3' if feet is None else b'LSF4') + struct.pack('<2I4f', w, h, lo[0], lo[1], CELL, y) + pic.tobytes())
    print(f'floor{mission}.bin', w, h, 'at', lo, 'height', y, '%.0f %% in the shadow' % (pic[..., 0].mean() / 2.55))
