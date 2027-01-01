# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Reads the pictures in the game's own files (menus: .GRP; world: .TIM and packed .DAT), as the game puts them in video memory."""
import glob, os, struct
import numpy as np
from plane_skins import unpack, hsv_round

DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'DATA')
_i = np.arange(256)
ORDER = np.where(_i & 0x18 == 8, _i + 8, np.where(_i & 0x18 == 16, _i - 8, _i))


def unpack_start(s, i, size):
    """Unpacks 'size' bytes of the packed data that starts at i (DualExpLz8, see plane_skins.unpack)."""
    o = bytearray()
    while i < len(s) and len(o) < size:
        flags = s[i]
        i += 1
        for bit in range(8):
            if i + (0 if flags & (128 >> bit) else 1) >= len(s) or len(o) >= size:
                break
            if flags & (128 >> bit):
                o.append(s[i])
                i += 1
            else:
                v = s[i] | s[i + 1] << 8
                i += 2
                p = len(o) + (v & 1023) - 1024
                for k in range((v >> 10) + 2):
                    o.append(o[p + k] if p + k >= 0 else 0)
    return bytes(o[:size])


def grp(name, folder='DUAL/DAT'):
    """All pictures (TM++, 256 colours) of a menu file: list of (offset in the file, RGBA array, its used width and
    height: the rest is only there to fill a width of 8 or 16)."""
    d = open(name if os.path.isabs(name) else os.path.join(DATA, folder, name), 'rb').read()
    out, at = [], -1
    while (at := d.find(b'\xfaTM++\x00', at + 1)) >= 0:
        h = struct.unpack('<32I', unpack_start(d, at, 128))
        w, hh = h[7], h[8]
        if not (h[2] == 1 and h[3] == 3 and 0 < w <= 1024 and 0 < hh <= 1024):
            print('other picture', name, at, h[:12])
            continue
        t = unpack_start(d, at, 128 + 1024 + w * hh)
        if len(t) < 1152 + w * hh:
            print('short picture', name, at, w, hh, len(t))
            continue
        pal = np.frombuffer(t, np.uint8, 1024, 128).reshape(256, 4)[ORDER]
        index, k = np.empty((hh, w), np.uint8), 1152  # wide pictures are stored in columns of h[9] (128) texels
        for x in range(0, w, h[9]):
            n = min(h[9], w - x)
            index[:, x:x + n] = np.frombuffer(t, np.uint8, n * hh, k).reshape(hh, n)
            k += n * hh
        used = h[10] if 0 < h[10] <= w else w, h[11] if 0 < h[11] <= hh else hh
        out.append((at, pal[index], used))
    return out


def blocks(path):
    """The parts of a packed .DAT: how many, then offset and size of each."""
    d = open(os.path.join(DATA, path), 'rb').read()
    n = struct.unpack('<I', d[:4])[0]
    t = struct.unpack(f'<{2 * n}I', d[4:4 + 8 * n])
    return [d[t[2 * i]:t[2 * i] + t[2 * i + 1]] for i in range(n)]


def tims(b):
    """All TIM pictures in some data: list of (offset, flags, w, h, indices or colours, palettes)."""
    out, at = [], 0
    while (at := b.find(b'\x10\x00\x00\x10', at)) >= 0:
        flags, = struct.unpack('<I', b[at + 4:at + 8]) if at + 8 <= len(b) else (0,)
        p, pal = at + 8, b''
        if flags in (8, 9) and p + 12 <= len(b):
            size, _, _, cw, ch = struct.unpack('<I4H', b[p:p + 12])
            pal, p = b[p + 12:p + size], p + size
        if flags in (2, 3, 8, 9) and p + 12 <= len(b):
            size, x, y, w, h = struct.unpack('<I4H', b[p:p + 12])
            if size == 12 + w * h * 2 and p + size <= len(b):
                out.append((at, flags, w, h, b[p + 12:p + size], pal, b[p + size:p + size + 1036]))
                at = p + size
                continue
        at += 4
    return out


def world(path):
    """All pictures of a world file: {name: RGBA array}, colours and alpha as in the file (the game may still change them)."""
    raw = open(os.path.join(DATA, path), 'rb').read()
    whole = path.endswith('TIM') or 'CLOUD' in path
    out = {}
    for i, u in enumerate([raw] if whole else [unpack(b) for b in blocks(path)]):
        found = tims(u)
        for k, (at, flags, w, h, d, pal, tail) in enumerate(found):
            colours = np.frombuffer(tail[12:1036], np.uint8).reshape(256, 4)[ORDER]
            name = os.path.basename(path).split('.')[0].lower() + (f'_{i}' if path.endswith('OTHERS.DAT') else '') + (f'_{k}' if len(found) > 1 else '')
            out[name] = colours[np.frombuffer(d, np.uint8).reshape(h, w * 2)]
    return out


def world_files():
    out = []
    for f in sorted(glob.glob(os.path.join(DATA, 'BIT', '**', '*.*'), recursive=True)):
        r = os.path.relpath(f, DATA).replace('\\', '/')
        if r.endswith(('.TIM', '.DAT')) and not r.endswith('MISSION.DAT') and ('AIRCRAFT/' not in r or r.endswith('COMMON.TIM')):
            out.append(r)
    return out
