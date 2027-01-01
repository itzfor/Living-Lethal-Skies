# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""planes.py: the game's own planes from DATA/BIT/AIRCRAFT (block 0 of a .DAT: how many pieces, then where each starts; the paint: textures/plane_skins.py)."""
import os, sys, struct
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(here, '..', '..', 'textures'))
import plane_skins


def block(name, k):
    d = open(os.path.join(plane_skins.FOLDER, name + '.DAT'), 'rb').read(); at, size = struct.unpack('<2I', d[4 + k * 8:12 + k * 8]); return plane_skins.unpack(d[at:at + size])


def pieces(name):
    """{number: triangles (n, 3, 8): place, normal, u, v}, in the plane's own axes: x right, y down, z ahead"""
    import tempfile, importlib.util
    d = block(name, 0); src = open(os.path.join(here, 'read_model.py')).read(); space = {'struct': struct, 'np': np, 'd': d, 'u': lambda a: struct.unpack_from('<I', d, a)[0]}
    exec('def model(at):' + src.split('def model(at):')[1].split('def pieces(i):')[0], space)
    n = struct.unpack_from('<H', d, 0)[0]; at = struct.unpack_from('<%dI' % n, d, 4); out = {}
    for k, a in enumerate(at):
        if a == 0xFFFFFFFF: continue
        t, x, code = space['model'](a); out[k] = (t, x, code)
    return out


# ---- Parked ----
LAYER = {'F16C': 0, 'F15E': 1, 'F14D': 2, 'FA18E': 3, 'C130': 4}  # as SKINS in pack_skins.py
PAINT = 16  # what it is made of: 16 + layer; the colour of a corner is then its place on the skin, 12 bits each way
OUT = {'F16C_H': (24, 25), 'LOW/F16C_L': (22, 23, 24), 'LOW/F15E_L': (22, 23, 24), 'LOW/F14D_L': (28, 29), 'LOW/FA18E_L': (28, 29), 'LOW/C130_L': (2, 9)}  # pieces twice there, flames, the far copy, spinning propellers
WINGS = {'F14D': (1, 2, 3, 4, 5, 6, 7, 8)}
_kept = {}


def cut(t, x):
    """splits triangles (n, 3, 8) that cross the plane |x| = x"""
    for side in (1, -1):
        out = []
        for a in t:
            d = a[:, 0] * side - x; up = d > 0
            if up.all() or not up.any() or np.abs(d).min() < 1e-3 and (np.abs(d) < 1e-3).sum() == 2: out.append(a); continue
            k = int(np.flatnonzero(up)[0]) if up.sum() == 1 else int(np.flatnonzero(~up)[0]); p, q, r = a[k], a[(k + 1) % 3], a[(k + 2) % 3]; dp, dq, dr = d[k], d[(k + 1) % 3], d[(k + 2) % 3]
            m, n = p + (q - p) * dp / (dp - dq), p + (r - p) * dp / (dp - dr); out += [np.stack(v) for v in ((p, m, n), (m, q, r), (m, r, n))]
        t = np.array(out)
    return t


def turned(t, at, axis, angle):
    """about an axis (1: up and down, 2: ahead) through at"""
    i, j = {1: (2, 0), 2: (0, 1)}[axis]; c, s = np.cos(angle), np.sin(angle); o = t.copy()
    for k, mid in ((0, at), (3, np.zeros(3))): a, b = t[..., k + i] - mid[i], t[..., k + j] - mid[j]; o[..., k + i], o[..., k + j] = mid[i] + a * c - b * s, mid[j] + b * c + a * s
    return o


def parked(name, level, stowed=False):
    """triangles (n, 3, 3), normals, colours of a plane on its wheels: x right, y up, nose toward -z, floor at 0. stowed: wings swept or folded, as on a deck"""
    if (name, level, stowed) in _kept: return _kept[name, level, stowed]
    f = 'LOW/%s_L' % name if level or name == 'C130' else name + '_H'; made = []
    for k, (t, _, _) in pieces(f).items():
        if not len(t) or k in OUT.get(f, ()): continue
        t = t.astype(float)
        if stowed and name == 'F14D' and k in WINGS[name]: s = np.sign(t[..., 0].mean()); t = turned(t, (s * 2.72, 0, -1.9), 1, s * .82)
        if stowed and name == 'FA18E' and np.abs(t[..., 0]).max() > 4.6 and k != 25 and k != 27:
            t = cut(t, 4.56); out = np.abs(t[..., 0].mean(1)) > 4.56
            for s in (1, -1): q = out & (t[..., 0].mean(1) * s > 0); t[q] = turned(t[q], (s * 4.56, -.27, 0), 2, -s * 1.85)
        made.append(t)
    t = np.concatenate(made); t = t[np.linalg.norm(np.cross(t[:, 1, :3] - t[:, 0, :3], t[:, 2, :3] - t[:, 0, :3]), axis=1) > 1e-7]
    turn = np.array([1., -1., -1.]); p, n = t[..., :3] * turn, t[..., 3:6] * turn; n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-6)
    side = np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]); wrong = (side * n.sum(1)).sum(1) < 0; uv = np.clip(np.round(t[..., 6:8] * 4095), 0, 4095).astype(int)
    p[wrong], n[wrong], uv[wrong] = p[wrong][:, ::-1], n[wrong][:, ::-1], uv[wrong][:, ::-1]
    c = np.stack([uv[..., 0] >> 4, (uv[..., 0] & 15) << 4 | uv[..., 1] >> 8, uv[..., 1] & 255], -1) / 255.
    p[..., 1] += {'C130': 3.35}[name] if name == 'C130' else -p[..., 1].min() - .02; _kept[name, level, stowed] = p, n, c
    return p, n, c


def put(k, name, at=(0, 0, 0), turn=0., stowed=False, thirds=False):
    """onto a Kit; thirds: make_targets.py's numbers for materials. Afterwards corners(k)."""
    p, n, c = parked(name, k.level if k.level < 2 else 1, stowed); a, b = np.cos(turn), np.sin(turn); r = lambda v: np.stack([v[..., 0] * a - v[..., 2] * b, v[..., 1], v[..., 2] * a + v[..., 0] * b], -1)
    k.p.append(r(p) + np.asarray(at, float)); k.n.append(r(n)); k.c.append(c); k.m.append(np.full(len(p), (PAINT + LAYER[name]) / 85. if thirds else PAINT + LAYER[name])); k.piece.append(np.zeros(len(p), int))


def corners(k):
    """a colour for every corner, as the painted ones need"""
    k.c = [np.asarray(c) if np.ndim(c) == 3 else np.repeat(np.asarray(c)[:, None], 3, 1) for c in k.c]; return k


if __name__ == '__main__':
    for n in sys.argv[1:]:
        print(n)
        for k, (t, x, code) in pieces(n).items():
            if not len(t): print('  %2d: nothing read' % k, [hex(c) for c in code[:12]]); continue
            w = t[..., :3].reshape(-1, 3); print('  %2d: %5d triangles' % (k, len(t)), ['%x' % (v & 0x3FFF) for v in np.unique(x)], w.min(0).round(2), w.max(0).round(2), 'uv', t[..., 6:].reshape(-1, 2).min(0).round(2), t[..., 6:].reshape(-1, 2).max(0).round(2))
