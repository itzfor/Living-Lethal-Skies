# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python release/make_zip.py <folder> <zip> <unpack here> : zips the folder (with its own name on top), unpacks it again and compares every file."""
import hashlib, os, sys, zipfile
src, z, out = (os.path.abspath(a) for a in sys.argv[1:4]); top = os.path.dirname(src); n = 0
with zipfile.ZipFile(z, 'x', zipfile.ZIP_DEFLATED, compresslevel=6) as o:
    for d, ds, fs in os.walk(src):
        if not ds and not fs: o.write(d, os.path.relpath(d, top))
        for f in fs: p = os.path.join(d, f); n += 1; o.write(p, os.path.relpath(p, top), zipfile.ZIP_STORED if f.lower().endswith(('.png', '.jpg', '.zip')) else None)
with zipfile.ZipFile(z) as o: o.extractall(out)
h = lambda p: hashlib.sha256(open(p, 'rb').read()).digest()
bad = [f for d, _, fs in os.walk(src) for f in fs if h(os.path.join(d, f)) != h(os.path.join(out, os.path.relpath(os.path.join(d, f), top)))]
print(f'{z}: {n} files, {os.path.getsize(z) / 1e6:.0f} MB, different after unpacking: {len(bad)}'); assert not bad
