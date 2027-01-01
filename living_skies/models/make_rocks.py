# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Desert rocks for Living Skies, made by Blender without its window.

blender -b --factory-startup -P make_rocks.py -- <out.npz> [picture.png]

Each kind: tilted blocks of layered stone melted into one body (voxel remesh), weathered along its layers, thinned out to three
levels of detail, crevices darkened (ambient occlusion baked by Cycles into the corners). Sizes: 1 = the rock's half width; z up; the
ground is z = 0 and the body goes on a little below it.
"""
import sys, math
import numpy as np
import bpy
from mathutils import Matrix, Vector

args = sys.argv[sys.argv.index('--') + 1:]
OUT, PIC = args[0], args[1] if len(args) > 1 else None
LEVELS = (6000, 1100, 160)  # triangles
# name, blocks, width spread, height, layers' tilt in degrees, layers per unit of height, seed
KINDS = [('outcrop_a', 9, 0.95, 0.62, 16, 9, 1), ('outcrop_b', 11, 1.0, 0.45, 24, 11, 2), ('outcrop_c', 8, 0.85, 0.85, 10, 8, 3), ('ledge', 7, 1.0, 0.30, 7, 14, 4),
         ('stack', 5, 0.55, 1.15, 5, 7, 5), ('boulder_a', 1, 0, 0.85, 20, 5, 6), ('boulder_b', 1, 0, 0.7, 35, 4, 7), ('boulder_c', 2, 0.4, 0.75, 12, 6, 8)]


def noise(p, seed):
    """Smooth noise -1..1 at the points p (n, 3)."""
    i = np.floor(p).astype(np.int64)
    f = p - i
    f = f * f * f * (f * (f * 6 - 15) + 10)
    out = np.zeros(len(p))
    for c in range(8):
        o = np.array([c & 1, c >> 1 & 1, c >> 2 & 1])
        q = i + o
        h = (q[:, 0] * 374761393 + q[:, 1] * 668265263 + q[:, 2] * 1274126177 + seed * 974711) & 0xFFFFFFFF
        h = ((h ^ (h >> 13)) * 1103515245) & 0xFFFFFFFF
        out += ((h ^ (h >> 16)) & 0xFFFF) / 32767.5 * np.prod(np.where(o, f, 1 - f), 1)
    return out - 1


def many(p, seed, times=4):
    return sum(noise(p * 2 ** k + 7.3 * k, seed + k) / 2 ** k for k in range(times)) / 1.6


def block(rng, at, size, turn):
    """A cube with corners cut off by random planes."""
    import bmesh
    b = bmesh.new()
    bmesh.ops.create_cube(b, size=2)
    for _ in range(9):
        n = Vector(rng.normal(size=3) * (1, 1, 0.7)).normalized()
        bmesh.ops.bisect_plane(b, geom=b.verts[:] + b.edges[:] + b.faces[:], plane_co=n * rng.uniform(0.80, 1.12), plane_no=n, clear_outer=True)
        bmesh.ops.holes_fill(b, edges=[e for e in b.edges if e.is_boundary])
    b.transform(Matrix.Translation(at) @ turn @ Matrix.Diagonal((*size, 1)))
    m = bpy.data.meshes.new('block')
    b.to_mesh(m)
    b.free()
    return m


def applied(o):
    m = bpy.data.meshes.new_from_object(o.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    o.modifiers.clear()
    o.data = m


def corners(m):
    v = np.empty(len(m.vertices) * 3, np.float32)
    m.vertices.foreach_get('co', v)
    return v.reshape(-1, 3).astype(float)


def rock(name, blocks, spread, high, tilt, layers, seed):
    rng = np.random.default_rng(seed)
    lean = Matrix.Rotation(rng.uniform(0, 6.28), 4, 'Z') @ Matrix.Rotation(math.radians(tilt), 4, 'X')
    import bmesh
    all_ = bmesh.new()
    for k in range(blocks):
        out = 0 if blocks == 1 else spread * (k / blocks) ** 0.7
        way = rng.uniform(0, 6.28)
        big = 1.0 if blocks == 1 else rng.uniform(0.28, 0.5) * (1.15 - 0.55 * out)
        tall = high * (1 - 0.72 * out ** 1.3) * rng.uniform(0.75, 1.1)
        turn = lean @ Matrix.Rotation(rng.uniform(-0.5, 0.5) + (k % 2) * 1.57, 4, 'Z') @ Matrix.Rotation(rng.uniform(-0.12, 0.12), 4, 'X')
        size = (big * rng.uniform(0.9, 1.35), big * rng.uniform(0.65, 1.0), tall * 0.62 + 0.10)
        all_.from_mesh(block(rng, (math.cos(way) * out * 0.85, math.sin(way) * out * 0.7, tall * 0.38), size, turn))
    m = bpy.data.meshes.new(name)
    all_.to_mesh(m)
    o = bpy.data.objects.new(name, m)
    bpy.context.collection.objects.link(o)
    r = o.modifiers.new('one', 'REMESH')
    r.mode, r.voxel_size = 'VOXEL', 0.017
    applied(o)
    # Weathering: hard layers stand out, soft ones are eaten away; cracks across; fine grain.
    m = o.data
    p = corners(m)
    n = np.empty(len(p) * 3, np.float32)
    m.vertex_normals.foreach_get('vector', n)
    n = n.reshape(-1, 3)
    axis = np.array(lean.to_3x3() @ Vector((0, 0, 1)))
    level = p @ axis + 0.05 * many(p * 1.7, seed + 50)
    s = level * layers
    hard = np.array([noise(np.stack([np.floor(s) * 1.71 + 0.5 + d, np.full(len(s), 0.5), np.full(len(s), 0.5)], 1), seed + 60) for d in (0, 1.71)])
    step = np.clip((s - np.floor(s) - 0.72) / 0.28, 0, 1)
    band = hard[0] * (1 - step) + hard[1] * step
    side = np.sqrt(np.clip(1 - (n @ axis) ** 2, 0, 1))  # layers show on the flanks
    crack = np.abs(many(p * np.array([2.6, 2.6, 0.8]), seed + 70, 3))
    crack = -np.clip(1 - crack / 0.07, 0, 1) * 0.045
    move = band * 0.050 * side + crack + many(p * 2.2, seed + 80, 3) * 0.055 + many(p * 9, seed + 90, 3) * 0.013
    p += n * move[:, None]
    p[:, 2] = np.maximum(p[:, 2], -0.16)
    m.vertices.foreach_set('co', p.astype(np.float32).ravel())
    m.update()
    return o


def baked(o):
    """Occlusion 0..1 for each corner."""
    m = o.data
    a = m.color_attributes.new('ao', 'BYTE_COLOR', 'POINT')
    m.color_attributes.active_color = a
    if not m.materials:
        m.materials.append(bpy.data.materials.get('plain') or bpy.data.materials.new('plain'))
    bpy.ops.object.select_all(action='DESELECT')
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.bake(type='AO', target='VERTEX_COLORS')
    c = np.empty(len(m.vertices) * 4, np.float32)
    a.data.foreach_get('color', c)
    return c.reshape(-1, 4)[:, 0]


bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = 'CYCLES'
scene.cycles.samples = 48
world = bpy.data.worlds.new('w')
scene.world = world
world.light_settings.distance = 0.6
bpy.ops.mesh.primitive_plane_add(size=60)
ground = bpy.context.object
found, shown = {}, []
for k, kind in enumerate(KINDS):
    full = rock(*kind)
    for l, count in enumerate(LEVELS):
        o = full.copy()
        o.data = full.data.copy()
        scene.collection.objects.link(o)
        tris = sum(len(f.vertices) - 2 for f in o.data.polygons)
        d = o.modifiers.new('fewer', 'DECIMATE')
        d.ratio = min(1, count * (0.6 if kind[1] <= 2 else 1) / tris)
        t = o.modifiers.new('triangles', 'TRIANGULATE')
        applied(o)
        for f in o.data.polygons:
            f.use_smooth = True
        others = [q for q in scene.objects if q not in (o, ground)]
        for q in others:
            q.hide_render = True
        ao = baked(o)
        for q in others:
            q.hide_render = False
        m = o.data
        n = np.empty(len(m.vertices) * 3, np.float32)
        m.vertex_normals.foreach_get('vector', n)
        i = np.empty(len(m.loops), np.int32)
        m.loops.foreach_get('vertex_index', i)
        found[f'{k}_{l}_p'], found[f'{k}_{l}_n'], found[f'{k}_{l}_a'], found[f'{k}_{l}_i'] = corners(m).astype(np.float32), n.reshape(-1, 3), ao, i
        print('ROCK', kind[0], l, len(m.vertices), len(i) // 3, 'dark %.2f..%.2f' % (ao.min(), ao.max()), flush=True)
        o.location = (k % 4 * 2.6, -(k // 4) * 2.8, 0)
        if l == 0:
            shown.append(o)
        else:
            bpy.data.objects.remove(o)
    bpy.data.objects.remove(full)
np.savez_compressed(OUT, names=np.array([k[0] for k in KINDS]), levels=len(LEVELS), **found)
if PIC:
    stone = bpy.data.materials['plain']
    stone.use_nodes = True
    next(q for q in stone.node_tree.nodes if q.type == 'BSDF_PRINCIPLED').inputs['Base Color'].default_value = (0.23, 0.14, 0.09, 1)
    sun = bpy.data.objects.new('sun', bpy.data.lights.new('sun', 'SUN'))
    sun.data.energy = 4
    sun.rotation_euler = (math.radians(50), 0, math.radians(40))
    scene.collection.objects.link(sun)
    world.use_nodes = True
    eye = bpy.data.objects.new('eye', bpy.data.cameras.new('eye'))
    eye.location = (3.9, -12.5, 6.0)
    eye.rotation_euler = (math.radians(66), 0, 0)
    eye.data.lens = 44
    scene.collection.objects.link(eye)
    scene.camera = eye
    scene.render.resolution_x, scene.render.resolution_y = 1600, 900
    scene.cycles.samples = 24
    scene.render.filepath = PIC
    bpy.ops.render.render(write_still=True)
