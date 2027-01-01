// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#ifndef PS2X_GS_TEXTURE_PACK_H
#define PS2X_GS_TEXTURE_PACK_H

#include "runtime/gs/gs_hw_renderer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Remastered pictures from textures/remaster. A pack replaces areas of the game's textures, not whole textures: the
// game loads changing pictures (each mission's map) into the same sheet as its HUD letters, and uses a sheet in several
// cuts. hud.txt and world.txt (planes) list the areas with a fingerprint of the original texels; an area is replaced only where they match.
namespace gs_texture_pack
{
    struct Result
    {
        const uint32_t *texels = nullptr; // in `out` or in `keep`
        uint32_t w = 0, h = 0;
        std::shared_ptr<const void> keep;
        const std::string *name = nullptr; // the one picture that covers all of the texture, "world/plane_f14d_h.png"
        float part[4] = {0, 0, 1, 1};      // which part of that picture the texture shows: from x, y, size (whole picture = 1)
        bool signs = false;   // shows a button: made anew when ps2xButtonSigns() changes
        bool waiting = false; // a picture for this texture is still being read: ask again when loadedCount() has changed
    };
    uint32_t loadedCount();

    struct Pixels
    {
        uint32_t w = 0, h = 0;
        std::vector<uint32_t> texels; // RGBA8
    };
    Pixels readPixels(const std::string &path); // a picture file as it is; empty when it cannot be read

    // Texels are RGBA8 with R in the low byte and GS alpha. (x0, y0) is the place of `texels` in the full texture.
    // Returns false when nothing matches (yet); else result has the enlarged texture. out is work space.
    // `smooth`: the rest of the texture is enlarged smoothly (drawn with bilinear filtering), else in whole texels.
    // hud, world: which of the two lists to use.
    bool apply(bool hud, bool world, const uint32_t *texels, uint32_t width, uint32_t height, uint32_t x0, uint32_t y0, bool smooth,
               std::vector<uint32_t> &out, Result &result);

    // Where on its map a ground tile lies (the maps are 40 x 40 tiles of 64 x 64 texels). False: not ground.
    // Needs only the fingerprints (the heads of ground/*.bin), not the enlarged pictures.
    bool groundPlace(const uint32_t *texels, uint32_t width, uint32_t height, float &x, float &y, int &map);

    // Whole pictures (menu.txt, pictures.txt): the texels are a piece of a picture the game uploaded, or reach over its edge.
    bool applyPicture(const GSHwTexture &texture, const uint32_t *texels, bool smooth, std::vector<uint32_t> &out, Result &result);
}

#endif
