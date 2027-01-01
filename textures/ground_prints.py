# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Takes the fingerprints of the ground's tiles out of textures/remaster/ground/*.bin: textures/remaster/ground_prints.bin.

Usage: python textures/ground_prints.py          (after make_ground.py)
The game finds its camera by the ground it recognises (gs_texture_pack::groundPlace). A player without HD ground needs these numbers, or
the land has no light and all our things float. No art in it, so it is in git and in the clean build.
File: 'GPR1', number of maps; for each: number of the map, tiles; for each tile: fingerprints of the whole and of the middle row.
"""
import glob, os, struct
import numpy as np

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'remaster')
files = sorted(glob.glob(HERE + '/ground/map*.bin'))
with open(HERE + '/ground_prints.bin', 'wb') as out:
    out.write(b'GPR1' + struct.pack('<I', len(files)))
    for p in files:
        with open(p, 'rb') as f:
            magic, tiles, sets = struct.unpack('<4sII', f.read(12))
            assert magic == b'GRD1' and tiles == 1600, p
            e = np.frombuffer(f.read(tiles * sets * 32), '<u8').reshape(-1, 4)
        out.write(struct.pack('<II', int(os.path.basename(p)[3:5]), len(e)) + e[:, :2].tobytes())
        print(os.path.basename(p), len(e))
