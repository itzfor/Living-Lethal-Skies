# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Draws the signs of the buttons for three kinds of controls: x = Xbox, p = PlayStation, k = keyboard. textures/remaster/signs/*.png, listed in signs.txt.

Usage: python textures/make_signs.py          (after make_menu.py: it takes the letters and the bar from its sheets)
bar, bar_j: "press . to select, . to cancel". l1, r1: beside "zoom" on the map. cross, circle: badges. All stand in place of a picture of the
game; which one is known by its fingerprints (columns of signs.txt: name, size in the game's texels, whole, middle row).
quit.png: "QUIT GAME" for the title's list. letters.png: the same three for the cross in a line of text. faces.png: A B X Y cross circle square triangle, for our own pages.
"""
import os
import numpy as np
import game_pictures
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'remaster')
OUT = os.path.join(ROOT, 'signs')
BIG = 512
BOLD = next(f for f in ('C:/Windows/Fonts/GOTHICB.TTF', 'C:/Windows/Fonts/segoeuib.ttf', 'C:/Windows/Fonts/arialbd.ttf') if os.path.exists(f))
FACES = {'A': (126, 222, 84), 'B': (255, 98, 88), 'X': (84, 170, 255), 'Y': (255, 208, 58),
         'cross': (140, 186, 255), 'circle': (255, 116, 116), 'square': (244, 152, 214), 'triangle': (92, 226, 180)}


def shape(d, what, at, r, w, fill):
    """The four signs of the PlayStation round the point at."""
    x, y = at
    if what == 'cross':
        r *= 0.86
        for s in (1, -1):
            d.line([(x - r, y - s * r), (x + r, y + s * r)], fill=fill, width=w)
            for t in (1, -1):
                d.ellipse([x + t * r - w / 2, y + t * s * r - w / 2, x + t * r + w / 2, y + t * s * r + w / 2], fill=fill)
    elif what == 'circle':
        d.ellipse([x - r - w / 2, y - r - w / 2, x + r + w / 2, y + r + w / 2], outline=fill, width=w)
    else:
        k = 0.88 * r
        p = [(x - k, y - k), (x + k, y - k), (x + k, y + k), (x - k, y + k)] if what == 'square' else \
            [(x + 1.12 * r * np.sin(a), y + 0.14 * r - 1.12 * r * np.cos(a)) for a in (0, 2 * np.pi / 3, 4 * np.pi / 3)]
        d.line(p + p[:2], fill=fill, width=w, joint='curve')


def shade(mask, top, bottom):
    """A colour from top to bottom in the shape of the mask."""
    h, w = mask.size[1], mask.size[0]
    t = np.linspace(0, 1, h)[:, None, None]
    c = np.broadcast_to(np.array(top) * (1 - t) + np.array(bottom) * t, (h, w, 3))
    return Image.fromarray(np.dstack([c, np.asarray(mask)]).astype(np.uint8), 'RGBA')


def face(what):
    im = Image.new('RGBA', (BIG, BIG))
    for inset, top, bottom in ((6, (214, 226, 240), (110, 124, 146)), (28, (50, 58, 74), (16, 20, 30))):
        m = Image.new('L', (BIG, BIG))
        ImageDraw.Draw(m).ellipse([inset, inset, BIG - inset, BIG - inset], fill=255)
        im.alpha_composite(shade(m, top, bottom))
    d = ImageDraw.Draw(im)
    if len(what) == 1:
        box = Image.new('L', (BIG, BIG))  # in the middle by its ink, not by the font's box
        ImageDraw.Draw(box).text((BIG / 2, BIG / 2), what, font=ImageFont.truetype(BOLD, 350), fill=255, anchor='mm')
        x0, y0, x1, y1 = box.getbbox()
        clean = face_plain()
        ImageDraw.Draw(clean).text((BIG - (x0 + x1) / 2, BIG - (y0 + y1) / 2), what, font=ImageFont.truetype(BOLD, 350), fill=FACES[what], anchor='mm')
        return clean
    shape(d, what, (BIG / 2, BIG / 2), 122, 46, FACES[what])
    return im


def face_plain():
    im = Image.new('RGBA', (BIG, BIG))
    for inset, top, bottom in ((6, (214, 226, 240), (110, 124, 146)), (28, (50, 58, 74), (16, 20, 30))):
        m = Image.new('L', (BIG, BIG))
        ImageDraw.Draw(m).ellipse([inset, inset, BIG - inset, BIG - inset], fill=255)
        im.alpha_composite(shade(m, top, bottom))
    return im


def key(text, height):
    """A key with its name, `height` high."""
    s = 4
    h = height * s
    f = ImageFont.truetype(BOLD, int(h * 0.5))
    w = max(h, int(f.getlength(text) + h * 0.62))
    im = Image.new('RGBA', (w, h))
    for box, top, bottom, r in (((0, 0, w - 1, h - 1), (92, 106, 130), (52, 62, 82), 0.24), ((s * 2, s, w - 1 - s * 2, h * 0.86), (250, 252, 255), (206, 216, 230), 0.2)):
        m = Image.new('L', (w, h))
        ImageDraw.Draw(m).rounded_rectangle(box, r * h, fill=255)
        im.alpha_composite(shade(m, top, bottom))
    ImageDraw.Draw(im).text((w / 2, h * 0.45), text, font=f, fill=(24, 32, 48), anchor='mm')
    return im.resize((w // s, height), Image.LANCZOS)


def small(what, size):
    return face(what).resize((size, size), Image.LANCZOS)


def entry(sheet, x, y, w, h):
    """(picture of the sheet, its line in menu.txt)"""
    for l in open(os.path.join(ROOT, 'menu.txt')):
        p = l.split()
        if p[0] == f'menu/{sheet}.png' and [int(v) for v in p[2:6]] == [x, y, w, h]:
            a = np.asarray(Image.open(os.path.join(ROOT, p[0])).convert('RGBA'))
            return a[y * 4:(y + h) * 4, x * 4:(x + w) * 4].copy(), f'{w} {h} {p[6]} {p[7]}'
    raise SystemExit(f'{sheet} {x},{y}: not in menu.txt (were the sheets made anew?)')


def put(a, sign, x, y):
    """Lays a sign (alpha 0..255) on a picture of the game (alpha 0..128)."""
    x, y = int(round(x)), int(round(y))
    s = np.asarray(sign).astype(np.float32)
    h, w = s.shape[:2]
    to = a[y:y + h, x:x + w].astype(np.float32)
    k, under = s[..., 3:] / 255, to[..., 3:] / 128
    whole = k + under * (1 - k)
    to[..., :3] = (s[..., :3] * k + to[..., :3] * under * (1 - k)) / np.maximum(whole, 1e-4)
    to[..., 3:] = whole * 128
    a[y:y + h, x:x + w] = np.clip(to + 0.5, 0, 255).astype(np.uint8)


def bar(a, words, signs):
    """words: the places (x0, x1) of "press", "to select," and "to cancel"; signs: what comes between them."""
    top, end = 16, 102
    ground = a.copy().astype(np.float32)
    x0, x1 = words[0][0] - 14, words[2][1] + 14
    row = a[8:14, :].astype(np.float32).mean(0)
    ground[top:end, x0:x1] = row[x0:x1]
    away = np.abs(a.astype(np.float32) - ground)
    ink = np.clip((away[..., :3].max(-1) * a[..., 3] / 128 + away[..., 3]) / 40 - 0.15, 0, 1)[..., None]
    out = ground.copy()

    def word(at, x):  # the word whose place was `at`, now from x on
        w = at[1] - at[0] + 12
        s, k = a[top:end, at[0] - 6:at[0] - 6 + w].astype(np.float32), ink[top:end, at[0] - 6:at[0] - 6 + w]
        to = out[top:end, x - 6:x - 6 + w]
        to[:] = to * (1 - k) + s * k

    places, x = [], words[2][0]
    word(words[2], x)
    for at, sign, near in ((words[1], signs[1], 14), (words[0], signs[0], 24)):
        x -= near + sign.width
        places.append((sign, x))
        x -= 24 + at[1] - at[0]
        word(at, x)
    out = np.clip(out + 0.5, 0, 255).astype(np.uint8)
    for sign, x in places:
        put(out, sign, x, 58 - sign.height / 2)
    return out


def letters(a):
    """The letters of a word: pieces between empty columns, cut to their rows."""
    solid = a[..., 3] > 40
    on = np.concatenate([[False], solid.any(0), [False]])
    edge = np.nonzero(np.diff(on.astype(int)))[0]
    return [a[:, i:j] for i, j in zip(edge[::2], edge[1::2])]


def quit_game():
    """quit.png: "QUIT GAME" for the title's list, from the letters of CONTINUE and GAME LEVEL (sheet2). The Q is the O with a tail."""
    c, _ = entry('sheet2', 226, 86, 128, 17)
    g, _ = entry('sheet2', 374, 86, 160, 17)
    o, t, i, u = (c[:, a:b + 1] for a, b in ((61, 129), (203, 264), (267, 285), (367, 428)))
    q = Image.fromarray(np.minimum(o.astype(int) * (1, 1, 1, 2), 255).astype(np.uint8), 'RGBA')
    big = Image.new('L', (q.width * 4, q.height * 4))
    ImageDraw.Draw(big).polygon([(150, 150), (196, 150), (268, 262), (222, 262)], fill=255)
    tail = np.asarray(big.resize(q.size, Image.LANCZOS))
    q = np.asarray(q).copy()
    q[..., 3] = np.maximum(q[..., 3], tail)
    q[..., :3] = 240
    full = lambda a: np.minimum(a.astype(int) * (1, 1, 1, 2), 255).astype(np.uint8)
    parts, gaps = [q, full(u), full(i), full(t), full(g[:, :283])], [7, 8, 5, 44, 0]
    out = np.zeros((q.shape[0], sum(p.shape[1] for p in parts) + sum(gaps), 4), np.uint8)
    out[..., :3] = 240
    x = 0
    for p, gap in zip(parts, gaps):
        out[:, x:x + p.shape[1]] = p
        x += p.shape[1] + gap
    Image.fromarray(out).save(os.path.join(OUT, 'quit.png'))


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def save(name, line, three):
        for kind, a in zip('xpk', three):
            Image.fromarray(np.asarray(a)).save(os.path.join(OUT, f'{name}_{kind}.png'))
        lines.append(f'{name} {line}')

    size = 88
    a, line = entry('sheet1', 614, 417, 368, 29)
    words = ((370, 536), (663, 950), (1077, 1362))
    save('bar', line, [bar(a, words, s) for s in ((small('A', size), small('Y', size)), (small('cross', size), small('triangle', size)), (key('Enter', 74), key('Backspace', 74)))])
    # The Japanese bar (circle selects, cross cancels) is in the files too, but this version of the game never shows it.

    quit_game()

    l1, line_l = entry('sheet3', 810, 987, 24, 10)
    r1, line_r = entry('sheet3', 854, 987, 24, 10)
    best, _ = entry('sheet3', 450, 956, 96, 11)
    best = best[:40]
    ink = letters(best)
    for name, a, line, first, other in (('l1', l1, line_l, None, 'Q'), ('r1', r1, line_r, None, 'E')):
        own = letters(a)
        middle = (np.nonzero((a[..., 3] > 40).any(0))[0][[0, -1]].sum() + 1) / 2

        def word(parts, gap=5):
            out = np.zeros_like(a)
            out[..., :3] = 255
            x = max(3, int(middle - (sum(p.shape[1] for p in parts) + gap * (len(parts) - 1)) / 2))
            for p in parts:
                out[:, x:x + p.shape[1]] = p
                x += p.shape[1] + gap
            return out

        letter = Image.new('RGBA', (96, 40), (255, 255, 255, 0))
        ImageDraw.Draw(letter).text((middle, 20), other, font=ImageFont.truetype(BOLD, 40), fill=(255, 255, 255, 255), anchor='mm')
        letter = np.asarray(letter).copy()
        letter[..., 3] = letter[..., 3] // 2 + (letter[..., 3] > 254)
        save(name, line, [word([own[0], ink[0]]), a, letter])

    for name, x, x_sign, p_sign, k_sign in (('circle', 254, 'B', 'circle', 'C'), ('cross', 298, 'A', 'cross', 'X')):
        a, line = entry('sheet1', x, 560, 24, 22)
        three = []
        for sign in (small(x_sign, 80), small(p_sign, 80), key(k_sign, 74)):
            b = np.zeros_like(a)
            put(b, sign, 44 - sign.width / 2, 44 - sign.height / 2)
            three.append(b)
        save(name, line, three)

    # The headlines of the pages for saving and loading: no memory card (PS2), put together from letters of the same headlines.
    found, check, plain, loading, over, form, saved = (entry('sheet1', *at) for at in (
        (458, 602, 304, 22), (166, 602, 272, 22), (738, 560, 200, 22), (874, 602, 80, 22), (10, 766, 104, 20), (918, 726, 80, 20), (390, 766, 160, 20)))
    piece = lambda e, x0, x1: e[0][:, x0:x1 + 1]
    folder = [piece(found, 969, 1003), piece(found, 1004, 1056), piece(loading, 7, 21), piece(loading, 126, 173), piece(over, 355, 397), piece(form, 107, 134)]
    save_folder = [piece(saved, 0, 185), 34] + folder
    for name, to, parts in (('folder_check', check, save_folder + [34, piece(check, 832, 1060)]), ('folder', plain, save_folder),
                            ('no_folder', found, [piece(found, 6, 107), 34] + save_folder + [34, piece(found, 969, 1199)])):
        out = np.zeros_like(to[0])
        out[..., :3] = 240
        x = 4
        for p in parts:
            if isinstance(p, int):
                x += p - 3
                continue
            foot = np.nonzero((p[..., 3] > 90).sum(1) > 3)[0][-1]
            up = max(0, 67 - foot)  # all stand on the same row
            h = min(p.shape[0], 88 - up)
            out[up:up + h, x:x + p.shape[1], 3] = np.where(p[:h, :, 3] > 24, p[:h, :, 3], 0)
            x += p.shape[1] + 3
        save(name, to[1], [out] * 3)

    # In a line of text: one colour, the sign cut out of a filled button. Cells of 24 x 22 texels, four times as large.
    s, cw, ch = 8, 24 * 4, 22 * 4
    m = Image.new('L', (3 * cw * s, ch * s))
    d = ImageDraw.Draw(m)
    cy, r = 13.6 * 4 * s, 7.6 * 4 * s
    for i in range(3):
        cx = (i + 0.5) * cw * s
        if i < 2:
            d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=255)
        else:
            d.rounded_rectangle([cx - 1.25 * r, cy - 0.95 * r, cx + 1.25 * r, cy + 0.95 * r], 0.35 * r, fill=255)
        if i == 0:
            d.text((cx, cy), 'A', font=ImageFont.truetype(BOLD, int(1.5 * r)), fill=0, anchor='mm')
        elif i == 1:
            shape(d, 'cross', (cx, cy), 0.5 * r, int(0.24 * r), 0)
        else:  # the arrow of the Enter key
            w = int(0.2 * r)
            d.line([(cx + 0.7 * r, cy - 0.5 * r), (cx + 0.7 * r, cy + 0.2 * r), (cx - 0.4 * r, cy + 0.2 * r)], fill=0, width=w, joint='curve')
            d.polygon([(cx - 0.8 * r, cy + 0.2 * r), (cx - 0.25 * r, cy - 0.2 * r), (cx - 0.25 * r, cy + 0.6 * r)], fill=0)
    alpha = np.asarray(m.resize((3 * cw, ch), Image.LANCZOS))
    # The messages write the cross with the wide (Japanese) font: its shape, for gs_texture_pack.cpp to find it.
    wide = np.fromfile(os.path.join(game_pictures.DATA, 'COMMON', 'SJIS00.DAT'), np.uint8).reshape(-1, 22, 11)[3580]
    np.stack([wide & 15, wide >> 4], 2).reshape(22, 22)[:, 3:19].astype(np.uint8).tofile(os.path.join(OUT, 'cross.bin'))
    Image.fromarray(np.dstack([np.full(alpha.shape + (3,), 255, np.uint8), alpha])).save(os.path.join(OUT, 'letters.png'))

    row = Image.new('RGBA', (8 * 160, 160))
    for i, what in enumerate(FACES):
        row.alpha_composite(face(what).resize((152, 152), Image.LANCZOS), (i * 160 + 4, 4))
    row.save(os.path.join(OUT, 'faces.png'))
    with open(os.path.join(ROOT, 'signs.txt'), 'w', newline='\n') as f:
        f.write('# Made by textures/make_signs.py\n' + '\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
