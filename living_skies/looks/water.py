# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""water.py <mission>...: where there is water on a mission's map: textures/remaster/looks/water<NN>.bin (1280 x 1280, 16 m a point; read by loadWater, gs_hw_look.inl).
From the map's own picture (bluer than the land, even) and its heights (living_skies/tests/runs/o<mission>/land.bin: water is level). Also a picture
to look at in tests/runs/water<NN>.png."""
import sys, os
import numpy as np
from PIL import Image
from scipy import ndimage as nd
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, '..', '..')
sys.path.insert(0, os.path.join(root, 'textures'))
import make_ground
# mission: function of (r, g, b 0..255 evened out, height, steepness) -> 0..1
RULES = {
    3: lambda r, g, b, h, s: np.clip((b - r - 14) / 12, 0, 1) * np.clip((2.5 - h) / 2, 0, 1),
    5: lambda r, g, b, h, s: np.clip((b - r - 6) / 8, 0, 1) * np.clip((130 - r) / 30, 0, 1) * (s < 0.12),
    8: lambda r, g, b, h, s: np.clip((b - g + 4) / 8, 0, 1) * np.clip((62 - r) / 10, 0, 1),
    14: lambda r, g, b, h, s: np.clip((b - r - 2) / 10, 0, 1),
    13: lambda r, g, b, h, s: np.clip((95 - r) / 30, 0, 1),
}
def river(pic, h, top):
    """A river painted in one plain grey: smooth, no colour, on the valley floor (below top), long. Dark woods are none of these all together."""
    g = pic.mean(2); sd = np.sqrt(np.maximum(nd.uniform_filter(g * g, 3) - nd.uniform_filter(g, 3) ** 2, 0))
    m = nd.binary_closing((sd < 1.6) & (np.ptp(pic, 2) < 7) & (g < 52) & (g > 18), iterations=2) & (h < top)
    core = nd.binary_closing((sd < 1.1) & (np.ptp(pic, 2) < 2.5) & (g < 52) & (g > 18), iterations=1) & (h < top); near = nd.binary_dilation(core, iterations=2)
    lab, n = nd.label(m & near, np.ones((3, 3))); size = np.bincount(lab.ravel()); size[0] = 0
    return nd.binary_dilation((size > 300)[lab]).astype(np.float32)  # out to the bank: the smooth test stops a point short of it
RIVERS = {6: 129.}  # mission 18 is the same river: copy water06.bin to water18.bin
if __name__ == '__main__':
    for m in [int(a) for a in sys.argv[1:]]:
        px, col = make_ground.read_map(m)
        pic = col[px][:, :, :3].astype(np.float32)
        small = pic.reshape(1280, 2, 1280, 2, 3).mean((1, 3))
        even = np.stack([nd.gaussian_filter(small[:, :, c], 0.8) for c in range(3)])
        h = np.fromfile(os.path.join(root, f'living_skies/tests/runs/o{m}/land.bin'), '<f4').reshape(321, 321)
        gy, gx = np.gradient(h, 64.0)
        at = np.mgrid[0:1280, 0:1280] * 0.25 + 0.125
        high, steep = nd.map_coordinates(h, at, order=1), nd.map_coordinates(np.hypot(gx, gy), at, order=1)
        w = river(small, high, RIVERS[m]) if m in RIVERS else RULES[m](*even, high, steep).astype(np.float32)
        lab, n = nd.label(w > 0.5)  # no single dots
        size = nd.sum(np.ones_like(w), lab, range(n + 1)); w[(size < 12)[lab] & (lab > 0)] = 0
        w = nd.gaussian_filter(w, 0.7); v = (np.clip(w, 0, 1) * 255 + 0.5).astype(np.uint8) // 8 * 8 + (np.clip(w, 0, 1) > 0.97) * 7
        v = v.astype(np.uint8).ravel(); cut = np.flatnonzero(np.diff(v)) + 1; starts = np.r_[0, cut]; ends = np.r_[cut, v.size]
        with open(os.path.join(root, f'textures/remaster/looks/water{m:02}.bin'), 'wb') as f:
            for a, b in zip(starts, ends):
                while a < b:
                    k = min(b - a, 65535); f.write(bytes([v[a], k & 255, k >> 8])); a += k
        show = small.copy(); show[:, :, 0] = np.maximum(show[:, :, 0], w * 255)
        Image.fromarray(show.astype(np.uint8)).save(os.path.join(root, f'living_skies/tests/runs/water{m:02}.png'))
        print(f'water{m:02}: {(w > 0.5).mean():.1%} water, heights there {np.percentile(high[w > 0.5], [0, 50, 100]) if (w > 0.5).any() else "-"}')
