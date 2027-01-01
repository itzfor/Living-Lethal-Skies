# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Reads the briefing films (DATA/DUAL/MVBF/BRIEFxx.BIN): 3 films of about 75 pictures each."""
import glob, os, struct
import numpy as np
from game_pictures import DATA, ORDER, unpack_start


def films(path):
    """For each film of the file: list of packed pictures."""
    d = open(path, 'rb').read()
    out = []
    for i in range(struct.unpack('<I', d[:4])[0]):
        o, s = struct.unpack('<2I', d[4 + 8 * i:12 + 8 * i])
        n = struct.unpack('<I', d[o:o + 4])[0]
        out.append([d[o + a:o + a + z] for a, z in (struct.unpack('<2I', d[o + 4 + 8 * k:o + 12 + 8 * k]) for k in range(n))])
    return out


def picture(packed):
    """RGBA array and its used width and height (see game_pictures.grp)."""
    h = struct.unpack('<32I', unpack_start(packed, 0, 128))
    w, hh = h[7], h[8]
    t = unpack_start(packed, 0, 1152 + w * hh)
    pal = np.frombuffer(t, np.uint8, 1024, 128).reshape(256, 4)[ORDER]
    index, k = np.empty((hh, w), np.uint8), 1152
    for x in range(0, w, h[9]):
        n = min(h[9], w - x)
        index[:, x:x + n] = np.frombuffer(t, np.uint8, n * hh, k).reshape(hh, n)
        k += n * hh
    return pal[index], (h[10], h[11])


def files():
    return sorted(glob.glob(os.path.join(DATA, 'DUAL/MVBF/BRIEF*.BIN')))
