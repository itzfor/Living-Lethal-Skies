// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#include "runtime/gs/gs_gpu_raster.h"

#if !defined(_WIN32)

std::unique_ptr<GSGpuRaster> GSGpuRaster::Create(uint8_t *, std::string &error)
{
    error = "the GPU rasterizer needs Direct3D 11 (Windows only)";
    return nullptr;
}

#else

#include "runtime/gs/ps2_gs_memory.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ps2_places.h"
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include "gs_shader_cache.h"
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace
{
    // ---------------------------------------------------------------------------------------------
    // Compute shader. One thread per pixel of a 16x16 tile; each group gathers, in submission order,
    // the batch's primitives whose bounds touch its tile, and every thread runs them on its pixel.
    // The arithmetic follows GSCpuBackend (DrawTriangle, DrawSprite, WritePixelFor, SampleTexture*).
    // ---------------------------------------------------------------------------------------------
    const char kShaderPart1[] = R"HLSL(
cbuffer Params : register(b0)
{
    uint gPrimCount;
    int gOriginX;
    int gOriginY;
    uint gUseCopy;
    uint gPrimBase;
    uint gStateBase;
    uint gClutBase;
    uint gSnapBase;
};

struct Prim
{
    int4 bb;
    uint kind;
    float fx0, fy0, fx1, fy1, fx2, fy2;
    float winding, invAbsDenom;
    int EA0, EB0, EA1, EB1, EA2, EB2;
    int X0, Y0, X2, Y2;
    uint bias;
    uint z0lo, z0hi, z1lo, z1hi, z2lo, z2hi, ieLo, ieHi;
    uint rgba0, rgba1, rgba2;
    uint fog;
    float s0, t0, q0, s1, t1, q1, s2, t2, q2;
    uint uv0, uv1, uv2;
};

struct State
{
    uint fbp, fbw, fpsm, fbmsk;
    uint zbp, zpsm, zflags, test;
    uint alpha, flags, fog, sc0;
    uint sc1, tex, tbp0, tbw;
    uint texW, texH, regU, regV;
    uint clutBase, texa;
    float lodScale, lodK;
    uint lv[7];
    uint snap;
};

#define F_ABE   0x001u
#define F_PABE  0x002u
#define F_FGE   0x004u
#define F_FBA   0x008u
#define F_TME   0x010u
#define F_FST   0x020u
#define F_IIP   0x040u
#define F_LIN   0x080u
#define F_COPY  0x100u
#define F_MIP   0x200u
#define F_LCM   0x400u
#define F_MMAG  0x800u
#define F_DATE  0x1000u

RWByteAddressBuffer Vram : register(u0);
ByteAddressBuffer VramCopy : register(t0);
StructuredBuffer<Prim> Prims : register(t1);
StructuredBuffer<int4> PrimBB : register(t2);
StructuredBuffer<State> States : register(t3);
StructuredBuffer<uint> Cluts : register(t4);
StructuredBuffer<uint> Swz : register(t5);
StructuredBuffer<uint> PageSnaps : register(t6);

struct Fmt
{
    uint tbl;
    uint pws;
    uint phs;
    uint ubits;
    uint boff;
    uint psize;
};

Fmt fmtOf(uint psm)
{
    Fmt f;
    f.tbl = 0u; f.pws = 6u; f.phs = 5u; f.ubits = 32u; f.boff = 0u; f.psize = 4u;
    switch (psm)
    {
    case 0x02u: f.tbl = 4096u;  f.phs = 6u; f.ubits = 16u; f.psize = 2u; break;
    case 0x0Au: f.tbl = 8192u;  f.phs = 6u; f.ubits = 16u; f.psize = 2u; break;
    case 0x32u: f.tbl = 12288u; f.phs = 6u; f.ubits = 16u; f.psize = 2u; break;
    case 0x3Au: f.tbl = 16384u; f.phs = 6u; f.ubits = 16u; f.psize = 2u; break;
    case 0x13u: f.tbl = 20480u; f.pws = 7u; f.phs = 6u; f.ubits = 8u; f.psize = 1u; break;
    case 0x14u: f.tbl = 28672u; f.pws = 7u; f.phs = 7u; f.ubits = 4u; f.psize = 1u; break;
    case 0x1Bu: f.boff = 24u; f.psize = 1u; break;
    case 0x24u: f.boff = 24u; f.psize = 1u; break;
    case 0x2Cu: f.boff = 28u; f.psize = 1u; break;
    case 0x30u: f.tbl = 2048u; break;
    case 0x31u: f.tbl = 2048u; break;
    default: break;
    }
    return f;
}

// GSMem::PixelStorageTraits::Address, then the bit address of the pixel.
uint pixelBits(Fmt f, uint bp, uint bw, uint x, uint y)
{
    uint area = f.pws + f.phs;
    uint page = (bp >> 5) + (y >> f.phs) * ((bw * 64u) >> f.pws) + (x >> f.pws);
    uint local = Swz[f.tbl + ((y & ((1u << f.phs) - 1u)) << f.pws) + (x & ((1u << f.pws) - 1u))];
    uint addr = (page << area) + (bp & 31u) * (1u << (area - 5u)) + local;
    return addr * f.ubits + f.boff;
}

uint byteOf(Fmt f, uint bits)
{
    return (bits >> 3) & (0x400000u - f.psize);
}

uint readPixel(uint psm, uint bp, uint bw, uint x, uint y, bool fromCopy, uint snap)
{
    Fmt f = fmtOf(psm);
    uint bits = pixelBits(f, bp, bw, x, y);
    uint b = byteOf(f, bits);
    uint a = b & ~3u;
    uint w;
    if (fromCopy)
        w = VramCopy.Load(a);
    else if (snap != 0xFFFFFFFFu && (a >> 13) == (snap >> 16))
        w = PageSnaps[gSnapBase + ((snap & 0xFFFFu) << 11) + ((a & 0x1FFFu) >> 2)];
    else
        w = Vram.Load(a);
    if (f.psize == 4u)
        return (psm == 0x01u || psm == 0x31u) ? (w & 0x00FFFFFFu) : w;
    if (f.psize == 2u)
        return (w >> ((b & 2u) * 8u)) & 0xFFFFu;
    uint by = (w >> ((b & 3u) * 8u)) & 0xFFu;
    if (psm == 0x14u || psm == 0x24u || psm == 0x2Cu)
        return (by >> (bits & 7u)) & 0x0Fu;
    return by;
}

bool isTarget16(uint psm)
{
    return psm == 0x02u || psm == 0x0Au || psm == 0x32u || psm == 0x3Au;
}

uint targetByte(uint psm, uint bp, uint bw, uint x, uint y)
{
    Fmt f = fmtOf(psm);
    return byteOf(f, pixelBits(f, bp, bw, x, y));
}

uint readTarget(uint psm, uint b)
{
    uint w = Vram.Load(b & ~3u);
    if (isTarget16(psm))
        return (w >> ((b & 2u) * 8u)) & 0xFFFFu;
    if (psm == 0x01u || psm == 0x31u)
        return w & 0x00FFFFFFu;
    return w;
}

void writeTarget(uint psm, uint b, uint v)
{
    uint a = b & ~3u;
    if (isTarget16(psm))
    {
        // Two pixels share the word and belong to different threads: change only this half.
        uint sh = (b & 2u) * 8u;
        uint old;
        Vram.InterlockedAnd(a, ~(0xFFFFu << sh), old);
        Vram.InterlockedOr(a, (v & 0xFFFFu) << sh, old);
        return;
    }
    if (psm == 0x01u || psm == 0x31u)
    {
        uint old = Vram.Load(a);
        Vram.Store(a, (old & 0xFF000000u) | (v & 0x00FFFFFFu));
        return;
    }
    Vram.Store(a, v);
}

uint c5551to8888(uint c)
{
    return ((c & 0x1Fu) << 3) | (((c >> 5) & 0x1Fu) << 11) | (((c >> 10) & 0x1Fu) << 19) | (((c >> 15) & 1u) << 31);
}

uint c8888to5551(uint c)
{
    return ((c & 0xFFu) >> 3) | ((((c >> 8) & 0xFFu) >> 3) << 5) | ((((c >> 16) & 0xFFu) >> 3) << 10) | ((c >> 31) << 15);
}

uint4 unpack8888(uint c)
{
    return uint4(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu, c >> 24);
}

uint applyTexa(uint texa, uint psm, uint t)
{
    if (psm == 0x00u)
        return t;
    uint ta0 = texa & 0xFFu;
    uint ta1 = (texa >> 8) & 0xFFu;
    bool aem = ((texa >> 16) & 1u) != 0u;
    bool rgbZero = (t & 0x00FFFFFFu) == 0u;
    uint a = t >> 24;
    if (psm == 0x01u)
        a = (aem && rgbZero) ? 0u : ta0;
    else if (psm == 0x02u || psm == 0x0Au)
        a = ((a & 0x80u) != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    return (t & 0x00FFFFFFu) | (a << 24);
}

uint convertTexel(State s, uint raw)
{
    if (s.clutBase != 0xFFFFFFFFu)
        return Cluts[gClutBase + s.clutBase + (raw & 0xFFu)];
    uint psm = s.tex & 0xFFu;
    switch (psm)
    {
    case 0x00u: case 0x30u: case 0x01u: case 0x31u:
        return applyTexa(s.texa, psm, raw);
    case 0x02u: case 0x0Au: case 0x32u: case 0x3Au:
        return applyTexa(s.texa, psm, c5551to8888(raw));
    default:
        break;
    }
    return 0xFFFF00FFu;
}

int wrapCoord(int c, int size, uint mode, uint rmin, uint rmax)
{
    switch (mode & 3u)
    {
    case 0u: return (int)((uint)c & (uint)(size - 1));
    case 1u: return clamp(c, 0, size - 1);
    case 2u: return min(max(c, (int)rmin), (int)rmax);
    default: return (int)(((uint)c & rmin) | rmax);
    }
}

struct Axis
{
    int c0;
    int c1;
    float frac;
};

Axis prepAxis(float coord, int size, uint mode, uint rmin, uint rmax, bool lin)
{
    Axis a;
    a.c0 = 0; a.c1 = 0; a.frac = 0.0f;
    if (!lin)
    {
        a.c0 = wrapCoord((int)coord, size, mode, rmin, rmax);
        return a;
    }
    precise float sample = coord - 0.5f;
    int c0 = (int)floor(sample);
    precise float frac = sample - (float)c0;
    a.frac = frac;
    a.c0 = wrapCoord(c0, size, mode, rmin, rmax);
    a.c1 = wrapCoord(c0 + 1, size, mode, rmin, rmax);
    return a;
}

uint lerpTexels(uint c00, uint c10, uint c01, uint c11, float fx, float fy)
{
    float4 a = (float4)unpack8888(c00);
    float4 b = (float4)unpack8888(c10);
    float4 c = (float4)unpack8888(c01);
    float4 d = (float4)unpack8888(c11);
    precise float4 top = a + (b - a) * fx;
    precise float4 bottom = c + (d - c) * fx;
    precise float4 v = top + (bottom - top) * fy + 0.5f;
    uint4 r = (uint4)clamp((int4)v, 0, 255);
    return r.x | (r.y << 8) | (r.z << 16) | (r.w << 24);
}

uint sampleAxes(State s, uint tbp, uint tbw, Axis u, Axis v, bool lin, bool fromCopy)
{
    uint psm = s.tex & 0xFFu;
    uint c00 = convertTexel(s, readPixel(psm, tbp, tbw, (uint)u.c0, (uint)v.c0, fromCopy, s.snap));
    if (!lin)
        return c00;
    uint c10 = convertTexel(s, readPixel(psm, tbp, tbw, (uint)u.c1, (uint)v.c0, fromCopy, s.snap));
    uint c01 = convertTexel(s, readPixel(psm, tbp, tbw, (uint)u.c0, (uint)v.c1, fromCopy, s.snap));
    uint c11 = convertTexel(s, readPixel(psm, tbp, tbw, (uint)u.c1, (uint)v.c1, fromCopy, s.snap));
    return lerpTexels(c00, c10, c01, c11, u.frac, v.frac);
}

float fabsQ(float q)
{
    return (abs(q) > 1.0e-8f) ? q : 1.0f;
}
)HLSL";

    const char kShaderPart2[] = R"HLSL(
uint sampleLevel0(State s, float texUf, float texVf, bool lin, bool fromCopy)
{
    uint wrapU = (s.tex >> 12) & 3u, wrapV = (s.tex >> 14) & 3u;
    return sampleAxes(s, s.tbp0, s.tbw,
                      prepAxis(texUf, (int)s.texW, wrapU, s.regU & 0xFFFFu, s.regU >> 16, lin),
                      prepAxis(texVf, (int)s.texH, wrapV, s.regV & 0xFFFFu, s.regV >> 16, lin),
                      lin, fromCopy);
}

uint sampleLod(State s, float texUf, float texVf, float q, bool fromCopy)
{
    float lod = s.lodK;
    if ((s.flags & F_LCM) == 0u)
        lod += -log2(max(fabsQ(q), 1.0e-30f)) * s.lodScale;
    uint mmin = (s.tex >> 20) & 7u;
    int mxl = (int)((s.tex >> 16) & 7u);
    int level = 0;
    bool lin;
    if (lod <= 0.0f)
        lin = (s.flags & F_MMAG) != 0u;
    else
    {
        lin = mmin == 1u || mmin >= 4u;
        if (mmin >= 2u)
            level = min((int)(lod + 0.5f), mxl);
    }
    if (level == 0)
        return sampleLevel0(s, texUf, texVf, lin, fromCopy);
    uint lv = s.lv[level];
    uint tbp = lv & 0xFFFFu;
    uint tbw = max(lv >> 16, 1u);
    int w = max((int)s.texW >> level, 1);
    int h = max((int)s.texH >> level, 1);
    float scale = 1.0f / (float)(1 << level);
    uint wrapU = (s.tex >> 12) & 3u, wrapV = (s.tex >> 14) & 3u;
    return sampleAxes(s, tbp, tbw,
                      prepAxis(texUf * scale, w, wrapU, (s.regU & 0xFFFFu) >> level, (s.regU >> 16) >> level, lin),
                      prepAxis(texVf * scale, h, wrapV, (s.regV & 0xFFFFu) >> level, (s.regV >> 16) >> level, lin),
                      lin, fromCopy);
}

uint4 combineTex(State s, uint4 v, uint4 t)
{
    uint tfx = (s.tex >> 8) & 3u;
    bool tcc = ((s.tex >> 10) & 1u) != 0u;
    uint4 o;
    if (tfx == 0u)
    {
        o.rgb = min((t.rgb * v.rgb) >> 7, 255u);
        o.a = tcc ? min((t.a * v.a) >> 7, 255u) : v.a;
    }
    else if (tfx == 1u)
    {
        o.rgb = t.rgb;
        o.a = tcc ? t.a : v.a;
    }
    else if (tfx == 2u)
    {
        o.rgb = min(((t.rgb * v.rgb) >> 7) + v.a, 255u);
        o.a = tcc ? min(t.a + v.a, 255u) : v.a;
    }
    else
    {
        o.rgb = min(((t.rgb * v.rgb) >> 7) + v.a, 255u);
        o.a = tcc ? t.a : v.a;
    }
    return o;
}

bool alphaPass(uint test, uint a)
{
    if ((test & 1u) == 0u)
        return true;
    uint aref = (test >> 4) & 0xFFu;
    switch ((test >> 1) & 7u)
    {
    case 0u: return false;
    case 1u: return true;
    case 2u: return a < aref;
    case 3u: return a <= aref;
    case 4u: return a == aref;
    case 5u: return a >= aref;
    case 6u: return a > aref;
    default: return a != aref;
    }
}

int3 pickRGB(uint sel, int3 cs, int3 cd)
{
    if (sel == 0u) return cs;
    if (sel == 1u) return cd;
    return int3(0, 0, 0);
}

void writePixel(State s, int x, int y, uint z, uint4 c, uint fog)
{
    if (x < (int)(s.sc0 & 0xFFFFu) || x > (int)(s.sc1 & 0xFFFFu) || y < (int)(s.sc0 >> 16) || y > (int)(s.sc1 >> 16))
        return;
    if ((s.flags & F_FGE) != 0u)
    {
        uint inv = 255u - fog;
        uint3 fc = uint3(s.fog & 0xFFu, (s.fog >> 8) & 0xFFu, (s.fog >> 16) & 0xFFu);
        c.rgb = ((fog * c.rgb) >> 8) + ((inv * fc) >> 8);
    }
    uint fpsm = s.fpsm;
    bool wRgb = true, wA = true, wZ = true;
    if (!alphaPass(s.test, c.a))
    {
        uint afail = (s.test >> 12) & 3u;
        if (afail == 1u)
            wZ = false;
        else if (afail == 2u)
        {
            wRgb = false;
            wA = false;
        }
        else if (afail == 3u)
        {
            wZ = false;
            if (fpsm == 0u)
                wA = false;
        }
        else
            return;
    }
    bool wFb = wRgb || wA;
    bool abe = (s.flags & F_ABE) != 0u;
    bool preserveA = wRgb && !wA && fpsm == 0u;
    bool fb16 = fpsm == 0x02u || fpsm == 0x0Au;
    bool frmw = (s.flags & F_DATE) != 0u || (wFb && (s.fbmsk != 0u || abe || preserveA));
    uint fb = targetByte(fpsm, s.fbp, s.fbw, (uint)x, (uint)y);
    uint raw = 0u, fbrgba = 0u;
    if (frmw)
    {
        raw = readTarget(fpsm, fb);
        fbrgba = raw;
        if (fb16)
            fbrgba = c5551to8888(raw);
        else if (fpsm == 0x01u)
            fbrgba |= 0x80000000u;
    }
    if (((s.test >> 14) & 1u) != 0u)
    {
        uint datm = (s.test >> 15) & 1u;
        if (fpsm == 0u && ((raw >> 31) & 1u) != datm)
            return;
        if (fb16 && ((raw >> 15) & 1u) != datm)
            return;
    }
    uint zpsm = s.zpsm;
    if (zpsm == 0x31u || zpsm == 0x01u)
        z = min(z, 0xFFFFFFu);
    else if (isTarget16(zpsm))
        z = min(z, 0xFFFFu);
    uint ztst = (s.zflags >> 1) & 3u;
    if (ztst == 0u)
        return;
    uint zb = 0u;
    if (ztst >= 2u)
    {
        zb = targetByte(zpsm, s.zbp, s.fbw, (uint)x, (uint)y);
        uint stored = readTarget(zpsm, zb);
        if (ztst == 2u ? (z < stored) : (z <= stored))
            return;
    }
    if (wFb)
    {
        int3 rgb = int3(c.rgb);
        uint a = c.a;
        if (abe && !((s.flags & F_PABE) != 0u && (a & 0x80u) == 0u))
        {
            int3 cd = int3(fbrgba & 0xFFu, (fbrgba >> 8) & 0xFFu, (fbrgba >> 16) & 0xFFu);
            int da = (int)(fbrgba >> 24);
            uint csel = (s.alpha >> 4) & 3u;
            int fix = (int)((s.alpha >> 8) & 0xFFu);
            int ca = csel == 0u ? (int)a : (csel == 1u ? da : fix);
            int3 A = pickRGB(s.alpha & 3u, rgb, cd);
            int3 B = pickRGB((s.alpha >> 2) & 3u, rgb, cd);
            int3 D = pickRGB((s.alpha >> 6) & 3u, rgb, cd);
            rgb = clamp((((A - B) * ca) >> 7) + D, 0, 255);
        }
        if (wA && (s.flags & F_FBA) != 0u)
            a |= 0x80u;
        uint pixel = (uint)rgb.x | ((uint)rgb.y << 8) | ((uint)rgb.z << 16) | (a << 24);
        if (s.fbmsk != 0u)
            pixel = (pixel & ~s.fbmsk) | (fbrgba & s.fbmsk);
        if (preserveA)
            pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
        if (fb16)
            pixel = c8888to5551(pixel);
        writeTarget(fpsm, fb, pixel);
    }
    if (wZ && (s.zflags & 1u) == 0u)
    {
        if (ztst < 2u)
            zb = targetByte(zpsm, s.zbp, s.fbw, (uint)x, (uint)y);
        writeTarget(zpsm, zb, z);
    }
}

void shadeTriangle(Prim p, State s, int x, int y, bool fromCopy)
{
    int PX = x * 16 + 8;
    int PY = y * 16 + 8;
    double e0 = (double)p.EA0 * (double)(PX - p.X2) + (double)p.EB0 * (double)(PY - p.Y2);
    double e1 = (double)p.EA1 * (double)(PX - p.X2) + (double)p.EB1 * (double)(PY - p.Y2);
    double e2 = (double)p.EA2 * (double)(PX - p.X0) + (double)p.EB2 * (double)(PY - p.Y0);
    if (e0 < (double)(p.bias & 1u) || e1 < (double)((p.bias >> 1) & 1u) || e2 < (double)((p.bias >> 2) & 1u))
        return;
    double zd = (asdouble(p.z0lo, p.z0hi) * e0 + asdouble(p.z1lo, p.z1hi) * e1 + asdouble(p.z2lo, p.z2hi) * e2) *
                asdouble(p.ieLo, p.ieHi);
    uint z = (uint)(zd + 0.5);

    precise float px = (float)x + 0.5f;
    precise float py = (float)y + 0.5f;
    precise float w0 = (((p.fy1 - p.fy2) * (px - p.fx2) + (p.fx2 - p.fx1) * (py - p.fy2)) * p.winding) * p.invAbsDenom;
    precise float w1 = (((p.fy2 - p.fy0) * (px - p.fx2) + (p.fx0 - p.fx2) * (py - p.fy2)) * p.winding) * p.invAbsDenom;
    precise float w2 = 1.0f - w0 - w1;

    uint4 c;
    if ((s.flags & F_IIP) != 0u)
    {
        precise float4 ci = (float4)unpack8888(p.rgba0) * w0 + (float4)unpack8888(p.rgba1) * w1 + (float4)unpack8888(p.rgba2) * w2;
        c = (uint4)clamp((int4)ci, 0, 255);
    }
    else
        c = unpack8888(p.rgba2);

    if ((s.flags & F_TME) != 0u)
    {
        float texUf, texVf, q = 1.0f;
        if ((s.flags & F_FST) != 0u)
        {
            precise float fu = (float)(p.uv0 & 0xFFFFu) * w0 + (float)(p.uv1 & 0xFFFFu) * w1 + (float)(p.uv2 & 0xFFFFu) * w2;
            precise float fv = (float)(p.uv0 >> 16) * w0 + (float)(p.uv1 >> 16) * w1 + (float)(p.uv2 >> 16) * w2;
            texUf = (float)((uint)(int)fu & 0xFFFFu) / 16.0f;
            texVf = (float)((uint)(int)fv & 0xFFFFu) / 16.0f;
        }
        else
        {
            precise float is = p.s0 * w0 + p.s1 * w1 + p.s2 * w2;
            precise float it = p.t0 * w0 + p.t1 * w1 + p.t2 * w2;
            precise float iq = p.q0 * w0 + p.q1 * w1 + p.q2 * w2;
            precise float invQ = 1.0f / fabsQ(iq);
            precise float tu = is * invQ * (float)s.texW;
            precise float tv = it * invQ * (float)s.texH;
            texUf = tu;
            texVf = tv;
            q = iq;
        }
        uint texel;
        if ((s.flags & F_MIP) != 0u)
            texel = sampleLod(s, texUf, texVf, q, fromCopy);
        else
            texel = sampleLevel0(s, texUf, texVf, (s.flags & F_LIN) != 0u, fromCopy);
        c = combineTex(s, c, unpack8888(texel));
    }
    uint f0 = p.fog & 0xFFu, f1 = (p.fog >> 8) & 0xFFu, f2 = (p.fog >> 16) & 0xFFu;
    precise float ff = (float)f0 * w0 + (float)f1 * w1 + (float)f2 * w2;
    uint fog = (uint)clamp((int)ff, 0, 255);
    writePixel(s, x, y, z, c, fog);
}

float axisCoord(float texF, int size, bool fst)
{
    if (fst)
    {
        precise float scaled = texF * 16.0f + 0.5f;
        int fixedPoint = (int)scaled;
        uint sample = (uint)clamp(fixedPoint, 0, 0xFFFF);
        return (float)sample / 16.0f;
    }
    precise float normalized = texF / (float)size;
    precise float r = normalized * (float)size;
    return r;
}

void shadeSprite(Prim p, State s, int x, int y, bool fromCopy)
{
    uint4 c = unpack8888(p.rgba2);
    if ((s.flags & F_TME) != 0u)
    {
        bool fst = (s.flags & F_FST) != 0u;
        precise float tx = ((float)(x - p.X0) + 0.5f) / p.fx1;
        precise float texUf = p.s0 + (p.s1 - p.s0) * tx;
        precise float ty = ((float)(y - p.Y0) + 0.5f) / p.fy1;
        precise float texVf = p.t0 + (p.t1 - p.t0) * ty;
        float cu = axisCoord(texUf, (int)s.texW, fst);
        float cv = axisCoord(texVf, (int)s.texH, fst);
        uint texel = sampleLevel0(s, cu, cv, (s.flags & F_LIN) != 0u, fromCopy);
        c = combineTex(s, c, unpack8888(texel));
    }
    writePixel(s, x, y, p.z0lo, c, (p.fog >> 16) & 0xFFu);
}

void shadeClear(Prim p, State s, int x, int y)
{
    uint fb = targetByte(s.fpsm, s.fbp, s.fbw, (uint)x, (uint)y);
    uint pixel = p.rgba2;
    uint mask = p.z0hi;
    if (mask != 0u)
        pixel = (pixel & ~mask) | (readTarget(s.fpsm, fb) & mask);
    writeTarget(s.fpsm, fb, isTarget16(s.fpsm) ? (pixel & 0xFFFFu) : pixel);
}

groupshared uint gsList[256];
groupshared uint gsScan[256];

[numthreads(16, 16, 1)]
void main(uint3 gid : SV_GroupID, uint3 tid : SV_GroupThreadID, uint tidx : SV_GroupIndex)
{
    int tx0 = gOriginX + (int)gid.x * 16;
    int ty0 = gOriginY + (int)gid.y * 16;
    int px = tx0 + (int)tid.x;
    int py = ty0 + (int)tid.y;
    for (uint base = 0u; base < gPrimCount; base += 256u)
    {
        uint idx = base + tidx;
        uint flag = 0u;
        if (idx < gPrimCount)
        {
            int4 bb = PrimBB[gPrimBase + idx];
            flag = (bb.x <= tx0 + 15 && bb.z >= tx0 && bb.y <= ty0 + 15 && bb.w >= ty0) ? 1u : 0u;
        }
        gsScan[tidx] = flag;
        GroupMemoryBarrierWithGroupSync();
        [unroll]
        for (uint off = 1u; off < 256u; off <<= 1)
        {
            uint v = (tidx >= off) ? gsScan[tidx - off] : 0u;
            GroupMemoryBarrierWithGroupSync();
            gsScan[tidx] += v;
            GroupMemoryBarrierWithGroupSync();
        }
        if (flag != 0u)
            gsList[gsScan[tidx] - 1u] = idx;
        uint count = gsScan[255];
        GroupMemoryBarrierWithGroupSync();
        for (uint i = 0u; i < count; ++i)
        {
            uint pi = gPrimBase + gsList[i];
            int4 bb = PrimBB[pi];
            if (px < bb.x || px > bb.z || py < bb.y || py > bb.w)
                continue;
            Prim p = Prims[pi];
            State s = States[gStateBase + (p.kind >> 4)];
            bool fromCopy = (s.flags & F_COPY) != 0u;
            uint kind = p.kind & 15u;
            if (kind == 2u)
                shadeTriangle(p, s, px, py, fromCopy);
            else if (kind == 1u)
                shadeSprite(p, s, px, py, fromCopy);
            else if (kind == 0u)
                writePixel(s, px, py, p.z0lo, unpack8888(p.rgba2), (p.fog >> 16) & 0xFFu);
            else
                shadeClear(p, s, px, py);
        }
        GroupMemoryBarrierWithGroupSync();
    }
}
)HLSL";

    // ---------------------------------------------------------------------------------------------
    // Host-side mirrors of the shader structures.
    // ---------------------------------------------------------------------------------------------
    struct GpuPrim
    {
        int32_t bb[4];
        uint32_t kind;
        float fx0, fy0, fx1, fy1, fx2, fy2;
        float winding, invAbsDenom;
        int32_t EA0, EB0, EA1, EB1, EA2, EB2;
        int32_t X0, Y0, X2, Y2;
        uint32_t bias;
        uint32_t z0lo, z0hi, z1lo, z1hi, z2lo, z2hi, ieLo, ieHi;
        uint32_t rgba0, rgba1, rgba2;
        uint32_t fog;
        float s0, t0, q0, s1, t1, q1, s2, t2, q2;
        uint32_t uv0, uv1, uv2;
    };
    static_assert(sizeof(GpuPrim) == 192, "GpuPrim layout");

    struct GpuState
    {
        uint32_t fbp, fbw, fpsm, fbmsk;
        uint32_t zbp, zpsm, zflags, test;
        uint32_t alpha, flags, fog, sc0;
        uint32_t sc1, tex, tbp0, tbw;
        uint32_t texW, texH, regU, regV;
        uint32_t clutBase, texa;
        float lodScale, lodK;
        uint32_t lv[7];
        uint32_t snap;
    };
    static_assert(sizeof(GpuState) == 128, "GpuState layout");

    enum : uint32_t
    {
        F_ABE = 0x001u,
        F_PABE = 0x002u,
        F_FGE = 0x004u,
        F_FBA = 0x008u,
        F_TME = 0x010u,
        F_FST = 0x020u,
        F_IIP = 0x040u,
        F_LIN = 0x080u,
        F_COPY = 0x100u,
        F_MIP = 0x200u,
        F_LCM = 0x400u,
        F_MMAG = 0x800u,
        F_DATE = 0x1000u,
    };

    enum : uint32_t
    {
        KIND_POINT = 0u,
        KIND_SPRITE = 1u,
        KIND_TRIANGLE = 2u,
        KIND_CLEAR = 3u,
    };

    enum FlushReason : uint32_t
    {
        FR_ALONE_BEFORE,
        FR_ALONE_AFTER,
        FR_TARGET,
        FR_READS_PENDING_WRITE,
        FR_WRITES_PENDING_READ,
        FR_FULL,
        FR_CPU_READ,
        FR_CPU_WRITE,
        FR_SYNC,
        FR_COUNT
    };
    const char *const kFlushReasonNames[FR_COUNT] = {"aloneBefore", "aloneAfter", "target", "readsPendingWrite",
                                                     "writesPendingRead", "full", "cpuRead", "cpuWrite", "sync"};

    constexpr uint32_t kPageSize = 8192u;
    constexpr uint32_t kPageCount = 512u;
    constexpr uint32_t kVramSize = kPageSize * kPageCount;
    constexpr size_t kMaxBatchPrims = 32768u;

    struct Pages
    {
        uint64_t w[8] = {};
        void clear() { std::memset(w, 0, sizeof(w)); }
        void setAll() { std::memset(w, 0xFF, sizeof(w)); }
        bool any() const
        {
            uint64_t a = 0;
            for (uint64_t x : w)
                a |= x;
            return a != 0;
        }
        bool test(uint32_t i) const { return (w[i >> 6] >> (i & 63u)) & 1u; }
        void set(GSGpuRaster::Span s)
        {
            for (uint32_t i = 0; i < s.count && i < kPageCount; ++i)
            {
                const uint32_t p = (s.first + i) % kPageCount;
                w[p >> 6] |= 1ull << (p & 63u);
            }
        }
        bool anyIn(GSGpuRaster::Span s) const
        {
            for (uint32_t i = 0; i < s.count && i < kPageCount; ++i)
            {
                const uint32_t p = (s.first + i) % kPageCount;
                if ((w[p >> 6] >> (p & 63u)) & 1u)
                    return true;
            }
            return false;
        }
        Pages within(GSGpuRaster::Span s) const
        {
            Pages r;
            for (uint32_t i = 0; i < s.count && i < kPageCount; ++i)
            {
                const uint32_t p = (s.first + i) % kPageCount;
                if ((w[p >> 6] >> (p & 63u)) & 1u)
                    r.w[p >> 6] |= 1ull << (p & 63u);
            }
            return r;
        }
        bool intersects(const Pages &o) const
        {
            for (int i = 0; i < 8; ++i)
                if (w[i] & o.w[i])
                    return true;
            return false;
        }
        void remove(const Pages &o)
        {
            for (int i = 0; i < 8; ++i)
                w[i] &= ~o.w[i];
        }
        void add(const Pages &o)
        {
            for (int i = 0; i < 8; ++i)
                w[i] |= o.w[i];
        }
        template <typename F>
        void forRuns(F &&f) const
        {
            uint32_t p = 0;
            while (p < kPageCount)
            {
                if (!test(p))
                {
                    ++p;
                    continue;
                }
                uint32_t e = p;
                while (e < kPageCount && test(e))
                    ++e;
                f(p, e - p);
                p = e;
            }
        }
        uint32_t count() const
        {
            uint32_t n = 0;
            for (uint64_t x : w)
                n += static_cast<uint32_t>(__popcnt64(x));
            return n;
        }
    };

    // Pages holding pixels [x0,x1]x[y0,y1] of a buffer, by GSMem's page addressing (a base block that is
    // not page aligned spills into the next page).
    void addRectPages(Pages &out, uint32_t bp, uint32_t bw, uint32_t psm, int x0, int y0, int x1, int y1)
    {
        if (x0 > x1 || y0 > y1)
            return;
        uint32_t pws = 6u, phs = 5u;
        switch (psm)
        {
        case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S: phs = 6u; break;
        case GS_PSM_T8: pws = 7u; phs = 6u; break;
        case GS_PSM_T4: pws = 7u; phs = 7u; break;
        default: break;
        }
        const uint32_t stride = (bw * 64u) >> pws;
        const uint32_t spill = (bp & 31u) != 0u ? 1u : 0u;
        for (uint32_t py = static_cast<uint32_t>(y0) >> phs; py <= (static_cast<uint32_t>(y1) >> phs); ++py)
        {
            const uint32_t first = (bp >> 5) + py * stride + (static_cast<uint32_t>(x0) >> pws);
            const uint32_t last = (bp >> 5) + py * stride + (static_cast<uint32_t>(x1) >> pws) + spill;
            out.set({first % kPageCount, std::min<uint32_t>(last - first + 1u, kPageCount)});
        }
    }

    bool spansOverlap(GSGpuRaster::Span a, GSGpuRaster::Span b)
    {
        if (a.count == 0u || b.count == 0u)
            return false;
        if (a.count + b.count > kPageCount)
            return true;
        auto has = [](GSGpuRaster::Span s, uint32_t page)
        { return ((page + kPageCount - s.first) % kPageCount) < s.count; };
        return has(a, b.first) || has(b, a.first);
    }

    template <typename T>
    void safeRelease(T *&p)
    {
        if (p)
        {
            p->Release();
            p = nullptr;
        }
    }

    uint32_t packRgba(const GSVertex &v)
    {
        return static_cast<uint32_t>(v.r) | (static_cast<uint32_t>(v.g) << 8) | (static_cast<uint32_t>(v.b) << 16) |
               (static_cast<uint32_t>(v.a) << 24);
    }

    void splitDouble(double d, uint32_t &lo, uint32_t &hi)
    {
        uint64_t bits;
        std::memcpy(&bits, &d, sizeof(bits));
        lo = static_cast<uint32_t>(bits);
        hi = static_cast<uint32_t>(bits >> 32);
    }

    int clampi(int v, int lo, int hi)
    {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    float fabsQ(float q)
    {
        return (std::fabs(q) > 1.0e-8f) ? q : 1.0f;
    }

    bool isIndexed(uint32_t psm)
    {
        return psm == GS_PSM_T8 || psm == GS_PSM_T8H || psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    // In-page pixel index tables of every format family, read off the CPU implementation so the GPU
    // swizzles exactly as GSMem does. Layout matches fmtOf() in the shader.
    std::vector<uint32_t> buildSwizzleTables()
    {
        std::vector<uint32_t> t(45056u, 0u);
        auto fromTarget = [&](uint32_t base, uint32_t psm, uint32_t w, uint32_t h, uint32_t bytesPerPixel)
        {
            const GSMem::PixelOffsetFn fn = GSMem::TargetPixelOffset(psm);
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x)
                    t[base + y * w + x] = fn ? fn(0u, 1u, x, y) / bytesPerPixel : 0u;
        };
        fromTarget(0u, GS_PSM_CT32, 64u, 32u, 4u);
        fromTarget(2048u, GS_PSM_Z32, 64u, 32u, 4u);
        fromTarget(4096u, GS_PSM_CT16, 64u, 64u, 2u);
        fromTarget(8192u, GS_PSM_CT16S, 64u, 64u, 2u);
        fromTarget(12288u, GS_PSM_Z16, 64u, 64u, 2u);
        fromTarget(16384u, GS_PSM_Z16S, 64u, 64u, 2u);

        // 8- and 4-bit formats: probe GSMem's reads with memory whose bytes spell their own address.
        std::vector<uint8_t> mem(GSMem::MEMORY_SIZE, 0u);
        for (uint32_t pass = 0; pass < 2; ++pass)
        {
            for (uint32_t i = 0; i < 16384u; ++i)
                mem[i] = static_cast<uint8_t>(pass == 0 ? (i & 0xFFu) : (i >> 8));
            for (uint32_t y = 0; y < 64u; ++y)
                for (uint32_t x = 0; x < 128u; ++x)
                    t[20480u + y * 128u + x] |= GSMem::ReadP8(mem.data(), 0u, 2u, x, y) << (8u * pass);
        }
        for (uint32_t pass = 0; pass < 4; ++pass)
        {
            for (uint32_t i = 0; i < 16384u; ++i)
            {
                const uint32_t lo = ((2u * i) >> (4u * pass)) & 0xFu;
                const uint32_t hi = ((2u * i + 1u) >> (4u * pass)) & 0xFu;
                mem[i] = static_cast<uint8_t>(lo | (hi << 4));
            }
            for (uint32_t y = 0; y < 128u; ++y)
                for (uint32_t x = 0; x < 128u; ++x)
                    t[28672u + y * 128u + x] |= (GSMem::ReadP4(mem.data(), 0u, 2u, x, y) & 0xFu) << (4u * pass);
        }
        return t;
    }

    bool statsEnabled()
    {
        static const bool on = std::getenv("PS2X_GS_STATS") != nullptr;
        return on;
    }

    class D3D11Raster final : public GSGpuRaster
    {
    public:
        ~D3D11Raster() override
        {
            for (DynBuf *b : {&m_primBuf, &m_bbBuf, &m_stateBuf, &m_clutBuf, &m_snapBuf})
            {
                safeRelease(b->srv);
                safeRelease(b->buf);
            }
            safeRelease(m_swzSrv);
            safeRelease(m_swzBuf);
            safeRelease(m_cb);
            safeRelease(m_uploadRing);
            safeRelease(m_staging);
            safeRelease(m_capStaging[0]);
            safeRelease(m_capStaging[1]);
            safeRelease(m_copySrv);
            safeRelease(m_copy);
            safeRelease(m_vramUav);
            safeRelease(m_vramBuf);
            safeRelease(m_cs);
            safeRelease(m_ctx);
            safeRelease(m_dev);
        }

        bool Init(uint8_t *vram, std::string &error)
        {
            m_vram = vram;
            const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
            D3D_FEATURE_LEVEL got{};
            HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
                                           &m_dev, &got, &m_ctx);
            if (FAILED(hr))
                hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels + 1, 1, D3D11_SDK_VERSION,
                                       &m_dev, &got, &m_ctx);
            if (FAILED(hr))
            {
                error = "D3D11CreateDevice failed";
                return false;
            }
            D3D11_FEATURE_DATA_DOUBLES doubles{};
            D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
            m_dev->CheckFeatureSupport(D3D11_FEATURE_DOUBLES, &doubles, sizeof(doubles));
            m_dev->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &options, sizeof(options));
            m_noOverwriteSrv = options.MapNoOverwriteOnDynamicBufferSRV != 0;
            if (!doubles.DoublePrecisionFloatShaderOps || !options.ExtendedDoublesShaderInstructions)
            {
                error = "the GPU lacks double-precision compute shader support";
                return false;
            }

            std::string source = std::string(kShaderPart1) + kShaderPart2;
            ID3DBlob *blob = nullptr;
            ID3DBlob *errors = nullptr;
            hr = cachedD3DCompile(source.data(), source.size(), "gs_gpu_raster.hlsl", nullptr, nullptr, "main", "cs_5_0",
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors);
            if (FAILED(hr))
            {
                error = "shader compile failed: ";
                if (errors)
                    error.append(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize());
                safeRelease(errors);
                safeRelease(blob);
                return false;
            }
            safeRelease(errors);
            hr = m_dev->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &m_cs);
            safeRelease(blob);
            if (FAILED(hr))
            {
                error = "CreateComputeShader failed";
                return false;
            }

            // Local memory, its copy for primitives that sample what they draw, and a readback buffer.
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = kVramSize;
            bd.Usage = D3D11_USAGE_DEFAULT;
            bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
            bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
            if (FAILED(m_dev->CreateBuffer(&bd, nullptr, &m_vramBuf)) || FAILED(m_dev->CreateBuffer(&bd, nullptr, &m_copy)))
            {
                error = "VRAM buffer creation failed";
                return false;
            }
            D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
            ud.Format = DXGI_FORMAT_R32_TYPELESS;
            ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            ud.Buffer.NumElements = kVramSize / 4u;
            ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = DXGI_FORMAT_R32_TYPELESS;
            sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
            sd.BufferEx.NumElements = kVramSize / 4u;
            sd.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
            if (FAILED(m_dev->CreateUnorderedAccessView(m_vramBuf, &ud, &m_vramUav)) ||
                FAILED(m_dev->CreateShaderResourceView(m_copy, &sd, &m_copySrv)))
            {
                error = "VRAM view creation failed";
                return false;
            }
            D3D11_BUFFER_DESC rd{};
            rd.ByteWidth = kVramSize;
            rd.Usage = D3D11_USAGE_STAGING;
            rd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(m_dev->CreateBuffer(&rd, nullptr, &m_staging)) || FAILED(m_dev->CreateBuffer(&rd, nullptr, &m_capStaging[0])) ||
                FAILED(m_dev->CreateBuffer(&rd, nullptr, &m_capStaging[1])))
            {
                error = "staging buffer creation failed";
                return false;
            }
            D3D11_BUFFER_DESC cd{};
            cd.ByteWidth = 32u;
            cd.Usage = D3D11_USAGE_DYNAMIC;
            cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            cd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            if (FAILED(m_dev->CreateBuffer(&cd, nullptr, &m_cb)))
            {
                error = "constant buffer creation failed";
                return false;
            }
            {
                D3D11_BUFFER_DESC ud{};
                ud.ByteWidth = kVramSize;
                ud.Usage = D3D11_USAGE_DYNAMIC;
                ud.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                ud.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                if (FAILED(m_dev->CreateBuffer(&ud, nullptr, &m_uploadRing)))
                    m_uploadRing = nullptr;
            }

            const std::vector<uint32_t> swz = buildSwizzleTables();
            D3D11_BUFFER_DESC zd{};
            zd.ByteWidth = static_cast<UINT>(swz.size() * 4u);
            zd.Usage = D3D11_USAGE_IMMUTABLE;
            zd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            zd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            zd.StructureByteStride = 4u;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = swz.data();
            if (FAILED(m_dev->CreateBuffer(&zd, &init, &m_swzBuf)) || FAILED(m_dev->CreateShaderResourceView(m_swzBuf, nullptr, &m_swzSrv)))
            {
                error = "swizzle table creation failed";
                return false;
            }
            m_primBuf.stride = sizeof(GpuPrim);
            m_bbBuf.stride = 16u;
            m_stateBuf.stride = sizeof(GpuState);
            m_clutBuf.stride = 4u;
            m_snapBuf.stride = 4u;
            std::fill_n(m_snapScanStart, kPageCount, size_t(0));

            m_cpuDirty.setAll();
            m_lastStats = std::chrono::steady_clock::now();
            return true;
        }

        void Rebind(uint8_t *vram) override
        {
            DropPending();
            m_vram = vram;
            m_gpuDirty.clear();
            m_cpuDirty.setAll();
        }

        void Reset() override
        {
            DropPending();
            m_gpuDirty.clear();
            m_cpuDirty.setAll();
        }

        void AddPrimitive(const GSPrimitiveBatch &batch, const uint32_t *clut, uint64_t clutKey, Span frame, Span depth,
                          Span texture) override
        {
            const GSDrawState &st = batch.state;
            const GSContext &ctx = st.context;
            const uint32_t ztest = static_cast<uint32_t>((ctx.test >> 17) & 3u);
            const bool depthUsed = ztest >= 2u || (ztest == 1u && !ctx.zbuf.zmask);
            if (!depthUsed)
                depth = {};
            if (!st.prim.tme)
                texture = {};
            bool selfAlias = texture.count != 0u && (spansOverlap(texture, frame) || spansOverlap(texture, depth));
            bool targetsOverlap = spansOverlap(frame, depth);
            if (selfAlias || targetsOverlap)
            {
                // The spans are linear page ranges; confirm with the pages of the actual rectangles (a texture
                // or depth buffer beside the drawn area shares the range without sharing a page).
                const int sx0 = ctx.scissor.x0, sy0 = ctx.scissor.y0, sx1 = ctx.scissor.x1, sy1 = ctx.scissor.y1;
                const uint32_t fbw = std::max<uint32_t>(ctx.frame.fbw, 1u);
                Pages fp, dp, tp;
                addRectPages(fp, ctx.frame.fbp << 5, fbw, ctx.frame.psm, sx0, sy0, sx1, sy1);
                if (depth.count)
                    addRectPages(dp, ctx.zbuf.zbp << 5, fbw, ctx.zbuf.psm, sx0, sy0, sx1, sy1);
                if (selfAlias)
                {
                    const GSTex0Reg &tex = ctx.tex0;
                    const uint64_t clamp = ctx.clamp;
                    auto extent = [](uint32_t mode, uint32_t size, uint32_t minC, uint32_t maxC) -> uint32_t
                    {
                        if (mode == 2u)
                            return std::max<uint32_t>(size, maxC + 1u);
                        if (mode == 3u)
                            return std::max<uint32_t>(size, (minC | maxC) + 1u);
                        return std::max<uint32_t>(size, 1u);
                    };
                    const uint32_t eu = std::min<uint32_t>(extent(clamp & 3u, st.textureWidth, (clamp >> 4) & 0x3FFu, (clamp >> 14) & 0x3FFu), 1024u);
                    const uint32_t ev = std::min<uint32_t>(extent((clamp >> 2) & 3u, st.textureHeight, (clamp >> 24) & 0x3FFu, (clamp >> 34) & 0x3FFu), 1024u);
                    addRectPages(tp, tex.tbp0, tex.tbw, tex.psm, 0, 0, static_cast<int>(eu) - 1, static_cast<int>(ev) - 1);
                    selfAlias = tp.intersects(fp) || tp.intersects(dp);
                    ++m_stats.aliasChecks;
                }
                if (targetsOverlap)
                    targetsOverlap = fp.intersects(dp);
            }
            const bool alone = selfAlias || targetsOverlap;
            const uint64_t targetKey = static_cast<uint64_t>(ctx.frame.fbp) | (static_cast<uint64_t>(ctx.frame.fbw) << 12) |
                                       (static_cast<uint64_t>(ctx.frame.psm) << 20) |
                                       (depthUsed ? ((static_cast<uint64_t>(ctx.zbuf.zbp) << 28) |
                                                     (static_cast<uint64_t>(ctx.zbuf.psm) << 40) | (1ull << 50))
                                                  : 0ull);
            if (!m_prims.empty())
            {
                FlushReason reason = FR_COUNT;
                if (alone)
                    reason = FR_ALONE_BEFORE;
                else if (m_pendingAlone)
                    reason = FR_ALONE_AFTER;
                else if (targetKey != m_targetKey)
                    reason = FR_TARGET;
                else if (m_pendWrite.anyIn(texture))
                    reason = FR_READS_PENDING_WRITE;
                else if (m_pendRead.anyIn(frame) || m_pendRead.anyIn(depth))
                    reason = FR_WRITES_PENDING_READ;
                else if (m_prims.size() >= kMaxBatchPrims)
                    reason = FR_FULL;
                if (reason != FR_COUNT)
                    FlushFor(reason);
            }
            const size_t before = m_prims.size();
            const uint32_t stateIndex = AddState(st, selfAlias, clut, clutKey, texture);
            switch (st.prim.type)
            {
            case GS_PRIM_SPRITE:
                SetupSprite(batch, stateIndex);
                break;
            case GS_PRIM_TRIANGLE:
            case GS_PRIM_TRISTRIP:
            case GS_PRIM_TRIFAN:
                SetupTriangle(batch, stateIndex);
                break;
            case GS_PRIM_LINE:
            case GS_PRIM_LINESTRIP:
                SetupLine(batch, stateIndex);
                break;
            case GS_PRIM_POINT:
                SetupPoint(batch.vertices[0], st, stateIndex);
                break;
            default:
                break;
            }
            if (m_prims.size() == before)
                return;
            m_targetKey = targetKey;
            m_target = {ctx.frame.fbp << 5, std::max<uint32_t>(ctx.frame.fbw, 1u), ctx.frame.psm, ctx.zbuf.zbp << 5, ctx.zbuf.psm,
                        depthUsed && !(ztest == 1u && ctx.zbuf.zmask)};
            m_pendWrite.set(frame);
            m_pendWrite.set(depth);
            m_pendRead.set(texture);
            if (selfAlias)
            {
                m_useCopy = true;
                m_copyPages.set(texture);
            }
            m_pendingAlone = alone;
            ++m_stats.prims;
            if (alone)
                FlushFor(FR_ALONE_AFTER);
        }

        void AddClear(uint32_t fbp, uint32_t fbw, uint32_t psm, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                      uint32_t value, uint32_t mask, Span frame) override
        {
            const uint64_t targetKey = static_cast<uint64_t>(fbp >> 5) | (static_cast<uint64_t>(fbw) << 12) |
                                       (static_cast<uint64_t>(psm) << 20) | (1ull << 62);
            if (!m_prims.empty() && (m_pendingAlone || targetKey != m_targetKey || m_pendRead.anyIn(frame) ||
                                     m_prims.size() >= kMaxBatchPrims))
                FlushFor(m_pendingAlone ? FR_ALONE_AFTER : FR_TARGET);
            GpuState s{};
            s.fbp = fbp;
            s.fbw = std::max<uint32_t>(fbw, 1u);
            s.fpsm = psm;
            s.clutBase = 0xFFFFFFFFu;
            s.snap = 0xFFFFFFFFu;
            const uint32_t stateIndex = PushState(s, {});
            GpuPrim p{};
            p.kind = KIND_CLEAR | (stateIndex << 4);
            p.rgba2 = value;
            p.z0hi = mask;
            if (!PushPrim(p, static_cast<int>(x0), static_cast<int>(y0), static_cast<int>(x1), static_cast<int>(y1)))
                return;
            m_targetKey = targetKey;
            m_target = {fbp, std::max<uint32_t>(fbw, 1u), psm, 0u, 0u, false};
            m_pendWrite.set(frame);
            m_pendingAlone = false;
            ++m_stats.clears;
        }

        void Flush() override
        {
            FlushFor(FR_SYNC);
        }

        void FlushFor(FlushReason reason)
        {
            if (m_prims.empty())
                return;
            ++m_stats.flushReasons[reason];
            const auto flushStart = std::chrono::steady_clock::now();
            struct FlushTimer
            {
                Stats &stats;
                std::chrono::steady_clock::time_point start;
                ~FlushTimer()
                {
                    stats.flushNs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                               std::chrono::steady_clock::now() - start)
                                                               .count());
                }
            } flushTimer{m_stats, flushStart};
            PushCpuDirty();
            // Primitives and their bounds share the cursor of their rings (same element counts).
            const size_t primAt = Upload(m_primBuf, m_prims.data(), m_prims.size());
            const size_t bbAt = Upload(m_bbBuf, m_bbs.data(), m_bbs.size() / 4u);
            const size_t stateAt = Upload(m_stateBuf, m_states.data(), m_states.size());
            const size_t clutAt = m_cluts.empty() ? 0u : Upload(m_clutBuf, m_cluts.data(), m_cluts.size());
            const size_t snapAt = m_snaps.empty() ? 0u : Upload(m_snapBuf, m_snaps.data(), m_snaps.size());
            if (primAt == SIZE_MAX || bbAt == SIZE_MAX || stateAt == SIZE_MAX || clutAt == SIZE_MAX || snapAt == SIZE_MAX || primAt != bbAt)
            {
                std::fprintf(stderr, "[gsgpu] buffer upload failed, batch dropped\n");
                m_primBuf.cursor = m_bbBuf.cursor = 0;
                DropPending();
                return;
            }
            if (m_useCopy)
            {
                ID3D11UnorderedAccessView *nullUav = nullptr;
                ID3D11ShaderResourceView *nullSrv = nullptr;
                m_ctx->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);
                m_ctx->CSSetShaderResources(0, 1, &nullSrv);
                m_bindingsDirty = true;
                // Only the pages the self-sampling primitives read.
                m_copyPages.forRuns([&](uint32_t first, uint32_t count)
                                    {
                    D3D11_BOX box{};
                    box.left = first * kPageSize;
                    box.right = (first + count) * kPageSize;
                    box.bottom = 1;
                    box.back = 1;
                    m_ctx->CopySubresourceRegion(m_copy, 0, first * kPageSize, 0, 0, m_vramBuf, 0, &box); });
                ++m_stats.copies;
            }
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(m_ctx->Map(m_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
            {
                const uint32_t params[8] = {static_cast<uint32_t>(m_prims.size()), static_cast<uint32_t>(m_ux0),
                                            static_cast<uint32_t>(m_uy0), m_useCopy ? 1u : 0u,
                                            static_cast<uint32_t>(primAt), static_cast<uint32_t>(stateAt),
                                            static_cast<uint32_t>(clutAt), static_cast<uint32_t>(snapAt)};
                std::memcpy(mapped.pData, params, sizeof(params));
                m_ctx->Unmap(m_cb, 0);
            }
            if (m_bindingsDirty)
            {
                m_ctx->CSSetShader(m_cs, nullptr, 0);
                m_ctx->CSSetUnorderedAccessViews(0, 1, &m_vramUav, nullptr);
                ID3D11ShaderResourceView *srvs[7] = {m_copySrv, m_primBuf.srv, m_bbBuf.srv, m_stateBuf.srv,
                                                     m_clutBuf.srv ? m_clutBuf.srv : m_swzSrv, m_swzSrv,
                                                     m_snapBuf.srv ? m_snapBuf.srv : m_swzSrv};
                m_ctx->CSSetShaderResources(0, 7, srvs);
                m_ctx->CSSetConstantBuffers(0, 1, &m_cb);
                m_bindingsDirty = (m_clutBuf.srv == nullptr) || (m_snapBuf.srv == nullptr);
            }
            const UINT gx = static_cast<UINT>((m_ux1 - m_ux0) / 16 + 1);
            const UINT gy = static_cast<UINT>((m_uy1 - m_uy0) / 16 + 1);
            m_ctx->Dispatch(gx, gy, 1);
            ++m_stats.dispatches;
            m_stats.groups += static_cast<uint64_t>(gx) * gy;
            m_stats.batchPrims += m_prims.size();
            // The batch can only have written pages under its bounds: CLUTs and textures kept beside the
            // drawn area stay readable without a readback.
            Pages written;
            addRectPages(written, m_target.fbp, m_target.fbw, m_target.fpsm, m_ux0, m_uy0, m_ux1, m_uy1);
            if (m_target.depthWritten || (m_targetKey >> 50 & 1u))
                addRectPages(written, m_target.zbp, m_target.fbw, m_target.zpsm, m_ux0, m_uy0, m_ux1, m_uy1);
            m_gpuDirty.add(written);
            DropPending();
        }

        bool BeforeCpuRead(Span pages) override
        {
            if (m_pendWrite.anyIn(pages))
                FlushFor(FR_CPU_READ);
            const Pages need = m_gpuDirty.within(pages);
            if (!need.any())
                return false;
            ++m_stats.readbackCause[0];
            if (statsEnabled() && m_readLogs < 40u)
            {
                ++m_readLogs;
                std::fprintf(stderr, "[gsgpu] cpu read of drawn pages %u+%u (target fbp=%u zbp=%u)\n", pages.first, pages.count,
                             m_target.fbp >> 5, m_target.zbp >> 5);
            }
            Readback(need);
            return true;
        }

        bool BeforeCpuWrite(Span pages) override
        {
            if (m_pendWrite.anyIn(pages) || m_pendRead.anyIn(pages))
            {
                const bool hitWrite = m_pendWrite.anyIn(pages);
                const bool hitRead = m_pendRead.anyIn(pages);
                if (!hitWrite && hitRead && pages.count == 1u && !m_useCopy && m_vram &&
                    !m_gpuDirty.within(pages).any() && (m_snaps.size() / (kPageSize / 4u)) < 256u)
                {
                    const uint32_t p = pages.first % kPageCount;
                    const size_t scanFrom = m_snapScanStart[p];
                    bool canSnap = true;
                    bool anyRef = false;
                    for (size_t i = scanFrom; i < m_states.size(); ++i)
                    {
                        if (m_stateTexSpan[i].count != 0u &&
                            ((p + kPageCount - m_stateTexSpan[i].first) % kPageCount) < m_stateTexSpan[i].count)
                        {
                            anyRef = true;
                            if (m_states[i].snap != 0xFFFFFFFFu)
                            {
                                canSnap = false;
                                break;
                            }
                        }
                    }
                    if (canSnap)
                    {
                        if (anyRef)
                        {
                            const uint32_t slot = static_cast<uint32_t>(m_snaps.size() / (kPageSize / 4u));
                            const size_t oldSz = m_snaps.size();
                            m_snaps.resize(oldSz + (kPageSize / 4u));
                            std::memcpy(m_snaps.data() + oldSz, m_vram + p * kPageSize, kPageSize);
                            const uint32_t tag = (p << 16) | slot;
                            for (size_t i = scanFrom; i < m_states.size(); ++i)
                            {
                                if (m_stateTexSpan[i].count != 0u &&
                                    ((p + kPageCount - m_stateTexSpan[i].first) % kPageCount) < m_stateTexSpan[i].count)
                                {
                                    m_states[i].snap = tag;
                                }
                            }
                            ++m_stats.cpuWriteSnaps;
                        }
                        m_snapScanStart[p] = m_states.size();
                        m_cpuDirty.set(pages);
                        return false;
                    }
                }
                if (statsEnabled())
                {
                    if (hitWrite)
                        ++m_stats.cpuWriteHitWrite;
                    if (hitRead)
                        ++m_stats.cpuWriteHitRead;
                    const uint32_t end = std::min<uint32_t>(pages.first + pages.count, kPageCount);
                    for (uint32_t p = pages.first; p < end; ++p)
                        ++m_stats.cpuWritePage[p];
                }
                FlushFor(FR_CPU_WRITE);
            }
            bool readBack = false;
            const Pages need = m_gpuDirty.within(pages);
            if (need.any())
            {
                ++m_stats.readbackCause[1];
                Readback(need);
                readBack = true;
            }
            m_cpuDirty.set(pages);
            return readBack;
        }

        bool SyncAll() override
        {
            Flush();
            if (!m_gpuDirty.any())
                return false;
            ++m_stats.readbackCause[2];
            Readback(m_gpuDirty);
            return true;
        }

        void BeginCapture() override
        {
            FlushFor(FR_SYNC);
            PushCpuDirty();
            m_capIndex ^= 1u;
            m_ctx->CopyResource(m_capStaging[m_capIndex], m_vramBuf);
            m_capValid[m_capIndex] = true;
        }

        bool ResolveCapture(uint8_t *dst) override
        {
            if (!m_capValid[m_capIndex])
                return false;
            const auto t0 = std::chrono::steady_clock::now();
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_capStaging[m_capIndex], 0, D3D11_MAP_READ, 0, &m)))
                return false;
            std::memcpy(dst, m.pData, kVramSize);
            m_ctx->Unmap(m_capStaging[m_capIndex], 0);
            m_stats.captureNs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            ++m_stats.captures;
            return true;
        }

        void PrintStatsIfDue() override
        {
            if (!statsEnabled())
                return;
            const auto now = std::chrono::steady_clock::now();
            const double secs = std::chrono::duration<double>(now - m_lastStats).count();
            if (secs < 5.0)
                return;
            m_lastStats = now;
            std::fprintf(stderr,
                         "[gsgpu] %.1fs: prims=%llu clears=%llu dispatches=%llu (avg %.0f prims, %.0f groups) copies=%llu "
                         "pushes=%llu (%.1f MB) readbacks=%llu (%.1f MB, %.1f ms)\n",
                         secs, (unsigned long long)m_stats.prims, (unsigned long long)m_stats.clears,
                         (unsigned long long)m_stats.dispatches,
                         m_stats.dispatches ? double(m_stats.batchPrims) / double(m_stats.dispatches) : 0.0,
                         m_stats.dispatches ? double(m_stats.groups) / double(m_stats.dispatches) : 0.0,
                         (unsigned long long)m_stats.copies, (unsigned long long)m_stats.pushes,
                         double(m_stats.pushBytes) / 1048576.0, (unsigned long long)m_stats.readbacks,
                         double(m_stats.readbackBytes) / 1048576.0, double(m_stats.readbackNs) / 1.0e6);
            std::fprintf(stderr, "[gsgpu] aliasChecks=%llu captures=%llu (resolve %.1f ms) flush cpu %.1f ms (push %.1f ms); reasons:",
                         (unsigned long long)m_stats.aliasChecks, (unsigned long long)m_stats.captures, double(m_stats.captureNs) / 1.0e6, double(m_stats.flushNs) / 1.0e6,
                         double(m_stats.pushNs) / 1.0e6);
            for (uint32_t i = 0; i < FR_COUNT; ++i)
                std::fprintf(stderr, " %s=%llu", kFlushReasonNames[i], (unsigned long long)m_stats.flushReasons[i]);
            std::fprintf(stderr, "; readbacks read=%llu write=%llu syncAll=%llu\n", (unsigned long long)m_stats.readbackCause[0],
                         (unsigned long long)m_stats.readbackCause[1], (unsigned long long)m_stats.readbackCause[2]);
            if (m_stats.cpuWriteHitRead || m_stats.cpuWriteHitWrite || m_stats.cpuWriteSnaps)
            {
                std::fprintf(stderr, "[gsgpu] cpuWriteFlush snaps=%llu hitRead=%llu hitWrite=%llu topPages:",
                             (unsigned long long)m_stats.cpuWriteSnaps,
                             (unsigned long long)m_stats.cpuWriteHitRead, (unsigned long long)m_stats.cpuWriteHitWrite);
                for (int k = 0; k < 6; ++k)
                {
                    uint32_t bestP = 0, bestC = 0;
                    for (uint32_t p = 0; p < kPageCount; ++p)
                        if (m_stats.cpuWritePage[p] > bestC)
                            bestC = m_stats.cpuWritePage[p], bestP = p;
                    if (!bestC)
                        break;
                    std::fprintf(stderr, " p%u=%u", bestP, bestC);
                    m_stats.cpuWritePage[bestP] = 0;
                }
                std::fprintf(stderr, "\n");
            }
            m_stats = {};
        }

    private:
        struct DynBuf
        {
            ID3D11Buffer *buf = nullptr;
            ID3D11ShaderResourceView *srv = nullptr;
            size_t capacity = 0; // elements
            size_t cursor = 0;   // next free element
            uint32_t stride = 0;
        };

        struct Stats
        {
            uint64_t prims = 0, clears = 0, dispatches = 0, groups = 0, batchPrims = 0, copies = 0;
            uint64_t pushes = 0, pushBytes = 0, readbacks = 0, readbackBytes = 0, readbackNs = 0;
            uint64_t flushNs = 0, pushNs = 0, captureNs = 0, captures = 0, aliasChecks = 0;
            uint64_t flushReasons[FR_COUNT] = {};
            uint64_t readbackCause[3] = {};
            uint64_t cpuWriteHitRead = 0, cpuWriteHitWrite = 0, cpuWriteSnaps = 0;
            uint32_t cpuWritePage[kPageCount] = {};
        };

        // Appends to a ring: NO_OVERWRITE while it fits (no driver renaming), DISCARD when it wraps.
        // Returns the element offset of the data, or SIZE_MAX on failure.
        size_t Upload(DynBuf &b, const void *data, size_t count)
        {
            if (!m_noOverwriteSrv)
                b.cursor = 0;
            bool wrap = false;
            if (count > b.capacity)
            {
                wrap = true;
                safeRelease(b.srv);
                safeRelease(b.buf);
                size_t cap = std::max<size_t>(b.capacity * 2u, 65536u);
                while (cap < count)
                    cap *= 2u;
                D3D11_BUFFER_DESC d{};
                d.ByteWidth = static_cast<UINT>(cap * b.stride);
                d.Usage = D3D11_USAGE_DYNAMIC;
                d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                d.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
                d.StructureByteStride = b.stride;
                if (FAILED(m_dev->CreateBuffer(&d, nullptr, &b.buf)) || FAILED(m_dev->CreateShaderResourceView(b.buf, nullptr, &b.srv)))
                {
                    safeRelease(b.srv);
                    safeRelease(b.buf);
                    b.capacity = 0;
                    return SIZE_MAX;
                }
                b.capacity = cap;
                m_bindingsDirty = true;
            }
            if (b.cursor + count > b.capacity)
                wrap = true;
            if (wrap)
                b.cursor = 0;
            D3D11_MAPPED_SUBRESOURCE m{};
            const D3D11_MAP mode = (wrap || !m_noOverwriteSrv) ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE;
            if (FAILED(m_ctx->Map(b.buf, 0, mode, 0, &m)))
                return SIZE_MAX;
            const size_t at = b.cursor;
            if (data)
                std::memcpy(static_cast<uint8_t *>(m.pData) + at * b.stride, data, count * b.stride);
            m_ctx->Unmap(b.buf, 0);
            b.cursor += count;
            return at;
        }

        void DropPending()
        {
            m_prims.clear();
            m_bbs.clear();
            m_states.clear();
            m_stateTexSpan.clear();
            m_cluts.clear();
            m_snaps.clear();
            std::fill_n(m_snapScanStart, kPageCount, size_t(0));
            m_hasClut = false;
            m_pendWrite.clear();
            m_pendRead.clear();
            m_useCopy = false;
            m_copyPages.clear();
            m_pendingAlone = false;
            m_ux0 = m_uy0 = INT32_MAX;
            m_ux1 = m_uy1 = INT32_MIN;
        }

        void PushCpuDirty()
        {
            if (!m_cpuDirty.any() || !m_vram)
                return;
            const auto pushStart = std::chrono::steady_clock::now();
            m_cpuDirty.forRuns([&](uint32_t first, uint32_t count)
                               {
                const uint32_t byteSize = count * kPageSize;
                if (m_uploadRing && byteSize <= kVramSize)
                {
                    D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
                    if (m_uploadCursor + byteSize > kVramSize)
                    {
                        m_uploadCursor = 0;
                        mapType = D3D11_MAP_WRITE_DISCARD;
                    }
                    D3D11_MAPPED_SUBRESOURCE mapped{};
                    if (SUCCEEDED(m_ctx->Map(m_uploadRing, 0, mapType, 0, &mapped)))
                    {
                        std::memcpy(static_cast<uint8_t *>(mapped.pData) + m_uploadCursor, m_vram + first * kPageSize, byteSize);
                        m_ctx->Unmap(m_uploadRing, 0);
                        D3D11_BOX srcBox{};
                        srcBox.left = m_uploadCursor;
                        srcBox.right = m_uploadCursor + byteSize;
                        srcBox.top = 0;
                        srcBox.bottom = 1;
                        srcBox.front = 0;
                        srcBox.back = 1;
                        m_ctx->CopySubresourceRegion(m_vramBuf, 0, first * kPageSize, 0, 0, m_uploadRing, 0, &srcBox);
                        m_uploadCursor += byteSize;
                        ++m_stats.pushes;
                        m_stats.pushBytes += byteSize;
                        return;
                    }
                }
                D3D11_BOX box{};
                box.left = first * kPageSize;
                box.right = (first + count) * kPageSize;
                box.top = 0;
                box.bottom = 1;
                box.front = 0;
                box.back = 1;
                m_ctx->UpdateSubresource(m_vramBuf, 0, &box, m_vram + first * kPageSize, 0, 0);
                ++m_stats.pushes;
                m_stats.pushBytes += static_cast<uint64_t>(count) * kPageSize; });
            m_cpuDirty.clear();
            m_stats.pushNs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - pushStart).count());
        }

        void Readback(const Pages &pages)
        {
            if (!m_vram)
                return;
            const auto t0 = std::chrono::steady_clock::now();
            pages.forRuns([&](uint32_t first, uint32_t count)
                          {
                D3D11_BOX box{};
                box.left = first * kPageSize;
                box.right = (first + count) * kPageSize;
                box.top = 0;
                box.bottom = 1;
                box.front = 0;
                box.back = 1;
                m_ctx->CopySubresourceRegion(m_staging, 0, first * kPageSize, 0, 0, m_vramBuf, 0, &box); });
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(m_ctx->Map(m_staging, 0, D3D11_MAP_READ, 0, &m)))
            {
                const uint8_t *src = static_cast<const uint8_t *>(m.pData);
                pages.forRuns([&](uint32_t first, uint32_t count)
                              { std::memcpy(m_vram + first * kPageSize, src + first * kPageSize, static_cast<size_t>(count) * kPageSize); });
                m_ctx->Unmap(m_staging, 0);
            }
            m_gpuDirty.remove(pages);
            ++m_stats.readbacks;
            m_stats.readbackBytes += static_cast<uint64_t>(pages.count()) * kPageSize;
            m_stats.readbackNs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
        }

        uint32_t PushState(const GpuState &s, Span texSpan)
        {
            if (!m_states.empty() && std::memcmp(&m_states.back(), &s, sizeof(GpuState)) == 0 &&
                m_stateTexSpan.back().first == texSpan.first && m_stateTexSpan.back().count == texSpan.count)
                return static_cast<uint32_t>(m_states.size() - 1u);
            m_states.push_back(s);
            m_stateTexSpan.push_back(texSpan);
            return static_cast<uint32_t>(m_states.size() - 1u);
        }

        uint32_t AddState(const GSDrawState &st, bool useCopy, const uint32_t *clut, uint64_t clutKey, Span texSpan)
        {
            const GSContext &ctx = st.context;
            GpuState s{};
            s.fbp = ctx.frame.fbp << 5;
            s.fbw = std::max<uint32_t>(ctx.frame.fbw, 1u);
            s.fpsm = ctx.frame.psm;
            s.fbmsk = ctx.frame.fbmsk;
            s.zbp = ctx.zbuf.zbp << 5;
            s.zpsm = ctx.zbuf.psm;
            s.zflags = (ctx.zbuf.zmask ? 1u : 0u) | (static_cast<uint32_t>((ctx.test >> 17) & 3u) << 1);
            s.test = static_cast<uint32_t>(ctx.test);
            s.alpha = static_cast<uint32_t>(ctx.alpha & 0xFFu) | (static_cast<uint32_t>((ctx.alpha >> 32) & 0xFFu) << 8);
            uint32_t flags = 0u;
            if (st.prim.abe)
                flags |= F_ABE;
            if (st.pabe)
                flags |= F_PABE;
            if (st.prim.fge)
                flags |= F_FGE;
            if ((ctx.fba & 1u) != 0u && ctx.frame.psm != GS_PSM_CT24)
                flags |= F_FBA;
            if (st.prim.iip)
                flags |= F_IIP;
            if (((ctx.test >> 14) & 1u) != 0u &&
                (ctx.frame.psm == GS_PSM_CT32 || ctx.frame.psm == GS_PSM_CT16 || ctx.frame.psm == GS_PSM_CT16S))
                flags |= F_DATE;
            s.fog = static_cast<uint32_t>(st.fogR) | (static_cast<uint32_t>(st.fogG) << 8) | (static_cast<uint32_t>(st.fogB) << 16);
            s.sc0 = static_cast<uint32_t>(ctx.scissor.x0) | (static_cast<uint32_t>(ctx.scissor.y0) << 16);
            s.sc1 = static_cast<uint32_t>(ctx.scissor.x1) | (static_cast<uint32_t>(ctx.scissor.y1) << 16);
            s.clutBase = 0xFFFFFFFFu;
            if (st.prim.tme)
            {
                const GSTex0Reg &tex = ctx.tex0;
                flags |= F_TME;
                if (st.prim.fst)
                    flags |= F_FST;
                if (st.linearFilter)
                    flags |= F_LIN;
                if (useCopy)
                    flags |= F_COPY;
                const uint64_t clamp = ctx.clamp;
                const uint64_t tex1 = ctx.tex1;
                const uint32_t mxl = static_cast<uint32_t>(std::min<uint64_t>((tex1 >> 2) & 0x7u, 6u));
                const uint32_t mmin = static_cast<uint32_t>((tex1 >> 6) & 0x7u);
                s.tex = static_cast<uint32_t>(tex.psm) | (static_cast<uint32_t>(tex.tfx & 3u) << 8) |
                        (static_cast<uint32_t>(tex.tcc ? 1u : 0u) << 10) | (static_cast<uint32_t>(clamp & 3u) << 12) |
                        (static_cast<uint32_t>((clamp >> 2) & 3u) << 14) | (mxl << 16) | (mmin << 20);
                s.tbp0 = tex.tbp0;
                s.tbw = tex.tbw;
                s.texW = std::max<uint32_t>(st.textureWidth, 1u);
                s.texH = std::max<uint32_t>(st.textureHeight, 1u);
                s.regU = static_cast<uint32_t>((clamp >> 4) & 0x3FFu) | (static_cast<uint32_t>((clamp >> 14) & 0x3FFu) << 16);
                s.regV = static_cast<uint32_t>((clamp >> 24) & 0x3FFu) | (static_cast<uint32_t>((clamp >> 34) & 0x3FFu) << 16);
                s.texa = static_cast<uint32_t>(st.texa.ta0) | (static_cast<uint32_t>(st.texa.ta1) << 8) | (st.texa.aem ? (1u << 16) : 0u);
                if ((tex1 & 1u) != 0u)
                    flags |= F_LCM;
                if (((tex1 >> 5) & 1u) != 0u)
                    flags |= F_MMAG;
                s.lodScale = static_cast<float>(1u << ((tex1 >> 19) & 0x3u));
                int32_t k = static_cast<int32_t>((tex1 >> 32) & 0xFFFu);
                if (k & 0x800)
                    k -= 0x1000;
                s.lodK = static_cast<float>(k) / 16.0f;
                if (mxl > 0u && mmin >= 2u && mmin <= 5u)
                {
                    flags |= F_MIP;
                    uint32_t levelTbp[7] = {tex.tbp0};
                    uint32_t levelTbw[7] = {tex.tbw};
                    if (((tex1 >> 9) & 1u) != 0u)
                    {
                        uint32_t bpp = 32u;
                        switch (tex.psm)
                        {
                        case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S: bpp = 16u; break;
                        case GS_PSM_T8: case GS_PSM_T8H: bpp = 8u; break;
                        case GS_PSM_T4: case GS_PSM_T4HL: case GS_PSM_T4HH: bpp = 4u; break;
                        default: break;
                        }
                        uint32_t bp = tex.tbp0, bw = std::max<uint32_t>(tex.tbw, 1u);
                        uint32_t w = s.texW, h = s.texH;
                        for (int i = 1; i <= 3; ++i)
                        {
                            bp += std::max<uint32_t>((w * h * bpp / 8u) / 256u, 1u);
                            bw = std::max<uint32_t>(bw / 2u, 1u);
                            w = std::max<uint32_t>(w / 2u, 1u);
                            h = std::max<uint32_t>(h / 2u, 1u);
                            levelTbp[i] = bp;
                            levelTbw[i] = bw;
                        }
                    }
                    else
                    {
                        for (int i = 0; i < 3; ++i)
                        {
                            levelTbp[1 + i] = static_cast<uint32_t>((ctx.miptbp1 >> (20 * i)) & 0x3FFFu);
                            levelTbw[1 + i] = static_cast<uint32_t>((ctx.miptbp1 >> (20 * i + 14)) & 0x3Fu);
                        }
                    }
                    for (int i = 0; i < 3; ++i)
                    {
                        levelTbp[4 + i] = static_cast<uint32_t>((ctx.miptbp2 >> (20 * i)) & 0x3FFFu);
                        levelTbw[4 + i] = static_cast<uint32_t>((ctx.miptbp2 >> (20 * i + 14)) & 0x3Fu);
                    }
                    for (int i = 0; i < 7; ++i)
                        s.lv[i] = levelTbp[i] | (levelTbw[i] << 16);
                }
                if (clut && isIndexed(tex.psm))
                {
                    if (!m_hasClut || clutKey != m_lastClutKey)
                    {
                        m_clutOffset = static_cast<uint32_t>(m_cluts.size());
                        m_cluts.insert(m_cluts.end(), clut, clut + 256);
                        m_lastClutKey = clutKey;
                        m_hasClut = true;
                    }
                    s.clutBase = m_clutOffset;
                }
            }
            s.flags = flags;
            s.snap = 0xFFFFFFFFu;
            return PushState(s, texSpan);
        }

        bool PushPrim(GpuPrim &p, int x0, int y0, int x1, int y1)
        {
            x0 = std::max(x0, 0);
            y0 = std::max(y0, 0);
            x1 = std::min(x1, 2047);
            y1 = std::min(y1, 2047);
            if (x0 > x1 || y0 > y1)
                return false;
            p.bb[0] = x0;
            p.bb[1] = y0;
            p.bb[2] = x1;
            p.bb[3] = y1;
            m_prims.push_back(p);
            m_bbs.insert(m_bbs.end(), {x0, y0, x1, y1});
            m_ux0 = std::min(m_ux0, x0);
            m_uy0 = std::min(m_uy0, y0);
            m_ux1 = std::max(m_ux1, x1);
            m_uy1 = std::max(m_uy1, y1);
            return true;
        }

        void SetupPoint(const GSVertex &v, const GSDrawState &st, uint32_t stateIndex)
        {
            const GSContext &ctx = st.context;
            const int px = static_cast<int>(v.x) - (ctx.xyoffset.ofx >> 4);
            const int py = static_cast<int>(v.y) - (ctx.xyoffset.ofy >> 4);
            EmitPoint(px, py, static_cast<uint32_t>(v.z), packRgba(v), v.fog, ctx, stateIndex);
        }

        void EmitPoint(int x, int y, uint32_t z, uint32_t rgba, uint8_t fog, const GSContext &ctx, uint32_t stateIndex)
        {
            if (x < ctx.scissor.x0 || x > ctx.scissor.x1 || y < ctx.scissor.y0 || y > ctx.scissor.y1)
                return;
            GpuPrim p{};
            p.kind = KIND_POINT | (stateIndex << 4);
            p.rgba2 = rgba;
            p.fog = static_cast<uint32_t>(fog) << 16;
            p.z0lo = z;
            PushPrim(p, x, y, x, y);
        }

        // GSCpuBackend::DrawLine, pixel by pixel.
        void SetupLine(const GSPrimitiveBatch &batch, uint32_t stateIndex)
        {
            const GSDrawState &state = batch.state;
            const GSVertex &v0 = batch.vertices[0];
            const GSVertex &v1 = batch.vertices[1];
            const GSContext &ctx = state.context;
            const int ofx = ctx.xyoffset.ofx >> 4;
            const int ofy = ctx.xyoffset.ofy >> 4;
            int x0 = static_cast<int>(v0.x) - ofx;
            int y0 = static_cast<int>(v0.y) - ofy;
            const int x1 = static_cast<int>(v1.x) - ofx;
            const int y1 = static_cast<int>(v1.y) - ofy;
            const int dx = std::abs(x1 - x0);
            const int dy = -std::abs(y1 - y0);
            const int sx = (x0 < x1) ? 1 : -1;
            const int sy = (y0 < y1) ? 1 : -1;
            int err = dx + dy;
            int totalSteps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
            if (totalSteps == 0)
                totalSteps = 1;
            int step = 0;
            for (int guard = 0; guard < 8192; ++guard)
            {
                const float t = static_cast<float>(step) / static_cast<float>(totalSteps);
                uint8_t r, g, b, a;
                auto lerp8 = [&](uint8_t c0, uint8_t c1) -> uint8_t
                { return static_cast<uint8_t>(std::clamp(static_cast<int>(c0 + (c1 - c0) * t), 0, 255)); };
                if (state.prim.iip)
                {
                    r = lerp8(v0.r, v1.r);
                    g = lerp8(v0.g, v1.g);
                    b = lerp8(v0.b, v1.b);
                    a = lerp8(v0.a, v1.a);
                }
                else
                {
                    r = v1.r;
                    g = v1.g;
                    b = v1.b;
                    a = v1.a;
                }
                const double z = v0.z + (v1.z - v0.z) * t;
                const uint8_t fog = lerp8(v0.fog, v1.fog);
                const uint32_t rgba = static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8) | (static_cast<uint32_t>(b) << 16) |
                                      (static_cast<uint32_t>(a) << 24);
                EmitPoint(x0, y0, static_cast<uint32_t>(z), rgba, fog, ctx, stateIndex);
                if (x0 == x1 && y0 == y1)
                    break;
                const int e2 = 2 * err;
                if (e2 >= dy)
                {
                    err += dy;
                    x0 += sx;
                }
                if (e2 <= dx)
                {
                    err += dx;
                    y0 += sy;
                }
                ++step;
            }
        }

        // GSCpuBackend::DrawSprite up to the pixel loop.
        void SetupSprite(const GSPrimitiveBatch &batch, uint32_t stateIndex)
        {
            const GSDrawState &state = batch.state;
            const GSVertex &v0 = batch.vertices[0];
            const GSVertex &v1 = batch.vertices[1];
            const GSContext &ctx = state.context;
            const int ofx = ctx.xyoffset.ofx >> 4;
            const int ofy = ctx.xyoffset.ofy >> 4;
            int x0 = static_cast<int>(v0.x) - ofx;
            int y0 = static_cast<int>(v0.y) - ofy;
            int x1 = static_cast<int>(v1.x) - ofx;
            int y1 = static_cast<int>(v1.y) - ofy;
            if (x0 > x1)
                std::swap(x0, x1);
            if (y0 > y1)
                std::swap(y0, y1);
            const int spanX = std::max(1, x1 - x0);
            const int spanY = std::max(1, y1 - y0);
            const int ux1 = x0 + spanX - 1;
            const int uy1 = y0 + spanY - 1;
            if (ux1 < ctx.scissor.x0 || x0 > ctx.scissor.x1 || uy1 < ctx.scissor.y0 || y0 > ctx.scissor.y1)
                return;
            GpuPrim p{};
            p.kind = KIND_SPRITE | (stateIndex << 4);
            p.X0 = x0;
            p.Y0 = y0;
            p.fx1 = static_cast<float>(spanX);
            p.fy1 = static_cast<float>(spanY);
            p.rgba2 = packRgba(v1);
            p.fog = static_cast<uint32_t>(v1.fog) << 16;
            p.z0lo = static_cast<uint32_t>(v1.z);
            if (state.prim.tme)
            {
                if (state.prim.fst)
                {
                    p.s0 = static_cast<float>(v0.u >> 4);
                    p.t0 = static_cast<float>(v0.v >> 4);
                    p.s1 = static_cast<float>(v1.u >> 4);
                    p.t1 = static_cast<float>(v1.v >> 4);
                }
                else
                {
                    const float texW = static_cast<float>(state.textureWidth);
                    const float texH = static_cast<float>(state.textureHeight);
                    const float q0 = fabsQ(v0.q);
                    const float q1 = fabsQ(v1.q);
                    p.s0 = (v0.s / q0) * texW;
                    p.t0 = (v0.t / q0) * texH;
                    p.s1 = (v1.s / q1) * texW;
                    p.t1 = (v1.t / q1) * texH;
                }
            }
            PushPrim(p, clampi(x0, ctx.scissor.x0, ctx.scissor.x1), clampi(y0, ctx.scissor.y0, ctx.scissor.y1),
                     clampi(ux1, ctx.scissor.x0, ctx.scissor.x1), clampi(uy1, ctx.scissor.y0, ctx.scissor.y1));
        }

        // GSCpuBackend::DrawTriangle's setup: bounds, the exact 1/16-pixel edge functions and depth weights.
        void SetupTriangle(const GSPrimitiveBatch &batch, uint32_t stateIndex)
        {
            const GSDrawState &state = batch.state;
            const GSVertex &v0 = batch.vertices[0];
            const GSVertex &v1 = batch.vertices[1];
            const GSVertex &v2 = batch.vertices[2];
            const GSContext &ctx = state.context;
            const int ofx = ctx.xyoffset.ofx >> 4;
            const int ofy = ctx.xyoffset.ofy >> 4;
            const float fx0 = v0.x - static_cast<float>(ofx);
            const float fy0 = v0.y - static_cast<float>(ofy);
            const float fx1 = v1.x - static_cast<float>(ofx);
            const float fy1 = v1.y - static_cast<float>(ofy);
            const float fx2 = v2.x - static_cast<float>(ofx);
            const float fy2 = v2.y - static_cast<float>(ofy);
            const int minXu = static_cast<int>(std::floor(std::min({fx0, fx1, fx2})));
            const int maxXu = static_cast<int>(std::ceil(std::max({fx0, fx1, fx2})));
            const int minYu = static_cast<int>(std::floor(std::min({fy0, fy1, fy2})));
            const int maxYu = static_cast<int>(std::ceil(std::max({fy0, fy1, fy2})));
            if (maxXu < ctx.scissor.x0 || minXu > ctx.scissor.x1 || maxYu < ctx.scissor.y0 || minYu > ctx.scissor.y1)
                return;
            const float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
            if (std::fabs(denom) < 0.001f)
                return;
            const int64_t X0 = std::llround(static_cast<double>(fx0) * 16.0), Y0 = std::llround(static_cast<double>(fy0) * 16.0);
            const int64_t X1 = std::llround(static_cast<double>(fx1) * 16.0), Y1 = std::llround(static_cast<double>(fy1) * 16.0);
            const int64_t X2 = std::llround(static_cast<double>(fx2) * 16.0), Y2 = std::llround(static_cast<double>(fy2) * 16.0);
            const int64_t wsgn = denom < 0.0f ? -1 : 1;
            const int64_t EA0 = (Y1 - Y2) * wsgn, EB0 = (X2 - X1) * wsgn;
            const int64_t EA1 = (Y2 - Y0) * wsgn, EB1 = (X0 - X2) * wsgn;
            const int64_t EA2 = (Y0 - Y1) * wsgn, EB2 = (X1 - X0) * wsgn;
            const uint32_t bias0 = (EA0 > 0 || (EA0 == 0 && EB0 > 0)) ? 0u : 1u;
            const uint32_t bias1 = (EA1 > 0 || (EA1 == 0 && EB1 > 0)) ? 0u : 1u;
            const uint32_t bias2 = (EA2 > 0 || (EA2 == 0 && EB2 > 0)) ? 0u : 1u;
            const int64_t edgeSum = EA0 * (X0 - X2) + EB0 * (Y0 - Y2);
            const double invEdgeSum = edgeSum != 0 ? 1.0 / static_cast<double>(edgeSum) : 0.0;

            GpuPrim p{};
            p.kind = KIND_TRIANGLE | (stateIndex << 4);
            p.fx0 = fx0;
            p.fy0 = fy0;
            p.fx1 = fx1;
            p.fy1 = fy1;
            p.fx2 = fx2;
            p.fy2 = fy2;
            p.winding = denom < 0.0f ? -1.0f : 1.0f;
            p.invAbsDenom = 1.0f / std::fabs(denom);
            p.EA0 = static_cast<int32_t>(EA0);
            p.EB0 = static_cast<int32_t>(EB0);
            p.EA1 = static_cast<int32_t>(EA1);
            p.EB1 = static_cast<int32_t>(EB1);
            p.EA2 = static_cast<int32_t>(EA2);
            p.EB2 = static_cast<int32_t>(EB2);
            p.X0 = static_cast<int32_t>(X0);
            p.Y0 = static_cast<int32_t>(Y0);
            p.X2 = static_cast<int32_t>(X2);
            p.Y2 = static_cast<int32_t>(Y2);
            p.bias = bias0 | (bias1 << 1) | (bias2 << 2);
            splitDouble(v0.z, p.z0lo, p.z0hi);
            splitDouble(v1.z, p.z1lo, p.z1hi);
            splitDouble(v2.z, p.z2lo, p.z2hi);
            splitDouble(invEdgeSum, p.ieLo, p.ieHi);
            p.rgba0 = packRgba(v0);
            p.rgba1 = packRgba(v1);
            p.rgba2 = packRgba(v2);
            p.fog = static_cast<uint32_t>(v0.fog) | (static_cast<uint32_t>(v1.fog) << 8) | (static_cast<uint32_t>(v2.fog) << 16);
            p.s0 = v0.s;
            p.t0 = v0.t;
            p.q0 = v0.q;
            p.s1 = v1.s;
            p.t1 = v1.t;
            p.q1 = v1.q;
            p.s2 = v2.s;
            p.t2 = v2.t;
            p.q2 = v2.q;
            p.uv0 = static_cast<uint32_t>(v0.u) | (static_cast<uint32_t>(v0.v) << 16);
            p.uv1 = static_cast<uint32_t>(v1.u) | (static_cast<uint32_t>(v1.v) << 16);
            p.uv2 = static_cast<uint32_t>(v2.u) | (static_cast<uint32_t>(v2.v) << 16);
            PushPrim(p, clampi(minXu, ctx.scissor.x0, ctx.scissor.x1), clampi(minYu, ctx.scissor.y0, ctx.scissor.y1),
                     clampi(maxXu, ctx.scissor.x0, ctx.scissor.x1), clampi(maxYu, ctx.scissor.y0, ctx.scissor.y1));
        }

        ID3D11Device *m_dev = nullptr;
        ID3D11DeviceContext *m_ctx = nullptr;
        ID3D11ComputeShader *m_cs = nullptr;
        ID3D11Buffer *m_vramBuf = nullptr;
        ID3D11UnorderedAccessView *m_vramUav = nullptr;
        ID3D11Buffer *m_copy = nullptr;
        ID3D11ShaderResourceView *m_copySrv = nullptr;
        ID3D11Buffer *m_staging = nullptr;
        ID3D11Buffer *m_capStaging[2] = {};
        uint32_t m_capIndex = 0;
        bool m_capValid[2] = {};
        ID3D11Buffer *m_cb = nullptr;
        ID3D11Buffer *m_uploadRing = nullptr;
        uint32_t m_uploadCursor = 0;
        ID3D11Buffer *m_swzBuf = nullptr;
        ID3D11ShaderResourceView *m_swzSrv = nullptr;
        DynBuf m_primBuf, m_bbBuf, m_stateBuf, m_clutBuf, m_snapBuf;

        uint8_t *m_vram = nullptr;
        Pages m_gpuDirty, m_cpuDirty, m_pendWrite, m_pendRead;
        std::vector<GpuPrim> m_prims;
        std::vector<int32_t> m_bbs;
        std::vector<GpuState> m_states;
        std::vector<Span> m_stateTexSpan;
        std::vector<uint32_t> m_cluts;
        std::vector<uint32_t> m_snaps;
        size_t m_snapScanStart[kPageCount] = {};
        uint64_t m_lastClutKey = 0;
        uint32_t m_clutOffset = 0;
        bool m_hasClut = false;
        uint64_t m_targetKey = 0;
        struct Target
        {
            uint32_t fbp, fbw, fpsm, zbp, zpsm;
            bool depthWritten;
        } m_target{};
        bool m_useCopy = false;
        uint32_t m_readLogs = 0;
        Pages m_copyPages;
        bool m_bindingsDirty = true;
        bool m_noOverwriteSrv = false;
        bool m_pendingAlone = false;
        int m_ux0 = INT32_MAX, m_uy0 = INT32_MAX, m_ux1 = INT32_MIN, m_uy1 = INT32_MIN;
        Stats m_stats;
        std::chrono::steady_clock::time_point m_lastStats;
    };
}

std::unique_ptr<GSGpuRaster> GSGpuRaster::Create(uint8_t *vram, std::string &error)
{
    auto raster = std::make_unique<D3D11Raster>();
    if (!raster->Init(vram, error))
        return nullptr;
    return raster;
}

#endif

extern std::atomic<int64_t> g_ps2xTickAt[16]; // EeScheduler.cpp
extern std::atomic<uint64_t> g_ps2xTicks;
extern std::atomic<long long> g_ps2xPauseLiveMs; // ps2_options_graphics.inl
extern std::atomic<bool> g_ps2xPausePage;
#include "gs_hw_renderer.inl"
