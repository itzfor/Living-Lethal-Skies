# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges the letters the menus write their texts with (DATA/COMMON/ASC00.DAT): textures/remaster/menu/sheet_font.png, and
font.bin with the original letters, by which the game's text lines are recognised (gs_texture_pack.cpp, applyText).

Usage: python textures/make_font.py
256 letters of 16 x 22 texels with 16 shades. On the sheet each has a cell of 32 x 38 texels, 16 letters a row, the letter 8 from its corner.
"""
import os
import numpy as np
from PIL import Image
import game_pictures, make_world
from make_menu import OUT

SHADES = np.array([0, 17, 32, 46, 59, 71, 82, 91, 100, 107, 114, 119, 123, 125, 127, 128], np.uint8)  # alpha; the last is 255 in the game

if __name__ == '__main__':
    d = np.frombuffer(open(os.path.join(game_pictures.DATA, 'COMMON', 'ASC00.DAT'), 'rb').read(), np.uint8).reshape(256, 22, 8)
    letters = np.stack([d & 15, d >> 4], 3).reshape(256, 22, 16)
    sheet = np.zeros((16 * 38, 16 * 32), np.uint8)
    for k in range(256):
        y, x = k // 16 * 38 + 8, k % 16 * 32 + 8
        sheet[y:y + 22, x:x + 16] = SHADES[letters[k]]
    big = make_world.enlarge_alpha(sheet).astype(np.float32)
    big = np.clip((big - 3) * 128 / 124, 0, 128) + 0.5  # nothing left of the faint dots around letters
    big = np.where(big >= 126, 255, big)  # the game gives full shade an alpha of 255
    os.makedirs(OUT, exist_ok=True)
    Image.fromarray(np.dstack([np.full(big.shape, 255, np.uint8)] * 3 + [big.astype(np.uint8)])).save(os.path.join(OUT, 'sheet_font.png'))
    letters.astype(np.uint8).tofile(os.path.join(OUT, 'font.bin'))
