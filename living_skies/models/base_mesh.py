# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""base_mesh.py <log of PS2X_FLOOR_LOG=2> <out.npz>: the air base as the game draws it: triangles on the map (n,3,3: x, height, z) and their picture (tbp); seen from several sides, each kept once."""
import sys, re, numpy as np
T, B = [], []
for l in open(sys.argv[1], errors='replace'):
    m = re.match(r'\[tri\] ([-\d.]+),([-\d.]+),([-\d.]+) ([-\d.]+),([-\d.]+),([-\d.]+) ([-\d.]+),([-\d.]+),([-\d.]+) (\d+) (\w+) (\d)', l)
    if m and m[12] == '0' and m[10] not in ('6720', '7744'): T.append([float(m[k]) for k in range(1, 10)]); B.append(int(m[10]))
T = np.array(T).reshape(-1, 3, 3); B = np.array(B); on = (T[..., 0] > 9400).all(1) & (T[..., 0] < 11400).all(1) & (T[..., 2] > 7600).all(1) & (T[..., 2] < 11000).all(1) & (T[..., 1] > 10).all(1) & (T[..., 1] < 110).all(1); T, B = T[on], B[on]
key = np.round(T.mean(1) / 1.5).astype(int); _, one = np.unique(np.c_[key, B], axis=0, return_index=True); T, B = T[one], B[one]; np.savez(sys.argv[2], t=T, b=B); print(len(T), 'triangles')
