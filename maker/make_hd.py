# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""make_hd.py <game folder> [names or parts of names ...] : makes the HD textures that are missing in <game folder>/HD Textures, from the player's own disc files in <game folder>/disc.

Started by the launcher (hd_pack.cpp, runMaker), which reads what is printed: "total n", "stage text", "made world/x.png", "error text", "done".
The work is done by the scripts of textures/ as they are; here they only get other places to read and write, and what is there already is left out.
The lists of the game (data/*.txt) say what is wanted. Pictures that were drawn by hand for them (_yours, _gray) get the automatic one under that name.
Every picture is written beside its place and then renamed: a stop at any moment leaves only whole ones."""
import json, os, re, runpy, shutil, subprocess, sys, threading
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.abspath(sys.argv[1]); ONLY = sys.argv[2:]
sys.path.insert(0, os.path.join(HERE, 'textures'))
DATA, HD, OUT = os.path.join(ROOT, 'data'), os.path.join(ROOT, 'HD Textures'), os.path.join(ROOT, 'HD Textures.work', 'made')
import numpy as np
from PIL import Image
import plane_skins, game_pictures
plane_skins.FOLDER = os.path.join(ROOT, 'disc', 'DATA', 'BIT', 'AIRCRAFT'); game_pictures.DATA = os.path.join(ROOT, 'disc', 'DATA')
import make_world
make_world.TOOL, make_world.OUT = os.path.join(HERE, 'realesrgan'), OUT
Image.MAX_IMAGE_PIXELS = None
TILE = ['200']  # what the enlarger takes by itself on cards with 2 GB and more; fixed, as other sizes give slightly other pictures
real_run, real_save = subprocess.run, Image.Image.save


class NoEnlarger(Exception):
    pass


def run(cmd, **k):
    """The enlarger, always with the same tiles; smaller ones only where the card's memory is too small."""
    k.pop('check', None); target = cmd[cmd.index('-o') + 1]; source = cmd[cmd.index('-i') + 1]
    want = len(os.listdir(source)) if os.path.isdir(source) else 1
    for tile in TILE + ['100', '32']:
        r = real_run(cmd + ['-t', tile], **k)
        there = len(os.listdir(target)) if os.path.isdir(target) else int(os.path.exists(target))
        if r.returncode == 0 and there >= want and b'failed' not in r.stderr: return r
        print('enlarger', r.returncode, 'tile', tile, r.stderr[-400:].decode(errors='replace'), file=sys.stderr, flush=True)
    raise NoEnlarger('The enlarger does not work on this PC. It needs a graphics card with Vulkan and an up-to-date driver.')


make_world.subprocess.run = run  # (the module itself: make_films uses it too)
lock = threading.Lock()


def say(*a):
    with lock: real_print(*a, flush=True)


import builtins
real_print = builtins.print
builtins.print = lambda *a, **k: real_print(*a, **{**k, 'file': k.get('file') or sys.stderr})  # what the scripts say goes to the log


def lists():
    """{name as made by the scripts: [names wanted]} for everything that is not there yet."""
    want = {}
    for l in ('world', 'pictures', 'menu', 'credits', 'films'):
        with open(os.path.join(DATA, l + '.txt')) as f:
            for line in f:
                n = line.split(' ')[0]
                if '/' in n and not os.path.exists(os.path.join(DATA, n)): want[n] = re.sub(r'_(yours|gray|pbr)(?=\.png$)', '', n)
    with open(os.path.join(DATA, 'ground_prints.bin'), 'rb') as f:
        b = f.read(); at = 8
        for _ in range(int.from_bytes(b[4:8], 'little')): n = f'ground/map{int.from_bytes(b[at:at + 4], "little"):02}.bin'; want[n] = n; at += 8 + 16 * int.from_bytes(b[at + 4:at + 8], 'little')
    for n in ('menu/sheet_font.png', 'menu/font.bin', 'models/skins.bin'): want[n] = n
    out = {}
    for n, made in want.items():
        if not os.path.exists(os.path.join(HD, n)) and (not ONLY or any(o in n for o in ONLY)): out.setdefault(made, []).append(n)
    return out


missing = lists() if __name__ == '__main__' else None


def deliver(path, made):
    """A finished file goes to its place, under every name it is wanted by."""
    names = missing.get(made, [])
    for n in names:
        to = os.path.join(HD, n); os.makedirs(os.path.dirname(to), exist_ok=True)
        shutil.copyfile(path, path + '.copy'); os.replace(path + '.copy', to); say('made', n)
    os.remove(path)


def save(self, fp, *a, **k):
    if missing is None or not isinstance(fp, str) or not os.path.abspath(fp).startswith(OUT + os.sep): return real_save(self, fp, *a, **k)
    made = os.path.relpath(fp, OUT).replace('\\', '/')
    if made not in missing: return
    if made == 'objects/others_2.png':  # our soft smoke, computed from the enlarged one
        import make_smoke
        sheet = np.array(self.convert('RGBA')); self = Image.fromarray(make_smoke.draw(sheet.copy(), sheet))
    os.makedirs(os.path.dirname(fp), exist_ok=True); real_save(self, fp, *a, **k); deliver(fp, made)


Image.Image.save = save
stem = lambda n: n.split('/')[1].rsplit('.', 1)[0]
group = lambda g: [n for n in missing if n.startswith(g + '/')]


def planes():
    import plane_marks
    writing, args, marks = plane_marks.load(), {}, {}
    for f in plane_skins.files():
        name = 'plane_' + f[:-4].replace('/', '_').lower()
        if f'world/{name}.png' in missing: args[name] = plane_skins.skin(f); marks[name] = writing.get(f[:-4], [])
    make_world.make(args, marks, clean=5)


def objects():
    import make_objects
    names = [stem(n) for n in group('objects')]; all_ = make_objects.pictures(); make_objects.make([n for n in names if n in all_], all_)


def menus():
    import make_menu
    if [n for n in group('menu') if 'credits' not in n and 'font' not in n]:
        was = sys.argv[:]; sys.argv = ['make_menu', *([stem(n) for n in group('menu')])]
        try: make_menu.main()
        finally: sys.argv[:] = was  # the helper processes find the game's folder by it
    if [n for n in group('menu') if 'font' in n]:
        runpy.run_module('make_font', run_name='__main__'); font = os.path.join(OUT, 'menu', 'font.bin'); deliver(font, 'menu/font.bin')
    if [n for n in group('menu') if 'credits' in n]: runpy.run_module('make_credits', run_name='__main__')


def ground():
    import make_ground
    names = sorted(group('ground'))
    for k, n in enumerate(names):
        say('stage', f'Making the ground, map {k + 1} of {len(names)}')
        r = make_ground.read_map(int(n[-6:-4]))
        if r: make_ground.write(stem(n), r[0], [r[1]]); deliver(os.path.join(OUT, n), n)


def films(pool):
    import film, make_films
    os.makedirs(make_films.OUT, exist_ok=True); work = os.path.join(OUT, 'film')
    for path in film.files():
        name = os.path.basename(path)[:-4].lower(); i, o = os.path.join(work, 'in'), os.path.join(work, 'out')
        todo = [(p, f'{name}_{f}_{k:03d}') for f, one in enumerate(film.films(path)) for k, p in enumerate(one)]
        todo = [(p, n) for p, n in todo if f'films/{n}.png' in missing]
        if not todo: continue
        shutil.rmtree(work, ignore_errors=True); os.makedirs(i); os.makedirs(o)
        list(pool.map(make_films.before, [(p, os.path.join(i, n + '.png')) for p, n in todo], chunksize=8))
        run([os.path.join(make_world.TOOL, 'realesrgan-ncnn-vulkan.exe'), '-i', i, '-o', o, '-n', 'realesrgan-x4plus', '-s', '4', '-m', os.path.join(make_world.TOOL, 'models'), '-j', '2:2:4'], capture_output=True)
        for line in pool.map(make_films.after, [(p, os.path.join(o, n + '.png'), n) for p, n in todo], chunksize=4):
            n = line.split(' ')[0]; deliver(os.path.join(OUT, n), n)
    shutil.rmtree(work, ignore_errors=True)


def parked(pool):
    """The paint of parked planes, from the plane pictures that are there now."""
    import pack_skins, struct
    pack_skins.root = OUT
    with open(os.path.join(DATA, 'world.txt')) as f: listed = {re.sub(r'_(yours|gray|pbr)(?=\.png$)', '', n): n for n in (l.split(' ')[0] for l in f) if '/' in n}
    os.makedirs(os.path.join(OUT, 'world'), exist_ok=True); os.makedirs(os.path.join(OUT, 'models'), exist_ok=True)
    for s in pack_skins.SKINS: shutil.copyfile(os.path.join(HD, listed[f'world/plane_{s}.png']), os.path.join(OUT, 'world', f'plane_{s}.png'))
    made = list(pool.map(skin_layer, pack_skins.SKINS)); n = 'models/skins.bin'
    with open(os.path.join(OUT, n), 'wb') as f:
        f.write(b'LSK1' + struct.pack('<4I', pack_skins.W, pack_skins.H, len(made), made[0][1]))
        for m, _ in made: f.write(m)
    deliver(os.path.join(OUT, n), n)


def skin_layer(name):  # in a process of its own
    import pack_skins
    pack_skins.root = OUT; return pack_skins.layer(name)


def main():
    from concurrent.futures import ProcessPoolExecutor
    say('total', sum(map(len, missing.values())))
    cores = max(1, min(8, (os.cpu_count() or 2) // 2))
    for title, names, work in (('Making planes', group('world'), planes), ('Making buildings, ships and clouds', group('objects'), objects), ('Making menus', group('menu'), menus),
                               ('Making the ground', group('ground'), ground)):
        if names: say('stage', title); work()
    if group('models') or group('films'):
        with ProcessPoolExecutor(cores) as pool:
            if group('models'): say('stage', 'Making parked planes'); parked(pool)
            if group('films'): say('stage', 'Making briefing films'); films(pool)
    shutil.rmtree(OUT, ignore_errors=True)
    left = [n for l in lists().values() for n in l]
    if left: print('not made:', *left, file=sys.stderr); say('error', f'{len(left)} pictures could not be made (more in logs\\maker.log).')
    else: say('done')


if __name__ == '__main__':
    try:
        shutil.rmtree(OUT, ignore_errors=True); main()
    except NoEnlarger as e:
        say('error', e); sys.exit(1)
    except OSError as e:
        import traceback; traceback.print_exc(); say('error', 'The drive is full.' if e.errno == 28 else 'A file could not be read or written (more in logs\\maker.log). What was made is kept.'); sys.exit(1)
