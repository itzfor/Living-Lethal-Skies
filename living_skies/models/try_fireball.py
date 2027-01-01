# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""try_fireball.py <puffs.npz> <p.txt: the [puff] lines of PS2X_FIRE_LOG=2> <folder of burst pictures without fire> <out.png>: the new fireball laid over still pictures, before it goes into the game."""
import sys, re, numpy as np
from PIL import Image
from scipy.ndimage import map_coordinates
film = np.load(sys.argv[1])['film'].astype(np.float32) / 255; N = len(film)
D = {}
for l in open(sys.argv[2]):
    w = l.split()
    if not re.fullmatch(r'\[puff\] \d+ t\w+ blend \w+ type 4( \| \S+ \S+ z \w+ uv \S+ \S+ q \S+ c [0-9a-f]{8}){3}', l.strip()): continue  # another message in between
    if w[2] == 't3a70' and w[4] == '48': D.setdefault(int(w[1]), []).append([[float(v) for v in p.split()[:2]] + [float(v) for v in re.search(r'uv (\S+) (\S+)', p).groups()] + [int(p.split()[-1][6:], 16), int(p.split()[3], 16)] for p in l.split('|')[1:]])
K = sorted(D); bg = np.asarray(Image.open(sys.argv[3]).convert('RGB').resize((1920, 1080))).astype(np.float32) / 255
def ramp(h):
    P = [0, .22, .45, .68, .86, 1]; C = np.array([(.05, .02, .01), (.42, .09, .02), (.92, .34, .07), (1, .60, .20), (1, .84, .50), (1, .96, .80)])
    return np.stack([np.interp(h, P, C[:, i]) for i in range(3)], -1)
AGE, THIN, RIM, COOL = (float(v) for v in sys.argv[5:9])
tiles = []
for step in (2, 8, 16, 26, 40, 55):
    im = bg.copy(); T = D[K[min(step, len(K) - 1)]]
    for t0 in sorted(T[::2], key=lambda t: t[0][5]):  # the farthest first
        p = np.array([v[:2] for v in t0]) * [3, 1080 / 224]; uv = np.array([v[2:4] for v in t0]); uv[:, 0] = (uv[:, 0] - .5) * 2; al = t0[0][4]
        m = np.linalg.solve(np.c_[p, np.ones(3)], uv); q = np.vstack([p, p[1] + p[2] - p[0]]); lo = np.maximum(np.floor(q.min(0)).astype(int), 0); hi = np.minimum(np.ceil(q.max(0)).astype(int), [1920, 1080])
        if (hi <= lo).any(): continue
        Y, X = np.mgrid[lo[1]:hi[1], lo[0]:hi[0]]; st = np.stack([X, Y, np.ones_like(X)], -1) @ m; ok = ((st >= 0) & (st <= 1)).all(-1)
        rr = ((st[..., :2] * 2 - 1) ** 2).sum(-1); f = np.clip((44 - al) * AGE + RIM * rr, 0, N - 1.001)  # cools from outside in
        c = np.stack([map_coordinates(film[..., i], [f, st[..., 1] * 127, st[..., 0] * 127], order=1, mode='nearest') for i in range(4)], -1)
        c[..., 1] *= np.clip(COOL + (1 - COOL) * (al - 22) / 22, .3, 1)
        hy, hx = np.gradient(c[..., 2]) if min(c.shape[:2]) > 2 else (0, 0); size = np.hypot(*(p[1] - p[0]))
        light = np.clip(.5 + (hy * -.0 + hy * .9 + hx * .45) * size * .55, 0, 1)
        smoke = np.array([.105, .088, .075]) + light[..., None] * np.array([.36, .30, .245]) * (.5 + .5 * c[..., :1])
        h = c[..., 1]; fire = ramp(h); w = np.clip((h - .10) / .35, 0, 1)[..., None]
        a = (c[..., 3] * ok * np.clip(al / 26, 0, 1) ** 1.3 * .92)[..., None]; cover = a * (THIN + (1 - THIN) * w)
        r = im[lo[1]:hi[1], lo[0]:hi[0]]; r[:] = r * (1 - cover) + smoke * (1 - w) * cover + fire * w * a; over = np.maximum(r - .8, 0); r[:] = r - over + .2 * (1 - np.exp(-over / .2))
    q = np.array([v[:2] for t in T for v in t]) * [3, 1080 / 224]; cx, cy = np.median(q, 0).astype(int); cx = min(max(cx, 320), 1600); cy = min(max(cy, 270), 810)
    tiles.append(im[cy - 270:cy + 270, cx - 320:cx + 320])
o = np.vstack([np.hstack(tiles[:3]), np.hstack(tiles[3:])]); Image.fromarray(np.clip(o * 255, 0, 255).astype(np.uint8)).save(sys.argv[4])
