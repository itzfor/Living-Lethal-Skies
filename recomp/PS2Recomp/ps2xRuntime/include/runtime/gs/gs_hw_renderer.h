// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once

#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// PC renderer (phase 1 skeleton): draws GS primitives with the Direct3D 11 graphics pipeline into render
// targets at N x the PS2 resolution. Fed by GSCpuBackend alongside the emulated rasterizer; the window shows
// its image when the "PC" renderer is selected (F2). Design: docs/superpowers/specs/2026-12-19-pc-renderer-design.md

// The game puts pictures side by side in video memory and draws pieces of them, so a texture is often a part of a picture or
// reaches over its edge. This tells which picture was uploaded where, so a remastered one can be recognised as a whole.
struct GSPicture
{
    uint64_t key = 0;           // changes with its content and palette
    int32_t x = 0, y = 0;       // place of its corner in the texture's coordinates (also negative)
    uint32_t w = 0, h = 0;
    uint32_t dbp = 0, dbw = 0, px = 0, py = 0; // where to read it
};
struct GSHwTexture;
class GSPictureSource
{
public:
    virtual ~GSPictureSource() = default;
    // The pictures under the texture, the one that covers most of it first.
    virtual uint32_t FindPictures(const GSHwTexture &texture, GSPicture *pictures, uint32_t most) const = 0;
    // Rows [first, first + rows) as RGBA8, with the palette of the texture being drawn now.
    virtual void DecodePicture(const GSPicture &picture, uint32_t first, uint32_t rows, uint32_t *rgba) const = 0;
};

// The texture of a textured primitive, described by GSCpuBackend (which owns local memory and the CLUT).
struct GSHwTexture
{
    uint64_t key = 0;           // 0 = untextured; changes whenever the texels the GS would read change
    uint32_t tbp0 = 0, psm = 0; // render-to-texture: CT32 with tbp0 == a colour target's fbp * 32
    uint32_t width = 1, height = 1;
    // Sub-rectangle: when fullWidth != 0 the texture holds only texels [x0, x0 + width) x [y0, y0 + height) of a
    // fullWidth x fullHeight texture (a REGION_CLAMP window of a big shared texture); coordinates are full-size.
    uint32_t fullWidth = 0, fullHeight = 0, x0 = 0, y0 = 0;
    std::function<void(uint32_t *rgba)> decode; // width*height RGBA8 (R in the low byte), GS alpha (0x80 = 1.0)
    uint32_t tbw = 0;
    const GSPictureSource *pictures = nullptr; // 8-bit textures: finds the game's picture these texels belong to
};

// Raw VU1 L_2a30 vertex-transform loop (shared by vu1aot_746cf33b786f5540 and vu1aot_9c035f32ffd4dce1).
struct GSHwVu746cVertex
{
    float pos[4];
    float nrm[4];
    float col[4];
    float stq[4]; // low 16 bits of stq[3] = ADC skip flag
};

struct GSHwVu746cParams
{
    float mvp[4][4];  // vf1, vf2, vf3, vf4
    float lmat[3][4]; // vf5, vf6, vf7
    float cmat[3][4]; // vf9, vf10, vf11
    float amb[4];     // vf12
    float fog[4];     // x = D[24].w, y = D[25].w, z = 255.0f
    uint32_t count;
    uint32_t pad[3];
};

static_assert(sizeof(GSHwVu746cVertex) == 64, "GSHwVu746cVertex must match VU1 4-qword stride");

class GSHwRenderer
{
public:
    // Null, with the reason in error, when Direct3D 11 is unavailable (or PS2X_HW_FORCE_FAIL=1).
    static std::unique_ptr<GSHwRenderer> Create(std::string &error);
    virtual ~GSHwRenderer() = default;

    // Internal resolution multiplier 1..6. yMultiplier is 2 when the game draws half-height fields that the
    // display line-doubles (interlaced FRAME mode), so the PC image gets full vertical detail. A change drops
    // every target (the game redraws each frame).
    // scale 1..6; yMultiplier 2 for line-doubled interlaced fields; widescreen draws 4/3 wider.
    // flat: a menu, whose picture is made for 4:3 (see menuPlace).
    virtual void SetScale(uint32_t scale, uint32_t yMultiplier, bool widescreen, bool flat) = 0;
    // msaa 1/2/4/8 samples; texFilter 0 game bilinear, 1 trilinear, 2 anisotropic 16x (3D surfaces only).
    virtual void SetOptions(uint32_t msaa, uint32_t texFilter) = 0;
    // hud: sharp letters from textures/remaster and smooth HUD lines, lineWidth PS2 pixels thick. world: its other pictures.
    virtual void SetRemaster(bool hud, float lineWidth, bool world) = 0;
    // Strength (1 = normal, 0 = off) of fine detail added to the ground, and of haze over distant land.
    // light: sun and shadows on the ground (0..1); clouds: shadows of clouds (0..1); sky: lit clouds and the sun (0..1). life: light beams, wisps, blowing sand, dust devils.
    virtual void SetScenery(float detail, float haze, float light, float shadows, float sky, float clouds, float wind, float life, bool rocks)
    {
        (void)detail, (void)haze, (void)light, (void)shadows, (void)sky, (void)clouds, (void)wind, (void)life;
    }
    // A completed host-to-local image transfer, decoded to RGBA8 (GS alpha), w*h pixels.
    virtual void Upload(uint32_t dbp, uint32_t dbw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        const uint32_t *rgba) = 0;
    // Whether Upload would use a transfer to (dbp, dbw, psm): lets the caller skip decoding it otherwise.
    virtual bool WantsUpload(uint32_t dbp, uint32_t dbw, uint32_t psm) const { (void)dbp; (void)dbw; (void)psm; return true; }
    // Drops every render target (local memory is being reset).
    // The game copies a part of a picture it drew to other video memory (from sx, sy of the buffer at sbp to column dx of the texture at dbp).
    virtual void CopyScreen(uint32_t sbp, uint32_t sbw, uint32_t sx, uint32_t sy, uint32_t dbp, uint32_t dbw, uint32_t dx, uint32_t w, uint32_t h)
    {
        (void)sbp; (void)sbw; (void)sx; (void)sy; (void)dbp; (void)dbw; (void)dx; (void)w; (void)h;
    }
    // Video memory was written (pages of 8 KB): a copy that lay there is gone.
    virtual void NoteWritten(uint32_t page, uint32_t count) { (void)page; (void)count; }
    virtual void Reset() = 0;

    // One primitive as GSCpuBackend receives it (1 vertex point, 2 line/sprite, 3 triangle).
    virtual void Draw(const GSPrimitiveBatch &batch, const GSHwTexture &texture) = 0;
    // A triangle in the very same state as the one before (and nothing written to local memory between): true when it is drawn, else Draw() must do it.
    virtual bool DrawSame(const GSPrimitiveBatch &) { return false; }
    // GPU-side vertex transform, lighting, fog and draw for the shared VU1 L_2a30 triangle-strip loop.
    virtual void DrawVu746c(const GSDrawState &state, const GSHwTexture &texture, const GSHwVu746cParams &params,
                            const GSHwVu746cVertex *verts) = 0;
    // Fills the scissor rectangle of ctx.frame with rgba (R in the low byte).
    virtual void Clear(const GSContext &ctx, uint32_t rgba) = 0;

    // GS thread, at a vblank: copies the top-left width x height (native pixels) of the colour target whose
    // FBP is fbp into the next readback slot. Does nothing when no such target exists.
    virtual void Capture(uint32_t fbp, uint32_t width, uint32_t height) = 0;
    // Window thread: when a capture newer than serial has finished, copies it (RGBA8, tightly packed, alpha
    // forced to 255) into rgba, updates w, h, serial and returns true. Otherwise returns false.
    virtual uint64_t LastCapture() { return 0; } // changes with every picture made, also while the GPU is still working on it
    virtual bool FetchLatest(std::vector<uint8_t> &rgba, uint32_t &w, uint32_t &h, uint64_t &serial) = 0;

    // Window thread: the picture FetchLatest gave last has its glow and contrast already, under the HUD (finishPicture).
    virtual bool FetchedFinished() const { return false; }
    // Window thread: when the vblank of that picture was due (steady clock, ns).
    virtual int64_t FetchedDue() const { return 0; }

    // Window thread: the size (window pixels) the picture fills on screen. Captures larger than it are scaled
    // down to it on the GPU (16-sample box filter) before the readback, so 4x+ costs no more to show than 3x.
    // 0 = no limit.
    virtual void SetOutputSize(uint32_t w, uint32_t h) { (void)w; (void)h; }

    // Every 5 s when PS2X_HW_LOG=1.
    virtual void PrintStatsIfDue() = 0;
};

// The live renderer, or null when none exists.
GSHwRenderer *gsHwRendererInstance();
