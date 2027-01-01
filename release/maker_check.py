# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python release/maker_check.py <game folder> : are the HD textures the maker made the ones we have in textures/remaster? Largest and mean difference, 0..255; sizes. Pictures by hand (_yours) are compared with the automatic ones."""
import os, re, sys
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image
Image.MAX_IMAGE_PIXELS = None
hd = os.path.join(sys.argv[1], 'HD Textures'); ref = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'textures', 'remaster')
def one(n):
    b = os.path.join(ref, re.sub(r'_(yours|gray|pbr)(?=\.png$)', '', n)); a = os.path.join(hd, n)
    if not os.path.exists(b): return n, 'not in ours', 0, 0
    if n.endswith('.bin'):
        x, y = (np.fromfile(p, np.uint8) for p in (a, b))
        return (n, 'size', 0, 0) if x.size != y.size else (n, 'ok' if (x == y).all() else 'other', int((x != y).sum()), float((x != y).mean()))
    x, y = (np.asarray(Image.open(p).convert('RGBA')).astype(np.int16) for p in (a, b))
    if x.shape != y.shape: return n, f'size {x.shape} {y.shape}', 0, 0
    d = np.abs(x - y); return n, 'ok' if d.max() == 0 else 'other', int(d.max()), float(d.mean())
names = sorted(os.path.relpath(os.path.join(r, f), hd).replace('\\', '/') for r, _, fs in os.walk(hd) for f in fs if f.endswith(('.png', '.bin')))
with ThreadPoolExecutor(8) as p: out = list(p.map(one, names))
same = [o for o in out if o[1] == 'ok']; print(len(out), 'files,', len(same), 'the same to the last bit')
for o in sorted((o for o in out if o[1] != 'ok'), key=lambda o: -o[3])[:25]: print('  %-42s %-12s largest %d mean %.4f' % o)
