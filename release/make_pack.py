# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python release/make_pack.py <version> <folder of HD textures> [output folder] : the HD Texture Pack for the download.
Writes textures.zip.part1.. (each below 2 GB, for a GitHub release) and textures.json. Only what the game's lists name is packed. Nothing is uploaded.
The list names the parts without an address: they are looked for next to it, so all files go into one GitHub release, under their names. Then put the address of textures.json
(https://github.com/<name>/<repository>/releases/download/<tag>/textures.json) into release/hd_pack_url.txt and make the release again.
CAREFUL: the pictures are made from the game's own art. Giving them away is the uploader's responsibility."""
import hashlib, json, os, re, sys, zipfile
P = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); art = os.path.join(P, 'textures', 'remaster')
version, src = sys.argv[1], os.path.abspath(sys.argv[2]); out = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else os.path.join(P, 'release', 'pack'))
assert re.fullmatch(r'\d[\w.-]{0,23}', version), 'a version such as 1.0'
PART = int(os.environ.get('PACK_PART', 1900 << 20)); os.makedirs(out, exist_ok=True); assert not [f for f in os.listdir(out) if f.startswith('textures.')], f'{out}: there is a pack already, move it away'
wanted = {l.split(' ')[0] for n in ('world', 'pictures', 'menu', 'films', 'credits') for l in open(f'{art}/{n}.txt') if '/' in l.split(' ')[0]} | {'menu/font.bin', 'menu/sheet_font.png', 'models/skins.bin'}
wanted |= {f'{d}/{f}' for d, e in (('ground', '.bin'), ('surface', '.png')) for f in os.listdir(f'{src}/{d}') if f.endswith(e)} if os.path.isdir(f'{src}/ground') else set()
wanted -= {'objects/sw21exp.png', 'objects/sw21fire.png'}  # ours, in the game's data
files = sorted(n for n in wanted if os.path.isfile(f'{src}/{n}')); print(len(files), 'files;', len(wanted) - len(files), 'of the lists are not in the folder'); assert files
sha = lambda: hashlib.sha256()


class Parts:
    """A file for zipfile that is cut into parts while it is written (no way back: zipfile then writes the sizes behind each file)."""
    def __init__(s): s.at, s.whole, s.done, s.f = 0, sha(), [], None
    def next(s):
        if s.f: s.f.close(); s.done.append((s.name, s.n, s.sum.hexdigest()))
        s.name = f'textures.zip.part{len(s.done) + 1}'; s.f, s.n, s.sum = open(f'{out}/{s.name}', 'wb'), 0, sha()
    def write(s, b):
        b = memoryview(b).cast('B'); size = len(b); s.whole.update(b); s.at += size
        while len(b):
            if not s.f or s.n == PART: s.next()
            c = b[:PART - s.n]; s.f.write(c); s.sum.update(c); s.n += len(c); b = b[len(c):]
        return size
    def flush(s): pass
    def close(s): s.next(); s.f.close(); os.remove(f'{out}/{s.name}')


p, unpacked = Parts(), 0
with zipfile.ZipFile(p, 'w', allowZip64=True) as z:
    def add(n, data, how): i = zipfile.ZipInfo(n, (2026, 1, 1, 0, 0, 0)); i.compress_type = how; z.writestr(i, data, compresslevel=6)
    add('pack.json', json.dumps({'version': version}), zipfile.ZIP_STORED)
    for n in files:
        d = open(f'{src}/{n}', 'rb').read(); unpacked += len(d); add('HD Textures/' + n, d, zipfile.ZIP_DEFLATED if n.endswith('.bin') else zipfile.ZIP_STORED)
p.close()
m = dict(version=version, total_size_bytes=p.at, extracted_size_bytes=unpacked, sha256=p.whole.hexdigest(), parts=[dict(name=n, url=n, size_bytes=s, sha256=h) for n, s, h in p.done])
json.dump(m, open(f'{out}/textures.json', 'w', newline='\n'), indent=1); print(f'{out}: version {version}, {len(p.done)} parts, {p.at / 1e9:.2f} GB, unpacked {unpacked / 1e9:.2f} GB')
