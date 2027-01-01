# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""base_list.py <base.npz of base_mesh.py> [map.png]: the game's buildings on the air base, near triangles joined: middle, size, height, textures; the map shows them from above"""
import sys, numpy as np
from scipy.ndimage import label, binary_dilation
from PIL import Image, ImageDraw
d = np.load(sys.argv[1]); t, b = d['t'], d['b']; X0, Z0, X1, Z1, C = 9400, 7600, 11400, 11000, 1.
high = (t[..., 1].max(1) > 21.2) & ~np.isin(b, (8832, 8896, 8768, 10432, 10816, 15424, 8352)); t, b = t[high], b[high]
def drawn(q):
    im = Image.new('L', (int((X1 - X0) / C), int((Z1 - Z0) / C))); p = ImageDraw.Draw(im)
    for s in q: s = [((x - X0) / C, (z - Z0) / C) for x, _, z in s]; p.polygon(s, 255); p.line(s + s[:1], 255)
    return np.asarray(im) > 0
lab, n = label(binary_dilation(drawn(t), iterations=2)); c = t.mean(1); own = lab[((c[:, 2] - Z0) / C).astype(int).clip(0, lab.shape[0] - 1), ((c[:, 0] - X0) / C).astype(int).clip(0, lab.shape[1] - 1)]
im = Image.new('RGB', (lab.shape[1], lab.shape[0]), (30, 30, 30)); p = ImageDraw.Draw(im)
for k in range(1, n + 1):
    q = t[own == k]
    if len(q) < 2: continue
    lo, hi = q.reshape(-1, 3).min(0), q.reshape(-1, 3).max(0); big = max(hi[0] - lo[0], hi[2] - lo[2]) > 8
    if big: print('%3d  middle %.1f %.1f  size %.1f x %.1f  height %.1f..%.1f  n %d  tex %s' % (k, *((lo + hi) / 2)[[0, 2]], *(hi - lo)[[0, 2]], lo[1], hi[1], len(q), sorted(set(b[own == k].tolist()))))
    for s in q: p.polygon([((x - X0) / C, (z - Z0) / C) for x, _, z in s], outline=(200, 170, 90) if big else (90, 90, 160))
    if big: p.text(((lo[0] - X0) / C, (hi[2] - Z0) / C), str(k), (255, 80, 80))
if len(sys.argv) > 2: im.save(sys.argv[2])
