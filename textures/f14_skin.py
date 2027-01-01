# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python -I textures/f14_skin.py gray | pbr | yours | before: which F-14 pictures the game uses. Restart the game afterwards.
  gray    your jet: F14_textures/clean_3d_gray (picture, normal, roughness, metallic); far and enemy F-14 as in "yours"
  pbr     your jet: F14_textures/pbr_rebuild (picture, normal, roughness, metallic); far and enemy F-14 as in "yours"
  yours   the ones upscaled by hand (F14_textures/upscaled)      before   make_planes.py's
All stay in remaster/world; only their names in world.txt change. The folders in F14_textures are only read, and are read again each time.
Every one also writes remaster/surface/plane_f14d_h.png for planeLight (gs_hw_renderer.inl): the three maps in one picture (of clean_3d_gray, else of pbr_rebuild), every value as it is
(linear, no sRGB): R, G = normal x, y (OpenGL, +Y up; z follows from them), B = roughness, A = metallic."""
import os, re, site, sys
sys.path.append(site.getusersitepackages())
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'); world = os.path.join(root, 'textures', 'remaster', 'world'); index = world + '.txt'
NAMES = {'plane_f14d_h': 'f14_player', 'plane_low_f14d_l': 'f14_far', 'plane_enemy_f14d_w': 'f14_enemy'}
def fitted(normal, rough, metal):
    """The maps' blocks put where the model really has the part (measured in the game with PS2X_PRIM_LOG, which gives the place in the picture of every corner)."""
    normal = np.asarray(normal)[..., :2].astype(np.float32); rough, metal = np.asarray(rough).astype(np.float32), np.asarray(metal).astype(np.float32)
    def mask(shapes):
        m = Image.new('L', (4096, 2048)); d = ImageDraw.Draw(m)
        for s in shapes: d.polygon(s, fill=255)
        return np.asarray(m.filter(ImageFilter.GaussianBlur(1.5))).astype(np.float32) / 255
    def box(x, y, X, Y): return [(x, y), (X, y), (X, Y), (x, Y)]
    def put(a, m, v): return a * (1 - m) + v * m
    # Nozzles: the blocks also lay on the white paint before and beside them, which then shone like a mirror.
    one = [(527, 1849), (667, 1849), (667, 1901), (662, 1901), (630, 1972), (503, 1972), (473, 1900), (505, 1898)]; two = [(1583 - x, y) for x, y in one]
    nozzle = mask([[(x + by, y) for x, y in q] for q in (one, two) for by in (0, 1568)]); beside = mask([box(x, 1804, x + 215, 1984) for x in (468, 900, 2036, 2468)]) * (1 - nozzle)
    rough, metal = put(rough, beside, 128), put(metal, beside, 10)
    # Canopy: its glass is the dark block at 2500..2930, 442..640. Where the maps have glass is the dull black paint before and behind the canopy.
    paint = mask([box(720, 292, 850, 444), box(708, 636, 860, 856)]) * (rough < 60); rough = put(rough, paint, 209)
    glass = mask([box(2510, 444, 2920, 640)]); normal = put(normal, glass[..., None], 127.5)  # no brushed metal on glass
    return np.dstack([normal, put(rough, glass, 31), put(metal, glass, 0)]).round().astype(np.uint8)
which = sys.argv[1]; assert which in ('gray', 'pbr', 'yours', 'before'); maps = 'clean_3d_gray' if which == 'gray' else 'pbr_rebuild'
def load(folder, file, mode): return Image.open(os.path.join(root, 'F14_textures', folder, file + '.png')).convert(mode)
text = open(index, newline='').read()
for name, file in NAMES.items():
    tag = '' if which == 'before' else '_' + which if file == 'f14_player' else '_yours'
    if tag:
        old = Image.open(os.path.join(world, name + '.png')).convert('RGBA'); new = load('upscaled' if tag == '_yours' else maps, file, 'RGB')
        assert new.size == old.size, (file, new.size, 'must be', old.size)  # another size: the first two numbers in world.txt too
        Image.fromarray(np.dstack([np.asarray(new), np.asarray(old)[..., 3]])).save(os.path.join(world, name + tag + '.png'))  # alpha (see_through_mask) as the game has it
    if file == 'f14_player':
        normal, rough, metal = (load(maps, file + m, k) for m, k in (('_normal', 'RGB'), ('_roughness', 'L'), ('_metallic', 'L')))
        assert normal.size == rough.size == metal.size == (4096, 2048)
        os.makedirs(os.path.join(root, 'textures', 'remaster', 'surface'), exist_ok=True)
        Image.fromarray(fitted(normal, rough, metal)).save(os.path.join(root, 'textures', 'remaster', 'surface', name + '.png'))
    text, n = re.subn(r'(?m)^world/%s(_yours|_pbr|_gray)?\.png ' % name, 'world/%s%s.png ' % (name, tag), text); assert n == 1, name
open(index, 'w', newline='').write(text); print('the F-14 wears:', which)
