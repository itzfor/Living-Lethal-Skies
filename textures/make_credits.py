# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges the credits (DATA/DUAL/DAT/STAFF*.DAT) 4 times: textures/remaster/menu/credits_*.png,
listed in textures/remaster/credits.txt (columns as menu.txt). The credits are one long picture cut in strips: it is enlarged whole,
so that writing on a cut fits together."""
import os
import numpy as np
from PIL import Image
import game_pictures, make_menu, make_world

OUT = make_menu.OUT
lines = {}


def save(name, a, big):
    h, w = a.shape[:2]
    Image.fromarray(big).save(os.path.join(OUT, name + '.png'))
    lines[make_world.fingerprint(a)] = f'menu/{name}.png 4 0 0 {w} {h} {make_world.fingerprint(a):016x} {make_world.fingerprint(a[h // 2]):016x}'


def enlarged(a):
    """The writing is grey towards its edges, on black: only its shape is enlarged, and the edges become see-through instead."""
    seen = a[..., 3] > 0
    if not seen.any():
        return np.zeros((a.shape[0] * 4, a.shape[1] * 4, 4), np.uint8)
    white = a[seen][:, :3].max(0)
    shape = np.where(seen, a[..., :3].max(2) * (128 / white.max()), 0)
    alpha = make_world.enlarge_alpha((shape + 0.5).astype(np.uint8))
    return np.dstack([np.broadcast_to(white, alpha.shape + (3,)), alpha]).astype(np.uint8)


if __name__ == '__main__':
    for f in ('STAFFUS', 'STAFFEU', 'STAFF'):
        parts = [a for _, a, _ in game_pictures.grp(f + '.DAT')]
        strips = [a for a in parts if a.shape[0] == 256]
        big = enlarged(np.vstack(strips))
        for i, a in enumerate(strips):
            if make_world.fingerprint(a) not in lines:
                save(f'credits_{f.lower()}_{i:02d}', a, big[i * 1024:i * 1024 + 1024])
        for i, a in enumerate(a for a in parts if a.shape[0] != 256):
            if make_world.fingerprint(a) not in lines:
                save(f'credits_{f.lower()}_page{i}', a, enlarged(a))
    with open(os.path.join(make_world.OUT, 'credits.txt'), 'w', newline='\n') as f:
        f.write('# Made by textures/make_credits.py\n' + '\n'.join(lines.values()) + '\n')
