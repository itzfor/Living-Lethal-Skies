// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#include <immintrin.h>
// Glue between VU1Interpreter and the natively translated microprograms in
// vu1_aot_generated.cpp (produced by recomp/vu1aot/vu1aot.py).
#include "vu1_aot_rt.h"
#include "runtime/ps2_memory.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <utility>
#include <vector>

#include <atomic>
std::atomic<unsigned long long> g_dbgVu1Hash{0};
std::atomic<unsigned> g_dbgVu1Pc{0};

static uint64_t s_aotLastHash = 0;

thread_local GS *g_vu746cGs = nullptr;

// PATH1 timing as the interpreter models it: the kick's issue cycle counts, then progressXgkick runs once per
// cycle (one qword per 2 cycles). vu.m_cycle is the transfer's cycle cursor while native code runs.
void vu1AotXgkick(VU1Interpreter &vu, uint32_t op, uint64_t cyc)
{
    auto advanceTo = [&](uint64_t target)
    {
        if (!vu.m_xgkick.active)
        {
            vu.m_cycle = std::max<uint64_t>(vu.m_cycle, target);
            return;
        }
        while (vu.m_xgkick.active && vu.m_cycle < target)
        {
            ++vu.m_cycle;
            vu.progressXgkick();
        }
        vu.m_cycle = std::max<uint64_t>(vu.m_cycle, target);
    };
    if (op == kAotKickSync)
    {
        advanceTo(cyc);
        return;
    }
    if (op == kAotKickDrain)
    {
        advanceTo(cyc);
        vu.drainXgkick();
        return;
    }
    advanceTo(cyc);
    vu.startXgkick(op);
#ifndef VU_AOT_TIMED_KICK
    vu.drainXgkick(); // send at once, as the fast interpreter does
#endif
}

#include "runtime/gs/gs_hw_renderer.h"

extern bool gsSubmitVu746cFromFrontend(GS *gs, uint64_t primReg, const void *data, size_t bytes);

bool vu1AotTryFast746cHdr(VU1AotCtx &c)
{
    static const bool enabled = []() {
        const char *el = std::getenv("PS2X_VU_L2760");
        return el && el[0] == '1';
    }();
    if (!enabled || !c.vu)
        return false;
    GS *gs = g_vu746cGs;
    if (!gs)
        return false;
    const VU1State &st = *c.st;
    const uint8_t *D = c.data;
    const uint32_t top = st.top & 0x3FFu;
    const uint32_t baseOff = (top * 16u) & 0x3FFFu;
    uint64_t gLo = 0, gHi = 0;
    std::memcpy(&gLo, D + baseOff, 8);
    std::memcpy(&gHi, D + baseOff + 8, 8);
    const uint32_t n = static_cast<uint32_t>(gLo & 0x7FFFu);
    const uint32_t pre = static_cast<uint32_t>((gLo >> 46u) & 1ull);
    const uint32_t nreg = static_cast<uint32_t>((gLo >> 60u) & 0xFull);
    const uint32_t flg = static_cast<uint32_t>((gLo >> 58u) & 3ull);
    const uint64_t primBits = (gLo >> 47u) & 0x7FFull;
    const bool validRegs = (nreg == 3u && gHi == 0x0000000000000412ull);
    if (n < 3u || n > 128u || !pre || flg != 0u || !validRegs)
        return false;
    const uint32_t primType = static_cast<uint32_t>(primBits & 7ull);
    if (primType != 4u) // TRISTRIP
        return false;

    // L_2760 stores ONE constant RGBA color at top+1, followed by N 3-qword vertices (pos, nrm, stq+adc).
    float constCol[4];
    std::memcpy(constCol, D + (((top + 1u) * 16u) & 0x3FFFu), 16);

    alignas(16) uint8_t buf[sizeof(GSHwVu746cParams) + 128u * sizeof(GSHwVu746cVertex)];
    GSHwVu746cParams params{};
    std::memcpy(params.mvp[0], st.vf[1], 16);
    std::memcpy(params.mvp[1], st.vf[2], 16);
    std::memcpy(params.mvp[2], st.vf[3], 16);
    std::memcpy(params.mvp[3], st.vf[4], 16);
    std::memcpy(params.lmat[0], st.vf[5], 16);
    std::memcpy(params.lmat[1], st.vf[6], 16);
    std::memcpy(params.lmat[2], st.vf[7], 16);
    std::memcpy(params.cmat[0], st.vf[9], 16);
    std::memcpy(params.cmat[1], st.vf[10], 16);
    std::memcpy(params.cmat[2], st.vf[11], 16);
    std::memcpy(params.amb, st.vf[12], 16);
    params.fog[0] = ldf(D, 24u * 16u + 12u);
    params.fog[1] = ldf(D, 25u * 16u + 12u);
    params.fog[2] = 255.0f;
    params.fog[3] = 0.0f; // mode = 0 (exact Lambert + ambient, same as L_2a30)
    params.count = n;
    std::memcpy(buf, &params, sizeof(params));

    auto *outV = reinterpret_cast<GSHwVu746cVertex *>(buf + sizeof(params));
    const uint32_t vStart = (top + 2u) * 16u;
    for (uint32_t k = 0; k < n; ++k)
    {
        const uint32_t b = vStart + k * 48u; // stride = 3 qwords (pos, nrm, stq)
        std::memcpy(outV[k].pos, D + (b & 0x3FFFu), 16);
        std::memcpy(outV[k].nrm, D + ((b + 16u) & 0x3FFFu), 16);
        std::memcpy(outV[k].col, constCol, 16);
        std::memcpy(outV[k].stq, D + ((b + 32u) & 0x3FFFu), 16);
    }
    const uint32_t vBytes = n * sizeof(GSHwVu746cVertex);
    if (!gsSubmitVu746cFromFrontend(gs, primBits, buf, sizeof(params) + vBytes))
        return false;
    c.cyc += 16u + static_cast<uint64_t>(n) * 16u;
    return true;
}

bool vu1AotTryFast746c(VU1AotCtx &c)
{
    static const bool enabled = []() {
        // On by default (GPU path for the main vertex loop); PS2X_VU_VS_POC=0 turns it off.
        const char *e = std::getenv("PS2X_VU_VS_POC");
        return !e || e[0] != '0';
    }();
    static uint64_t s_pocCnt[8]{};
    auto bump = [&](int k) -> bool {
        if ((++s_pocCnt[k] % 100000u) == 1u)
            std::fprintf(stderr, "[poc-gate] en=%llu gs=%llu hdr=%llu prim=%llu sub=%llu ok=%llu\n",
                         (unsigned long long)s_pocCnt[0], (unsigned long long)s_pocCnt[1],
                         (unsigned long long)s_pocCnt[2], (unsigned long long)s_pocCnt[3],
                         (unsigned long long)s_pocCnt[4], (unsigned long long)s_pocCnt[5]);
        return false;
    };
    if (!enabled || !c.vu)
        return bump(0);
    GS *gs = g_vu746cGs;
    if (!gs)
        return bump(1);
    const VU1State &st = *c.st;
    const uint8_t *D = c.data;
    const uint32_t top = st.top & 0x3FFu;
    const uint32_t baseOff = (top * 16u) & 0x3FFFu;
    uint64_t gLo = 0, gHi = 0;
    std::memcpy(&gLo, D + baseOff, 8);
    std::memcpy(&gHi, D + baseOff + 8, 8);
    const uint32_t n = static_cast<uint32_t>(gLo & 0x7FFFu);
    const uint32_t pre = static_cast<uint32_t>((gLo >> 46u) & 1ull);
    const uint32_t nreg = static_cast<uint32_t>((gLo >> 60u) & 0xFull);
    const uint32_t flg = static_cast<uint32_t>((gLo >> 58u) & 3ull);
    const uint64_t primBits = (gLo >> 47u) & 0x7FFull;
    if (n < 3u || n > 128u || !pre || flg != 0u || nreg != 3u || gHi != 0x0000000000000412ull)
        return bump(2);
    if ((primBits & 7ull) != 4ull) // TRISTRIP
        return bump(3);

    // Pack constant buffer + raw vertices directly out of VU1 state & data memory.
    alignas(16) uint8_t buf[sizeof(GSHwVu746cParams) + 128u * sizeof(GSHwVu746cVertex)];
    GSHwVu746cParams params{};
    std::memcpy(params.mvp[0], st.vf[1], 16);
    std::memcpy(params.mvp[1], st.vf[2], 16);
    std::memcpy(params.mvp[2], st.vf[3], 16);
    std::memcpy(params.mvp[3], st.vf[4], 16);
    std::memcpy(params.lmat[0], st.vf[5], 16);
    std::memcpy(params.lmat[1], st.vf[6], 16);
    std::memcpy(params.lmat[2], st.vf[7], 16);
    std::memcpy(params.cmat[0], st.vf[9], 16);
    std::memcpy(params.cmat[1], st.vf[10], 16);
    std::memcpy(params.cmat[2], st.vf[11], 16);
    std::memcpy(params.amb, st.vf[12], 16);
    params.fog[0] = ldf(D, 24u * 16u + 12u);
    params.fog[1] = ldf(D, 25u * 16u + 12u);
    params.fog[2] = 255.0f;
    params.fog[3] = 0.0f;
    params.count = n;
    std::memcpy(buf, &params, sizeof(params));

    const uint32_t vStart = (top + 1u) * 16u;
    const uint32_t vBytes = n * sizeof(GSHwVu746cVertex);
    if ((vStart & 0x3FFFu) + vBytes <= 0x4000u)
    {
        std::memcpy(buf + sizeof(params), D + (vStart & 0x3FFFu), vBytes);
    }
    else
    {
        for (uint32_t k = 0; k < n; ++k)
            std::memcpy(buf + sizeof(params) + k * 64u, D + ((vStart + k * 64u) & 0x3FFFu), 64u);
    }

    if (!gsSubmitVu746cFromFrontend(gs, primBits, buf, sizeof(params) + vBytes))
        return bump(4);
    bump(5);
    c.cyc += 16u + static_cast<uint64_t>(n) * 16u;
    return true;
}

bool vu1AotTryFast59f7(VU1AotCtx &c)
{
    static const bool enabled = []() {
        const char *e59 = std::getenv("PS2X_VU_59F7");
        return e59 && e59[0] == '1';
    }();
    if (!enabled || !c.vu)
        return false;
    GS *gs = g_vu746cGs;
    if (!gs)
        return false;
    const VU1State &st = *c.st;
    const uint8_t *D = c.data;
    const uint32_t top = st.top & 0x3FFu;
    const uint32_t baseOff = (top * 16u) & 0x3FFFu;
    uint64_t gLo = 0, gHi = 0;
    std::memcpy(&gLo, D + baseOff, 8);
    std::memcpy(&gHi, D + baseOff + 8, 8);
    const uint32_t n = static_cast<uint32_t>(gLo & 0x7FFFu);
    const uint32_t pre = static_cast<uint32_t>((gLo >> 46u) & 1ull);
    const uint32_t nreg = static_cast<uint32_t>((gLo >> 60u) & 0xFull);
    const uint32_t flg = static_cast<uint32_t>((gLo >> 58u) & 3ull);
    const uint64_t primBits = (gLo >> 47u) & 0x7FFull;
    if (n < 3u || n > 128u || !pre || flg != 0u || nreg != 4u || gHi != 0x000000000000412eull)
        return false;
    const uint32_t primType = static_cast<uint32_t>(primBits & 7ull);
    if (primType != 4u) // TRISTRIP
        return false;
    {
        static uint64_t s_l2760Calls = 0;
        static uint32_t s_seenHdr[8]{};
        static uint32_t s_seenCnt = 0;
        const uint32_t h0 = ldu(D, ((top + 1u) * 16u) & 0x3FFFu);
        bool found = false;
        for (uint32_t i = 0; i < s_seenCnt; ++i) if (s_seenHdr[i] == h0) found = true;
        if (!found && s_seenCnt < 8u)
        {
            s_seenHdr[s_seenCnt++] = h0;
            std::fprintf(stderr, "[l2760] n=%u nreg=%u gHi=%016llx prim=0x%llx hdr=(0x%x,0x%x,0x%x,0x%x)\n",
                         n, nreg, (unsigned long long)gHi, (unsigned long long)primBits,
                         h0, ldu(D, (((top + 1u) * 16u) & 0x3FFFu) + 4),
                         ldu(D, (((top + 1u) * 16u) & 0x3FFFu) + 8),
                         ldu(D, (((top + 1u) * 16u) & 0x3FFFu) + 12));
        }
        if ((++s_l2760Calls % 100000u) == 1u)
            std::fprintf(stderr, "[l2760] calls=%llu\n", (unsigned long long)s_l2760Calls);
    }

    alignas(16) uint8_t buf[sizeof(GSHwVu746cParams) + 128u * sizeof(GSHwVu746cVertex)];
    GSHwVu746cParams params{};
    std::memcpy(params.mvp[0], st.vf[1], 16);
    std::memcpy(params.mvp[1], st.vf[2], 16);
    std::memcpy(params.mvp[2], st.vf[3], 16);
    std::memcpy(params.mvp[3], st.vf[4], 16);
    std::memcpy(params.lmat[0], st.vf[5], 16);
    std::memcpy(params.lmat[1], st.vf[6], 16);
    std::memcpy(params.lmat[2], st.vf[7], 16);
    std::memcpy(params.cmat[0], st.vf[9], 16);
    std::memcpy(params.cmat[1], st.vf[10], 16);
    std::memcpy(params.cmat[2], st.vf[11], 16);
    std::memcpy(params.amb, st.vf[12], 16);
    params.fog[0] = ldf(D, 24u * 16u + 12u);
    params.fog[1] = ldf(D, 25u * 16u + 12u);
    params.fog[2] = 255.0f;
    params.fog[3] = 1.0f; // mode = 59f7
    std::memcpy(params.pad, D + 29u * 16u, 12); // D[29].xyz
    params.count = n;
    std::memcpy(buf, &params, sizeof(params));

    const uint32_t vStart = (top + 2u) * 16u; // 59f7 has 1 header qword at top+1
    const uint32_t vBytes = n * sizeof(GSHwVu746cVertex);
    if ((vStart & 0x3FFFu) + vBytes <= 0x4000u)
    {
        std::memcpy(buf + sizeof(params), D + (vStart & 0x3FFFu), vBytes);
    }
    else
    {
        for (uint32_t k = 0; k < n; ++k)
            std::memcpy(buf + sizeof(params) + k * 64u, D + ((vStart + k * 64u) & 0x3FFFu), 64u);
    }
    if (!gsSubmitVu746cFromFrontend(gs, primBits, buf, sizeof(params) + vBytes))
        return false;
    c.cyc += 20u + static_cast<uint64_t>(n) * 20u;
    return true;
}

void vu1AotPoc59f7Probe(VU1AotCtx &c)
{
    static const bool on = std::getenv("PS2X_VU_59F7_PROBE") != nullptr;
    if (!on)
        return;
    static uint64_t calls = 0, verts = 0;
    static bool sampleDone = false;
    const VU1State &st = *c.st;
    const uint8_t *D = c.data;
    const uint32_t top = st.top & 0x3FFu;
    const uint32_t n = ldu(D, (top * 16u) & 0x3FFFu) & 0x7FFFu;
    ++calls;
    verts += n;
    if (!sampleDone && n >= 4u)
    {
        sampleDone = true;
        uint64_t gLo = 0, gHi = 0;
        std::memcpy(&gLo, D + ((top * 16u) & 0x3FFFu), 8);
        std::memcpy(&gHi, D + ((top * 16u) & 0x3FFFu) + 8, 8);
        const uint32_t hdrOff = ((top + 1u) * 16u) & 0x3FFFu;
        std::fprintf(stderr, "[59f7-sample] top=%u n=%u giftag=%016llx:%016llx hdr=(0x%x,0x%x,0x%x,0x%x) fog=(%.4f,%.4f)\n",
                     top, n, (unsigned long long)gHi, (unsigned long long)gLo,
                     ldu(D, hdrOff), ldu(D, hdrOff + 4), ldu(D, hdrOff + 8), ldu(D, hdrOff + 12),
                     ldf(D, 24u * 16u + 12u), ldf(D, 25u * 16u + 12u));
        std::fprintf(stderr, "[59f7-sample] d29=(%.3f,%.3f,%.3f,%.3f) vf5=(%.3f,%.3f,%.3f) vf9=(%.3f,%.3f,%.3f) vf12=(%.3f,%.3f,%.3f)\n",
                     ldf(D, 29u * 16u), ldf(D, 29u * 16u + 4), ldf(D, 29u * 16u + 8), ldf(D, 29u * 16u + 12),
                     st.vf[5][0], st.vf[5][1], st.vf[5][2],
                     st.vf[9][0], st.vf[9][1], st.vf[9][2],
                     st.vf[12][0], st.vf[12][1], st.vf[12][2]);
        for (uint32_t k = 0; k < 3u; ++k)
        {
            const uint32_t b = ((top + 2u + k * 4u) * 16u) & 0x3FFFu;
            std::fprintf(stderr,
                         "[59f7-sample] v%u pos=(%.2f,%.2f,%.2f,%.2f) nrm=(%.2f,%.2f,%.2f) q2=(%.2f,%.2f,%.2f,%.2f) q3=(%.3f,%.3f,%.3f,u16=0x%x)\n",
                         k, ldf(D, b), ldf(D, b + 4), ldf(D, b + 8), ldf(D, b + 12),
                         ldf(D, b + 16), ldf(D, b + 20), ldf(D, b + 24),
                         ldf(D, b + 32), ldf(D, b + 36), ldf(D, b + 40), ldf(D, b + 44),
                         ldf(D, b + 48), ldf(D, b + 52), ldf(D, b + 56), ldu(D, b + 60) & 0xFFFFu);
        }
    }
    if ((calls % 20000u) == 0u)
        std::fprintf(stderr, "[59f7-stats] calls=%llu verts=%llu\n", (unsigned long long)calls, (unsigned long long)verts);
}

void vu1AotPocProbe(VU1AotCtx &c, uint32_t tag)
{
    static const bool on = std::getenv("PS2X_VU_POC_STATS") != nullptr;
    if (!on)
        return;
    static uint64_t calls[4]{}, verts[4]{};
    static uint64_t lastPrint = 0;
    static bool printedSample[4]{};
    const uint32_t slot = (g_dbgVu1Hash.load(std::memory_order_relaxed) == 0x746cf33b786f5540ull) ? 0u :
                          (g_dbgVu1Hash.load(std::memory_order_relaxed) == 0x9c035f32ffd4dce1ull) ? 1u : 2u;
    const VU1State &st = *c.st;
    const uint8_t *D = c.data;
    const uint32_t top = st.top & 0x3FFu;
    const uint32_t n = ldu(D, (top * 16u) & 0x3FFFu) & 0x7FFFu;
    ++calls[slot];
    verts[slot] += n;
    if (!printedSample[slot] && n >= 4u)
    {
        printedSample[slot] = true;
        uint64_t gLo = 0, gHi = 0;
        std::memcpy(&gLo, D + ((top * 16u) & 0x3FFFu), 8);
        std::memcpy(&gHi, D + ((top * 16u) & 0x3FFFu) + 8, 8);
        const float fogA = ldf(D, 24u * 16u + 12u);
        const float fogB = ldf(D, 25u * 16u + 12u);
        std::fprintf(stderr,
                     "[poc-sample] tag=%u top=%u n=%u giftag=%016llx:%016llx vi12=%d vi14=%d vi15=%d fog=(%.4f,%.4f)\n",
                     slot, top, n, (unsigned long long)gHi, (unsigned long long)gLo,
                     (int)st.vi[12], (int)st.vi[14], (int)st.vi[15], fogA, fogB);
        std::fprintf(stderr, "[poc-sample] vf1=(%.3f,%.3f,%.3f,%.3f) vf4=(%.3f,%.3f,%.3f,%.3f) vf12=(%.3f,%.3f,%.3f,%.3f)\n",
                     st.vf[1][0], st.vf[1][1], st.vf[1][2], st.vf[1][3],
                     st.vf[4][0], st.vf[4][1], st.vf[4][2], st.vf[4][3],
                     st.vf[12][0], st.vf[12][1], st.vf[12][2], st.vf[12][3]);
        for (uint32_t k = 0; k < 3u; ++k)
        {
            const uint32_t b = ((top + 1u + k * 4u) * 16u) & 0x3FFFu;
            std::fprintf(stderr,
                         "[poc-sample] v%u pos=(%.2f,%.2f,%.2f,%.2f) nrm=(%.2f,%.2f,%.2f) col=(%.1f,%.1f,%.1f,%.1f) stq=(%.3f,%.3f,%.3f,u16=0x%x)\n",
                         k, ldf(D, b), ldf(D, b + 4), ldf(D, b + 8), ldf(D, b + 12),
                         ldf(D, b + 16), ldf(D, b + 20), ldf(D, b + 24),
                         ldf(D, b + 32), ldf(D, b + 36), ldf(D, b + 40), ldf(D, b + 44),
                         ldf(D, b + 48), ldf(D, b + 52), ldf(D, b + 56), ldu(D, b + 60) & 0xFFFFu);
        }
    }
    const uint64_t totalCalls = calls[0] + calls[1] + calls[2] + calls[3];
    if (totalCalls - lastPrint >= 50000u)
    {
        lastPrint = totalCalls;
        std::fprintf(stderr, "[poc-stats] 746c=%llu(%llu v) 9c03=%llu(%llu v) 59f7=%llu(%llu v)\n",
                     (unsigned long long)calls[0], (unsigned long long)verts[0],
                     (unsigned long long)calls[1], (unsigned long long)verts[1],
                     (unsigned long long)calls[2], (unsigned long long)verts[2]);
    }
}

void vu1AotTrace(VU1AotCtx &c, uint32_t pc, uint32_t upReg, uint32_t loReg, uint32_t viReg, uint32_t accMask)
{
    if (c.trace->size() >= 200000u)
        return;
    VU1PairTrace t{};
    t.pc = pc;
    const VU1State &st = *c.st;
    if (upReg)
    {
        t.upReg = static_cast<uint8_t>(upReg);
        std::memcpy(t.up, st.vf[upReg], sizeof(t.up));
    }
    if (loReg)
    {
        t.loReg = static_cast<uint8_t>(loReg);
        std::memcpy(t.lo, st.vf[loReg], sizeof(t.lo));
    }
    if (viReg)
    {
        t.viReg = static_cast<uint8_t>(viReg);
        t.vi = st.vi[viReg];
    }
    if (accMask)
    {
        t.accMask = static_cast<uint8_t>(accMask);
        std::memcpy(t.acc, st.acc, sizeof(t.acc));
    }
    c.trace->push_back(t);
}

static uint64_t g_aotStat[7];
static void aotStat(int k, uint32_t pc)
{
    static const bool on = std::getenv("PS2X_VU_STATS") != nullptr;
    if (!on)
        return;
    ++g_aotStat[k];
    static uint32_t handPcs[16];
    if (k == 5)
        handPcs[g_aotStat[5] & 15] = pc;
    const uint64_t total = g_aotStat[0] + g_aotStat[1] + g_aotStat[2] + g_aotStat[3] + g_aotStat[4] + g_aotStat[5];
    if ((total % 20000u) == 0u)
    {
        std::fprintf(stderr, "[vuaot] native=%llu handoff=%llu nofn=%llu pending=%llu other=%llu progRetry=%llu | handoff pcs:",
                     (unsigned long long)g_aotStat[0], (unsigned long long)g_aotStat[5], (unsigned long long)g_aotStat[1],
                     (unsigned long long)g_aotStat[2], (unsigned long long)g_aotStat[3], (unsigned long long)g_aotStat[6]);
        for (uint32_t h : handPcs)
            std::fprintf(stderr, " %04x", h);
        std::fprintf(stderr, "\n");
    }
}

// Per-program lookup: the program whose own bytes [0, end) match micro memory. PS2X_VU_PROG=0 disables it.
static const void *s_aotProgFn = nullptr;   // the program's preferred function
static const void *s_aotProgFull = nullptr; // the program's complete generic function (handoff fallback)
static const VU1AotProgEntry *findProgram(const uint8_t *code, uint32_t codeSize)
{
    static const bool enabled = []() {
        const char *e = std::getenv("PS2X_VU_PROG");
        return !(e && e[0] == '0');
    }();
    if (!enabled)
        return nullptr;
    // Ends sorted once; one FNV pass over micro memory yields the hash at every end.
    static std::vector<size_t> order = []() {
        std::vector<size_t> o(g_vu1AotProgCount);
        for (size_t i = 0; i < o.size(); ++i)
            o[i] = i;
        std::sort(o.begin(), o.end(), [](size_t a, size_t b) { return g_vu1AotProgTable[a].end < g_vu1AotProgTable[b].end; });
        return o;
    }();
    uint64_t h = 1469598103934665603ull;
    uint32_t pos = 0;
    const VU1AotProgEntry *best = nullptr;
    for (size_t idx : order)
    {
        const VU1AotProgEntry &e = g_vu1AotProgTable[idx];
        if (e.end > codeSize)
            break;
        for (; pos < e.end; ++pos)
            h = (h ^ code[pos]) * 1099511628211ull;
        if (h == e.hash)
            best = &e; // the longest matching program wins
    }
    return best;
}

bool VU1Interpreter::tryRunNative(uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory)
{
    const bool ok = tryRunNativeImpl(vuCode, codeSize, memory);
    return ok;
}

bool VU1Interpreter::tryRunNativeImpl(uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory)
{
    if (m_unit != Unit::VU1 || !memory || vuCode != memory->getVU1Code() || codeSize != 0x4000u)
    {
        aotStat(3, 0);
        return false;
    }
    if (m_state.branchPending || m_state.ebit || m_state.haltAfterDelaySlot || pipelinesPending())
    {
        aotStat(2, 0);
        return false;
    }

    const uint64_t gen = memory->getVU1CodeGeneration();
    if (gen != m_aotGen || vuCode != m_aotCode)
    {
        m_aotGen = gen;
        m_aotCode = vuCode;
        static struct AotImageCache
        {
            uint64_t hash = 0;
            const void *fn = nullptr;
            const void *progFn = nullptr;
            const void *progFull = nullptr;
            bool valid = false;
            uint8_t code[0x4000]{};
        } s_cache[8];
        static size_t s_cacheNext = 0;

        bool hit = false;
        uint64_t h = 0;
        m_aotFn = nullptr;
        s_aotProgFn = nullptr;
        s_aotProgFull = nullptr;
        for (size_t i = 0; i < 8; ++i)
        {
            if (s_cache[i].valid && std::memcmp(s_cache[i].code, vuCode, codeSize) == 0)
            {
                h = s_cache[i].hash;
                m_aotFn = s_cache[i].fn;
                s_aotProgFn = s_cache[i].progFn;
                s_aotProgFull = s_cache[i].progFull;
                hit = true;
                break;
            }
        }
        if (!hit)
        {
            h = 1469598103934665603ull;
            for (uint32_t i = 0; i < codeSize; ++i)
                h = (h ^ vuCode[i]) * 1099511628211ull;
            // The per-program translations come first (complete entries, GPU hooks, register-resident code).
            // PS2X_VU_PROG=legacy: the hand-tuned whole-image functions first, as before 2026-12-21.
            static const bool legacy = []() { const char *e = std::getenv("PS2X_VU_PROG"); return e && e[0] == 'l'; }();
            const VU1AotProgEntry *pe = findProgram(vuCode, codeSize);
            if (pe)
                s_aotProgFull = reinterpret_cast<const void *>(pe->full);
            if (pe && !legacy)
                m_aotFn = s_aotProgFull;
            for (size_t i = 0; !m_aotFn && i < g_vu1AotCount; ++i)
            {
                if (g_vu1AotTable[i].hash == h)
                {
                    m_aotFn = reinterpret_cast<const void *>(g_vu1AotTable[i].fn);
                    break;
                }
            }
            if (pe)
                s_aotProgFn = legacy ? reinterpret_cast<const void *>(pe->fn) : s_aotProgFull;
            AotImageCache &slot = s_cache[s_cacheNext & 7u];
            ++s_cacheNext;
            slot.hash = h;
            slot.fn = m_aotFn;
            slot.progFn = s_aotProgFn;
            slot.progFull = s_aotProgFull;
            std::memcpy(slot.code, vuCode, codeSize);
            slot.valid = true;
        }
        // A whole-image miss means the same program with different leftover bytes above it, or a program
        // first seen in this mission: run the per-program translation.
        if (!m_aotFn)
            m_aotFn = s_aotProgFn;
        s_aotLastHash = h;
        static const bool verbose = std::getenv("PS2X_VU_STATS") != nullptr;
        if (verbose && !hit)
            std::fprintf(stderr, "[vuaot] image %016llx -> %s\n", (unsigned long long)h,
                         m_aotFn == nullptr ? "interpreter" : (m_aotFn == s_aotProgFn ? "native (program)" : "native"));
    }
    g_dbgVu1Hash.store(s_aotLastHash, std::memory_order_relaxed);
    g_dbgVu1Pc.store(m_state.pc, std::memory_order_relaxed);
    if (!m_aotFn)
    {
        aotStat(1, 0);
        return false;
    }

    VU1AotCtx c;
    c.st = &m_state;
    c.data = m_activeVuData;
    c.vu = this;
    c.cyc = m_cycle;
    c.workingClip = m_workingClip;
    c.efuFree = m_efuResourceReady;
    c.trace = m_trace;

    // Denormal inputs read as zero and denormal results flush to zero, as on the VU: the generated code then
    // only clamps Inf/NaN (see VN). Restored before returning to EE code.
    const unsigned savedCsr = _mm_getcsr();
    _mm_setcsr(savedCsr | 0x8040u);
    int rc = reinterpret_cast<VU1AotFn>(m_aotFn)(c, m_state.pc & 0x3FFFu);
    // The whole-image translation lacks this entry: the per-program translation has every static entry.
    if (rc == 2 && s_aotProgFull && s_aotProgFull != m_aotFn && !m_state.branchPending && !m_state.ebit &&
        !m_state.haltAfterDelaySlot)
    {
        VU1AotCtx c2;
        c2.st = &m_state;
        c2.data = m_activeVuData;
        c2.vu = this;
        c2.cyc = c.cyc;
        c2.workingClip = c.workingClip;
        c2.efuFree = c.efuFree;
        c2.trace = m_trace;
        c2.kickLive = c.kickLive;
        rc = reinterpret_cast<VU1AotFn>(s_aotProgFull)(c2, m_state.pc & 0x3FFFu);
        c.cyc = c2.cyc;
        c.workingClip = c2.workingClip;
        c.efuFree = c2.efuFree;
        aotStat(6, 0);
    }
    _mm_setcsr(savedCsr);

    m_cycle = c.cyc;
    m_state.cycles = m_cycle;
    m_workingClip = c.workingClip;
    m_efuResourceReady = c.efuFree;
    m_state.vi[0] = 0;
    m_viBranchBackupValid = false;
    aotStat(rc == 1 ? 0 : 5, m_state.pc);
    if (rc != 1)
    {
        // PS2X_VU_DUMP: record untranslated jump targets so the translator can add them as entries.
        static const char *dumpDir = std::getenv("PS2X_VU_DUMP");
        static std::vector<std::pair<uint64_t, uint32_t>> seen;
        const std::pair<uint64_t, uint32_t> key{s_aotLastHash, m_state.pc};
        if (dumpDir && std::find(seen.begin(), seen.end(), key) == seen.end())
        {
            seen.push_back(key);
            char path[512];
            std::snprintf(path, sizeof(path), "%s/entries.txt", dumpDir);
            if (FILE *f = std::fopen(path, "a"))
            {
                std::fprintf(f, "%016llx %04x\n", (unsigned long long)key.first, key.second);
                std::fclose(f);
            }
        }
    }
    return rc == 1;
}
