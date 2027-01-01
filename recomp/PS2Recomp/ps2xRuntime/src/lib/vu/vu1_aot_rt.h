// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Runtime support for natively translated VU1 microprograms (see recomp/vu1aot/vu1aot.py).
// Semantics mirror the VU1 interpreter's fast path; Q/P/MAC/CLIP keep their latencies
// against a cycle counter that the generated code advances with statically computed stalls.
#pragma once

#include "runtime/ps2_vu1.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
#include <limits>
#include <vector>

struct VU1AotCtx
{
    VU1State *st = nullptr;
    uint8_t *data = nullptr;
    VU1Interpreter *vu = nullptr;
    uint64_t cyc = 0;
    bool entered = false;

    // FDIV (Q)
    bool qPend = false;
    uint64_t qReady = 0;
    float qVal = 0.0f;
    uint32_t qDi = 0;

    // EFU (P)
    bool pPend = false;
    uint64_t pReady = 0;
    float pVal = 0.0f;
    uint64_t efuFree = 0;

    // MAC/status flag pipeline (FIFO, issue order == ready order)
    static constexpr uint32_t kRing = 16;
    uint32_t fHead = 0, fCount = 0;
    uint64_t fReady[kRing]{};
    uint32_t fMac[kRing]{}, fStat[kRing]{};

    // CLIP flag pipeline
    uint32_t cHead = 0, cCount = 0;
    uint64_t cReady[kRing]{};
    uint32_t cVal[kRing]{};
    uint32_t workingClip = 0;

    // PATH1 (XGKICK) streams one qword every 2 cycles; stores made after the kick can still reach the packet.
    bool kickLive = false;

    std::vector<VU1PairTrace> *trace = nullptr;
};

using VU1AotFn = int (*)(VU1AotCtx &, uint32_t);
struct VU1AotEntry
{
    uint64_t hash;
    VU1AotFn fn;
};
extern const VU1AotEntry g_vu1AotTable[];
extern const size_t g_vu1AotCount;
// One translation per VU1 program in the ELF, keyed by the FNV-1a of the program's own bytes [0, end).
// Used when the whole-image table misses (leftover bytes above the program differ) or hands off.
struct VU1AotProgEntry
{
    uint32_t end;
    uint64_t hash;
    VU1AotFn fn;   // preferred: a hand-tuned whole-image function for the same program, else full
    VU1AotFn full; // generic translation with every static entry
};
extern const VU1AotProgEntry g_vu1AotProgTable[];
extern const size_t g_vu1AotProgCount;

void vu1AotXgkick(VU1Interpreter &vu, uint32_t qword, uint64_t cyc);
// vu1AotXgkick op values besides a start qword address.
static constexpr uint32_t kAotKickSync = 0xFFFFFFFFu;  // advance the transfer up to cycle cyc
static constexpr uint32_t kAotKickDrain = 0xFFFFFFFEu; // finish the transfer
#ifndef VU_AOT_TIMED_KICK
#define VU_KICKSYNC(c) do { } while (0)
#else
#define VU_KICKSYNC(c) do { if ((c).kickLive) vu1AotXgkick(*(c).vu, kAotKickSync, (c).cyc); } while (0)
#endif
void vu1AotTrace(VU1AotCtx &c, uint32_t pc, uint32_t upReg, uint32_t loReg, uint32_t viReg, uint32_t accMask);
void vu1AotPocProbe(VU1AotCtx &c, uint32_t tag);
bool vu1AotTryFast746c(VU1AotCtx &c);
bool vu1AotTryFast746cHdr(VU1AotCtx &c);
void vu1AotPoc59f7Probe(VU1AotCtx &c);
bool vu1AotTryFast59f7(VU1AotCtx &c);
#ifdef VU_AOT_TRACE
#define VU_TRACE(c, ...) do { if ((c).trace) vu1AotTrace((c), __VA_ARGS__); } while (0)
#else
#define VU_TRACE(c, ...) do { } while (0)
#endif

// ---- bit helpers -------------------------------------------------------------
static inline uint32_t bits_u(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
static inline int32_t bits_i(float f) { int32_t i; std::memcpy(&i, &f, 4); return i; }
static inline float i_bits(int32_t i) { float f; std::memcpy(&f, &i, 4); return f; }
static inline float f_bits(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
static inline float ldf(const uint8_t *d, uint32_t a) { float f; std::memcpy(&f, d + a, 4); return f; }
static inline uint32_t ldu(const uint8_t *d, uint32_t a) { uint32_t u; std::memcpy(&u, d + a, 4); return u; }
static inline void stw(uint8_t *d, uint32_t a, uint32_t v) { std::memcpy(d + a, &v, 4); }

// normalizeOperand: denormals -> signed zero, Inf/NaN -> +/-max.
// Native code runs with MXCSR DAZ|FTZ, so denormals already act as signed zero.
// Define VU_AOT_EXACT_INF to also clamp Inf/NaN on every operand/result.
static inline float N(float v)
{
#ifdef VU_AOT_EXACT_INF
    uint32_t b = bits_u(v);
    const uint32_t s = b & 0x80000000u;
    const uint32_t mag = b & 0x7FFFFFFFu;
    return f_bits(s | (mag > 0x7F7FFFFFu ? 0x7F7FFFFFu : mag));
#else
    return v;
#endif
}

// normalizeResult with lane flags (Z=1 S=2 U=4 O=8).
static inline float R(float v, uint32_t &f)
{
    uint32_t b = bits_u(v);
    const uint32_t sign = b & 0x80000000u;
    const uint32_t mag = b & 0x7FFFFFFFu;
    const uint32_t e = (b >> 23) & 0xFFu;
    f = sign ? 0x2u : 0u;
    if (mag == 0u)
        f |= 0x1u;
    else if (e == 0u)
    {
        f |= 0x5u;
        b = sign;
    }
    else if (e == 0xFFu)
    {
        f |= 0x8u;
        b = sign | 0x7F7FFFFFu;
    }
    return f_bits(b);
}

static inline float RN(float v)
{
    uint32_t f;
    return R(v, f);
}

// ---- 4-lane SIMD forms (bit-identical to N/RN per lane) ------------------------------
static inline __m128 VL(const float *p) { return _mm_loadu_ps(p); }
// Native code runs with MXCSR DAZ|FTZ (vu1_aot.cpp): denormal operands already act as signed zero and
// denormal results flush. Q/P/div/sqrt/rsqrt still clamp via RN; define VU_AOT_EXACT_INF for per-op clamping.
static inline __m128 VN(__m128 x)
{
#ifdef VU_AOT_EXACT_INF
    const __m128 signMask = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int>(0x80000000u)));
    const __m128 maxF = _mm_castsi128_ps(_mm_set1_epi32(0x7F7FFFFF));
    const __m128 mag = _mm_andnot_ps(signMask, x);
    return _mm_or_ps(_mm_min_ps(mag, maxF), _mm_and_ps(x, signMask));
#else
    return x;
#endif
}
#define VBC(v, k) _mm_shuffle_ps((v), (v), _MM_SHUFFLE(k, k, k, k))

static inline float vmax(float a, float b) { return (a > b) ? a : b; }
static inline float vmin(float a, float b) { return (a < b) ? a : b; }

static inline __m128 vuFtoiVec(__m128 v, float scale)
{
    const __m128 s = _mm_mul_ps(v, _mm_set1_ps(scale));
    const __m128 hiLim = _mm_set1_ps(2147483648.0f);
    const __m128 loLim = _mm_set1_ps(-2147483648.0f);
    const __m128i raw = _mm_cvttps_epi32(s);
    const __m128i isHi = _mm_castps_si128(_mm_cmpge_ps(s, hiLim));
    const __m128i isLo = _mm_castps_si128(_mm_cmple_ps(s, loLim));
    __m128i r = _mm_or_si128(_mm_andnot_si128(isHi, raw), _mm_and_si128(isHi, _mm_set1_epi32(0x7FFFFFFF)));
    r = _mm_or_si128(_mm_andnot_si128(isLo, r), _mm_and_si128(isLo, _mm_set1_epi32(static_cast<int>(0x80000000u))));
    return _mm_castsi128_ps(r);
}

static inline int32_t vuFloatToIntAot(float value, float scale)
{
    // scale is always a power of 2 (1, 16, 4096, 32768), so float multiply is exact;
    // 2^31 (2147483648.0f) is also exact in float32.
    const float scaled = value * scale;
    if (scaled >= 2147483648.0f)
        return std::numeric_limits<int32_t>::max();
    if (scaled <= -2147483648.0f)
        return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(scaled);
}

// ---- Q -------------------------------------------------------------------------
static inline void vuCommitQ(VU1AotCtx &c)
{
    c.st->q = c.qVal;
    const uint32_t di = c.qDi & 0x30u;
    c.st->status = (c.st->status & 0xFCFu) | di | (di << 6);
    c.qPend = false;
}
#define VU_COMMITQ(c) do { if ((c).qPend && (c).cyc >= (c).qReady) vuCommitQ(c); } while (0)
#define VU_WAITQ(c) do { if ((c).qPend) { if ((c).cyc < (c).qReady) (c).cyc = (c).qReady; vuCommitQ(c); } } while (0)
#define VU_FDIV_ISSUE(c) VU_WAITQ(c)

static inline void vuQueueQ(VU1AotCtx &c, float value, uint32_t latency, uint32_t di)
{
    c.qVal = RN(value);
    c.qReady = c.cyc + latency;
    c.qDi = di & 0x30u;
    c.qPend = true;
}

static inline void vuDivAot(VU1AotCtx &c, float num, float den)
{
    uint32_t di = 0u;
    float result;
    if (den == 0.0f)
    {
        di = num == 0.0f ? 0x10u : 0x20u;
        result = std::signbit(num) != std::signbit(den) ? -std::numeric_limits<float>::max()
                                                        : std::numeric_limits<float>::max();
    }
    else
        result = num / den;
    vuQueueQ(c, result, 7u, di);
}

static inline void vuSqrtAot(VU1AotCtx &c, float val)
{
    vuQueueQ(c, std::sqrt(std::fabs(val)), 7u, val < 0.0f ? 0x10u : 0u);
}

static inline void vuRsqrtAot(VU1AotCtx &c, float num, float radicand)
{
    const float den = std::sqrt(std::fabs(radicand));
    uint32_t di = radicand < 0.0f ? 0x10u : 0u;
    float result = 0.0f;
    if (den != 0.0f)
        result = num / den;
    else
    {
        di = num == 0.0f ? 0x10u : 0x20u;
        result = std::signbit(num) ? -std::numeric_limits<float>::max() : std::numeric_limits<float>::max();
    }
    vuQueueQ(c, result, 13u, di);
}

// ---- P -------------------------------------------------------------------------
#define VU_COMMITP(c) do { if ((c).pPend && (c).cyc >= (c).pReady) { (c).st->p = (c).pVal; (c).pPend = false; } } while (0)
#define VU_WAITP(c) do { if ((c).pPend) { if ((c).cyc < (c).pReady) (c).cyc = (c).pReady; (c).st->p = (c).pVal; (c).pPend = false; } } while (0)
#define VU_EFU_ISSUE(c) do { if ((c).cyc < (c).efuFree) (c).cyc = (c).efuFree; VU_COMMITP(c); } while (0)

static inline void vuQueuePAot(VU1AotCtx &c, float value, uint32_t latency)
{
    if (c.pPend)
    {
        c.st->p = c.pVal; // second EFU slot: older result lands first
        c.pPend = false;
    }
    c.pVal = RN(value);
    c.pReady = c.cyc + latency;
    c.efuFree = c.cyc + (latency > 0u ? latency - 1u : 0u);
    c.pPend = true;
}

// ---- MAC / status flags ----------------------------------------------------------
static inline void vuApplyFlags(VU1AotCtx &c, uint32_t mac, uint32_t status)
{
    c.st->mac = mac;
    const uint32_t cur = status & 0xFu;
    c.st->status = (c.st->status & 0xFF0u) | cur | (cur << 6);
}

static inline void vuCommitFlags(VU1AotCtx &c)
{
    while (c.fCount && c.fReady[c.fHead] <= c.cyc)
    {
        vuApplyFlags(c, c.fMac[c.fHead], c.fStat[c.fHead]);
        c.fHead = (c.fHead + 1u) & (VU1AotCtx::kRing - 1u);
        --c.fCount;
    }
}
#define VU_COMMITFLAGS(c) vuCommitFlags(c)

static inline void vuPushFlagsVec(VU1AotCtx &c, uint32_t dest, __m128 v)
{
    const __m128i vi = _mm_castps_si128(v);
    const __m128i absV = _mm_and_si128(vi, _mm_set1_epi32(0x7FFFFFFF));
    const uint32_t sMask = static_cast<uint32_t>(_mm_movemask_ps(v));
    const uint32_t zMask = static_cast<uint32_t>(_mm_movemask_ps(_mm_cmpeq_ps(v, _mm_setzero_ps())));
    const uint32_t oMask = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(absV, _mm_set1_epi32(0x7F7FFFFF)))));
    constexpr uint64_t kRev4 = 0xF7B3D591E6A2C480ull;
    const uint32_t z = static_cast<uint32_t>(kRev4 >> (zMask << 2)) & dest;
    const uint32_t s = static_cast<uint32_t>(kRev4 >> (sMask << 2)) & dest;
    const uint32_t o = static_cast<uint32_t>(kRev4 >> (oMask << 2)) & dest;
    const uint32_t mac = z | (s << 4) | (o << 12);
    const uint32_t status = (z ? 1u : 0u) | (s ? 2u : 0u) | (o ? 8u : 0u);
    if (c.fCount && c.fReady[c.fHead] <= c.cyc)
    {
        vuApplyFlags(c, c.fMac[c.fHead], c.fStat[c.fHead]);
        c.fHead = (c.fHead + 1u) & (VU1AotCtx::kRing - 1u);
        --c.fCount;
        if (c.fCount && c.fReady[c.fHead] <= c.cyc)
            vuCommitFlags(c);
    }
    if (c.fCount == VU1AotCtx::kRing)
    {
        vuApplyFlags(c, c.fMac[c.fHead], c.fStat[c.fHead]);
        c.fHead = (c.fHead + 1u) & (VU1AotCtx::kRing - 1u);
        --c.fCount;
    }
    const uint32_t slot = (c.fHead + c.fCount) & (VU1AotCtx::kRing - 1u);
    c.fReady[slot] = c.cyc + 4u;
    c.fMac[slot] = mac;
    c.fStat[slot] = status;
    ++c.fCount;
}
#define VU_PUSHFLAGS_V(c, dest, v) vuPushFlagsVec(c, dest, v)

static inline void vuPushFlags(VU1AotCtx &c, uint32_t dest, uint32_t f0, uint32_t f1, uint32_t f2, uint32_t f3)
{
    uint32_t mac = 0u, status = 0u;
    if (dest & 8u)
    {
        mac |= ((f0 & 1u) << 3) | ((f0 & 2u) << 6) | ((f0 & 4u) << 9) | ((f0 & 8u) << 12);
        status |= f0;
    }
    if (dest & 4u)
    {
        mac |= ((f1 & 1u) << 2) | ((f1 & 2u) << 5) | ((f1 & 4u) << 8) | ((f1 & 8u) << 11);
        status |= f1;
    }
    if (dest & 2u)
    {
        mac |= ((f2 & 1u) << 1) | ((f2 & 2u) << 4) | ((f2 & 4u) << 7) | ((f2 & 8u) << 10);
        status |= f2;
    }
    if (dest & 1u)
    {
        mac |= (f3 & 1u) | ((f3 & 2u) << 3) | ((f3 & 4u) << 6) | ((f3 & 8u) << 9);
        status |= f3;
    }
    vuCommitFlags(c);
    if (c.fCount == VU1AotCtx::kRing)
    {
        vuApplyFlags(c, c.fMac[c.fHead], c.fStat[c.fHead]);
        c.fHead = (c.fHead + 1u) & (VU1AotCtx::kRing - 1u);
        --c.fCount;
    }
    const uint32_t slot = (c.fHead + c.fCount) & (VU1AotCtx::kRing - 1u);
    c.fReady[slot] = c.cyc + 4u;
    c.fMac[slot] = mac;
    c.fStat[slot] = status;
    ++c.fCount;
}
#define VU_PUSHFLAGS(c, dest, a, b, d, e) vuPushFlags(c, dest, a, b, d, e)

// ---- CLIP flags -------------------------------------------------------------------
static inline void vuCommitClip(VU1AotCtx &c)
{
    while (c.cCount && c.cReady[c.cHead] <= c.cyc)
    {
        c.st->clip = c.cVal[c.cHead];
        c.cHead = (c.cHead + 1u) & (VU1AotCtx::kRing - 1u);
        --c.cCount;
    }
}
#define VU_COMMITCLIP(c) vuCommitClip(c)

static inline void vuPushClip(VU1AotCtx &c, uint32_t value)
{
    if (c.cCount && c.cReady[c.cHead] <= c.cyc)
        vuCommitClip(c);
    if (c.cCount == VU1AotCtx::kRing)
    {
        c.st->clip = c.cVal[c.cHead];
        c.cHead = (c.cHead + 1u) & (VU1AotCtx::kRing - 1u);
        --c.cCount;
    }
    const uint32_t slot = (c.cHead + c.cCount) & (VU1AotCtx::kRing - 1u);
    c.cReady[slot] = c.cyc + 4u;
    c.cVal[slot] = value;
    ++c.cCount;
}

static inline void vuClipAot(VU1AotCtx &c, const float *fs, const float *ft)
{
    const uint32_t wBits = bits_u(ft[3]);
    const int32_t limit = (wBits & 0x7F800000u) != 0u ? static_cast<int32_t>(wBits & 0x7FFFFFFFu) : 0x007FFFFF;
    const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i *>(fs));
    const __m128i lim = _mm_set1_epi32(limit);
    const __m128i sgn = _mm_set1_epi32(static_cast<int>(0x80000000u));
    const uint32_t pos = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(v, lim))));
    const uint32_t neg = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(_mm_xor_si128(v, sgn), lim))));
    // Bit order: +x(0x01), -x(0x02), +y(0x04), -y(0x08), +z(0x10), -z(0x20)
    const uint32_t flags = (pos & 1u) | ((neg & 1u) << 1) |
                           ((pos & 2u) << 1) | ((neg & 2u) << 2) |
                           ((pos & 4u) << 2) | ((neg & 4u) << 3);
    c.workingClip = ((c.workingClip << 6) | flags) & 0xFFFFFFu;
    vuPushClip(c, c.workingClip);
}
#define VU_CLIP(c, fs, ft) vuClipAot(c, fs, ft)
// Register-local forms used by the per-program translations (registers live in __m128 locals).
static inline void vuClipAotV(VU1AotCtx &c, __m128 fs, __m128 ft)
{
    alignas(16) float a[4], b[4];
    _mm_store_ps(a, fs);
    _mm_store_ps(b, ft);
    vuClipAot(c, a, b);
}
#define VU_CLIPV(c, fs, ft) vuClipAotV(c, fs, ft)
template <int L>
static inline float vfLane(__m128 v)
{
    if constexpr (L == 0)
        return _mm_cvtss_f32(v);
    else
        return _mm_cvtss_f32(_mm_shuffle_ps(v, v, _MM_SHUFFLE(L, L, L, L)));
}
#define VFL(v, l) vfLane<l>(v)
#define VU_FCSET(c, v) do { (c).workingClip = (v) & 0xFFFFFFu; vuPushClip(c, (c).workingClip); } while (0)

// ---- exit -----------------------------------------------------------------------------
// Commit every pending result in ready order (like flushPipelines) and advance the cycle.
static inline void vuFlushAll(VU1AotCtx &c)
{
    if (!c.qPend && !c.pPend && !c.fCount && !c.cCount)
        return;
    for (;;)
    {
        uint64_t best = UINT64_MAX;
        int kind = -1;
        if (c.qPend && c.qReady < best) { best = c.qReady; kind = 0; }
        if (c.pPend && c.pReady < best) { best = c.pReady; kind = 1; }
        if (c.fCount && c.fReady[c.fHead] < best) { best = c.fReady[c.fHead]; kind = 2; }
        if (c.cCount && c.cReady[c.cHead] < best) { best = c.cReady[c.cHead]; kind = 3; }
        if (kind < 0)
            break;
        if (best > c.cyc)
            c.cyc = best;
        if (kind == 0) vuCommitQ(c);
        else if (kind == 1) { c.st->p = c.pVal; c.pPend = false; }
        else if (kind == 2) vuCommitFlags(c);
        else vuCommitClip(c);
    }
}

static inline int vu1AotFinish(VU1AotCtx &c)
{
    vuFlushAll(c);
    if (c.kickLive)
        vu1AotXgkick(*c.vu, kAotKickDrain, c.cyc);
    c.kickLive = false;
    return 1;
}

static inline int vu1AotHandoff(VU1AotCtx &c)
{
    vuFlushAll(c);
    if (c.kickLive)
        vu1AotXgkick(*c.vu, kAotKickSync, c.cyc); // the interpreter carries on with the transfer
    return 2;
}
