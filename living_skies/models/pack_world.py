# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""pack_world.py <world.npz from make_world.py> <land.bin> <mission>[,<mission>...] [sun x,y,z] [foam metres]
-> textures/remaster/models/mission<N>.bin (gs_hw_rocks.inl, version 4): all shapes, places, and the picture of their shadows and feet on the map."""
import os, sys, json
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from place_rocks import square, packed, SQUARE, SHADOW, MIPS, OVER, MAP, ROOT

ON_FLOOR = {'F16C', 'F15E', 'C130', 'fuel', 'tow', 'lampmast', 'boxes0', 'boxes1', 'flood', 'sock', 'lorry0', 'lorry1', 'lorry2'}  # on a floor of the game's, which on some maps is drawn at 0.9 of its distance

ON_HOUSE = ('roof', 'mast')  # on the game's own buildings, which it leaves out of the small target picture: there these would hang in the air


def main():
    d = np.load(sys.argv[1]); land = np.fromfile(sys.argv[2], '<f4').reshape(321, 321).astype(float); names = d['names']; places = json.loads(str(d['places'])); kinds = len(names)
    sun = np.array([float(v) for v in sys.argv[4].split(',')]) if len(sys.argv) > 4 else np.array([.4866, .6444, .59]); foam = float(sys.argv[5]) if len(sys.argv) > 5 else 6.; sun[1] = max(sun[1], .25)
    from scipy.ndimage import map_coordinates
    height = lambda x, z: map_coordinates(land, [np.ravel(z) / 64, np.ravel(x) / 64], order=1, mode='nearest').reshape(np.shape(x))
    parts, verts, inds, first_v, first_i, sizes = [], [], [], 0, 0, []
    for k in range(kinds):
        p0 = d[f'{k}_0_p'].reshape(-1, 3); size = max(np.hypot(p0[:, 0], p0[:, 2]).max(), np.abs(p0[:, 1]).max() / 1.5, .1); sizes.append(size)
        for l in range(3):
            p, n, c, m, a = (d[f'{k}_{l}_{q}'] for q in 'pncma'); v = np.zeros(len(p) * 3, [('p', '<f4', 3), ('n', 'i1', 4), ('c', 'u1', 4)])
            v['p'] = np.round(p.reshape(-1, 3), 3) / size; v['n'][:, :3] = np.round(n.reshape(-1, 3) * 127); v['n'][:, 3] = np.round(a.reshape(-1) * 25) * 5
            if f'{k}_{l}_s' in d: v['n'][:, 3] = np.round(a.reshape(-1).clip(0, 1) * 10) * 11 + np.round(d[f'{k}_{l}_s'].reshape(-1) * 10)  # vsMain takes them apart
            v['c'][:, :3] = np.round(np.clip(c.reshape(-1, 3) if c.ndim == 3 else np.repeat(c, 3, 0), 0, 1) * 255); v['c'][:, 3] = np.repeat(m, 3)
            one, inv = np.unique(v.view('V20'), return_inverse=True); one = one.view(v.dtype); assert len(one) < 65536, (names[k], l, len(one))
            parts.append((first_i, len(inv), first_v, 0)); verts.append(one); inds.append(inv.astype('<u2').ravel()); first_v += len(one); first_i += len(inv)
    out = np.zeros(len(places), [('at', '<f4', 4), ('yaw', '<f4'), ('squash', '<f4'), ('kind', '<u4'), ('tint', 'u1', 4)]); by = {}

    def shade(t, feet):  # t: (n, 3, 3) on the map
        x, y, z = t[..., 0], t[..., 1], t[..., 2]; lx, lz = x, z
        for _ in range(3): up = np.maximum(y - height(lx, lz), 0) / sun[1]; lx, lz = x - sun[0] * up, z - sun[2] * up
        q = np.stack([lx, lz], -1).reshape(-1, 6); box = q.reshape(-1, 3, 2); lo, hi = box.min(1), box.max(1)
        cell0, cell1 = np.floor((lo / 2 - OVER) / SQUARE).astype(int), np.floor((hi / 2 + OVER) / SQUARE).astype(int)
        for i in range(max(cell0[:, 0].min(), 0), min(cell1[:, 0].max(), SHADOW // SQUARE - 1) + 1):
            for j in range(max(cell0[:, 1].min(), 0), min(cell1[:, 1].max(), SHADOW // SQUARE - 1) + 1):
                on = (cell0[:, 0] <= i) & (cell1[:, 0] >= i) & (cell0[:, 1] <= j) & (cell1[:, 1] >= j)
                if on.any(): by.setdefault((i, j), (i * SQUARE, j * SQUARE, [], []))[2].append(q[on].astype('f4'))
        for f in feet:
            i, j = int(f[0] / 2 // SQUARE), int(f[1] / 2 // SQUARE)
            for a in range(i - 1, i + 2):
                for b in range(j - 1, j + 2):
                    if 0 <= a < SHADOW // SQUARE and 0 <= b < SHADOW // SQUARE: by.setdefault((a, b), (a * SQUARE, b * SQUARE, [], []))[3].append(f)

    for o, (k, x, y, z, yaw, scale, squash, tint, ring) in zip(out, places):
        o['at'], o['yaw'], o['squash'], o['kind'] = (x, y, z, sizes[k] * scale), yaw, squash, k; o['tint'][3] = 254 if str(names[k]).startswith('own_') else 255 if str(names[k]) in ON_FLOOR else 1 if str(names[k]).startswith(ON_HOUSE) else 0  # 254: in place of a building of the game's
        o['tint'][:3] = np.clip(np.array(tint) * 255, 0, 255)
        t = d[f'{k}_2_p'].astype(float)[d[f'{k}_2_m'] < 96] * scale; c, s = np.cos(yaw), np.sin(yaw)
        if len(t): shade(np.stack([x + t[..., 0] * c + t[..., 2] * s, y + t[..., 1] * squash, z + t[..., 2] * c - t[..., 0] * s], -1), [(x, z, ring + foam)] if ring else [])
    if len(d['shadows']): shade(d['shadows'].astype(float), [])
    floor_ = [(k, x, y, z, yaw, scale) for k, x, y, z, yaw, scale, *_ in places if (str(names[k]) in ON_FLOOR or str(names[k]).startswith('own_')) and str(names[k]) not in ('lampmast', 'flood', 'sock')]  # its shadow is a hair's breadth: it would shimmer
    if floor_:
        import floors; t, feet, turns = [], [], []
        for k, x, y, z, yaw, scale in floor_:
            q = d[f'{k}_1_p'].astype(float)[d[f'{k}_1_m'] < 96] * scale; c, s = np.cos(yaw), np.sin(yaw); t.append(np.stack([x + q[..., 0] * c + q[..., 2] * s, y + q[..., 1], z + q[..., 2] * c - q[..., 0] * s], -1)); str(names[k]).startswith('own_') and not str(names[k]).startswith('own_bare_') and (feet.append(t[-1]), turns.append((t[-1], yaw)))
        for number in sys.argv[3].split(','): floors.write(int(number), np.concatenate(t), floor_[0][2], sun, np.concatenate(feet) if feet else None, turns, [(x, z) for k, x, y, z, *_ in floor_ if str(names[k]) in ('F16C', 'F15E', 'C130', 'fuel')])
    for x, z, a, b, w in json.loads(str(d['rings'])):  # feet of the game's own houses: their rectangle, corners too, and the foam round it
        c, q, a, b = np.cos(w), np.sin(w), a + foam * 1.4, b + foam * 1.4; r = np.hypot(a, b)
        corners = tuple(float(v) for u, t in ((-a, -b), (a, -b), (a, b), (-a, b)) for v in (x + c * u - q * t, z + q * u + c * t))
        for i in range(int((x - r) / 2 // SQUARE), int((x + r) / 2 // SQUARE) + 1):
            for k in range(int((z - r) / 2 // SQUARE), int((z + r) / 2 // SQUARE) + 1):
                if 0 <= i < SHADOW // SQUARE and 0 <= k < SHADOW // SQUARE: by.setdefault((i, k), (i * SQUARE, k * SQUARE, [], []))[3].append(corners)
    pic = np.zeros((SHADOW, SHADOW, 2), 'u1')
    with ProcessPoolExecutor(8) as pool:
        for (i, j), done in zip(by, pool.map(square, by.values())): pic[j * SQUARE:(j + 1) * SQUARE, i * SQUARE:(i + 1) * SQUARE] = done
    pic[[0, -1]] = 0; pic[:, [0, -1]] = 0; tail, m = [], pic
    for _ in range(MIPS):
        blocks = np.stack([packed(m[..., 0]), packed(m[..., 1])], 1); full = (blocks[:, 0] & np.uint64(0xFFFF)) + (blocks[:, 1] & np.uint64(0xFFFF)) > 0
        tail += [np.packbits(full, bitorder='little'), blocks[full]]; m = m.reshape(m.shape[0] // 2, 2, m.shape[1] // 2, 2, 2).mean((1, 3)).round().astype('u1')
    for number in sys.argv[3].split(','):
        name = os.path.join(ROOT, 'textures', 'remaster', 'models', f'mission{int(number)}.bin'); assert int(number) != 2
        with open(name, 'wb') as f:
            f.write(b'LSR1' + np.array([4, kinds, 3, first_v, first_i, len(places), SHADOW], '<u4').tobytes() + np.array([0, 0, MAP, 0], '<f4').tobytes() + np.array(parts, '<u4').tobytes())
            for group in (verts, inds, [out], tail):
                for a in group: f.write(a.tobytes())
        if 'gone' in d:
            with open(os.path.join(os.path.dirname(name), f'gone{int(number)}.txt'), 'w') as f: f.writelines(' '.join('%g' % v for v in (*b[:6], *b[6])) + '\n' for b in json.loads(str(d['gone'])))
        print(os.path.basename(name), '%.1f MB, %d kinds, %d places' % (os.path.getsize(name) / 1e6, kinds, len(places)))


if __name__ == '__main__': main()
