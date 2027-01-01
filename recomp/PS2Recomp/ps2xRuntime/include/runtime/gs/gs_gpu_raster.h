// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once

#include "runtime/gs/gs_types.h"

#include <cstdint>
#include <memory>
#include <string>

// Direct3D 11 compute rasterizer for GS primitives (PS2X_GS_GPU=1).
//
// The GPU keeps its own copy of the 4 MB GS local memory and draws primitives into it with the same
// swizzling, texturing and pixel pipeline as the CPU rasterizer. The CPU copy stays the master for
// everything else the backend does (image transfers, palette loads, presentation): pages the GPU drew
// are read back before the CPU reads them, and pages the CPU wrote are pushed before the GPU next draws.
//
// Primitives are batched; a batch is drawn by one dispatch in which each thread owns one pixel and
// walks the batch's primitives in order, so per-pixel ordering is exact. Batches end where a primitive
// would sample memory an earlier one wrote (or the reverse), or when the render target changes.
class GSGpuRaster
{
public:
    struct Span
    {
        uint32_t first = 0; // first 8 KB page
        uint32_t count = 0; // pages, wrapping at 512
    };

    // Null (with a reason in error) when Direct3D 11 or double-precision compute is unavailable.
    static std::unique_ptr<GSGpuRaster> Create(uint8_t *vram, std::string &error);
    virtual ~GSGpuRaster() = default;

    // A new VRAM binding: the CPU copy becomes authoritative for every page.
    virtual void Rebind(uint8_t *vram) = 0;
    // Drops queued primitives (their memory is being reset) and marks every page as CPU-written.
    virtual void Reset() = 0;

    // clut: 256 expanded RGBA8 entries for indexed textures, otherwise null. clutKey identifies the
    // palette contents so consecutive primitives share one copy.
    virtual void AddPrimitive(const GSPrimitiveBatch &batch, const uint32_t *clut, uint64_t clutKey,
                              Span frame, Span depth, Span texture) = 0;
    // Fills [x0,x1]x[y0,y1] of a colour buffer (block address fbp) with value, keeping bits set in mask.
    virtual void AddClear(uint32_t fbp, uint32_t fbw, uint32_t psm, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                          uint32_t value, uint32_t mask, Span frame) = 0;

    // Starts drawing everything queued (does not wait for the GPU).
    virtual void Flush() = 0;
    // Makes the CPU copy of these pages current. Returns true when pages were read back.
    virtual bool BeforeCpuRead(Span pages) = 0;
    // Prepares the CPU to write these pages (and marks them for upload). Returns true when pages were read back.
    virtual bool BeforeCpuWrite(Span pages) = 0;
    // Makes every page of the CPU copy current. Returns true when pages were read back.
    virtual bool SyncAll() = 0;

    // Asynchronous snapshot of all of local memory as of now (GPU-drawn and CPU-written pages alike).
    // ResolveCapture waits for the most recent one and copies it out; false if none was taken.
    virtual void BeginCapture() = 0;
    virtual bool ResolveCapture(uint8_t *dst) = 0;

    virtual void PrintStatsIfDue() = 0;
};
