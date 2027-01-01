# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python release/make_release.py [version] [folder] : makes the clean folder of Living Lethal Skies (default: C:\\Living Lethal Skies) from the workshop.
Build the game first (ps2EntryRunner). Only what is listed here is copied: no file of the disc, no HD picture made from the game's art. What the player has
in the folder (disc, HD Textures, Saves, graphics.ini, logs) is left alone; bin, data, licences and maker (HD textures from the disc) are made anew.
The address of the HD Texture Pack: release/hd_pack_url.txt (see make_pack.py)."""
import glob, hashlib, os, re, shutil, subprocess, sys, urllib.request, zipfile
P = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); os.chdir(P)
version = sys.argv[1] if len(sys.argv) > 1 else '1.0 test 1'; assert re.fullmatch(r'[\w. ]+', version)
out = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 else 'C:\\Living Lethal Skies'
assert not out.lower().startswith(P.lower()), 'not inside the workshop'
build, art = 'recomp/build/ps2xRuntime', 'textures/remaster'
VS = 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools'
DLLS = 'avcodec-61 avutil-59 swscale-8 swresample-5 libwebpmux jxl jxl_threads libwebp zlib1 jxl_cms brotlidec brotlienc libsharpyuv brotlicommon'.split()
CRT = 'msvcp140 msvcp140_1 msvcp140_2 msvcp140_atomic_wait vcruntime140 vcruntime140_1'.split()
# HD pictures the players make themselves, by folder
MADE = {'ground': 'the ground of each mission', 'world': 'planes', 'objects': 'buildings, ships, tanks, giant enemies, clouds, fire', 'menu': 'menus and credits',
        'films': 'briefing films', 'surface': 'what the skins are made of (shine, metal, rivets)', 'models': 'skins.bin only: paint of parked planes'}

def fresh(folder):
    path = os.path.join(out, folder)
    if os.path.isdir(path): shutil.rmtree(path)
    os.makedirs(path); return path

def copy(src, dst):
    os.makedirs(os.path.dirname(dst), exist_ok=True); shutil.copy2(src, dst)

# our own files: those in git, and the button signs, which are drawn by make_signs.py
ours = subprocess.run(['git', 'ls-files', '-z', art], capture_output=True, check=True).stdout.decode().split('\0')[:-1]
ours = sorted(set(ours) | {f.replace('\\', '/') for f in glob.glob(art + '/signs/*.png')})
allowed = re.compile(r'(looks/[a-z0-9]+\.(txt|bin)|models/(mission|floor|lights|gone)\d+\.(bin|txt)|models/(dish_b|materials|puffs|targets)\.bin|signs/\w+\.(png|bin)|objects/sw21(exp|fire)\.png|ground_prints\.bin|(credits|films|hud|menu|pictures|signs|world)\.txt|hud_(letters|signs)\.png)')
for f in ours: assert allowed.fullmatch(f[len(art) + 1:]), f'{f}: not known, may it be given away? Then add it to "allowed"'

running = subprocess.run(['tasklist'], capture_output=True, text=True, errors='replace').stdout
assert 'LivingLethalSkies.exe' not in running, 'close the game first'
os.makedirs(out, exist_ok=True)
data, bin_, maker, licences = fresh('data'), fresh('bin'), fresh('maker'), fresh('licences')
for f in os.listdir('release/licences'): copy('release/licences/' + f, os.path.join(licences, f))
if os.path.isfile('recomplauncher.json'): copy('recomplauncher.json', os.path.join(out, 'recomplauncher.json'))
copy('release/hd_pack_url.txt', os.path.join(data, 'hd_pack.txt'))
for f in ours: copy(f, os.path.join(data, f[len(art) + 1:]))
copy(build + '/ps2EntryRunner.exe', os.path.join(bin_, 'LivingLethalSkies.exe'))
for d in DLLS: copy(f'{build}/{d}.dll', os.path.join(bin_, d + '.dll'))
crt = sorted(glob.glob(VS + '/VC/Redist/MSVC/14*/x64/Microsoft.VC143.CRT'))[-1]
for d in CRT: copy(f'{crt}/{d}.dll', os.path.join(bin_, d + '.dll'))

# the launcher
work = os.path.join(P, 'recomp', 'build', 'launcher'); os.makedirs(work, exist_ok=True)
bat = os.path.join(work, 'build.bat')
with open(bat, 'w') as f:
    f.write(f'''@echo off
call "{VS}/Common7/Tools/VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul 2>nul
cd /d "{P}\\launcher"
rc /nologo /fo "{work}\\launcher.res" launcher.rc || exit /b 1
cl /nologo /O2 /MT /W0 /c "{P}\\recomp\\PS2Recomp\\ps2xRuntime\\src\\hdpack\\miniz\\miniz.c" "/Fo{work}\\miniz.obj" || exit /b 1
cl /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /W4 "/DVERSION=L\\"{version}\\"" /DUNICODE /external:W0 /external:I "{P}\\recomp\\build\\_deps\\nlohmann_json-src\\single_include" disc.cpp launcher.cpp "{work}\\miniz.obj" "{P}\\recomp\\PS2Recomp\\ps2xRuntime\\src\\hdpack\\hd_pack.cpp" "/Fo{work}\\\\" "/Fe{work}\\launcher.exe" "{work}\\launcher.res" /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:launcher.manifest || exit /b 1
''')
r = subprocess.run(['cmd', '/c', bat], capture_output=True, text=True, errors='replace')
if r.returncode or 'warning' in r.stdout: print(r.stdout[-3000:])
assert r.returncode == 0, 'the launcher was not built'
copy(os.path.join(work, 'launcher.exe'), os.path.join(out, 'Living Lethal Skies.exe'))

# the maker: our scripts, a Python of its own (python.org, PyPI: checked by their sums), the enlarger with one model
PARTS = {'python-3.12.10-embed-amd64.zip': ('https://www.python.org/ftp/python/3.12.10/', '4acbed6dd1c744b0376e3b1cf57ce906f9dc9e95e68824584c8099a63025a3c3'),
         'numpy-2.2.6-cp312-cp312-win_amd64.whl': ('numpy==2.2.6', 'c1f9540be57940698ed329904db803cf7a402f3fc200bfe599334c9bd84a40b2'),
         'scipy-1.15.3-cp312-cp312-win_amd64.whl': ('scipy==1.15.3', '52092bc0472cfd17df49ff17e70624345efece4e1a12b23783a1ac59a1b728ed'),
         'pillow-12.1.1-cp312-cp312-win_amd64.whl': ('pillow==12.1.1', '21329ec8c96c6e979cd0dfd29406c40c1d52521a90544463057d2aaa937d66a6')}
cache = os.path.join(P, 'recomp', 'build', 'maker_parts'); os.makedirs(cache, exist_ok=True)
for f, (where, want) in PARTS.items():
    p = os.path.join(cache, f)
    if not os.path.exists(p):
        if where.startswith('https'): urllib.request.urlretrieve(where + f, p)
        else: subprocess.run([sys.executable, '-m', 'pip', 'download', '-q', '--only-binary=:all:', '--python-version', '3.12', '--platform', 'win_amd64', '--no-deps', '-d', cache, where], check=True)
    assert hashlib.sha256(open(p, 'rb').read()).hexdigest() == want, f'{p}: not the file it should be'
    skip = re.compile(r'^scipy/(.*/)?tests/|^scipy/(stats|signal|integrate|io|cluster|odr|datasets|misc|fftpack|differentiate)/|dist-info/RECORD$')
    with zipfile.ZipFile(p) as z:
        if f.endswith('.zip'): z.extractall(os.path.join(maker, 'python'))
        else: z.extractall(os.path.join(maker, 'python', 'Lib'), [n for n in z.namelist() if not skip.search(n)])
with open(os.path.join(maker, 'python', 'python312._pth'), 'w') as f: f.write('python312.zip\n.\nLib\n')
for f in ['make_hd.py'] + [os.path.basename(x) for x in glob.glob('maker/LICENSE.*')]: copy('maker/' + f, os.path.join(maker, f))
for f in 'make_world make_objects make_menu make_font make_credits make_films make_ground make_walls film game_pictures plane_marks plane_skins'.split(): copy(f'textures/{f}.py', f'{maker}/textures/{f}.py')
for f in ('textures/plane_marks.json', 'textures/object_marks.json', 'living_skies/models/pack_skins.py', 'living_skies/models/make_smoke.py'): copy(f, f'{maker}/textures/{os.path.basename(f)}')
for f in ('realesrgan-ncnn-vulkan.exe', 'vcomp140.dll', 'models/realesrgan-x4plus.bin', 'models/realesrgan-x4plus.param'): copy('tools/realesrgan/' + f, f'{maker}/realesrgan/{f}')

r = subprocess.run([f'{maker}/python/python.exe', '-I', '-B', '-c', "import sys; sys.path.insert(0, sys.argv[1]); import make_objects, make_menu, make_films, make_ground, film, pack_skins, make_smoke, concurrent.futures, runpy", f'{maker}/textures'], capture_output=True, text=True)
assert r.returncode == 0, 'the maker does not start: ' + r.stderr[-600:]

# the folders for HD pictures, with a guide made from the lists the game reads
hd = os.path.join(out, 'HD Textures')
names = {k: set() for k in MADE}
for l in ('world', 'pictures', 'menu', 'films', 'credits'):
    for line in open(f'{art}/{l}.txt'):
        p = line.split()
        if p and f'{art}/{p[0]}' in ours: continue # comes with the game
        if len(p) > 3 and '/' in p[0] and p[0].split('/')[0] in names: names[p[0].split('/')[0]].add((p[0].split('/')[1], p[1]))
names['ground'] = {(os.path.basename(f), '') for f in glob.glob(art + '/ground/*.bin')}
names['surface'] = {(os.path.basename(f), '') for f in glob.glob(art + '/surface/*.png')}
names['models'] = {('skins.bin', '')}; names['menu'].add(('font.bin', ''))
for k in MADE: os.makedirs(os.path.join(hd, k), exist_ok=True)
with open(os.path.join(hd, 'READ ME.txt'), 'w', newline='\r\n') as f:
    f.write('HD TEXTURES\n\nThe game works without them and then shows its original pictures. Any part can be missing.\nThe launcher (HD textures) downloads them, installs them from a ZIP, or makes them from your own disc.\nPictures of your own are never replaced by a download. To add some, put your pictures in these folders, with exactly the names listed below:\n\n')
    for k, what in MADE.items(): f.write(f'  {k + chr(92):<10} {what} ({len(names[k])} files)\n')
    f.write('\nPNG pictures are the original enlarged 4 times unless another number stands behind the name; same layout, nothing moved or cropped.\n')
    for k in MADE:
        f.write(f'\n\n--- {k} ---\n')
        if k == 'films':
            sets = {}
            for n, s in names[k]: sets.setdefault((n.rsplit('_', 1)[0], s), []).append(n)
            for (n, s), v in sorted(sets.items()): f.write(f'{min(v)} to {max(v)}   ({s} times)\n')
        else:
            for n, s in sorted(names[k]): f.write(n + (f'   ({s} times)' if s and s != '4' else '') + '\n')

# is it clean?
sums = {hashlib.md5(open(f, 'rb').read()).hexdigest(): f for t in ('DATA', 'SOUND', 'MODULE') for r_, _, fs in os.walk(t) for f in (os.path.join(r_, x) for x in fs)}
sums[hashlib.md5(open('SLUS_203.86', 'rb').read()).hexdigest()] = 'SLUS_203.86'
total = n = 0
for t in ('bin', 'data', 'maker', 'licences'):
    for r_, _, fs in os.walk(os.path.join(out, t)):
        for x in fs:
            p = os.path.join(r_, x); b = open(p, 'rb').read(); total += len(b); n += 1
            assert hashlib.md5(b).hexdigest() not in sums, f'{p} is a file of the disc'
            if x == 'hd_pack.txt': b = re.sub(rb'(?m)^https://\S+', b'', b)  # the public address of the pack
            assert os.environ.get('USERNAME', '?').lower().encode() not in b.lower().replace(b'itzfor', b''), f'{p} holds your user name'
print(f'{out}: version {version}, {n} files, {total / 1e6:.0f} MB, nothing from the disc')
