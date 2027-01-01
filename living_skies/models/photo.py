# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""photo.py <mission> <out.npz>: for worlds/wild.py: the map's own picture (1280 x 1280, 16 m a point, red green blue 0..255) and where every object of the game stands (x, z on the map, object)."""
import sys, os, struct
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(here, '..', '..', 'textures')); import make_ground
m = int(sys.argv[1]); got = make_ground.read_map(m)  # none for the canyons (4, 12): plain grey
pic = got[1][got[0]][:, :, :3].astype('f4').reshape(1280, 2, 1280, 2, 3).mean((1, 3)).astype('u1') if got else np.full((1280, 1280, 3), 90, 'u1')
r = open(os.path.join(here, '..', 'tests', 'runs', f'o{m}', 'ram.bin'), 'rb').read(); u = lambda a: struct.unpack_from('<I', r, a & 0x1FFFFFF)[0]; b = u(0x49EC70 - 0x5C28); at = []
for i in range(256):
    a = b + i * 0x130; n = u(a + 0xCC) >> 16
    if 0 < n < 256 and u(a + 8): x, y, z = struct.unpack_from('<3f', r, (a + 0x20) & 0x1FFFFFF); at.append((x + 10496, -z + 10496, i, -y))
np.savez(sys.argv[2], pic=pic, at=np.array(at, 'f4').reshape(-1, 4)); print('mission', m, len(at), 'objects; picture means', pic.mean((0, 1)).round())
