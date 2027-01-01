# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""check_upscaled.py <folder of pictures> [sheet.jpg]: are upscaled plane pictures the same layout, size and colour as PLANE_textures/original; their maps. Run with -I; PYLIBS = folder of numpy."""
import glob, os, sys
sys.path.append(os.environ.get('PYLIBS', ''))
import numpy as np
from PIL import Image
Image.MAX_IMAGE_PIXELS = 140_000_000
src = sys.argv[1]; ref = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'PLANE_textures', 'original', os.path.basename(os.path.normpath(src)))
rows = []
for f in sorted(glob.glob(src + '/*.png')):
    n = os.path.basename(f)[:-4]; im = Image.open(f); im.load(); kind = next((k for k in ('_normal', '_roughness', '_metallic') if n.endswith(k)), '')
    a = np.asarray(im.convert('RGB').resize((1024, 512), Image.BOX)).astype(float)
    if kind: print(f'   {n:22} {im.size} {im.mode} mean {a.mean((0, 1)).round().astype(int)} spread {a.std((0, 1)).round(1)}'); continue
    q = Image.open(os.path.join(ref, n + '.png')).convert('RGB'); b = np.asarray(q.resize((1024, 512))).astype(float); g, h = a.mean(2), b.mean(2)
    best = max((np.corrcoef(np.roll(g, (y, x), (0, 1)).ravel(), h.ravel())[0, 1], x, y) for x in range(-4, 5) for y in range(-4, 5)); al = np.asarray(im)[..., 3] if im.mode == 'RGBA' else None
    print(f'{n:10} {im.size} {im.mode} x{im.width / q.width:g} same {np.corrcoef(g.ravel(), h.ravel())[0, 1]:.3f} best {best[0]:.3f} at {best[1:]} off {abs(a - b).mean():.1f} mean {a.mean((0, 1)).round().astype(int)} was {b.mean((0, 1)).round().astype(int)} alpha {None if al is None else (al.min(), al.max())}')
    rows.append((n, q, im))
if len(sys.argv) > 2:
    s = Image.new('RGB', (1920, 240 * len(rows)))
    for r, (n, q, im) in enumerate(rows):
        s.paste(q.resize((480, 240)), (0, r * 240)); s.paste(im.convert('RGB').resize((480, 240)), (480, r * 240))
        for c, k in enumerate(('_normal', '_roughness', '_metallic')):
            p = f'{src}/{n}{k}.png'
            if os.path.exists(p): s.paste(Image.open(p).convert('RGB').resize((320, 160)), (960 + c * 320, r * 240))
    s.save(sys.argv[2], quality=92)
