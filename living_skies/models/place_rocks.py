# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Puts the rocks of make_rocks.py on mission 2's land: textures/remaster/models/mission2.bin (read by gs_hw_rocks.inl).

python place_rocks.py <rocks.npz> <land.bin> [map picture.png]
land.bin: the land's heights, from the game with PS2X_LAND_DUMP=<file>.

Rule: rock only where the mission's own ground picture shows rock, boulders at its feet, in that place's own colours; targets, the road
and the tracks stay clear. First the trial area (4 x 4 km, seen and liked by the user: its rocks must not move), then the rest of the map
with fewer, in groups: on the ridges and along the foot of the mountains. About a minute. Lengths in metres over the map (x, z), heights up.
"""
import os, sys
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from PIL import Image, ImageDraw
from scipy.ndimage import gaussian_filter as soft, distance_transform_edt as away, map_coordinates

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..', '..')
sys.path.insert(0, os.path.join(ROOT, 'textures'))
import make_ground

ORIGIN, SIZE = np.array([10176.0, 12160.0]), 4096.0  # the trial: around the first group of targets
SUN = np.array([0.4866, 0.6444, 0.5900])  # as in gs_hw_renderer.inl
MAP = 20480.0
SHADOW = 10240  # points of 2 m over the whole map
MIPS = 10  # down to 20 points: compressed pictures come in blocks of 4
# Groups of targets in the game's axes (x, z): PS2X_FLIGHT_LOG, [target].
TRIAL_TARGETS = np.array([(-1314, -3989), (-1364, -3979), (-1432, -3963), (1685, -3882), (1635, -3582), (1765, -3882), (1728, -3710), (1835, -3582), (4229, -4908), (4292, -4891), (4346, -4856)]) * (1, -1) + 10496
TARGETS = np.concatenate([TRIAL_TARGETS, np.array([(-1356, 2856), (-1156, 2856), (-1306, 2556), (-1226, 2556), (-1264, 2714), (508, 241), (708, 241), (558, -59), (638, -59), (600, 106), (-6252, 1500), (-6134, 1474),
                                                   (-6188, 1485), (3350, 945), (3410, 1065), (3380, 1005)]) * (1, -1) + 10496])

# Shadows on the ground (red) and the dark, stony ground at the rocks' feet (green), 2 m a point; drawn at twice that, in squares.
SQUARE, OVER = 1024, 32  # points; over the edge, for the blur


def square(job):
    x0, z0, shapes_, feet_ = job
    n = (SQUARE + 2 * OVER) * 2
    fine, feet = Image.new('L', (n, n)), Image.new('L', (n, n))
    pen, pen2 = ImageDraw.Draw(fine), ImageDraw.Draw(feet)
    off = np.array([x0 - OVER, z0 - OVER]) * 2
    for q in shapes_:
        for t in (q - np.tile(off, 3)).tolist():
            pen.polygon(t, 255)
    for f in feet_:
        if len(f) == 8: pen2.polygon((np.array(f) - np.tile(off, 4)).tolist(), 255); continue  # a house's rectangle
        mx, mz, e = f
        pen2.ellipse([mx - off[0] - e, mz - off[1] - e, mx - off[0] + e, mz - off[1] + e], 255)
    half = lambda im, blur: soft(np.asarray(im.resize((n // 2, n // 2), Image.BOX), np.float32), blur)[OVER:-OVER, OVER:-OVER]
    return np.stack([half(fine, 0.6), half(feet, 2.2)], -1).clip(0, 255).astype('u1')


def packed(p):
    """BC4: 4 x 4 points as two ends and 3 bits a point. p: whole blocks of one channel, 0..255; returns (blocks, 8 bytes)."""
    n = p.shape[0] // 4
    b = p.reshape(n, 4, n, 4).swapaxes(1, 2).reshape(-1, 16).astype(np.int32)
    hi, lo = b.max(1), b.min(1)
    w = np.maximum(hi - lo, 1)[:, None]
    step = np.round((b - lo[:, None]) * 7 / w).astype(np.int64)  # 7 = the high end
    code = np.where(step == 7, 0, np.where(step == 0, 1, 8 - step))
    code[hi == lo] = 0
    bits = (code << (np.arange(16) * 3)).sum(1).astype('<u8')
    return (hi.astype('<u8') | lo.astype('<u8') << np.uint64(8) | bits << np.uint64(16)).astype('<u8')


if __name__ == '__main__':
    rng = np.random.default_rng(20261223)
    d = np.load(sys.argv[1])
    land = np.fromfile(sys.argv[2], '<f4').reshape(321, 321).astype(float)
    index, pal = make_ground.read_map(2)
    photo = pal[index][..., :3].astype(np.float32)
    f = np.stack([soft(photo[..., k], 1.5) for k in range(3)], -1)
    light = f @ [.3, .59, .11]
    sandy = np.clip((light - 84) / 16, 0, 1) * np.clip((f[..., 0] - f[..., 2] - 38) / 16, 0, 1)
    rocky = soft(1 - sandy, 1.5)
    road = (photo @ [.3, .59, .11] - soft(photo @ [.3, .59, .11], 6)) > 22
    print('rock: %.2f of the area' % (rocky[int(ORIGIN[1] / 8):int((ORIGIN[1] + SIZE) / 8), int(ORIGIN[0] / 8):int((ORIGIN[0] + SIZE) / 8)] > 0.5).mean())
    to_rock, to_road = away(rocky < 0.55) * 8, away(~road) * 8
    colour = np.stack([soft(photo[..., k], 2.5) for k in range(3)], -1)


    def at(picture, x, z, metres):
        return map_coordinates(picture, [np.atleast_1d(z) / metres, np.atleast_1d(x) / metres], order=1, mode='nearest')


    def height(x, z):
        return at(land, x, z, 64.0)


    rocks = []  # x, base, z, size, yaw, kind, squash
    grid = {}


    def room(x, z, r, gap):
        c = int(x // 120), int(z // 120)
        for i in range(c[0] - 1, c[0] + 2):
            for j in range(c[1] - 1, c[1] + 2):
                for q in grid.get((i, j), ()):
                    if np.hypot(q[0] - x, q[2] - z) < (q[3] + r) * gap:
                        return False
        return True


    def put(x, z, r, kind, squash):
        around = np.arange(8) * np.pi / 4
        base = float(height(x + np.cos(around) * r * 0.8, z + np.sin(around) * r * 0.8).min())
        base -= 0.07 * r  # no edge hangs over the slope
        q = (x, base, z, r, rng.uniform(0, 6.2832), kind, squash)
        rocks.append(q)
        grid.setdefault((int(x // 120), int(z // 120)), []).append(q)


    def scatter(tries, choose):
        for x, z in ORIGIN + 40 + rng.random((tries, 2)) * (SIZE - 80):
            near = np.hypot(TRIAL_TARGETS[:, 0] - x, TRIAL_TARGETS[:, 1] - z).min()
            if near < 150 or at(to_road, x, z, 8)[0] < 45:
                continue
            choose(x, z, float(at(rocky, x, z, 8)[0]), float(at(to_rock, x, z, 8)[0]))


    def outcrops(x, z, rock, _):
        if rock < 0.56 or rng.random() > rock:
            return
        r = 13 + 42 * rng.random() ** 1.7
        if room(x, z, r, 0.60):
            put(x, z, r, rng.choice(5, p=[.28, .27, .13, .24, .08]), rng.uniform(0.75, 1.1))


    def boulders(x, z, rock, far):
        if rng.random() > max(np.exp(-far / 70.0) * 0.9, 0.012):
            return
        r = 2.5 + 9.0 * rng.random() ** 2.6
        if room(x, z, r, 1.0):
            put(x, z, r, 5 + rng.integers(3), rng.uniform(0.7, 1.05))


    scatter(9000, outcrops)
    big = len(rocks)
    scatter(9000, boulders)


    def tint(q):
        x, _, z, _, _, kind, _ = q
        own = np.array([at(colour[..., c], x, z, 8)[0] for c in range(3)])
        if kind >= 5 and own @ [.3, .59, .11] > 88:  # a boulder on sand fell from the darker rock
            own = own * 0.82 + np.array([70, 56, 47]) * 0.18
        return np.clip(own * rng.uniform(0.92, 1.1), 0, 255)


    tints = [tint(q) for q in rocks]

    # The rest of the map.
    trial = len(rocks)
    rng = np.random.default_rng(20261224)
    wide = soft(rng.standard_normal((512, 512)), 6, mode='wrap')  # groups of a few hundred metres, 40 m a point
    wide = np.clip((wide - np.quantile(wide, 0.55)) / (np.quantile(wide, 0.95) - np.quantile(wide, 0.55)), 0, 1)
    ridge = np.clip((land - soft(land, 4)) / 14, 0, 1)  # above the land around it
    foot = np.exp(-away(rocky >= 0.55) * 8 / 90.0) * (rocky < 0.55) + np.exp(-away(rocky < 0.55) * 8 / 130.0) * (rocky >= 0.55)  # the edge of the rock


    def rest(tries, choose):
        p = 40 + rng.random((tries, 2)) * (MAP - 80)
        x, z = p.T
        ok = ~((x > ORIGIN[0]) & (x < ORIGIN[0] + SIZE) & (z > ORIGIN[1]) & (z < ORIGIN[1] + SIZE)) & (at(to_road, x, z, 8) > 60)
        ok &= np.hypot(TARGETS[:, :1] - x, TARGETS[:, 1:] - z).min(0) > 220
        x, z = x[ok], z[ok]
        values = [at(rocky, x, z, 8), at(to_rock, x, z, 8), at(wide, x, z, 40), at(ridge, x, z, 64), at(foot, x, z, 8)]
        for v in zip(x, z, *values):
            choose(*map(float, v))


    def far_outcrops(x, z, rock, _, group, crest, edge):
        chance = min(group * (0.25 + 0.75 * max(crest, edge)) + 0.35 * crest * edge, 1.0)
        if rock < 0.56 or rng.random() > chance:
            return
        r = 14 + 46 * rng.random() ** (2.0 - 0.8 * crest)
        if room(x, z, r, 0.60):
            put(x, z, r, rng.choice(5, p=[.27, .26, .15, .22, .10]), rng.uniform(0.75, 1.15))


    def far_boulders(x, z, rock, far, group, crest, edge):
        chance = max(np.exp(-far / 70.0) * (0.12 + 0.75 * group) * (0.3 + 0.7 * edge), 0.012)
        if rng.random() > chance:
            return
        r = 2.5 + 9.0 * rng.random() ** 2.2
        if room(x, z, r, 1.0):
            put(x, z, r, 5 + rng.integers(3), rng.uniform(0.7, 1.05))


    rest(55000, far_outcrops)
    more = len(rocks)
    rest(60000, far_boulders)
    tints += [tint(q) for q in rocks[trial:]]
    print('trial area %d outcrops, %d boulders; the rest %d outcrops, %d boulders; tallest %.0f m' % (big, trial - big, more - trial, len(rocks) - more, max(q[3] * q[6] * d[f'{q[5]}_0_p'][:, 2].max() for q in rocks)))

    # Shapes: all levels of all kinds one behind the other.
    parts, vertices, indices, first_v, first_i = [], [], [], 0, 0
    kinds, levels = len(d['names']), int(d['levels'])
    for k in range(kinds):
        for l in range(levels):
            p, n, a, i = (d[f'{k}_{l}_{c}'] for c in 'pnai')
            v = np.zeros(len(p), [('p', '<f4', 3), ('n', 'i1', 4)])
            v['p'] = np.stack([p[:, 0], p[:, 2], -p[:, 1]], 1)  # Blender's z is up; a turn, not a mirror
            v['n'][:, :3] = np.round(np.stack([n[:, 0], n[:, 2], -n[:, 1]], 1) * 127)
            v['n'][:, 3] = np.round(np.clip(a, 0, 1) * 127)
            parts.append((first_i, len(i), first_v, 0))
            vertices.append(v)
            indices.append(i.astype('<u2'))
            first_v += len(p)
            first_i += len(i)

    by = {}
    for x, base, z, r, yaw, kind, squash in rocks:
        part = kind * levels + (1 if r > 24 else 2)
        v = vertices[part]['p'] * (r, r * squash, r)
        c, s = np.cos(yaw), np.sin(yaw)
        px, pz, py = x + v[:, 0] * c + v[:, 2] * s, z - v[:, 0] * s + v[:, 2] * c, base + v[:, 1]
        lx, lz = px, pz
        for _ in range(3):  # to where the shadow meets the land
            up = np.maximum(py - height(lx, lz), 0) / SUN[1]
            lx, lz = px - SUN[0] * up, pz - SUN[2] * up
        q = np.stack([lx, lz], 1)[indices[part].reshape(-1, 3).astype(int)].reshape(-1, 6)
        e = r * 1.12
        lo = np.minimum([lx.min(), lz.min()], [x - e, z - e]) / 2 - OVER
        hi = np.maximum([lx.max(), lz.max()], [x + e, z + e]) / 2 + OVER
        for i in range(max(int(lo[0] // SQUARE), 0), min(int(hi[0] // SQUARE), SHADOW // SQUARE - 1) + 1):
            for j in range(max(int(lo[1] // SQUARE), 0), min(int(hi[1] // SQUARE), SHADOW // SQUARE - 1) + 1):
                job = by.setdefault((i, j), (i * SQUARE, j * SQUARE, [], []))
                job[2].append(q.astype('f4'))
                job[3].append((x, z, e))
    shade = np.zeros((SHADOW, SHADOW, 2), 'u1')
    with ProcessPoolExecutor(8) as pool:
        for (i, j), done in zip(by, pool.map(square, by.values())):
            shade[j * SQUARE:(j + 1) * SQUARE, i * SQUARE:(i + 1) * SQUARE] = done
    shade[[0, -1]] = 0
    shade[:, [0, -1]] = 0
    # Every size of it, as BC5 blocks: a bit for each block that is not empty, then those blocks.
    shade_file, m = [], shade
    for _ in range(MIPS):
        blocks = np.stack([packed(m[..., 0]), packed(m[..., 1])], 1)
        full = (blocks[:, 0] & np.uint64(0xFFFF)) + (blocks[:, 1] & np.uint64(0xFFFF)) > 0
        shade_file += [np.packbits(full, bitorder='little'), blocks[full]]
        m = m.reshape(m.shape[0] // 2, 2, m.shape[1] // 2, 2, 2).mean((1, 3)).round().astype('u1')

    out = np.zeros(len(rocks), [('at', '<f4', 4), ('yaw', '<f4'), ('squash', '<f4'), ('kind', '<u4'), ('tint', 'u1', 4)])
    for o, own, (x, base, z, r, yaw, kind, squash) in zip(out, tints, rocks):
        o['at'], o['yaw'], o['squash'], o['kind'] = (x, base, z, r), yaw, squash, kind
        o['tint'][:3] = own
    to = os.path.join(ROOT, 'textures', 'remaster', 'models')
    os.makedirs(to, exist_ok=True)
    with open(os.path.join(to, 'mission2.bin'), 'wb') as w:
        w.write(b'LSR1' + np.array([3, kinds, levels, first_v, first_i, len(rocks), SHADOW], '<u4').tobytes() + np.array([0, 0, MAP, 0], '<f4').tobytes())
        w.write(np.array(parts, '<u4').tobytes())
        for part in (vertices, indices, [out], shade_file):
            for a in part:
                w.write(a.tobytes())
    print('mission2.bin %.1f MB' % (os.path.getsize(os.path.join(to, 'mission2.bin')) / 1e6))
    if len(sys.argv) > 3:
        m = np.asarray(Image.fromarray(photo.astype('u1')).resize((2560, 2560)), np.float32)
        small = shade.reshape(2560, 4, 2560, 4, 2).mean((1, 3)) / 255
        m = Image.fromarray((m * (1 - small[..., :1] * 0.75) * (1 - small[..., 1:] * 0.5)).astype('u1'))
        pen = ImageDraw.Draw(m)
        for x, z in TARGETS / 8:
            pen.ellipse([x - 8, z - 8, x + 8, z + 8], outline=(0, 255, 0), width=2)
        m.save(sys.argv[3])
