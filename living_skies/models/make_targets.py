# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""What we fasten to the game's own targets (ships, vehicles, bases): rails, masts, containers ... The game's target itself stays: place, lock, damage.

blender -b --factory-startup -P make_targets.py -- <plan.py> <obj.npz from read_model.py> <out.npz>
<plan.py> (living_skies/worlds/targets): MARK (from same_targets.py) and def build(t), which calls t.part(piece, shape(kit)); shape is called for
three levels (5 px, 1.3 px, 0.12 px a metre). Axes: x as in the game, y up, z = MINUS the game's (its front is +z, here -z): f(x, up, forward) helps.
Then pack_targets.py puts all of them into textures/remaster/models/targets.bin."""
import sys, math, os
import numpy as np
argv = sys.argv[sys.argv.index('--') + 1:]; PLAN, OBJ, OUT = argv[:3]
here = os.path.dirname(os.path.abspath(__file__)); sys.argv = ['x', '--', OBJ, OUT]
exec(open(os.path.join(here, 'make_dish.py')).read().split('# The dish:')[0])
WHITE, GREY, STEEL, DARK, CONCRETE, RED, YELLOW = (.62, .61, .58), (.40, .41, .41), (.25, .26, .27), (.06, .06, .065), (.40, .37, .33), (.42, .07, .04), (.55, .38, .06)
SOLID, PAVED, THIN, METAL, MESH, GLASS = 0, .5, 2, 2, 2.5, 3; LAMP = BLINK = 2; PANEL = 0
exec('class Shape:' + open(os.path.join(here, 'make_dish.py')).read().split('class Shape:')[1].split('def onto(p)')[0])
src = open(os.path.join(here, 'make_world.py')).read(); exec('class Kit(Shape):' + src.split('class Kit(Shape):')[1].split('class World:')[0])
import bpy
f = lambda x, up, ahead: np.array([x, up, -ahead], float)


class Target:
    def __init__(self): self.parts = []; self.face = {k: t for k, t in ORIG.items() if len(t) > 2}
    def once(self):
        """the pieces, each shape once (with COPIES = True in the plan the others get the same parts)"""
        import json; copy = {c[0] for e in json.load(open(os.path.join(os.path.dirname(OBJ), 'targets.json'))) if e['mark'] == MARK for c in e['copies']}; return [p for p in self.face if p not in copy]
    def part(self, piece, shape, after=()):
        """after: pieces that are shot off together; the part is seen only once they are gone (a wreck)"""
        self.parts.append((piece, [shape(l) for l in range(3)], tuple(after)))
    def top(self, x, ahead, pieces, below=1e9):
        """height of the highest face of these pieces at (x, ahead); None: nothing there"""
        best = None
        for k in pieces:
            t = self.face[k]; a, b, c = (t[:, i][:, [0, 2]] for i in range(3)); p = np.array([x, -ahead]); d = (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])
            with np.errstate(divide='ignore', invalid='ignore'):
                u = ((p[0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (p[1] - a[:, 1]) * (c[:, 0] - a[:, 0])) / d; v = ((b[:, 0] - a[:, 0]) * (p[1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (p[0] - a[:, 0])) / d
            on = (np.abs(d) > 1e-6) & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
            if on.any():
                y = t[on, 0, 1] + (t[on, 1, 1] - t[on, 0, 1]) * u[on] + (t[on, 2, 1] - t[on, 0, 1]) * v[on]; y = y[y < below]
                if len(y): best = max(y.max(), best if best is not None else -1e9)
        return best
    def edge(self, ahead, pieces, side=1, wide=60., inside=.35, least=-1e9):
        """(x, height) of the deck's edge there"""
        for x in np.arange(wide, 0, -.1):
            y = self.top(side * x, ahead, pieces)
            if y is not None and y > least: x = max(x - inside, 0.); return side * x, self.top(side * x, ahead, pieces) or y
        return None


def bake(shape, host):
    p, n, c, m, _ = shape.all(); k = len(p); on = lambda q: np.stack([q[..., 0], -q[..., 2], q[..., 1]], -1).reshape(-1, 3); made = []
    for name, tri in (('shape', p), ('host', host)):
        g = bpy.data.meshes.new(name); g.from_pydata(on(tri).tolist(), [], np.arange(len(tri) * 3).reshape(-1, 3).tolist()); o = bpy.data.objects.new(name, g); bpy.context.scene.collection.objects.link(o); g.materials.append(plain); made.append(o)
    o = made[0]; a = o.data.color_attributes.new('ao', 'BYTE_COLOR', 'POINT'); o.data.color_attributes.active_color = a
    bpy.ops.object.select_all(action='DESELECT'); o.select_set(True); bpy.context.view_layer.objects.active = o; bpy.ops.object.bake(type='AO', target='VERTEX_COLORS')
    q = np.empty(k * 12, np.float32); a.data.foreach_get('color', q); ao = np.clip(q.reshape(-1, 4)[:, 0].reshape(-1, 3), 0, 1)
    for t in made: g = t.data; bpy.data.objects.remove(t); bpy.data.meshes.remove(g)
    return p, n, c, m, .2 + .8 * ao


bpy.ops.wm.read_factory_settings(use_empty=True); scene = bpy.context.scene; scene.render.engine = 'CYCLES'; scene.cycles.samples = 16
world = bpy.data.worlds.new('w'); scene.world = world; world.light_settings.distance = 8.; plain = bpy.data.materials.new('plain')
t = Target(); exec(compile(open(PLAN).read(), PLAN, 'exec'), globals()); build(t); save = {}; total = [0, 0, 0]
for k, (piece, shapes, after) in enumerate(t.parts):
    host = np.concatenate([v for q, v in t.face.items() if q not in after])
    for l, s in enumerate(shapes):
        if not s.p: continue
        p, n, c, m, a = bake(s, host); total[l] += len(p)
        for key, val in zip('pncma', (p.astype('f4'), n.astype('f4'), c.astype('f4'), np.asarray(m).astype('f4'), a.astype('f4'))): save[f'{k}_{l}_{key}'] = val
print('DONE', os.path.basename(PLAN), len(t.parts), 'parts', total, 'triangles', flush=True)
np.savez(OUT, mark=MARK, copies=bool(globals().get('COPIES')), also=np.array(globals().get('ALSO', []), 'U10'), pieces=np.array([q[0] for q in t.parts]), after=np.array([q[2][0] if q[2] else -1 for q in t.parts]), **save)
