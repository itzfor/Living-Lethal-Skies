# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python -I pack_materials.py: living_skies/materials/<name>_d.jpg, _n.jpg (Poly Haven, CC0, see SOURCES.md there) -> textures/remaster/models/materials.bin (gs_hw_rocks.inl).
'LSM1', count, side, sizes; for each material all sizes of its colour (BC1; its own mean is 0.5, the model's colour says what it is), then for each its slopes (BC5)."""
import os, sys, io, site; sys.path.append(site.getusersitepackages())
import numpy as np
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__)); SRC = os.path.join(here, '..', 'materials'); SIDE = 1024
NAMES = ['concrete_layers_02', 'concrete_panels', 'concrete_floor_worn_001', 'corrugated_iron_02', 'worn_corrugated_iron', 'box_profile_metal_sheet', 'green_metal_rust', 'metal_plate', 'rusty_metal_02', 'brick_wall_10',
         'painted_plaster_wall', 'rusty_painted_metal', 'brushed_concrete', 'grey_plaster_03', 'canyon12']  # canyon12: canyon() below


def canyon():
    """the layered wall of mission 12's canyon, from the game's own picture (objects/map12.png, made by make_objects.py): so that our rocks there are of the same stone. Colour and slopes, both repeat."""
    a = np.asarray(Image.open(os.path.join(here, '..', '..', 'textures', 'remaster', 'objects', 'map12.png')).convert('RGB').crop((0, 190, 1024, 930)).resize((SIDE, SIDE), Image.LANCZOS)).astype(float) / 255
    n = SIDE // 8; t = np.linspace(0, 1, n)[:, None, None]  # its top runs into its foot, its left into its right
    for _ in range(2): b = a[:SIDE - n].copy(); b[:n] = a[SIDE - n:] * (1 - t) + a[:n] * t; a = np.asarray([np.asarray(Image.fromarray((b[..., c] * 255).astype('f4')).resize((SIDE, SIDE), Image.BICUBIC)) for c in range(3)]).transpose(1, 2, 0) / 255; a = a.transpose(1, 0, 2)
    h = a.mean(2); h = sum(np.asarray(Image.fromarray(np.tile(h, (3, 3)).astype('f4')).resize((3 * SIDE // k,) * 2, Image.BOX).resize((3 * SIDE,) * 2, Image.BICUBIC))[SIDE:2 * SIDE, SIDE:2 * SIDE] * k ** .5 for k in (2, 6, 16)) * 14
    x, y = (np.roll(h, 1, i) - np.roll(h, -1, i) for i in (1, 0)); g = np.stack([x, y, np.ones_like(x) * 2.], -1); g /= np.linalg.norm(g, axis=2, keepdims=True)
    return np.clip(a, 0, 1), g * .5 + .5


def dds(im, kind): b = io.BytesIO(); im.save(b, 'DDS', pixel_format=kind); return b.getvalue()[128 if kind == 'DXT1' else 148:]


if __name__ == '__main__':
    colour, slope = [], []
    for n in NAMES:
        own = canyon() if n == 'canyon12' else None; a = own[0] if own else np.asarray(Image.open(f'{SRC}/{n}_d.jpg').convert('RGB').resize((SIDE, SIDE), Image.LANCZOS)).astype(float) / 255
        low = np.asarray(Image.fromarray((a * 255).astype('u1')).resize((4, 4), Image.BOX).resize((SIDE, SIDE), Image.BICUBIC)).astype(float) / 255
        a = np.clip(a / (.5 * low + .5 * a.mean((0, 1))) * .5, 0, 1)  # large blotches evened out, or the repeats show
        g = own[1] if own else np.asarray(Image.open(f'{SRC}/{n}_n.jpg').convert('RGB').resize((SIDE, SIDE), Image.LANCZOS)).astype(float) / 255
        if own: Image.fromarray(np.concatenate([a, g], 1).__mul__(255).astype('u1')).save(os.path.join(here, '..', 'tests', 'runs', 'canyon12.png'))
        s = SIDE
        while s >= 4:
            colour.append(dds(Image.fromarray(np.round(a * 255).astype('u1')), 'DXT1')); slope.append(dds(Image.fromarray(np.round(g * 255).astype('u1')), 'BC5'))
            assert len(colour[-1]) == s * s // 2 and len(slope[-1]) == s * s, (n, s, len(colour[-1]), len(slope[-1]))
            a, g = (q.reshape(s // 2, 2, s // 2, 2, 3).mean((1, 3)) for q in (a, g)); s //= 2
    out = os.path.join(here, '..', '..', 'textures', 'remaster', 'models', 'materials.bin')
    with open(out, 'wb') as f: f.write(b'LSM1' + np.array([len(NAMES), SIDE, len(colour) // len(NAMES)], '<u4').tobytes()); [f.write(q) for q in colour + slope]
    print(len(NAMES), 'materials, %.1f MB' % (os.path.getsize(out) / 1e6))
    if len(sys.argv) > 1:
        im = Image.new('RGB', (7 * 270, 2 * 270)); [im.paste(Image.open(f'{SRC}/{n}_d.jpg').convert('RGB').resize((270, 270)), (i % 7 * 270, i // 7 * 270)) for i, n in enumerate(NAMES[:14])]; im.save(sys.argv[1])
