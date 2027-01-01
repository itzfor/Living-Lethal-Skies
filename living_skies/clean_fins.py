# clean_fins.py : takes the squadron's snake and "SW" off the INNER sides of the fins of the player's F-22 and YF-23 (near and far pictures); outer sides, stripes, panel lines and camouflage stay.
# Reads the user's pictures (PLANE_textures/upscaled, untouched) and the bump pictures as they were (PLANE_textures/before_clean_fins), writes textures/remaster/world/*_yours.png and surface/*.png.
# Run again after those were made anew (then put the new surface pictures in before_clean_fins first). Which side wears what: tests/finfaces.py. F-22: both fins wear the picture at the
# left edge on their inner side; YF-23: the two fins of the left half are the upper, inner sides.
import os
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage as nd
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
W = 'textures/remaster/'

def poly(shape, pts, k, soft=0.0):
    im = Image.new('L', (shape[1], shape[0]), 0); ImageDraw.Draw(im).polygon([(x * k, y * k) for x, y in pts], fill=255)
    m = np.asarray(im) > 127
    return nd.gaussian_filter(m.astype(np.float64), soft) if soft else m

def fill(p, mask, source):
    """smooth from the source's colours at the edge of the mask inwards"""
    near = nd.distance_transform_edt(~source, return_distances=False, return_indices=True); out = p.copy()
    for c in range(3):
        base = nd.median_filter(p[..., c], 5)[tuple(near)]; ch = np.where(mask, base, p[..., c]); keep = np.where(source, p[..., c], base)
        for s in (20, 10, 5, 2.5):
            for _ in range(20):
                ch = np.where(mask, nd.gaussian_filter(ch, s), keep)
        out[..., c] = np.where(mask, ch, p[..., c])
    return out

def clean(name, upscaled, jobs):
    pic = np.array(Image.open(f'PLANE_textures/upscaled/{upscaled}.png').convert('RGB')); surf = np.array(Image.open(f'PLANE_textures/before_clean_fins/{name}.png'))
    k = pic.shape[1] / 4096; rng = np.random.default_rng(1)
    for j in jobs:
        x0, y0, x1, y1 = (int(v * k) for v in j['box']); sl = np.s_[y0:y1, x0:x1]; p = pic[sl].astype(np.float64); at = lambda pts: [(x - j['box'][0], y - j['box'][1]) for x, y in pts]
        grain = p - nd.gaussian_filter(p, (2, 2, 0)); lum = p.mean(2); sat = p.max(2) - p.min(2)
        # the stripes under the snake's head: as further along them
        b = np.array(at([j['snake'][:2], j['snake'][2:]])).ravel(); r = np.array(at([j['like'][:2], j['like'][2:]])).ravel(); b, r = (np.round(v * k).astype(int) for v in (b, r))
        like = p[r[1]:r[3], r[0]:r[2]]; stripes = np.zeros(lum.shape, bool); stripes[b[1]:b[3], b[0]:b[2]] = True
        p[b[1]:b[3], b[0]:b[2]] = np.median(like, 1)[:, None] if j['along'] else np.median(like, 0)[None]
        area = poly(lum.shape, at(j['area']), k); logo = ((sat > j.get('sat', 45)) | (lum < j['dark']) | (lum > 196)) & area
        logo = nd.binary_fill_holes(nd.binary_closing(nd.binary_dilation(logo, iterations=max(1, round(9 * k))), iterations=round(8 * k))) & area
        if 'patch' in j: # dark camouflage behind the logo: both sides of its edge filled from their own colours
            patch = poly(lum.shape, at(j['patch']), k); far = round(7 * k); ok = nd.binary_dilation(area, iterations=round(12 * k)) & ~logo & ~stripes & (np.arange(lum.shape[0])[:, None] >= b[3] + round(4 * k))
            light = fill(p, logo, ok & ~nd.binary_dilation(patch, iterations=far) & (lum > 140)); dark = fill(p, logo, ok & nd.binary_erosion(patch, iterations=far) & (lum < 150))
            soft = poly(lum.shape, at(j['patch']), k, 2.2 * k)[..., None]; q = np.where(logo[..., None], light * (1 - soft) + dark * soft, p)
        else:
            q = fill(p, logo, area & ~logo & ~nd.binary_dilation((p.max(2) - p.min(2)) > 45, iterations=round(8 * k)))
        ys, xs = np.nonzero(area & ~nd.binary_dilation(logo, iterations=round(4 * k))); pick = rng.integers(0, len(ys), int(logo.sum()))
        g = np.zeros_like(q); g[logo] = np.clip(grain[ys[pick], xs[pick]], -5, 5); q += nd.gaussian_filter(g, (.7, .7, 0)) * 1.5
        pic[sl] = np.clip(q, 0, 255).round().astype(np.uint8)
        flat = nd.binary_dilation(logo | stripes, iterations=round(5 * k)); m = surf[sl]; m[flat] = np.median(m[area & ~flat], 0)
    alpha = np.array(Image.open(f'{W}world/{name}_yours.png').convert('RGBA'))[..., 3:]
    Image.fromarray(np.concatenate([pic, alpha], 2)).save(f'{W}world/{name}_yours.png'); Image.fromarray(surf).save(f'{W}surface/{name}.png'); print(name)

F22 = [dict(box=(0, 0, 512, 512), along=True, snake=(130, 164, 250, 204), like=(300, 164, 420, 204), dark=78, sat=60,
            area=[(50, 204), (430, 204), (430, 415), (340, 415), (230, 390), (140, 348), (50, 335)],
            patch=[(225, 200), (294, 200), (299, 243), (315, 279), (332, 320), (345, 365), (349, 390), (349, 430), (80, 430), (85, 415), (103, 368), (119, 345), (150, 335), (180, 295), (196, 262), (205, 235)])]
def yf(m): # the fin at the left; the other is its mirror about x = 1024
    f = (lambda x: 2048 - x) if m else (lambda x: x)
    e = 357 if m else 354 # where its stripes end
    box = lambda a: (min(f(a[0]), f(a[2])), a[1], max(f(a[0]), f(a[2])), a[3])
    return dict(box=box((200, 1600, 680, 2048)), along=False, snake=box((316, 1838, e, 1912)), like=box((316, 1770, e, 1836)), dark=92,
                area=[(f(x), y) for x, y in ((e, 1764), (556, 1676), (612, 1706), (612, 1974), (514, 2008), (e, 1948))])
if __name__ == '__main__':
    for n, u in (('plane_f22_h', '1_player_near/f22_h'), ('plane_low_f22_l', '2_far/f22_l')): clean(n, u, F22)
    for n, u in (('plane_yf23_h', '1_player_near/yf23_h'), ('plane_low_yf23_l', '2_far/yf23_l')): clean(n, u, [yf(False), yf(True)])
