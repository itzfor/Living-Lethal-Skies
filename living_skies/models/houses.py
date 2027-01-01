# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""houses.py <mission> <out.npz> [picture.png]: every still object of a mission with its own shape, split into separate bodies (each house of a
block by itself), placed on the map. From the memory copy tests/runs/o<mission>/ram.bin. For make_world.py.

out: 'bodies' (json): object, model, body (number within the model), at (x, z of the object on the map, metres), foot, yaw (radians, as the
rocks' shader turns), top, low, box: middle, half sides and angle of the top's rectangle in the object's own axes (x, y up, z = minus the
game's), flat (is the top one flat rectangle); 'b<model>_<body>': its triangles (n, 3, 3) in those axes."""
import sys, os, json
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); m = int(sys.argv[1]); OUT = sys.argv[2]; PIC = sys.argv[3] if len(sys.argv) > 3 else None
sys.argv = ['read_model.py', os.path.join(here, '..', 'tests', 'runs', f'o{m}', 'ram.bin')]
sys.path.insert(0, here); import read_model as rm
ob = rm.ob; FLIP = np.array([1., -1., -1.])


def split(t):
    """triangles that share corners belong together"""
    key = np.round(t.reshape(-1, 3), 1); _, inv = np.unique(key, axis=0, return_inverse=True); inv = inv.reshape(-1, 3)
    root = np.arange(inv.max() + 1)
    def find(a):
        while root[a] != a: root[a] = root[root[a]]; a = root[a]
        return a
    for a, b, c in inv:
        a = find(a); root[find(b)] = a; root[find(c)] = find(a)
    who = np.array([find(a) for a in inv[:, 0]])
    return [t[who == w] for w in np.unique(who)]


def rectangle(p):
    """smallest rectangle round points (n, 2): middle, half sides, angle"""
    from scipy.spatial import ConvexHull
    try: q = p[ConvexHull(p).vertices]
    except Exception: q = p
    best = None
    for a, b in zip(q, np.roll(q, -1, 0)):
        w = np.arctan2(*(b - a)[::-1]); c, s = np.cos(w), np.sin(w); r = q @ np.array([[c, -s], [s, c]]); lo, hi = r.min(0), r.max(0); area = np.prod(hi - lo)
        if best is None or area < best[0] - 1e-3: best = (area, np.array([[c, -s], [s, c]]) @ ((lo + hi) / 2), (hi - lo) / 2, w)
    return best[1:]


def main():
    save, shapes, found = {}, {}, []
    for i in range(256):
        o = ob.objs + i * 0x130
        if ob.u(o + 8) == 0 or not 1 <= ob.h(o + 0xCE) <= int(os.environ.get('HOUSES_MOST', 60)): continue
        who = ob.h(o + 0xCC); place = np.array(ob.f(o + 0x20, 3)); turn = ob.f(o + 0x10, 3)
        if who not in shapes:
            ps, n = rm.pieces(i); parts = []
            for k, at, par, mod in ps:
                if not mod: continue
                try: t = rm.model(mod)[0][:, :, :3].astype(float) * FLIP
                except Exception: continue
                q = n + k * 0x130; own, spin = np.array(ob.f(q + 0x20, 3)), ob.f(q + 0x10, 3)
                if par == n and not np.any(np.abs(spin) > 1e-3): t = t + own * FLIP  # a part can stand beside the object's middle (the two towers 50 m off in mission 1); turned ones (missions 7, 16) are not done
                if len(t): parts += split(t[np.linalg.norm(np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]), axis=1) > 1e-6])
            shapes[who] = []
            for b, t in enumerate(parts):
                p = t.reshape(-1, 3); top = p[:, 1].max(); mid, half, w = rectangle(p[p[:, 1] > top - 1.0][:, [0, 2]]) if (p[:, 1] > top - 1.0).sum() > 2 else (p[:, [0, 2]].mean(0), np.ones(2), 0.)
                fm, fh, fw = rectangle(p[:, [0, 2]])
                shapes[who].append(dict(body=b, top=float(top), low=float(p[:, 1].min()), box=[*map(float, mid), *map(float, half), float(w)], foot_box=[*map(float, fm), *map(float, fh), float(fw)], flat=bool(np.prod(half) > .9 * np.prod(fh)), tris=len(t)))
                save[f'b{who}_{b}'] = t.astype('f4')
        for s in shapes[who]:
            # The shader turns x' = x cos + z sin, z' = z cos - x sin; the game's turn t gives x' = x cos t - z sin t in these axes: yaw = -t (checked with its matrices, objects 69, 85, 100).
            found.append(dict(object=i, model=who, at=[float(place[0] + 10496), float(-place[2] + 10496)], foot=float(-place[1]), yaw=-float(turn[1]), lean=[float(turn[0]), float(turn[2])], **s))
    np.savez_compressed(OUT, bodies=json.dumps(found), **save)
    print(len(found), 'bodies,', len(shapes), 'models')
    for who, s in shapes.items(): print(who, [(round(q['top']), q['tris'], 'flat' if q['flat'] else '') for q in s][:14])
    if PIC:
        import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
        plt.figure(figsize=(14, 14))
        for q in found:
            x, z, a, b, w = q['foot_box']; c, s = np.cos(w), np.sin(w); r = np.array([(x + c * u * a - s * v * b, z + s * u * a + c * v * b) for u, v in ((-1, -1), (1, -1), (1, 1), (-1, 1), (-1, -1))])
            c, s = np.cos(q['yaw']), np.sin(q['yaw']); plt.plot(q['at'][0] + r[:, 0] * c + r[:, 1] * s, q['at'][1] + r[:, 1] * c - r[:, 0] * s, 'k', lw=.6)
        for i, x, z in {(q['object'], *q['at']) for q in found}: plt.text(x, z, i, color='r', fontsize=7)
        plt.gca().invert_yaxis(); plt.axis('equal'); plt.tight_layout(); plt.savefig(PIC, dpi=70)


if __name__ == '__main__': main()
