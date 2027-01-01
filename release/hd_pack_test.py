# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python release/hd_pack_test.py [folder] : the texture service against a server on this computer: redirect, resume, damage, cancel, room, own pictures, swap. About half a minute.
Works in a folder of its own (default: a new temp folder) and only touches that."""
import struct
import hashlib, http.server, json, os, random, shutil, subprocess, sys, tempfile, threading, time, zipfile
here = os.path.dirname(os.path.abspath(__file__)); VS = 'C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools'
base = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else tempfile.mkdtemp(prefix='hdpack_'); os.makedirs(base, exist_ok=True)
rt = os.path.join(here, '..', 'recomp', 'PS2Recomp', 'ps2xRuntime'); js = os.path.join(here, '..', 'recomp', 'build', '_deps', 'nlohmann_json-src', 'single_include')
bat = os.path.join(base, 'build.bat'); exe = os.path.join(base, 'tool.exe')
open(bat, 'w').write(f'''@echo off
call "{VS}/Common7/Tools/VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul 2>nul
cd /d "{base}"
cl /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /W4 /DUNICODE /external:W0 /external:I "{js}" "{here}\\hd_pack_tool.cpp" "{rt}\\src\\hdpack\\hd_pack.cpp" /Fe:tool.exe /c || exit /b 1
cl /nologo /O2 /MT /W0 /c "{rt}\\src\\hdpack\\miniz\\miniz.c" || exit /b 1
link /nologo hd_pack_tool.obj hd_pack.obj miniz.obj /OUT:tool.exe || exit /b 1
''')
r = subprocess.run(['cmd', '/c', bat], capture_output=True, text=True, errors='replace'); print('\n'.join(l for l in r.stdout.splitlines() if 'warning' in l or 'error' in l)); assert r.returncode == 0, r.stdout[-2500:]

random.seed(4); blob = lambda n: random.randbytes(n)
def pack(version, files, parts=3):
    z = os.path.join(base, f'{version}.zip')
    with zipfile.ZipFile(z, 'w') as f:
        f.writestr('pack.json', json.dumps({'version': version}))
        for n, d in files.items(): f.writestr('HD Textures/' + n, d, zipfile.ZIP_DEFLATED if n.endswith('.bin') else zipfile.ZIP_STORED)
    d = open(z, 'rb').read(); size = len(d) // parts + 1; sha = lambda b: hashlib.sha256(b).hexdigest(); cut = [d[i:i + size] for i in range(0, len(d), size)]
    for k, c in enumerate(cut): served[f'/{version}.part{k + 1}'] = c
    m = dict(version=version, total_size_bytes=len(d), extracted_size_bytes=sum(map(len, files.values())), sha256=sha(d),
             parts=[dict(name=f'textures.zip.part{k + 1}', url=f'http://127.0.0.1:{port}/go/{version}.part{k + 1}', size_bytes=len(c), sha256=sha(c)) for k, c in enumerate(cut)])
    served['/textures.json'] = json.dumps(m).encode(); return z, m
served, asked, trick = {}, [], {}
class H(http.server.BaseHTTPRequestHandler):
    def log_message(s, *a): pass
    def do_GET(s):
        asked.append((s.path, s.headers.get('Range')))
        if s.path.startswith('/go/'): s.send_response(302); s.send_header('Location', s.path[3:]); s.send_header('Content-Length', '0'); return s.end_headers()
        d = served.get(s.path)
        if d is None: return s.send_error(404)
        t = trick.get(s.path, [None]); what = t.pop(0) if t else None; r = s.headers.get('Range'); at = int(r[6:-1]) if r and what != 'norange' else 0
        if what == 'damage': d = d[:len(d) // 2] + bytes([d[len(d) // 2] ^ 1]) + d[len(d) // 2 + 1:]
        s.send_response(206 if at else 200)
        if at: s.send_header('Content-Range', f'bytes {at}-{len(d) - 1}/{len(d)}')
        s.send_header('Content-Length', str(len(d) - at)); s.end_headers(); d = d[at:]
        if what == 'break': s.wfile.write(d[:len(d) // 2]); s.wfile.flush(); return s.connection.close()
        if what == 'slow':
            step = len(d) // 60 + 1  # two seconds
            for i in range(0, len(d), step): s.wfile.write(d[i:i + step]); time.sleep(.03)
            return
        s.wfile.write(d)
http.server.ThreadingHTTPServer.handle_error = lambda *a: None  # the program hangs up when it is cancelled
srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H); port = srv.server_port; threading.Thread(target=srv.serve_forever, daemon=True).start()

def fresh(name):
    r = os.path.join(base, name); shutil.rmtree(r, ignore_errors=True); os.makedirs(r + '/data'); open(r + '/data/hd_pack.txt', 'w').write(f'# where\nhttp://127.0.0.1:{port}/textures.json\n'); asked.clear(); trick.clear(); return r
wentback = []
def go(root, *a):
    again = any(w in ('damage', 'norange') for l in trick.values() for w in l)  # then a part is fetched once more, and it may
    o = subprocess.run([exe, root, *a], capture_output=True, text=True, timeout=100).stdout; wentback.extend([(root, a, o)] * ('WENT BACK' in o and not again)); return o
def there(root, files):
    hd = root + '/HD Textures'; got = {os.path.relpath(os.path.join(d, f), hd).replace('\\', '/') for d, _, fs in os.walk(hd) for f in fs} - {'manifest.installed.json'}
    return got == set(files) and all(open(f'{hd}/{n}', 'rb').read() == b for n, b in files.items())
count = [0, 0]
def check(what, ok, more=''): count[not ok] += 1; print(('ok   ' if ok else 'FAIL ') + what + ('' if ok else '\n' + str(more)))
bar = lambda o: float(o.split('bar: ')[1].split()[0]) if 'WENT BACK' not in o else -1
work = lambda r: os.path.exists(r + '/HD Textures.work')

one = {'ground/map01.bin': b'abc' * 900000, 'world/a.png': blob(9000000), 'menu/font.bin': blob(500), 'films/b_0.png': blob(3000000)}
# what is really in the folder counts, not only our record (with the game's lists there)
def lists(r):
    open(r + '/data/world.txt', 'w').write('# made by\nworld/a.png 4 0 0\nworld/a.png 4 1 1\nworld/In_Data.png 4 0\n'); os.makedirs(r + '/data/world'); open(r + '/data/world/In_Data.png', 'w').write('x')
    open(r + '/data/menu.txt', 'w').write('films/b_0.png 3 0\n'); open(r + '/data/ground_prints.bin', 'wb').write(b'LSGP' + struct.pack('<III', 1, 1, 2) + bytes(32)); return r
def put(r, names, to='/HD Textures/'):
    for n in names: os.makedirs(os.path.dirname(r + to + n), exist_ok=True); open(r + to + n, 'wb').write(one[n])
z1, m1 = pack('1.0', one); r = lists(fresh('hand')); o = go(r, 'launcher', 'none'); check('nothing there', 'end: Not installed' in o, o)
put(r, ['world/a.png']); o = go(r, 'launcher', 'none'); check('one of three copied in by hand', 'Not complete (1 of 3 files)' in o, o)
put(r, one); o = go(r, 'launcher', 'none') + go(r, 'game', 'look'); check('all copied in by hand: installed, in both programs', o.count('end: Installed |') == 2, o)
o = go(r, 'launcher', 'install'); check('download over them: the same pictures are ours now', there(r, one) and 'of your own' not in o and 'Installed (v1.0)' in o and len(json.load(open(r + '/HD Textures/manifest.installed.json'))['files']) == 4, o)
o = go(r, 'launcher', 'check'); check('check for updates: newest', 'newest version' in o and 'end: Up to date (v1.0)' in o and not work(r), o)
o = go(r, 'launcher', 'install', '-', 'downloading=3000000'); check('reinstall cancelled: all stays, nothing left over', 'stay as they are' in o and there(r, one) and not work(r) and 'end: Installed (v1.0)' in o, o)
keep_ = served['/textures.json']; j = json.loads(keep_); j['version'] = '1.1'; served['/textures.json'] = json.dumps(j).encode(); o = go(r, 'launcher', 'check'); check('check for updates: a newer one', 'Update available (v1.0 to v1.1)' in o and 'Version 1.1 of the HD textures is out' in o, o)
o = go(r, 'launcher', 'install', '-', 'downloading=3000000'); check('an update cancelled: what is loaded is kept', 'so far is kept' in o and work(r) and there(r, one), o)
served['/textures.json'] = keep_; o = go(r, 'launcher', 'check'); check('newest again: the leftovers go', not work(r) and there(r, one), o)
served['/textures.json'] = keep_; open(r + '/data/hd_pack.txt', 'w').write('http://127.0.0.1:9/textures.json'); o = go(r, 'launcher', 'check'); check('check for updates, not online: still installed', 'end: Installed (v1.0) | Could not look for an update. No connection' in o, o)
os.remove(r + '/HD Textures/films/b_0.png'); o = go(r, 'launcher', 'none'); check('one deleted later', 'Not complete (2 of 3 files)' in o, o)
for n in one: os.path.exists(f'{r}/HD Textures/{n}') and os.remove(f'{r}/HD Textures/{n}')
o = go(r, 'launcher', 'none'); check('all deleted, only our record left', 'end: Not installed' in o, o)
r = lists(fresh('deep')); put(r, one, '/HD Textures/HD Textures/'); o = go(r, 'launcher', 'none'); check('unpacked one folder too deep: said', 'too deep' in o and 'Not installed' in o, o)
z1, m1 = pack('1.0', one); r = fresh('plain'); o = go(r, 'launcher', 'install')
check('download, 3 parts over a redirect, merged, unpacked, in place', there(r, one) and not work(r) and 'Installed (v1.0)' in o and 'Step 3 of 3' in o and bar(o) > .85, o)
o = go(r, 'game', 'look'); check('the game sees the same version', 'Installed (v1.0)' in o and 'available=1.0' in o, o)

r = fresh('broken'); trick['/1.0.part2'] = ['break', 'break']; o = go(r, 'launcher', 'install'); ranges = [a for a in asked if a[1]]
check('a line that breaks twice goes on where it was', there(r, one) and len(ranges) >= 2 and all('part2' in a[0] for a in ranges), (o, asked))
r = fresh('norange'); trick['/1.0.part1'] = ['break', 'norange']; o = go(r, 'launcher', 'install'); check('a server that cannot go on: from the start', there(r, one), o)
r = fresh('damage'); trick['/1.0.part2'] = ['damage']; o = go(r, 'launcher', 'install'); check('a damaged part is fetched again', there(r, one), o)
r = fresh('damage2'); trick['/1.0.part2'] = ['damage'] * 9; o = go(r, 'launcher', 'install'); check('always damaged: failed, says so, nothing installed', 'damaged twice' in o and 'Failed' in o and not os.path.exists(r + '/HD Textures/world'), o)
r = fresh('cancel'); trick['/1.0.part1'] = ['slow']; o = go(r, 'launcher', 'install', '-', 'downloading=3000000'); left = sum(os.path.getsize(f'{r}/HD Textures.work/{f}') for f in os.listdir(r + '/HD Textures.work') if 'part' in f)
a = 'Stopped' in o and left > 1000000; asked.clear(); o2 = go(r, 'launcher', 'install'); sent = [x for x in asked if x[0].startswith('/1.0')]
check('cancel, then on from there', a and there(r, one) and (sent[0][1] or 'part1' not in sent[0][0]), (o, left, o2, asked))
r = fresh('cancel2'); o = go(r, 'launcher', 'install', '-', 'extracting=4000000'); a = 'Stopped' in o and not os.path.exists(r + '/HD Textures.work/new'); asked.clear(); o2 = go(r, 'launcher', 'install')
check('cancel while unpacking: no second download', a and there(r, one) and not any('part' in x[0] for x in asked), (o, o2, asked))
# a merge broken off by a power cut: part 1 and half of part 2 in the archive
r = fresh('cut'); w = r + '/HD Textures.work'; os.makedirs(w); json.dump({'sha256': m1['sha256']}, open(w + '/pack.json', 'w')); p = [served[f'/1.0.part{k}'] for k in (1, 2, 3)]
open(w + '/textures.zip', 'wb').write(p[0] + p[1][:1000000]); [open(f'{w}/textures.zip.part{k}', 'wb').write(p[k - 1]) for k in (2, 3)]
o = go(r, 'launcher', 'install'); check('a merge cut off by a power failure', there(r, one) and not any('part' in x[0] for x in asked), (o, asked))

keep = served['/textures.json']; big = json.loads(keep); big['extracted_size_bytes'] = 10 ** 15; served['/textures.json'] = json.dumps(big).encode()
r = fresh('room'); o = go(r, 'launcher', 'install'); check('too little room: said before the download', 'not enough room' in o and not any('part' in x[0] for x in asked), o)
served['/textures.json'] = b'<html>'; o = go(fresh('html'), 'launcher', 'install'); check('no manifest but a web page', 'cannot be read' in o, o)
bad = json.loads(keep); bad['parts'][0]['name'] = '../../evil'; served['/textures.json'] = json.dumps(bad).encode(); o = go(fresh('evil'), 'launcher', 'install'); check('a part that is called ../../evil', 'cannot be read' in o, o)
# an archive of more than 2 GB as zipfile writes it, in small: the real offsets are in the zip64 fields only (the first full pack was refused for it)
zipfile.ZIP64_LIMIT = 1000; z64 = f'{base}/big.zip'
with zipfile.ZipFile(z64, 'w') as f:
    f.writestr('pack.json', json.dumps({'version': '1.0'})); [f.writestr('HD Textures/' + n, d) for n, d in one.items()]
zipfile.ZIP64_LIMIT = (1 << 31) - 1; r = fresh('zip64'); o = go(r, 'launcher', 'zip', z64); check('an archive with zip64 offsets', b'\xff\xff\xff\xff' in open(z64, 'rb').read()[-400:] and there(r, one), o)
near_ = json.loads(keep); [q.update(url=f'1.0.part{k + 1}') for k, q in enumerate(near_['parts'])]; served['/textures.json'] = json.dumps(near_).encode(); r = fresh('beside'); o = go(r, 'launcher', 'install'); check('parts named without an address lie next to the list', there(r, one), o)
bad = json.loads(keep); bad['parts'][0]['url'] = 'http://example.com/x'; served['/textures.json'] = json.dumps(bad).encode(); o = go(fresh('http'), 'launcher', 'install'); check('a part without https', 'cannot be read' in o, o)
bad = json.loads(keep); bad['sha256'] = '0' * 64; served['/textures.json'] = json.dumps(bad).encode(); r = fresh('whole'); o = go(r, 'launcher', 'install'); check('the whole archive does not fit its sum', 'damaged and was deleted' in o and not os.path.exists(r + '/HD Textures.work/textures.zip'), o)
served['/textures.json'] = keep; r = fresh('gone'); del served['/1.0.part3']; o = go(r, 'launcher', 'install'); check('a part is not on the server', '404' in o, o); served['/1.0.part3'] = p[2]
r = fresh('empty'); open(r + '/data/hd_pack.txt', 'w').write('# nothing yet\n'); o = go(r, 'launcher', 'install'); check('no address set', 'No download has been set up' in o, o)

# in the game: waits for the next start, then an update with own pictures
r = fresh('game'); o = go(r, 'game', 'install'); check('in the game: waits for a restart, nothing touched', 'Restart the game' in o and not os.path.exists(r + '/HD Textures/world'), o)
rr = fresh('twice'); o = go(rr, 'game', 'twice'); check('pressed again while it waits: no second download', 'Restart the game' in o and sum('/go/1.0.part' in x[0] for x in asked) == 3, (o, asked))
o = go(r, 'game', 'none'); check('at the next start in place', 'pending: 1' in o and there(r, one) and not work(r), o)
open(r + '/HD Textures/world/a.png', 'wb').write(b'mine'); open(r + '/HD Textures/world/new.png', 'wb').write(b'also mine')
two = {'ground/map01.bin': b'xyz' * 500000, 'world/a.png': blob(70000), 'world/new.png': blob(10), 'objects/c.png': blob(5000)}; z2, m2 = pack('1.1', two)
o = go(r, 'launcher', 'look'); check('update seen', 'Update available (v1.0 to v1.1)' in o, o)
o = go(r, 'launcher', 'install'); want = dict(two, **{'world/a.png': b'mine', 'world/new.png': b'also mine'}); check("update: old files gone, the player's own kept", there(r, want) and '2 pictures of your own' in o, o)
# swap broken off in the middle
r = fresh('swap'); go(r, 'game', 'install'); w = r + '/HD Textures.work'; os.makedirs(r + '/HD Textures/ground'); j = json.load(open(w + '/ready.json')); j['kept'] = []; json.dump(j, open(w + '/ready.json', 'w')); os.rename(w + '/new/ground/map01.bin', r + '/HD Textures/ground/map01.bin')
o = go(r, 'launcher', 'none'); check('a swap that was cut off goes on', there(r, two) and not work(r), o)
r = fresh('again'); go(r, 'game', 'install'); o = go(r, 'game', 'install'); o = go(r, 'game', 'none'); check('two installs before one restart', there(r, two), o)

# two programs at once on one folder
r = fresh('both'); trick['/1.1.part1'] = ['slow']; first = subprocess.Popen([exe, r, 'game', 'install'], stdout=subprocess.PIPE, text=True); time.sleep(.7); o = go(r, 'launcher', 'none'); o1 = first.communicate()[0]
check('the launcher sees that the game is at it', 'other window' in o and 'Restart the game' in o1, (o, o1)); o = go(r, 'launcher', 'none'); check('and puts it in place when the game is closed', there(r, two), o)
r = fresh('zip'); o = go(r, 'launcher', 'zip', z2); check('ZIP by hand, the one of the server', there(r, two) and 'Checking the ZIP' in o and 'v1.1' in o, o)
d = bytearray(open(z2, 'rb').read()); d[len(d) // 2] ^= 1; zd = base + '/d.zip'; open(zd, 'wb').write(d); r2 = fresh('zipd'); o = go(r2, 'launcher', 'zip', zd); check('the same, damaged', 'ZIP is damaged' in o, o)
served['/textures.json'] = b''; o = go(r, 'launcher', 'zip', z1); check('another ZIP, no server: its own version', there(r, one) and 'v1.0' in o, o)
o = go(r, 'launcher', 'zip', zd); check('damaged, no server: the installed ones stay', there(r, one) and 'damaged' in o, o)
ze = base + '/e.zip'
with zipfile.ZipFile(ze, 'w') as f: f.writestr('ground/x.bin', b'1'); f.writestr('../../evil.png', b'2')
o = go(r, 'launcher', 'zip', ze); check('a name that leads out', 'leads out' in o and there(r, one) and not os.path.exists(base + '/evil.png'), o)
with zipfile.ZipFile(ze, 'w') as f: f.writestr('holiday/beach.jpg', b'2')
o = go(r, 'launcher', 'zip', ze); check('holiday pictures', 'no HD textures' in o, o)
open(ze, 'wb').write(b'7z\xbc\xaf' * 100); o = go(r, 'launcher', 'zip', ze); check('not a ZIP', 'not a ZIP' in o, o)
check('the bar never went back, in all of these', not wentback, wentback)
print(f'{count[0]} right, {count[1]} wrong'); srv.shutdown(); sys.exit(count[1] > 0)
