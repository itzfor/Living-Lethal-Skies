# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""shapes.py <mission> <out.jpg> <object>...: the game's own shape of these objects, seen from a corner above; sizes printed."""
import sys, os, subprocess
import numpy as np
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
from mpl_toolkits.mplot3d.art3d import Poly3DCollection
here = os.path.dirname(os.path.abspath(__file__)); m = sys.argv[1]; ids = sys.argv[3:]
ram = os.path.join(here, '..', 'tests', 'runs', 'o' + m, 'ram.bin'); out = os.path.join(here, '..', 'tests', 'runs', 'o' + m)
fig = plt.figure(figsize=(19, 6.4 * ((len(ids) + 2) // 3)))
for s, i in enumerate(ids):
    f = os.path.join(out, f'obj{i}.npz'); p = subprocess.run([sys.executable, os.path.join(here, 'read_model.py'), ram, i, f], capture_output=True, text=True); print('object', i); print(p.stdout[-1500:], p.stderr[-300:])
    d = np.load(f); ax = fig.add_subplot((len(ids) + 2) // 3, 3, s + 1, projection='3d'); all_ = []
    for k in d.files:
        if k[0] != 'p': continue
        v = d[k][:, :, :3]; all_.append(v.reshape(-1, 3)); n = np.cross(v[:, 1] - v[:, 0], v[:, 2] - v[:, 0]); n /= np.linalg.norm(n, axis=1)[:, None] + 1e-9
        c = .55 + .4 * np.abs(n @ [.35, .8, .5]); ax.add_collection3d(Poly3DCollection(np.stack([v[..., 0], v[..., 2], -v[..., 1]], -1), facecolor=np.stack([c, c, c], -1), edgecolor='k', linewidth=.25))
    a = np.concatenate(all_); lo, hi = a.min(0), a.max(0); r = (hi - lo).max() / 2; c = (lo + hi) / 2
    ax.set_xlim(c[0] - r, c[0] + r); ax.set_ylim(c[2] - r, c[2] + r); ax.set_zlim(-c[1] - r, -c[1] + r); ax.view_init(35, -55); ax.set_title(f'object {i}')
plt.tight_layout(); plt.savefig(sys.argv[2], dpi=70)
