# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python release/make_source.py <version> <folder> : makes the source folder of Living Lethal Skies from what is in git.
Left out: the translated code of the game (recomp/output, src/runner, its two headers, vu1_aot_generated.cpp and what belongs to it), the game's VU1 programs, notes, tests with recordings,
and the large files of `data` (they are in the release's ZIP). Two empty stand-ins make it compile without the game."""
import os, re, subprocess, sys
P = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')); os.chdir(P)
version, out = sys.argv[1], os.path.abspath(sys.argv[2]); assert re.fullmatch(r'[\w. ]+', version) and not out.lower().startswith(P.lower() + os.sep)
assert not os.path.exists(out) or not os.listdir(out), f'{out} is not empty'
R = 'recomp/PS2Recomp'; V = 'ps2xRuntime/src/lib/vu/'; BASE = 'a25c97a'  # the version of PS2Recomp this began from
def git(repo, *a): return subprocess.run(['git', '-C', repo, *a], capture_output=True, check=True).stdout
def files(repo): return git(repo, 'ls-files', '-z').decode().split('\0')[:-1]

skip = re.compile(r'(MENU|PLANE)_textures/|recomp/(output/|vu1aot/programs/|SESSION_MEMORY)|living_skies/(tests|pictures|previews)/|living_skies/user_settings|docs/|[^/]+$|release/(missions_test|game_textures_test|launcher_\w*test)|textures/remaster/(models/.*\.bin|looks/.*\.bin|ground_prints\.bin|signs/)')
skipR = re.compile(r'ps2xRuntime/src/runner/|ps2xRuntime/include/ps2_recompiled_(functions|stubs)\.h|' + re.escape(V) + r'vu1_aot_(generated|programs)|ps2xRuntime/vita/module/')
todo = [('.', f, f) for f in files('.') if not skip.match(f)] + [(R, f, f'{R}/{f}') for f in files(R) if not skipR.match(f)]
n = size = 0; user = os.environ['USERNAME'].lower().encode()
def put(name, b):
    global n, size
    p = os.path.join(out, name); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(b); n += 1; size += len(b)
for repo, f, name in todo:
    b = git(repo, 'show', 'HEAD:' + f) if repo == '.' and f == 'recomp/config.toml' else open(os.path.join(repo, f), 'rb').read()
    assert user not in b.lower().replace(b'itzfor', b''), f'{name} holds the user name'
    put(name, b)
put(f'{R}/ps2xRuntime/src/runner/register_functions.cpp', git(R, 'show', f'{BASE}:ps2xRuntime/src/runner/register_functions.cpp'))
put(f'{R}/{V}vu1_aot_generated.cpp', b'''// Stand-in: the real file is made from your own copy of the game by recomp/vu1aot/vu1aot.py (see README). Without it the interpreter does the work, slower.
#include "vu1_aot_rt.h"

const VU1AotEntry g_vu1AotTable[] = {{}};
const size_t g_vu1AotCount = 0;
const VU1AotProgEntry g_vu1AotProgTable[] = {{}};
const size_t g_vu1AotProgCount = 0;
''')
put('LICENSE', open(f'{R}/LICENSE', 'rb').read())
for f in sorted(os.listdir('release/licences')): put('licences/' + f, open('release/licences/' + f, 'rb').read())
for f in ('AUTHORS.txt', 'NOTICE.txt'): put(f, open('release/licences/' + f, 'rb').read())
put('README.md', open('release/SOURCE_README.md', encoding='utf8').read().replace('{version}', version).replace('{base}', git(R, 'rev-parse', BASE).decode().strip()).encode())

# is it clean?
import hashlib
disc = {hashlib.md5(open(os.path.join(r, x), 'rb').read()).hexdigest() for t in ('DATA', 'SOUND', 'MODULE') for r, _, fs in os.walk(t) for x in fs} | {hashlib.md5(open('SLUS_203.86', 'rb').read()).hexdigest()}
code = re.compile(rb'^\s*void \w+_0x[0-9a-f]{6}\(uint8_t\s*\*\s*rdram', re.M)
for r, _, fs in os.walk(out):
    for x in fs:
        p = os.path.join(r, x); b = open(p, 'rb').read()
        assert hashlib.md5(b).hexdigest() not in disc, f'{p} is a file of the disc'
        assert not code.search(b), f'{p} holds translated code of the game'
print(f'{out}: source of version {version}, {n} files, {size / 1e6:.0f} MB')
