# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""floor_heights.py <log of PS2X_FLOOR_LOG=2>: how high the sheets of the air base (missions 5, 19) really lie. The log's heights carry the camera's small error; the land there is known (17.65, land.bin): what it is off by is taken away."""
import sys, re, numpy as np
P = {}
for l in open(sys.argv[1], errors='replace'):
    m = re.match(r'\[tri\] ([-\d.]+),([-\d.]+),([-\d.]+) ([-\d.]+),([-\d.]+),([-\d.]+) ([-\d.]+),([-\d.]+),([-\d.]+) (\d+) (\w+) (\d) (\d+)', l)
    if m: P.setdefault(int(m[13]), {}).setdefault(int(m[10]), []).append(np.array([float(m[k]) for k in range(1, 10)]).reshape(3, 3))
for f, by in sorted(P.items()):
    land = np.concatenate(by.get(6720, [np.zeros((0, 3))])); ok = (np.abs(land[:, 0] - 10500) < 700) & (np.abs(land[:, 2] - 9400) < 700) & (np.abs(land[:, 1] - 18) < 3); land = land[ok]
    if len(land) < 12: continue
    A = lambda q: np.c_[np.ones(len(q)), q[:, 0] - 10500, q[:, 2] - 9400]; fit = np.linalg.lstsq(A(land), land[:, 1] - 17.65, rcond=None)[0]; print('picture', f, 'land', len(land), 'left over %.3f' % np.std(land[:, 1] - 17.65 - A(land) @ fit))
    for tbp, t in sorted(by.items()):
        t = np.array(t); t = t[(np.ptp(t[..., 1], 1) < .8)]; q = t.reshape(-1, 3); q = q[(np.abs(q[:, 0] - 10550) < 500) & (np.abs(q[:, 2] - 9400) < 500)]
        if len(q) and tbp not in (6720, 7744): h = q[:, 1] - A(q) @ fit; h = h[h < 21]; len(h) > 5 and print('   ', tbp, len(h), 'corners at', np.percentile(h, [2, 25, 50, 75, 98]).round(2))
