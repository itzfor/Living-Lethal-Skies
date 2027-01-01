# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""make_films.py: the game's two films of fire (60 pictures each: explosion sw21exp, burning wreck sw21fire), new, from a simulation of fire and smoke.

blender -b --factory-startup -P make_films.py -- <blast|flame> <folder> [resolution of the simulation] [size of a picture] [samples]
Writes <folder>/<kind>.npz: 60 pictures of raw light (colour times cover, and cover). pack_films.py makes the sheets for the game.
"""
import bpy, sys, os, math
a = sys.argv[sys.argv.index('--') + 1:]
kind, out = a[0], os.path.abspath(a[1]); res, size, samples = (int(v) for v in (a[2:5] + ['96', '256', '24'][len(a) - 2:]))
os.makedirs(out, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene; blast = kind == 'blast'
burn, rise, lift, fuel, wide = (float(v) for v in os.environ.get('FLAME', '.19,2.0,11.0,1.0,.45').split(','))  # the flames: how fast they burn up (more = shorter), speed at the foot, buoyancy, fuel, size of the spots
PACE = 1 if blast else 2  # the game shows 15 pictures a second
first = 1 if blast else int(os.environ.get('FIRST', 70))  # the flames must burn for a while first
last = first + (59 if blast else int(os.environ.get('LAST', 77 * PACE)))  # the flames: 18 more, laid over the first ones for a film without end
sc.frame_start, sc.frame_end = 1, last; sc.render.fps = 30

def add(name, make, **k):
    make(**k); o = bpy.context.object; o.name = name; return o

dom = add('domain', bpy.ops.mesh.primitive_cube_add, size=1, location=(0, 0, 3.9 if blast else 3.6)); dom.scale = (9, 9, 9) if blast else (6.4, 6.4, 7.6); bpy.ops.object.transform_apply(scale=True)
m = dom.modifiers.new('f', 'FLUID'); m.fluid_type = 'DOMAIN'; d = m.domain_settings
d.domain_type = 'GAS'; d.resolution_max = res; d.use_adaptive_domain = False; d.cache_directory = os.path.join(out, 'cache_' + kind); d.cache_type = 'ALL'; d.cache_frame_start, d.cache_frame_end = 1, last
d.use_noise = True; d.noise_scale = 2; d.noise_strength = 1.4 if blast else 1.0; d.vorticity = .06 if blast else .08; d.alpha = .04 if blast else 1.0; d.beta = .45 if blast else lift
d.burning_rate = .55 if blast else burn; d.flame_smoke = 1.6 if blast else .30; d.flame_vorticity = .25 if blast else .2; d.flame_max_temp = 2.2; d.flame_ignition = 1.2; d.flame_smoke_color = (.05, .045, .04)
d.use_dissolve_smoke = True; d.dissolve_speed = 46 if blast else 28; d.time_scale = 1.0 if blast else .9
for s in ('use_collision_border_bottom', 'use_collision_border_top', 'use_collision_border_left', 'use_collision_border_right', 'use_collision_border_front', 'use_collision_border_back'): setattr(d, s, False)

import random
random.seed(4)
def ball(k, n, r):  # evenly over a ball, so that it bursts to all sides
    z = 1 - 2 * (k + .5) / n; w = k * 2.39996; s = math.sqrt(1 - z * z); q = r * random.uniform(.55, 1.1)
    return s * math.cos(w) * q, s * math.sin(w) * q, 3.6 + z * q, random.uniform(.25, .6)
spots = [ball(k, 26, .85) for k in range(26)] if blast else [(-1.75, .1, .30, .30), (-1.3, -.4, .32, .42), (-.8, .4, .34, .48), (-.3, -.2, .36, .60), (.25, .5, .34, .46), (.55, -.4, .36, .58), (1.05, .2, .34, .48), (1.5, -.3, .32, .38), (1.9, .2, .30, .26)]  # a pool of burning fuel
if not blast:  # one fire, not a row of small ones: close together round the middle, strongest there, so that they join and pull each other up
    n = 17; reach = float(os.environ.get('REACH', '1.25')); spots = []
    for k in range(n): q = reach * math.sqrt((k + .5) / n); w = k * 2.39996; spots.append((q * math.cos(w), q * math.sin(w) * .8, .30, .62 - .30 * q / reach))
for k, (x, y, z, r) in enumerate(spots):
    o = add('s%d' % k, bpy.ops.mesh.primitive_ico_sphere_add, subdivisions=2, radius=r if blast else r * wide * (1.15 - .4 * abs(x) / 1.9), location=(x, y, z)); o.hide_render = True
    f = o.modifiers.new('f', 'FLUID'); f.fluid_type = 'FLOW'; w = f.flow_settings; w.flow_type = 'BOTH'; w.flow_behavior = 'INFLOW'; w.fuel_amount = 2.0 if blast else 1.0; w.temperature = 2.2 if blast else 1.3; w.density = .7 if blast else .15
    w.use_initial_velocity = True
    if blast:
        v = (x * 7, y * 7, (z - 3.6) * 7 + 1.0); w.velocity_coord = v; w.velocity_normal = 3.0
        for fr, on in ((1, True), (3 + k % 4, False)): w.use_inflow = on; w.keyframe_insert('use_inflow', frame=fr)
    else:
        w.velocity_coord = (0, 0, rise)
        for fr in range(1, last + 1, 5): w.fuel_amount = fuel * random.uniform(.3, 1.7); w.keyframe_insert('fuel_amount', frame=fr)
if not blast:
    b = add('wind', bpy.ops.object.effector_add, type='TURBULENCE', location=(0, 0, 2)); b.field.strength = 1.4; b.field.size = 1.6; b.field.flow = .4

mat = bpy.data.materials.new('v'); mat.use_nodes = True; nt = mat.node_tree; nt.nodes.clear()
o = nt.nodes.new('ShaderNodeOutputMaterial'); pv = nt.nodes.new('ShaderNodeVolumePrincipled'); nt.links.new(pv.outputs[0], o.inputs['Volume'])
pv.inputs['Color'].default_value = (.10, .085, .075, 1) if blast else (.12, .10, .09, 1); pv.inputs['Density'].default_value = 7.0 if blast else 1.6; pv.inputs['Anisotropy'].default_value = .2
fl = nt.nodes.new('ShaderNodeAttribute'); fl.attribute_name = 'flame'
ramp = nt.nodes.new('ShaderNodeValToRGB'); e = ramp.color_ramp.elements
e[0].position, e[0].color = 0.02, (0, 0, 0, 1); e[1].position, e[1].color = .95, (1, .72, .30, 1)
for p, c in ((.18, (.30, .030, .003, 1)), (.42, (.85, .17, .015, 1)), (.70, (1, .42, .07, 1))): q = e.new(p); q.color = c
mul = nt.nodes.new('ShaderNodeMath'); mul.operation = 'MULTIPLY'; mul.inputs[1].default_value = 16.0 if blast else 9.0
nt.links.new(fl.outputs['Fac'], ramp.inputs[0]); nt.links.new(fl.outputs['Fac'], mul.inputs[0]); nt.links.new(ramp.outputs[0], pv.inputs['Emission Color']); nt.links.new(mul.outputs[0], pv.inputs['Emission Strength'])
dom.data.materials.clear(); dom.data.materials.append(mat)

bpy.context.view_layer.objects.active = dom; dom.select_set(True)
import time; t = time.time()
bpy.ops.fluid.bake_all(); print('FILM bake %.1f s' % (time.time() - t), flush=True)

cam = bpy.data.objects.new('c', bpy.data.cameras.new('c')); sc.collection.objects.link(cam); sc.camera = cam; cam.data.type = 'ORTHO'; cam.data.ortho_scale = 8.8 if blast else 6.2; cam.location = (0, -30, 3.9 if blast else 3.0); cam.rotation_euler = (math.radians(90), 0, 0)
sun = bpy.data.objects.new('sun', bpy.data.lights.new('sun', 'SUN')); sun.data.energy = 4.0; sun.rotation_euler = (math.radians(40), math.radians(25), 0); sc.collection.objects.link(sun)
wo = bpy.data.worlds.new('w'); sc.world = wo; wo.use_nodes = True; wo.node_tree.nodes['Background'].inputs[0].default_value = (.5, .55, .65, 1); wo.node_tree.nodes['Background'].inputs[1].default_value = .6
sc.render.engine = 'CYCLES'; sc.cycles.samples = samples; sc.cycles.use_denoising = True; sc.cycles.volume_bounces = 2
try:
    p = bpy.context.preferences.addons['cycles'].preferences; p.compute_device_type = 'OPTIX'; p.get_devices()
    for v in p.devices: v.use = v.type == 'OPTIX'
    sc.cycles.device = 'GPU'
except Exception as x: print('FILM no gpu', x)
sc.render.film_transparent = True; sc.render.resolution_x = sc.render.resolution_y = size; sc.render.image_settings.file_format = 'OPEN_EXR'; sc.render.image_settings.color_mode = 'RGBA'; sc.view_settings.view_transform = 'Raw'
only = os.environ.get('ONLY'); frames = [int(v) for v in only.split(',')] if only else range((last - first) // PACE + 1)
t = time.time()
for k in frames:
    sc.frame_set(first + k * PACE); sc.render.filepath = os.path.join(out, '%s_%02d.exr' % (kind, k)); bpy.ops.render.render(write_still=True)
import numpy as np
done = []
for k in frames:  # raw light (colour times cover, cover), for pack_films.py
    i = bpy.data.images.load(os.path.join(out, '%s_%02d.exr' % (kind, k))); a = np.empty(size * size * 4, np.float32); i.pixels.foreach_get(a); done.append(a.reshape(size, size, 4)[::-1].astype(np.float16))
np.savez_compressed(os.path.join(out, kind + '.npz'), frames=np.array(frames), light=np.array(done))
print('FILM render %.1f s for %d' % (time.time() - t, len(frames)))
