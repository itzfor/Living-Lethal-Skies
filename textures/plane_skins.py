# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Reads the planes' skins from DATA/BIT/AIRCRAFT, exactly as the game puts them in video memory.

A plane file (.DAT) has 4 packed blocks; the second is a TIM picture with 256 colours and a full-colour palette at its end.
"""
import glob, os, struct
import numpy as np

FOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'DATA', 'BIT', 'AIRCRAFT')


def files():
    return sorted(os.path.relpath(f, FOLDER).replace('\\', '/') for f in glob.glob(os.path.join(FOLDER, '**', '*.DAT'), recursive=True))


def unpack(s):  # DualExpLz8 (0x11d168)
    o, i = bytearray(), 0
    while i < len(s):
        flags = s[i]
        i += 1
        for bit in range(8):
            if i >= len(s):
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
    return bytes(o)


def hsv_round(r, g, b):  # HSVcontrol (0x101570) with the game's settings 0, 100, 100, 0: only its rounding is left
    div = lambda a, n: int(a / n)
    top, d = max(r, g, b), max(r, g, b) - min(r, g, b)
    v = top * 100 // 255 * 255 // 100
    s = d * 100 // top if d else 0
    if s == 0:
        return v, v, v
    if top == b:
        h = div((r - g) * 60, d) + 240
    elif top == g:
        h = div((b - r) * 60, d) + 120
    else:
        h = div((g - b) * 60, d)
    h = (h + 360 if h < 0 else h) % 360
    f = h % 60
    p, t, q = v * (100 - s) // 100, v * (100 - s * (60 - f) // 60) // 100, v * (100 - s * f // 60) // 100
    return ((v, t, p), (q, v, p), (p, v, t), (p, q, v), (t, p, v), (v, p, q))[h // 60]


def skin(name):
    """The picture as an RGBA array, alpha as the game has it (128 = opaque)."""
    d = open(os.path.join(FOLDER, name), 'rb').read()
    at, size = struct.unpack('<2I', d[12:20])
    t = unpack(d[at:at + size])
    magic, flags, clut = struct.unpack('<3I', t[:12])
    _, _, w, h = struct.unpack('<4H', t[8 + clut + 4:8 + clut + 12])
    assert magic == 0x10000010 and flags == 9 and len(t) == 8 + clut + 12 + w * 2 * h + 12 + 1024, name
    index = np.frombuffer(t, np.uint8, w * 2 * h, 8 + clut + 12).reshape(h, w * 2)
    pal = np.frombuffer(t[-1024:], np.uint8).reshape(256, 4).copy()
    i = np.arange(256)
    pal = pal[np.where(i & 0x18 == 8, i + 8, np.where(i & 0x18 == 16, i - 8, i))]  # the GS's order of palette entries
    for c in pal:
        c[:3] = hsv_round(*map(int, c[:3]))
    return pal[index]
