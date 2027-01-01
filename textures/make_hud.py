# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Draws the sharp HUD letters, lamps and signs in textures/remaster (hud_letters.png, hud_signs.png, hud.txt).

Usage: python textures/make_hud.py <letters sheet> <signs sheet> [preview.png]
The two sheets are the game's own 256x256 pictures at VRAM 0x1a40 and 0x3a40, saved with
PS2X_TEX_DUMP=<folder> PS2X_TEX_DUMP_TBP=1a40,3a40 (TGA files 1a40_0,0_256x256_*.tga and 3a40_...). They are only used
for the fingerprint of each area. Every area is redrawn in place, 4 times wider and 8 times taller (a PS2 pixel is about
twice as tall as it is wide). To change a sign by hand, edit the PNG: it is laid out like the game's sheet.
"""
import sys, math
import numpy as np
from PIL import Image, ImageDraw

SX, SY, SS = 4, 8, 4  # size of the new sheets, and oversampling while drawing
W = H = 256
R = 0.9  # corner radius, share of half the letter width

# Strokes on a 0..1 x 0..1 box: (points, corner radius on/off)
G = {
    'A': [([(0, 1), (0, 0), (1, 0), (1, 1)], 1), ([(0, .68), (1, .68)], 0)],
    'B': [([(0, 0), (.96, 0), (.96, .5), (0, .5)], 1), ([(0, .5), (1, .5), (1, 1), (0, 1)], 1), ([(0, 0), (0, 1)], 0)],
    'C': [([(1, 0), (0, 0), (0, 1), (1, 1)], 1)],
    'D': [([(0, 0), (1, 0), (1, 1), (0, 1)], 1), ([(0, 0), (0, 1)], 0)],
    'E': [([(1, 0), (0, 0), (0, 1), (1, 1)], 1), ([(0, .5), (.94, .5)], 0)],
    'F': [([(1, 0), (0, 0), (0, 1)], 1), ([(0, .5), (.94, .5)], 0)],
    'G': [([(1, 0), (0, 0), (0, 1), (1, 1), (1, .52), (.55, .52)], 1)],
    'H': [([(0, 0), (0, 1)], 0), ([(1, 0), (1, 1)], 0), ([(0, .5), (1, .5)], 0)],
    'I': [([(.5, 0), (.5, 1)], 0)],
    'J': [([(1, 0), (1, 1), (0, 1), (0, .72)], 1)],
    'K': [([(0, 0), (0, 1)], 0), ([(0, .5), (.36, .5), (1, 0)], 0), ([(.36, .5), (1, 1)], 0)],
    'L': [([(0, 0), (0, 1), (1, 1)], 1)],
    'M': [([(0, 1), (0, 0), (.5, .55), (1, 0), (1, 1)], 0)],
    'N': [([(0, 1), (0, 0), (1, 1), (1, 0)], 0)],
    'O': [([(.5, 0), (1, 0), (1, 1), (0, 1), (0, 0), (.5, 0)], 1)],
    'P': [([(0, .56), (1, .56), (1, 0), (0, 0)], 1), ([(0, 0), (0, 1)], 0)],
    'Q': [([(.5, 0), (1, 0), (1, 1), (0, 1), (0, 0), (.5, 0)], 1), ([(.62, .62), (1.08, 1.08)], 0)],
    'R': [([(0, .56), (1, .56), (1, 0), (0, 0)], 1), ([(0, 0), (0, 1)], 0), ([(.5, .56), (1, 1)], 0)],
    'S': [([(1, 0), (0, 0), (0, .5), (1, .5), (1, 1), (0, 1)], 1)],
    'T': [([(0, 0), (1, 0)], 0), ([(.5, 0), (.5, 1)], 0)],
    'U': [([(0, 0), (0, 1), (1, 1), (1, 0)], 1)],
    'V': [([(0, 0), (0, .3), (.5, 1), (1, .3), (1, 0)], 0)],
    'W': [([(0, 0), (0, 1), (.5, .45), (1, 1), (1, 0)], 0)],
    'X': [([(0, 0), (1, 1)], 0), ([(1, 0), (0, 1)], 0)],
    'Y': [([(0, 0), (.5, .52), (1, 0)], 0), ([(.5, .52), (.5, 1)], 0)],
    'Z': [([(0, 0), (1, 0), (0, 1), (1, 1)], 0)],
    '1': [([(.22, .2), (.5, 0), (.5, 1)], 0)],
    '2': [([(0, 0), (1, 0), (1, .5), (0, .5), (0, 1), (1, 1)], 1)],
    '3': [([(0, 0), (1, 0), (1, 1), (0, 1)], 1), ([(.15, .5), (1, .5)], 0)],
    '4': [([(.74, 1), (.74, 0), (0, .7), (1.04, .7)], 0)],
    '6': [([(1, 0), (0, 0), (0, 1), (1, 1), (1, .5), (0, .5)], 1)],
    '7': [([(0, 0), (1, 0), (.42, 1)], 0)],
    '8': [([(.5, 0), (.96, 0), (.96, .5), (.04, .5), (.04, 0), (.5, 0)], 1), ([(.5, .5), (1, .5), (1, 1), (0, 1), (0, .5), (.5, .5)], 1)],
    '9': [([(1, .5), (0, .5), (0, 0), (1, 0), (1, 1), (0, 1)], 1)],
    '-': [([(.22, .5), (.78, .5)], 0)],
}
G['0'] = G['O']
G['5'] = [([(1, 0), (.06, 0), (.06, .46)], 0), ([(.06, .46), (1, .46), (1, 1), (0, 1)], 1)]  # square top, so it does not read as S


class Mask:
    """Coverage of one area; positions are in the game's pixels."""

    def __init__(self, x, y, w, h):
        self.x, self.y, self.w, self.h = x, y, w, h
        self.im = Image.new('L', (w * SX * SS, h * SY * SS), 0)
        self.d = ImageDraw.Draw(self.im)

    def p(self, x, y):
        return (x - self.x) * SX * SS, (y - self.y) * SY * SS

    def path(self, pts, width, fill=255):
        """width in rows (a row is as tall as two columns are wide); square ends, round joints."""
        q = [self.p(*a) for a in pts]
        w = width * SY * SS
        self.d.line(q, fill=fill, width=max(1, round(w)))
        for a in q[1:-1]:
            self.d.ellipse((a[0] - w / 2, a[1] - w / 2, a[0] + w / 2, a[1] + w / 2), fill=fill)

    def poly(self, pts, fill=255):
        self.d.polygon([self.p(*a) for a in pts], fill=fill)

    def result(self):
        return np.asarray(self.im.resize((self.w * SX, self.h * SY), Image.BOX), np.float32) / 255


def rounded(pts, r):
    """Cuts corners of a path with arcs; r in rows, x counts half."""
    out = [pts[0]]
    for a, b, c in zip(pts, pts[1:], pts[2:]):
        def step(t):
            dx, dy = (t[0] - b[0]) / 2, t[1] - b[1]
            n = math.hypot(dx, dy)
            k = min(r, n * .5) / n if n else 0
            return b[0] + dx * 2 * k, b[1] + dy * k
        s, e = step(a), step(c)
        for i in range(9):
            t = i / 8
            out.append(tuple((1 - t) ** 2 * s[j] + 2 * t * (1 - t) * b[j] + t * t * e[j] for j in (0, 1)))
    return out + [pts[-1]]


def glyph(m, ch, x0, y0, x1, y1, w, fill=255):
    """Letter filling the game's pixels x0..x1, y0..y1 with strokes w rows thick."""
    if ch in ':.':
        for y in ((y0 + .28 * (y1 - y0), y1 - .28 * (y1 - y0)) if ch == ':' else (y1 - w * .6,)):
            c = (x0 + x1) / 2
            m.poly([(c - w * 1.15, y - w * .58), (c + w * 1.15, y - w * .58), (c + w * 1.15, y + w * .58), (c - w * 1.15, y + w * .58)], fill)
        return
    ax, bx, ay, by = x0 + w, x1 - w, y0 + w / 2, y1 - w / 2
    r = min((bx - ax) / 4, (by - ay) / 2) * R
    for pts, soft in G[ch]:
        # Ends that finish on the outline reach the edge of the letter.
        q = [(ax + px * (bx - ax), ay + py * (by - ay)) for px, py in pts]
        for i, j in ((0, 1), (-1, -2)):
            (x, y), (nx, ny) = q[i], q[j]
            px, py = pts[i]
            closed = pts[0] == pts[-1]
            if not closed and px in (0, 1) and y == ny:
                q[i] = (x0 if px == 0 and nx > x else x1 if px == 1 and nx < x else x, y)
            elif not closed and py in (0, 1) and x == nx:
                q[i] = (x, y0 if py == 0 and ny > y else y1 if py == 1 and ny < y else y)
        m.path(rounded(q, r) if soft else q, w, fill)


def frame(m, x0, y0, x1, y1, w, r=0.0, fill=255):
    a, b, c, d = x0 + w, y0 + w / 2, x1 - w, y1 - w / 2
    q = [((a + c) / 2, b), (c, b), (c, d), (a, d), (a, b), ((a + c) / 2, b)]
    m.path(rounded(q, r) if r else q, w, fill)


letters = np.zeros((H * SY, W * SX, 4), np.uint8)
signs = np.zeros_like(letters)
index = []


def put(sheet, m, rgb, opaque=False):
    """opaque: the cockpit screen draws the area without transparency, so its holes are black."""
    a = m.result()
    s = letters if sheet == 'hud_letters.png' else signs
    y, x = m.y * SY, m.x * SX
    k = a if opaque else a > 0
    s[y:y + m.h * SY, x:x + m.w * SX, :3] = np.array(rgb) * k[..., None]
    s[y:y + m.h * SY, x:x + m.w * SX, 3] = np.clip(a * 255 + .5, 0, 255)
    index.append((sheet, m.x, m.y, m.w, m.h))


def word(sheet, cell, text, y0, y1, xs, w, rgb=(255, 255, 255), border=None, extra=None):
    m = Mask(*cell)
    if border:
        frame(m, *border)
    for ch, (a, b) in zip(text, xs):
        glyph(m, ch, a, y0, b, y1, w)
    if extra:
        extra(m)
    put(sheet, m, rgb)


L, S = 'hud_letters.png', 'hud_signs.png'
STROKE = .86
for row, text in ((208, 'ABCDEFGHIJKLMNOPQRSTU'), (216, 'VWXYZ0123456789:.-')):
    for i, ch in enumerate(text):
        # I, 1 and : sit right of the middle in the game's letters
        x = i * 10
        word(L, (x, row, 10, 8), ch, row + 1, row + 6, [(x + 1, x + 9)], STROKE)

word(L, (0, 192, 64, 11), 'SHOOT', 194, 201, [(5, 14), (16, 25), (27, 37), (39, 49), (49.5, 59.5)], .95, border=(0, 192, 64, 203, .8))


def flight_mark(m):
    c = (80, 195.5)
    m.path([(65, 195.5), (75.4, 195.5)], .7)
    m.path([(84.6, 195.5), (95, 195.5)], .7)
    ring = [(c[0] + 4.7 * math.cos(t * math.pi / 32), c[1] + 2.35 * math.sin(t * math.pi / 32)) for t in range(65)]
    m.path(ring, .7)


word(L, (64, 192, 32, 8), '', 0, 0, [], 1, extra=flight_mark)
word(L, (104, 192, 12, 7), '', 0, 0, [], 1, extra=lambda m: m.poly([(110, 192.4), (115.2, 197.8), (104.8, 197.8)]))
word(L, (0, 224, 64, 8), 'SLOW', 225, 231, [(11, 20), (22, 31), (32, 41), (42, 53)], .95)
word(L, (64, 224, 64, 8), 'FAST', 225, 231, [(75, 84), (85, 95), (96, 104), (104, 115)], .95, extra=lambda m: m.path([(121, 224), (121, 232)], .8))
word(L, (128, 224, 56, 8), 'LOW', 225, 231, [(141, 150), (151, 160), (161, 172)], .95)
word(L, (184, 224, 56, 8), 'HIGH', 225, 231, [(196, 204), (205, 209), (210, 219), (220, 229)], .95)

T = .95
word(S, (0, 176, 68, 9), 'REFUEL', 177, 183, [(2, 13), (14, 23), (24, 33), (34, 45), (46, 55), (56, 66)], T, border=(0, 176, 68, 185, .75))
word(S, (72, 176, 78, 9), 'LANDING', 177, 183, [(74, 84), (85, 96), (97, 108), (109, 120), (120, 124), (124, 136), (137, 148)], T, border=(72, 176, 150, 185, .75))
BLUE = (2, 82, 249)
word(S, (14, 195, 160, 10), 'ENEMYDAMAGED', 197, 203,
     [(17, 27), (28, 39), (40, 49), (50, 62), (62, 74), (85, 97), (98, 109), (110, 122), (123, 134), (135, 147), (148, 158), (159, 170)], T, BLUE, (15, 195, 173, 205, .75))
word(S, (14, 211, 182, 10), 'ENEMYDESTROYED', 213, 219,
     [(18, 28), (29, 40), (41, 50), (51, 63), (63, 75), (86, 98), (99, 108), (109, 119), (119, 131), (131, 142), (143, 155), (155, 167), (168, 178), (179, 191)],
     T, BLUE, (16, 211, 194, 221, .75))
for i, name in enumerate(('WG', 'FL', 'EJ', 'FC', 'GR', 'E1', 'E2')):
    x = i * 30
    boxes = [(x + 4, x + 14), (x + 15, x + 25)] if name != 'E1' else [(x + 4, x + 14), (x + 14, x + 24)]
    word(S, (x, 224, 30, 9), name, 225.2, 231.2, boxes, .85, (234, 234, 234), (x, 224, x + 29, 233, .62, 1.2))
    m = Mask(x, 234, 30, 9)
    m.poly(rounded([(x + 14.5, 234), (x + 29, 234), (x + 29, 243), (x, 243), (x, 234), (x + 14.5, 234)], 1.4))
    for ch, (a, b) in zip(name, boxes):
        glyph(m, ch, a, 235.5, b, 241.5, .9, 25)
    put(S, m, (240, 240, 240))
for i, name in enumerate(('WG', 'FL', 'FC', 'E1', 'E2')):
    y = 128 + 8 * i
    m = Mask(0, y, 14, 7)
    m.poly(rounded([(7.2, y), (14, y), (14, y + 7), (.6, y + 7), (.6, y), (7.2, y)], .9))
    for ch, (a, b) in zip(name, ((2, 7), (7.8, 12.8))):
        glyph(m, ch, a, y + 1.2, b, y + 5.8, .62, 0)
    put(S, m, (150, 150, 150), True)


def fingerprint(a):  # the same sum as gs_texture_pack.cpp
    h = 0xCBF29CE484222325
    for v in a.reshape(-1).tolist():
        h = ((h ^ v) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


src = {L: np.array(Image.open(sys.argv[1]).convert('RGBA')), S: np.array(Image.open(sys.argv[2]).convert('RGBA'))}
Image.fromarray(letters).save('textures/remaster/' + L)
Image.fromarray(signs).save('textures/remaster/' + S)
with open('textures/remaster/hud.txt', 'w', newline='\n') as f:
    f.write('# Made by textures/make_hud.py. picture, scale x y, place in the picture (x y), place in the game\'s texture (x y), size (w h), fingerprints of the original area and of its middle row\n')
    for sheet, x, y, w, h in index:
        # The game also uses parts of a sheet as textures of their own, starting at any video memory page (32 rows).
        for top in range(0, y + 1, 32):
            f.write(f'{sheet} {SX} {SY} {x} {y} {x} {y - top} {w} {h} {fingerprint(src[sheet][y:y + h, x:x + w]):016x} {fingerprint(src[sheet][y + h // 2, x:x + w]):016x}\n')
print(len(index), 'areas')

if len(sys.argv) > 3:
    rows = []
    for sheet, new, boxes in ((L, letters, [(0, 192, 128, 11), (0, 208, 128, 16), (84, 208, 128, 16), (0, 224, 128, 8), (124, 224, 128, 8)]),
                              (S, signs, [(0, 128, 128, 38), (0, 176, 150, 9), (14, 195, 184, 10), (14, 211, 184, 10), (0, 224, 120, 19), (90, 224, 120, 19)])):
        for x, y, w, h in boxes:
            o = Image.fromarray(src[sheet][y:y + h, x:x + w]).resize((w * SX, h * SY), 0)
            n = Image.fromarray(new[y * SY:(y + h) * SY, x * SX:(x + w) * SX])
            for im in (o, n):
                b = Image.new('RGBA', im.size, (40, 70, 110, 255))
                b.alpha_composite(im)
                rows.append(b)
    out = Image.new('RGB', (max(r.width for r in rows) + 8, sum(r.height + 6 for r in rows)), (90, 0, 90))
    y = 0
    for r in rows:
        out.paste(r.convert('RGB'), (4, y))
        y += r.height + 6
    out.save(sys.argv[3])
