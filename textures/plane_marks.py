# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The writing on the plane skins, drawn again with real letters.

Real-ESRGAN invents wrong letters for writing that is only a few texels high. So each text in TEXTS is taken off the skin before
it is enlarged, and is then drawn 4 times as large at the same place, in the same colour (fonts: the ones in Windows).
Where exactly it sits, and which font is nearest, was measured from the game's own texels:

  python textures/plane_marks.py --fit   measures again and writes plane_marks.json (needs scipy; about a minute)
"""
import json, os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage

HERE = os.path.dirname(os.path.abspath(__file__))
FITTED = os.path.join(HERE, 'plane_marks.json')
FONTS = ['ariblk.ttf', 'arialbd.ttf', 'arialbi.ttf', 'framd.ttf', 'framdit.ttf', 'impact.ttf', 'seguibl.ttf', 'seguibli.ttf',
         'tahomabd.ttf', 'verdanaz.ttf', 'GILLUBCD.TTF']

B = ['ariblk.ttf']  # Arial Black
I = ['impact.ttf']
# skin, text, middle x and y, length, height, angle (all in texels / degrees clockwise), mirrored, and if needed the fonts to try and
# the rectangle to look at (where other things are close to the text)
TEXTS = [
    *[(p, *t) for p in ('F16C_H', 'F16S_H') for t in (
        ('SIDEWINDER', 33, 11.2, 46, 3.2, 0, 1, B, (5, 9, 70, 14)), ('FRONTIER', 91.5, 69.5, 35, 5, 0, 1, B, (60, 60, 130, 73)),
        ('NATIONS', 103, 75.5, 30, 5, 0, 1, B, (70, 73, 130, 85)),
        ('SIDEWINDER', 838, 11.2, 46, 3.2, 0, 0, B, (808, 9, 875, 14)), ('FRONTIER', 897.5, 69.5, 35, 5, 0, 0, B, (870, 60, 930, 73)),
        ('NATIONS', 910, 75.5, 30, 5, 0, 0, B, (870, 73, 930, 85)))],
    ('EF2000_H', 'Frontier Nations', 580, 38.6, 61, 6, 0, 0),
    ('EF2000_H', 'Frontier', 269.5, 257.5, 15, 3.5, 90, 0, B), ('EF2000_H', 'Nations', 269.5, 302.5, 15, 3.5, 90, 0, B),
    ('EF2000_H', 'Frontier', 243.5, 257.5, 15, 3.5, 90, 1, B), ('EF2000_H', 'Nations', 243.5, 302.5, 15, 3.5, 90, 1, B),
    ('F25_H', 'FRONTIER NATIONS', 430, 385.5, 89, 6, 14, 0),
    ('F25_H', 'CAUTION', 1001.5, 16.5, 15, 3, 0, 0), ('F25_H', 'CAUTION', 960.4, 59.5, 17.5, 3, 90, 1, I, (955, 50, 967, 70)),
    ('F25_H', 'CAUTION', 984, 130, 17.5, 3, -90, 0, I, (978, 120, 990, 140)),
    ('F22_H', 'Frontier Nations', 209.3, 359.5, 69, 6, 90, 0), ('F22_H', 'SIDEWINDER', 461, 360, 68, 7, -12, 0),
    ('FA18E_H', 'MCDONNELL', 114.5, 134, 52, 6, 0, 1, B, (92, 129, 146, 139)),
    ('FA18E_H', 'DOUGLAS', 114.7, 142.3, 40, 6, 0, 1, B, (92, 139, 146, 148)),
    ('FA18E_H', 'UNITED NATIONS', 436.5, 32.3, 49, 4, 0, 1), ('FA18E_H', 'UN', 455, 23.5, 13, 6, 0, 1),
    ('S37_H', 'Frontier Nations', 210.2, 199, 54, 5, 90, 0, B),
    ('YF23_H', 'SIDEWINDER', 450.6, 315.5, 71, 8, -27, 0), ('YF23_H', 'FRONTIER NATIONS', 186.2, 364.5, 71, 5, 96, 0),
    ('JAS39_H', 'PARA', 502.5, 73, 17, 14, 0, 0, ['arialbd.ttf', 'framd.ttf', 'FRAMDCN.TTF', 'arial.ttf'], (494, 63, 514, 83)),
    ('ENEMY/F16C_W', 'GR', 45.5, 34, 13.5, 11, 0, 1), ('ENEMY/F16C_W', 'GR', 449.5, 34, 13.5, 11, 0, 0),
    ('ENEMY/F22_W', 'WORF', 21, 42, 26, 9, 0, 0, I),
    ('ENEMY/F25_W', 'WORLD ORDER REORGANIZATION FRONT', 211.5, 191.5, 52, 2.5, 14, 0),
    ('ENEMY/FA18E_W', 'MCDONNELL', 58, 66.5, 24, 3, 0, 1, B), ('ENEMY/FA18E_W', 'DOUGLAS', 57, 71, 20, 3, 0, 1, B),
    ('ENEMY/FA18E_W', 'The Gulf Republic', 281, 29, 30, 4, 0, 0), ('ENEMY/FA18E_W', 'The Gulf Republic', 281.7, 54, 30, 4, 0, 1),
    ('ENEMY/JAS39_W', 'GR', 225.5, 26, 11, 25, 0, 0), ('ENEMY/JAS39_W', 'GR', 289, 28, 11, 25, 0, 1),
    ('ENEMY/JAS39_W', 'WORF', 247.5, 89, 31, 9, 0, 0), ('ENEMY/JAS39_W', 'WORF', 247.5, 124, 31, 9, 0, 1),
    ('ENEMY/YF23_W', 'The Gulf Republic', 93.5, 183, 30, 4, 95, 0),
    ('ENEMY/YF23_W', 'WORF', 68, 223, 13, 6, -90, 0, I), ('ENEMY/YF23_W', 'WORF', 189.5, 223, 13, 6, 90, 1, I),
    ('ENEMY/YF23_W', 'GR', 325, 221.5, 9, 10, -90, 1, I), ('ENEMY/YF23_W', 'GR', 443, 221.5, 9, 10, 90, 1, I),
    ('ENEMY/YF23_W', 'WORF', 112, 51, 12, 3, 97, 0),
    ('ENEMY/EF2000_W', 'WORF', 35.5, 48.5, 19, 7, 0, 1, I), ('ENEMY/EF2000_W', 'WORF', 483.5, 111, 19, 7, 0, 0, I),
    ('ENEMY/TIGER_W', 'WORF', 115.5, 91, 15, 12, 0, 1), ('ENEMY/TIGER_W', 'WORF', 124, 219, 15, 12, 0, 0),
    ('ENEMY/S37_W', 'GR', 243, 17, 24, 17, 0, 1), ('ENEMY/S37_W', 'GR', 246, 50, 24, 17, 0, 0),
]

# The snake with SW: the S-37 has it large and clean, so its enlarged picture is the pattern for the planes where it is small, pale or
# damaged. skin, then where the pattern's fang tip, lowest point of the S and left end of the head are (texels)
PATTERN = 'S37_H', (8, 40, 94, 112), ((48.8, 70.8), (86.8, 106.4), (13.3, 82.8))
SNAKES = [
    *[(p, (57.5 + dx, 33.6), (87.7 + dx, 61.4), (27.1 + dx, 40.7)) for p in ('F16C_H', 'F16S_H') for dx in (0, 805.8)],
    *[('MIG29_H', (43.2 + dx, 38.4), (76.2 + dx, 67.7), (12.3 + dx, 47.5)) for dx in (0, 850)],
    *[('SU27_H', (76.2 + dx, 85.3), (124.5 + dx, 130), (30.4 + dx, 102)) for dx in (0, 846)],
]
# The enemy's four diamonds where they are too small for Real-ESRGAN: tip opposite the red one, tip of the red one, top
DIAMONDS = [(p, (x - w * d, y), (x + w * d, y), (x, y - h)) for p, x, y, w, h, d in (
    ('ENEMY/F16C_W', 35.7, 171.5, 6, 3.3, 1), ('ENEMY/F16C_W', 221.2, 171.5, 6, 3.3, 1), ('ENEMY/F22_W', 42.4, 41.6, 6.6, 4.6, 1),
    ('ENEMY/JAS39_W', 33.5, 190.7, 9.7, 5, 1), ('ENEMY/JAS39_W', 222.7, 190.7, 9.7, 5, 1), ('ENEMY/JAS39_W', 285.3, 193.5, 9.7, 5, 1),
    ('ENEMY/JAS39_W', 480.7, 193.5, 9.7, 5, 1), ('ENEMY/JAS39_W', 241.8, 79.6, 9.8, 4.4, 1), ('ENEMY/JAS39_W', 243.5, 115.6, 9.8, 4.4, -1))]
# Marks nobody can read, only 2 or 3 texels high: Real-ESRGAN makes scribbles of them, so these stay as soft as the game has them
SOFT = {'EF2000_H': [(238, 270, 249, 291), (168, 60, 190, 71), (323, 60, 345, 71)],
        'ENEMY/F16C_W': [(6, 4, 29, 7), (406, 4, 432, 7)],
        'ENEMY/JAS39_W': [(85, 130, 90, 150), (85, 180, 90, 202), (168, 130, 173, 150), (168, 180, 173, 202), (145, 180, 151, 202)],
        **{p: [(485, 37, 504, 56), (595, 46, 610, 56)] for p in ('F16C_H', 'F16S_H')}}


def letters(text, font, cache={}):
    """The text in white on black, cut to its ink."""
    if (text, font) not in cache:
        f = ImageFont.truetype(font, 128)
        im = Image.new('L', (int(f.getlength(text)) + 200, 300))
        ImageDraw.Draw(im).text((100, 60), text, 255, f)
        cache[text, font] = np.array(im.crop(im.getbbox())).astype(np.float32) / 255
    return cache[text, font]


def mask(m, box, scale):
    """How much of each pixel the text covers; box in texels, 'scale' pixels to a texel."""
    x0, y0, x1, y1 = box
    ink = letters(m['text'], m['font'])
    n = 4 if scale == 1 else 3  # points per pixel, each way
    s = scale * n
    small = ink.shape[0] / abs(m['h']) / s  # font points per sample
    ink = np.pad(ndimage.gaussian_filter(ink, (max(0, small - 1) * .5, max(0, ink.shape[1] / m['w'] / s - 1) * .5)), 2)
    y, x = np.mgrid[y0 * s:y1 * s, x0 * s:x1 * s]
    x, y = (x + .5) / s - m['x'], (y + .5) / s - m['y']
    a = np.radians(m['angle'])
    u, v = x * np.cos(a) + y * np.sin(a), -x * np.sin(a) + y * np.cos(a)
    u = (u + m['slant'] * v) / m['w'] * (-1 if m['mirror'] else 1) + .5
    v = v / m['h'] + .5
    c = ndimage.map_coordinates(ink, [v * (ink.shape[0] - 4) + 1.5, u * (ink.shape[1] - 4) + 1.5], order=1)
    return c.reshape((y1 - y0) * scale, n, (x1 - x0) * scale, n).mean((1, 3))


def box_of(m, shape, more=4):
    a = np.radians(m['angle'])
    w = (m['w'] + abs(m['slant'] * m['h'])) / 2
    dx = abs(np.cos(a)) * w + abs(np.sin(a)) * m['h'] / 2 + more
    dy = abs(np.sin(a)) * w + abs(np.cos(a)) * m['h'] / 2 + more
    return (max(0, int(m['x'] - dx)), max(0, int(m['y'] - dy)),
            min(shape[1], int(np.ceil(m['x'] + dx))), min(shape[0], int(np.ceil(m['y'] + dy))))


def explain(m, a, box, near):
    """Best 'plain ground + colour * text' for the texels. Returns the error and the colour step the text makes."""
    c = a[box[1]:box[3], box[0]:box[2], :3].astype(np.float64)
    t = ndimage.gaussian_filter(mask(m, box, 1), m['blur'])
    y, x = np.nonzero(near)
    A = np.c_[t[near], np.ones(len(x)), x, y]
    k, *_ = np.linalg.lstsq(A, c[near], rcond=None)
    e = c[near] - A @ k
    return float(np.sqrt((e ** 2).mean())), k[0], float(np.sqrt(((c[near] - c[near].mean(0)) ** 2).mean()))


def fit(job):
    from scipy.optimize import minimize
    import plane_skins
    skin, text, x, y, w, h, angle, mirror = job[:8]
    fonts = job[8] if len(job) > 8 else FONTS
    look = job[9] if len(job) > 9 else (0, 0, 9999, 9999)
    a = plane_skins.skin(skin + '.DAT')
    best = None
    for font in fonts:
        def mark(p):
            return dict(text=text, font=font, x=x + p[0], y=y + p[1], w=max(4, w + p[2]), h=max(1.5, h + p[3]), angle=angle + p[4] * 3,
                        slant=p[5] * .2, blur=abs(p[6]) * .3, mirror=mirror)
        box = box_of(mark([0] * 7), a.shape, 6)
        yy, xx = np.mgrid[box[1]:box[3], box[0]:box[2]] + .5
        c, s = np.cos(np.radians(angle)), np.sin(np.radians(angle))
        near = ((abs((xx - x) * c + (yy - y) * s) < w / 2 + 3) & (abs((yy - y) * c - (xx - x) * s) < h / 2 + 2.5)
                & (xx > look[0]) & (yy > look[1]) & (xx < look[2]) & (yy < look[3]))
        most = (3, 2.5, 4, h * .3, 2, 2, 3)  # how far each number may go from the start
        cost = lambda p: explain(mark(p), a, box, near)[0] + 20 * sum(max(0, abs(q) - m) for q, m in zip(p, most))
        starts = sorted(([dx, dy, 0, 0, 0, 0, 1] for dx in (-2, -1, 0, 1, 2) for dy in (-1.5, -.75, 0, .75, 1.5)), key=cost)[:2]
        for p in starts:
            r = minimize(cost, p, method='Nelder-Mead', options=dict(maxiter=350, xatol=.02, fatol=.01,
                         initial_simplex=np.array([p] + [np.add(p, np.eye(7)[i] * .8) for i in range(7)])))
            if best is None or r.fun < best[0]:
                best = r.fun, mark(r.x), explain(mark(r.x), a, box, near)
    if look[2] < 9999:
        best[1]['look'] = look
    m = {k: round(float(v), 3) if isinstance(v, (float, np.floating)) else v for k, v in best[1].items()}
    return skin, dict(m, colour=[round(float(v), 1) for v in best[2][1]], left=round(best[2][0] / best[2][2], 3))


def diamonds():
    """The enemy's four diamonds; the right one is the red one. 32 pixels to a texel of the 4 x 4 pattern."""
    y, x = np.mgrid[0:160, 0:160] / 32 - 2.5
    one = lambda cx, cy, size=.85: np.abs(x - cx) + np.abs(y - cy) < size
    red = one(1.1, 0)
    c = np.zeros((160, 160, 4), np.float32)
    c[..., 3] = one(1.1, 0, .6) * 255  # it has a border
    return c, (red | one(-1.1, 0) | one(0, 1.1) | one(0, -1.1)).astype(np.float32), 32, (-2.5, -2.5, 2.5, 2.5), ((-2, 0), (2, 0), (0, -2))


def pattern(kind='snake', cache={}):
    """A picture to draw: colours (red, green, blue, how much it is the red part), cover, pixels to a unit, box, the 3 points."""
    if kind not in cache and kind == 'diamonds':
        cache[kind] = diamonds()
    if kind not in cache:
        import make_world, plane_skins
        x0, y0, x1, y1 = PATTERN[1]
        c = np.array(make_world.enlarge(plane_skins.skin(PATTERN[0] + '.DAT')[:128, :256]))[y0 * 4:y1 * 4, x0 * 4:x1 * 4, :3].astype(np.float32)
        ground = np.median(c.reshape(-1, 3), 0)
        off = np.abs(c - ground).max(-1)
        parts, n = ndimage.label(off > 55)
        size = ndimage.sum(off > 55, parts, range(1, n + 1))
        keep = np.zeros(off.shape, bool)
        for i in np.argsort(size)[::-1]:
            y, x = np.nonzero(parts == i + 1)
            if size[i] > 150 and not (x.max() > off.shape[1] - 3 or y.min() < 2):  # not the white edge of the fin
                keep |= parts == i + 1
        keep = ndimage.binary_opening(ndimage.binary_closing(keep, iterations=1), iterations=1)
        solid = ndimage.binary_erosion(keep, iterations=1)
        _, (iy, ix) = ndimage.distance_transform_edt(~solid, return_indices=True)
        c = c[iy, ix]
        y, x = np.mgrid[:c.shape[0], :c.shape[1]]
        eye = (c[..., 0] > 150) & (c[..., 1] < 90) & (x < 80) & (y < 120)
        eye = ndimage.gaussian_filter(eye.astype(np.float32), .7)
        cache[kind] = np.dstack([c, eye * 255]), ndimage.gaussian_filter(keep.astype(np.float32), .7), 4, PATTERN[1], PATTERN[2]
    return cache[kind]


def snake(m, box, scale):
    """Colours and cover of the snake for the pixels of the box."""
    x0, y0, x1, y1 = box
    c, cover, fine, corner, _ = pattern(m['snake'])
    n = (4 if scale == 1 else 2) * (1 if m['snake'] == 'snake' else 2)
    s = scale * n
    y, x = np.mgrid[y0 * s:y1 * s, x0 * s:x1 * s]
    x, y = (x + .5) / s, (y + .5) / s
    a = m['place']  # texel of the skin -> texel of the pattern's skin
    u, v = a[0] * x + a[1] * y + a[2], a[3] * x + a[4] * y + a[5]
    at = [(v - corner[1]) * fine - .5, (u - corner[0]) * fine - .5]
    small = lambda p: p.reshape((y1 - y0) * scale, n, (x1 - x0) * scale, n).mean((1, 3))
    w = ndimage.map_coordinates(cover, at, order=1)
    return np.stack([small(ndimage.map_coordinates(c[..., i], at, order=1) * w) for i in range(4)], -1), small(w)


def snake_box(m, shape):
    a = np.array(m['place']).reshape(2, 3)
    x0, y0, x1, y1 = pattern(m['snake'])[3]
    p = np.linalg.solve(a[:, :2], np.array([(x, y) for x in (x0, x1) for y in (y0, y1)]).T - a[:, 2:])
    return (max(0, int(p[0].min())), max(0, int(p[1].min())), min(shape[1], int(p[0].max()) + 1), min(shape[0], int(p[1].max()) + 1))


def explain_snake(m, a, box):
    """Best 'ground + recoloured snake' for the texels: error, colour change (3 x 5)."""
    c = a[box[1]:box[3], box[0]:box[2], :3].astype(np.float64)
    col, w = snake(m, box, 1)
    near = ndimage.binary_dilation(w > .05, iterations=2)
    y, x = np.nonzero(near)
    one = 1 - w[near]
    A = np.c_[col[near], w[near], one, one * x, one * y, one * x * y / 50]
    k, *_ = np.linalg.lstsq(A, c[near], rcond=None)
    return float(np.sqrt(((c[near] - A @ k) ** 2).mean())), k[:5].T, float(c[near].std(0).mean())


def fit_snake(job):
    from scipy.optimize import minimize
    import plane_skins
    kind, skin, *points = job
    a = plane_skins.skin(skin + '.DAT')
    to = np.array(pattern(kind)[4])
    def mark(p):
        A = np.c_[np.array(points) + np.reshape(p, (3, 2)), np.ones(3)]
        return dict(snake=kind, place=np.linalg.solve(A, to).T.reshape(-1).tolist())
    box = snake_box(mark([0] * 6), a.shape)
    cost = lambda p: explain_snake(mark(p), a, box)[0]
    r = min((minimize(cost, p, method='Nelder-Mead', options=dict(maxiter=220, xatol=.02, fatol=.01,
             initial_simplex=np.array([p] + [np.add(p, np.eye(6)[i] * (1.5 if kind == 'snake' else .7)) for i in range(6)]))) for p in ([0] * 6, [1, 1] * 3, [-1, 0] * 3) if kind == 'snake' or p != [1, 1] * 3), key=lambda r: r.fun)
    m = mark(r.x)
    e, k, all_ = explain_snake(m, a, box)
    return skin, dict(snake=kind, place=[round(v, 5) for v in m['place']], colour=[[round(float(v), 4) for v in l] for l in k], left=round(e / all_, 3))


def fit_far(job):
    """The far skin is the near one at half size: the same marks, measured again within one texel. None if it is not there."""
    import plane_skins
    skin, m = job
    far = 'LOW/' + skin[:-1] + 'L'
    a = plane_skins.skin(far + '.DAT')
    best = None
    if m.get('text') in ('MCDONNELL', 'DOUGLAS'):
        m = {k: v for k, v in m.items() if k != 'look'}
    if 'look' in m:
        m = dict(m, look=[int(np.floor(v / 2)) if i < 2 else int(np.ceil(v / 2)) for i, v in enumerate(m['look'])])
    wide = 5 if 'snake' in m else 1
    for dx in np.arange(-wide, wide + .01, .25):
        for dy in np.arange(-1, 1.01, .25):
            if 'snake' in m:
                p = m['place']
                n = dict(m, place=[p[0] * 2, p[1] * 2, p[2] + dx * 2, p[3] * 2, p[4] * 2, p[5] + dy * 2])
                box = snake_box(n, a.shape)
                e, k, all_ = explain_snake(n, a, box)
                k = [[round(float(v), 4) for v in l] for l in k]
                if best is None or e / all_ < best['left']:
                    best = dict(n, colour=k, left=round(e / all_, 3))
                continue
            for blur in (.15, .4):
                n = dict(m, x=m['x'] / 2 + dx, y=m['y'] / 2 + dy, w=m['w'] / 2, h=m['h'] / 2, blur=blur)
                box = box_of(dict(n, x=m['x'] / 2, y=m['y'] / 2), a.shape)
                near = ndimage.binary_dilation(mask(dict(n, x=m['x'] / 2, y=m['y'] / 2), box, 1) > .05, iterations=1)
                e, k, all_ = explain(n, a, box, near)
                if best is None or e / all_ < best['left']:
                    best = dict(n, colour=[round(float(v), 1) for v in k], left=round(e / all_, 3))
    return far, best


def load():
    with open(FITTED) as f:
        return json.load(f)


def clean(a, marks):
    """The skin without the texts."""
    a = a.copy()
    for m in marks:
        if 'soft' in m:
            continue
        if 'snake' in m:
            x0, y0, x1, y1 = box = snake_box(m, a.shape)
            hole = ndimage.binary_dilation(snake(m, box, 1)[1] > .02, iterations=2)
        else:
            x0, y0, x1, y1 = box = box_of(m, a.shape)
            hole = ndimage.binary_dilation(ndimage.gaussian_filter(mask(m, box, 1), m['blur']) > .04, iterations=1 if 'look' in m else 2)
            if 'look' in m:  # nothing outside of it is touched, nor used to fill the hole
                l = m['look']
                y0, y1, x0, x1, was = max(y0, l[1]), min(y1, l[3]), max(x0, l[0]), min(x1, l[2]), (y0, x0)
                hole = hole[y0 - was[0]:y1 - was[0], x0 - was[1]:x1 - was[1]]
        c = a[y0:y1, x0:x1, :3].astype(np.float64)
        far, (iy, ix) = ndimage.distance_transform_edt(hole, return_indices=True)
        fill = c[iy, ix]
        for _ in range(200):  # soft fill from the edge of the hole
            fill = np.where(hole[..., None], ndimage.uniform_filter(fill, (3, 3, 1), mode='nearest'), c)
        a[y0:y1, x0:x1, :3] = np.clip(np.rint(fill), 0, 255)
    return a


def draw(big, marks, a):
    """Puts the texts on the enlarged picture (RGBA array, 4 pixels to a texel); a = the game's skin."""
    for m in marks:
        shape = big.shape[0] // 4, big.shape[1] // 4
        if 'soft' in m:
            x0, y0, x1, y1 = m['soft']
            im = Image.fromarray(a[..., :3].copy()).resize(((x1 - x0) * 4, (y1 - y0) * 4), Image.BICUBIC, m['soft'])
            edge = np.pad(np.ones((im.height - 2, im.width - 2)), 1)
            edge = np.minimum(1, ndimage.distance_transform_edt(edge) / 4)[..., None]
            c = big[y0 * 4:y1 * 4, x0 * 4:x1 * 4, :3]
            c[:] = np.rint(np.array(im) * edge + c * (1 - edge))
            continue
        x0, y0, x1, y1 = box = snake_box(m, shape) if 'snake' in m else box_of(m, shape)
        c = big[y0 * 4:y1 * 4, x0 * 4:x1 * 4, :3]
        if 'snake' in m:
            col, w = snake(m, box, 4)
            k = np.array(m['colour'])
            c[:] = np.clip(np.rint(c * (1 - w[..., None]) + col @ k[:, :4].T + w[..., None] * k[:, 4]), 0, 255)
            continue
        c[:] = np.clip(np.rint(c + mask(m, box, 4)[..., None] * m['colour']), 0, 255)
    return big


if __name__ == '__main__' and '--fit' in sys.argv:
    from multiprocessing import Pool
    out = {}
    pattern()
    with Pool(max(1, os.cpu_count() // 2)) as pool:
        snakes = pool.map_async(fit_snake, [('snake', *j) for j in SNAKES] + [('diamonds', *j) for j in DIAMONDS], chunksize=1)
        for skin, m in pool.imap(fit, TEXTS, chunksize=1):
            print(skin, m['text'], m['font'], *(m[k] for k in ('x', 'y', 'w', 'h', 'angle', 'slant', 'blur', 'colour', 'left')), flush=True)
            out.setdefault(skin, []).append(m)
        for skin, m in snakes.get():
            print(skin, 'snake', m['left'], m['place'], m['colour'])
            out[skin] = [m] + out.get(skin, [])
        for skin, l in SOFT.items():
            out[skin] = out.get(skin, []) + [dict(soft=b) for b in l]
        jobs = [(s, m) for s, l in out.items() if '/' not in s for m in l if 'soft' not in m and m.get('text') != 'CAUTION']
        for (skin, was), (far, m) in zip(jobs, pool.map(fit_far, jobs, chunksize=1)):
            same = 'snake' in m or np.dot(m['colour'], was['colour']) > .5 * np.linalg.norm(m['colour']) * np.linalg.norm(was['colour'])
            print(far, m.get('text', 'snake'), m['left'], 'yes' if same and m['left'] < .9 else 'NO')
            if same and m['left'] < .9:
                out.setdefault(far, []).append(m)
    with open(FITTED, 'w', newline='\n') as f:
        f.write('{\n' + ',\n'.join(f' "{s}": [\n  ' + ',\n  '.join(json.dumps(m) for m in l) + ']' for s, l in out.items()) + '\n}\n')
