# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""What we add to a world (a map that one or more missions fly over): roofs, masts, bridges ..., made by Blender.

blender -b --factory-startup -P make_world.py -- <plan.py> <houses.npz> <land.bin> <out.npz>

<plan.py> (living_skies/worlds): def build(w), which calls w.kind(name, shape(level), host) and w.place(name, x, z, ...).
Shapes: metres, y up, foot at 0, x and z as on the map. Every corner has a colour and a material: SOLID, THIN (not solid), LAMP, BLINK.
Blender darkens the corners that are hidden from the sky (Cycles, ambient occlusion), with the game's own house (host) standing there.
Then pack_world.py makes textures/remaster/models/mission<N>.bin of it."""
import sys, math, os, json
import numpy as np
argv = sys.argv[sys.argv.index('--') + 1:]; PLAN, HOUSES, LAND, OUT = argv[:4]
here = os.path.dirname(os.path.abspath(__file__)); sys.argv = ['x', '--', HOUSES, OUT]
exec(open(os.path.join(here, 'make_dish.py')).read().split("args = sys.argv")[0])
WHITE, GREY, STEEL, DARK, CONCRETE, RED, YELLOW = (.62, .61, .58), (.40, .41, .41), (.25, .26, .27), (.06, .06, .065), (.40, .37, .33), (.42, .07, .04), (.55, .38, .06)
SOLID, THIN, LAMP, BLINK = 0, 64, 128, 192
METAL = THIN
src = open(os.path.join(here, 'make_dish.py')).read(); exec('class Shape:' + src.split('class Shape:')[1].split('def onto(p)')[0])
import bpy


class Kit(Shape):
    """Shape with fewer words: boxes and tubes that say where they stand."""
    def __init__(self, level=0): super().__init__(); self.level = level
    def block(self, x, y, z, sx, sy, sz, colour, turn=0., made=SOLID, taper=1., cell=14.):  # y: its foot
        c, s = math.cos(turn), math.sin(turn); self.box((x, y + sy / 2, z), (sx, sy, sz), colour, made, 0, x=(c, 0, s), cell=cell, taper=taper)
    def slab(self, at, size, colour, x=(1, 0, 0), y=(0, 1, 0), made=SOLID): self.box(at, size, colour, made, 0, x=x, y=y, cell=14.)
    def pipe(self, a, b, r, colour, seg=5, made=THIN): self.tube(a, b, r, colour, made, 0, seg if self.level == 0 else 3)
    def drum(self, x, y, z, rows, colour, seg=12, made=SOLID): self.turned((x, y, z), (0, 1, 0), rows, colour, made, 0, max(5, seg >> self.level))
    def lamp(self, x, y, z, r, colour, blink=False): self.turned((x, y, z), (0, 1, 0), [(-r, 0.01), (-.4 * r, .9 * r), (.4 * r, .9 * r), (r, .01)], colour, BLINK if blink else LAMP, 0, 6)
    def sheet(self, pts, colour, made=THIN):
        """a flat many-sided plate, both sides seen"""
        p = [np.asarray(q, float) for q in pts]; n = np.cross(p[1] - p[0], p[2] - p[0]); n /= np.linalg.norm(n) + 1e-9
        self.tris([[p[0], p[k], p[k + 1]] for k in range(1, len(p) - 1)], n, colour, made, 0)
    def bush(self, x, y, z, r, rng, colour=(.09, .13, .045)):
        a = rng.uniform(0, 6.28, 6); k = 5; ring = [np.array([x + math.cos(t * 6.283 / k + a[0]) * r * rng.uniform(.7, 1.1), y, z + math.sin(t * 6.283 / k + a[0]) * r * rng.uniform(.7, 1.1)]) for t in range(k)]
        top = np.array([x + rng.uniform(-.3, .3) * r, y + r * rng.uniform(.6, 1.), z + rng.uniform(-.3, .3) * r]); m = [(q + top) / 2 + (q - top) * np.array([.28, 0, .28]) + np.array([0, r * .18, 0]) for q in ring]
        c = np.array(colour) * rng.uniform(.75, 1.3)
        for i in range(k):
            j = (i + 1) % k
            for t in ((ring[i], ring[j], m[j]), (ring[i], m[j], m[i]), (m[i], m[j], top)):
                n = sum(t) / 3 - np.array([x, y - r * .4, z]); self.tris([t], n / np.linalg.norm(n), c, THIN, 0)
    def data(self): p, n, c, m, _ = self.all(); return p, n, c, m


class World:
    def __init__(self):
        d = np.load(HOUSES); self.bodies = json.loads(str(d['bodies'])); self.shape = {k[1:]: d[k].astype(float) for k in d.files if k[0] == 'b' and k != 'bodies'}
        self.land = np.fromfile(LAND, '<f4').reshape(321, 321).astype(float); self.kinds, self.places, self.names, self.shadows = [], [], {}, []; self.gone = []; self.turns = {}
        self.feet = [(*self.on_map(b, b['foot_box'][:2]), float(np.hypot(*b['foot_box'][2:4]))) for b in self.bodies]
    def height(self, x, z):
        u, v = np.clip(x / 64, 0, 319.99), np.clip(z / 64, 0, 319.99); i, j = int(u), int(v); f, g = u - i, v - j; L = self.land
        return float((L[j, i] * (1 - f) + L[j, i + 1] * f) * (1 - g) + (L[j + 1, i] * (1 - f) + L[j + 1, i + 1] * f) * g)
    def on_map(self, b, p):
        c, s = math.cos(b['yaw']), math.sin(b['yaw']); return b['at'][0] + p[0] * c + p[1] * s, b['at'][1] + p[1] * c - p[0] * s
    def tris_on_map(self, b):
        t = self.shape['%d_%d' % (b['model'], b['body'])]; c, s = math.cos(b['yaw']), math.sin(b['yaw'])
        return np.stack([b['at'][0] + t[..., 0] * c + t[..., 2] * s, b['foot'] + t[..., 1], b['at'][1] + t[..., 2] * c - t[..., 0] * s], -1)
    def kind(self, name, shape, host=None, stone=False, turn=0.):
        """shape(level) -> Kit; host: triangles that stand there already (hide the sky, are not kept)"""
        self.turns[name] = turn  # own_ things: the angle they will be placed at, for the sun baked into them
        self.names[name] = len(self.kinds); self.kinds.append((name, [shape(l) for l in range(3)], host))
    def place(self, name, x, z, y=None, yaw=0., scale=1., squash=1., tint=(1, 1, 1), ring=None):
        self.places.append((self.names[name], x, self.height(x, z) if y is None else y, z, yaw, scale, squash, tint, ring))
        if ring: self.feet.append((x, z, ring))
    def free(self, x, z, r, gap=1.): return all(math.hypot(a - x, b - z) > (q + r) * gap for a, b, q in self.feet)


def finer(p, n, c, m, most):
    """cuts every edge longer than `most` in half until none is left: neighbours cut the same edge at the same place, so no gaps. Pipes, rails and other thin things stay as they are"""
    side = np.linalg.norm(p - np.roll(p, -1, 1), axis=2).max(1); wide = np.linalg.norm(np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]), axis=1) / np.maximum(side, 1e-9) > .8
    done = [(p[~wide], n[~wide], c[~wide], m[~wide])]; p, n, c, m = p[wide], n[wide], c[wide], m[wide]
    while len(p):
        long = np.linalg.norm(p - np.roll(p, -1, 1), axis=2); e = np.round(long, 3).argmax(1); cut = long.max(1) > most
        done.append((p[~cut], n[~cut], c[~cut], m[~cut])); p, n, c, m, e = p[cut], n[cut], c[cut], m[cut], e[cut]
        if not len(p): break
        r = np.arange(len(p)); turn = (e[:, None] + np.arange(3)) % 3; p, n = p[r[:, None], turn], n[r[:, None], turn]; cc = c[r[:, None], turn] if c.ndim == 3 else c
        half = lambda v: (v[:, 0] + v[:, 1]) / 2
        two = lambda v: np.concatenate([np.stack([v[:, 0], half(v), v[:, 2]], 1), np.stack([half(v), v[:, 1], v[:, 2]], 1)])
        p, n = two(p), two(n); n = n / np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-9); c = two(cc) if c.ndim == 3 else np.concatenate([c, c]); m = np.concatenate([m, m])
    return tuple(np.concatenate(v) for v in zip(*done))


def unburied(v, a, foot=False):
    """corners inside another part see nothing and would darken the whole face: they take the mean of the face's others"""
    hid = (a < .42) | foot; some = hid.any(1) & ~hid.all(1); mean = (v * ~hid).sum(1) / np.maximum((~hid).sum(1), 1)
    return np.where(hid & some[:, None], mean[:, None], v)


def bake(shape, host, name):
    p, n, c, m = shape.data()
    if name.startswith('own_') and shape.level < 2: p, n, c, m = finer(p, n, c, m, (3.2, 6.5)[shape.level])
    k = len(p); mesh = bpy.data.meshes.new(name); v = np.stack([p[..., 0], -p[..., 2], p[..., 1]], -1).reshape(-1, 3)
    mesh.from_pydata(v.tolist(), [], np.arange(k * 3).reshape(-1, 3).tolist()); o = bpy.data.objects.new(name, mesh); bpy.context.scene.collection.objects.link(o); h = None
    if host is not None and len(host):
        g = bpy.data.meshes.new('host'); w = np.stack([host[..., 0], -host[..., 2], host[..., 1]], -1).reshape(-1, 3); g.from_pydata(w.tolist(), [], np.arange(len(w)).reshape(-1, 3).tolist()); h = bpy.data.objects.new('host', g); bpy.context.scene.collection.objects.link(h)
    a = mesh.color_attributes.new('ao', 'BYTE_COLOR', 'POINT'); mesh.color_attributes.active_color = a; mesh.materials.append(plain)
    scene.cycles.samples = 96 if name.startswith('own_') and shape.level < 2 else 16
    bpy.ops.object.select_all(action='DESELECT'); o.select_set(True); bpy.context.view_layer.objects.active = o; bpy.ops.object.bake(type='AO', target='VERTEX_COLORS')
    q = np.empty(k * 12, np.float32); a.data.foreach_get('color', q); ao = np.clip(q.reshape(-1, 4)[:, 0].reshape(-1, 3), 0, 1)
    for t in (o, h):
        if t: g = t.data; bpy.data.objects.remove(t); bpy.data.meshes.remove(g)
    return p, n, c, m, .25 + .75 * ao


bpy.ops.wm.read_factory_settings(use_empty=True); scene = bpy.context.scene; scene.render.engine = 'CYCLES'; scene.cycles.samples = 16
world = bpy.data.worlds.new('w'); scene.world = world; world.light_settings.distance = 12.; plain = bpy.data.materials.new('plain')
def sunlight(p, n, sun, host=None):
    """share of the sun each corner gets, 0..1, soft at the edges: rays against the thing itself, without its masts and rails: the shadow of one on a single corner is a smudge metres wide"""
    from mathutils.bvhtree import BVHTree
    from mathutils import Vector
    sun = np.array(sun) / np.linalg.norm(sun); all_ = p if host is None else np.concatenate([p, host]); side = np.linalg.norm(all_ - np.roll(all_, -1, 1), axis=2).max(1); all_ = all_[np.linalg.norm(np.cross(all_[:, 1] - all_[:, 0], all_[:, 2] - all_[:, 0]), axis=1) / np.maximum(side, 1e-9) > .5]; tree = BVHTree.FromPolygons(all_.reshape(-1, 3).tolist(), np.arange(len(all_) * 3).reshape(-1, 3).tolist()); at = p * .96 + p.mean(1, keepdims=True) * .04; rng = np.random.default_rng(1)
    ways = [Vector(sun + d) for d in rng.normal(0, .035, (8, 3))]; key = np.round(np.concatenate([at, n], -1).reshape(-1, 6), 2); one, back = np.unique(key, axis=0, return_inverse=True); out = np.zeros(len(one))
    for i, q in enumerate(one):
        if q[3:] @ sun > 0: o = Vector(q[:3] + q[3:] * .06); out[i] = sum(tree.ray_cast(o, d, 150.)[0] is None for d in ways) / 8
    return out[back.ravel()].reshape(p.shape[:2])


def kept(name, shape, host):
    """bake and sunlight of an own_ thing, from the last time if nothing about it has changed: each takes many seconds"""
    import hashlib
    p, n, c, m = shape.data(); t = w.turns.get(name, 0.); s = w.sun; sun = np.array([s[0] * math.cos(t) - s[2] * math.sin(t), s[1], s[0] * math.sin(t) + s[2] * math.cos(t)]); mark = hashlib.sha256(b'3' + b''.join(np.round(np.asarray(v, float), 4).tobytes() for v in (p, n, c, m, sun, np.zeros(0) if host is None else host)) + bytes([shape.level])).hexdigest()[:24]
    d = os.path.join(os.path.dirname(OUT), 'baked'); f = os.path.join(d, mark + '.npz'); os.makedirs(d, exist_ok=True)
    if os.path.exists(f): q = np.load(f); return [q[v] for v in 'pncmas']
    p, n, c, m, a = bake(shape, host, name); foot = (p[..., 1] < .3) & (np.abs(n[..., 1]) < .85)  # foot: behind the kerb
    got = p, n, c, m, unburied(a, a, foot), unburied(sunlight(p.astype(float), n.astype(float), sun, host), a, foot); np.savez(f, **dict(zip('pncmas', got))); return got


w = World(); space = {}; exec(compile(open(PLAN).read(), PLAN, 'exec'), globals()); build(w)
save = {}; total = [0, 0, 0]
for k, (name, shapes, host) in enumerate(w.kinds):
    for l, s in enumerate(shapes):
        own = name.startswith('own_'); p, n, c, m, a, *lit = kept(name, s, host) if own else bake(s, host, name); total[l] += len(p)
        for key, val in zip('pncmas', (p.astype('f4'), n.astype('f4'), c.astype('f4'), m.astype('u1'), a.astype('f4'), *(q.astype('f4') for q in lit))): save[f'{k}_{l}_{key}'] = val
    if k % 20 == 0: print('KIND', k, name, [len(save[f'{k}_{l}_p']) for l in range(3)], flush=True)
print('DONE', len(w.kinds), 'kinds', total, 'triangles;', len(w.places), 'places', flush=True)
np.savez(OUT, names=np.array([q[0] for q in w.kinds]), places=json.dumps(w.places), gone=json.dumps(w.gone), shadows=np.concatenate([w.tris_on_map(b) for b in w.shadows]).astype('f4') if w.shadows else np.zeros((0, 3, 3), 'f4'),
         rings=json.dumps([(*w.on_map(b, b['foot_box'][:2]), *b['foot_box'][2:4], b['foot_box'][4] - b['yaw']) for b in w.shadows]), **save)
