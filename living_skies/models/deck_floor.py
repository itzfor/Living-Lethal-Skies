# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""deck_floor.py: shadows of the planes on the deck of our carrier (parts of targets/carrier.py) -> floor<mission>.bin (floors.py)."""
import os, struct, sys, re
import numpy as np
import floors
here = os.path.dirname(os.path.abspath(__file__)); runs = os.path.join(here, '..', 'tests', 'runs')
d = np.load(os.path.join(runs, 'targets', 'carrier.npz')); p, m = d['0_1_p'].astype(float), d['0_1_m'] * 85; p = p[(m > 15.5) & (m < 24.5)]  # the planes only
q = d['0_1_p'].astype(float); y = np.sort(p[..., 1].ravel())[50]
for mission, obj in ((1, 52), (11, 64), (17, 64), (20, 48)):
    ram = open(os.path.join(runs, f'o{mission}', 'ram.bin'), 'rb').read(); objs = struct.unpack_from('<I', ram, 0x49EC70 - 0x5C28)[0] + obj * 0x130
    turn, at = struct.unpack_from('<3f', ram, objs + 0x10)[1], struct.unpack_from('<3f', ram, objs + 0x20); c, s = np.cos(turn), np.sin(turn)
    x, z = p[..., 0], -p[..., 2]; X, Z = at[0] + x * c + z * s, at[2] - x * s + z * c
    look = open(os.path.join(here, '..', '..', 'textures', 'remaster', 'looks', f'mission{mission:02}.txt')).read(); sun = re.search(r'^sun = (.*)$', look, re.M); sun = [float(v) for v in sun[1].split()[:3]] if sun else [.4866, -.6444, -.59]
    print(mission, 'at', at, 'turn', round(turn, 2), 'sun', sun); floors.write(mission, np.stack([X + 10496, p[..., 1] - at[1], 10496 - Z], -1), y - at[1], np.array([sun[0], -sun[1], -sun[2]]))
