#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/gs_gpu_raster.h"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "ThreadNaming.h"
#include "runtime/gs/ps2_gs_common.h"
#include "runtime/gs/ps2_gs_psmct16.h"
#include "runtime/gs/ps2_gs_psmct32.h"
#include "runtime/gs/ps2_gs_psmt4.h"
#include "runtime/gs/ps2_gs_psmt8.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"
#include "ps2_log.h"
#include <atomic>
#include <algorithm>
#include <chrono>
#include <string>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <condition_variable>
#include <functional>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <immintrin.h>
#include <fstream>
#include <map>
#include <iostream>
#include <stdexcept>

using namespace GSInternal;

namespace
{
    // PS2X_GS_STATS=1 prints where GS time goes every 5 s. Rasterizer bands add their counters once per
    // pass, so leaving this compiled in costs a predictable branch per primitive.
    bool gsStatsEnabled()
    {
        static const bool enabled = std::getenv("PS2X_GS_STATS") != nullptr;
        return enabled;
    }

    enum GSTimeCategory : uint32_t
    {
        kTimeTracked,
        kTimeUntracked,
        kTimeSerialBatch,
        kTimeAlone,
        kTimeClut,
        kTimeTransfer,
        kTimeUpload,
        kTimeCapture,
        kTimeClear,
        kTimeSubmitOther,
        kTimeOther,
        kTimeIdle,
        kTimeCount,
    };
    const char *const kTimeNames[kTimeCount] = {"tracked", "untracked", "serialBatch", "alone", "clut", "transfer",
                                                "upload", "capture", "clear", "submitOther", "other", "idle"};
    const char *const kFlushNames[] = {"full", "targetChange", "targetOverlap", "readsPendingWrites", "writesPendingReads",
                                       "trackMismatch", "drawAlone", "clut", "transfer", "textureFlush", "capture", "idle",
                                       "readback", "other"};

    struct GSStatCounters
    {
        std::atomic<uint64_t> prims[8]{};
        std::atomic<uint64_t> texturedPrims{};
        std::atomic<uint64_t> batches[3]{};      // tracked, untracked parallel, serial
        std::atomic<uint64_t> batchPrims[3]{};
        std::atomic<uint64_t> batchPixels[3]{};
        std::atomic<uint64_t> alonePrims{};
        std::atomic<uint64_t> trackStart[2]{}; // a primitive sampling its own target, or a page queued ones draw
        std::atomic<uint32_t> trackSample[7]{};
        std::atomic<uint64_t> flushes[16]{};
        std::atomic<uint64_t> undoEntries{};
        std::atomic<uint64_t> boxPixels{};
        std::atomic<uint64_t> insidePixels{};
        std::atomic<uint64_t> writtenPixels{};
        std::atomic<uint64_t> texSamples{};
        std::atomic<uint64_t> bigBoxPixels{};
        std::atomic<uint64_t> bigInsidePixels{};
        std::atomic<uint64_t> timeNs[kTimeCount]{};
        std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    };

    GSStatCounters &gsStats()
    {
        static GSStatCounters counters;
        return counters;
    }

    uint64_t take(std::atomic<uint64_t> &counter)
    {
        return counter.exchange(0u, std::memory_order_relaxed);
    }

    // Producer-side waits on the GS thread (ns), by kind: queue full, Sync by reason, other blocking reads.
    std::atomic<uint64_t> g_gsWaitNs[8];
    struct GsWaitTimer
    {
        int slot;
        std::chrono::steady_clock::time_point t0;
        explicit GsWaitTimer(int s) : slot(s), t0(std::chrono::steady_clock::now()) {}
        ~GsWaitTimer()
        {
            g_gsWaitNs[slot].fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                           std::chrono::steady_clock::now() - t0).count()),
                                       std::memory_order_relaxed);
        }
    };

    void printGsStatsIfDue()
    {
        GSStatCounters &s = gsStats();
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - s.last).count();
        if (seconds < 5.0)
            return;
        s.last = now;
        const double perSec = 1.0 / seconds;
        std::fprintf(stderr, "[gsstats] prims/s point=%.0f line=%.0f tri=%.0f tristrip=%.0f trifan=%.0f sprite=%.0f textured=%.0f alone=%.0f\n",
                     take(s.prims[0]) * perSec, (take(s.prims[1]) + take(s.prims[2])) * perSec, take(s.prims[3]) * perSec,
                     take(s.prims[4]) * perSec, take(s.prims[5]) * perSec, take(s.prims[6]) * perSec, take(s.texturedPrims) * perSec,
                     take(s.alonePrims) * perSec);
        const char *batchNames[3] = {"tracked", "untracked", "serial"};
        for (int i = 0; i < 3; ++i)
        {
            const uint64_t batches = take(s.batches[i]);
            const uint64_t prims = take(s.batchPrims[i]);
            const uint64_t pixels = take(s.batchPixels[i]);
            std::fprintf(stderr, "[gsstats] batches %s/s=%.1f prims/batch=%.1f boxpx/batch=%.0f\n", batchNames[i], batches * perSec,
                         batches ? double(prims) / batches : 0.0, batches ? double(pixels) / batches : 0.0);
        }
        std::string flushes;
        for (size_t i = 0; i < sizeof(kFlushNames) / sizeof(kFlushNames[0]); ++i)
        {
            const uint64_t count = take(s.flushes[i]);
            if (count)
                flushes += " " + std::string(kFlushNames[i]) + "=" + std::to_string(static_cast<uint64_t>(count * perSec));
        }
        std::fprintf(stderr, "[gsstats] flushes/s%s\n", flushes.c_str());
        std::fprintf(stderr, "[gsstats] tracked starts/s self=%.1f cross=%.1f; last: fbp=%u fpsm=0x%x zbp=%u zpsm=0x%x tbp0=%u tpsm=0x%x prim=%u\n",
                     take(s.trackStart[0]) * perSec, take(s.trackStart[1]) * perSec, s.trackSample[0].load(), s.trackSample[1].load(),
                     s.trackSample[2].load(), s.trackSample[3].load(), s.trackSample[4].load(), s.trackSample[5].load(), s.trackSample[6].load());
        std::fprintf(stderr, "[gsstats] Mpx/s box=%.2f inside=%.2f written=%.2f texsamples=%.2f bigbox=%.2f biginside=%.2f undo=%.2f\n",
                     take(s.boxPixels) * perSec * 1e-6, take(s.insidePixels) * perSec * 1e-6, take(s.writtenPixels) * perSec * 1e-6,
                     take(s.texSamples) * perSec * 1e-6, take(s.bigBoxPixels) * perSec * 1e-6, take(s.bigInsidePixels) * perSec * 1e-6,
                     take(s.undoEntries) * perSec * 1e-6);
        std::string times;
        for (uint32_t i = 0; i < kTimeCount; ++i)
        {
            char item[64];
            std::snprintf(item, sizeof(item), " %s=%.1f%%", kTimeNames[i], take(s.timeNs[i]) * 1e-9 * perSec * 100.0);
            times += item;
        }
        std::fprintf(stderr, "[gsstats] gs-thread time%s\n", times.c_str());
        {
            static const char *names[8] = {"queueFull", "syncFinish", "syncLocalToHost", "syncPresent", "syncDebug", "syncReset", "readOther", "-"};
            std::string waits;
            for (int i = 0; i < 7; ++i)
            {
                const uint64_t ns = g_gsWaitNs[i].exchange(0u, std::memory_order_relaxed);
                char part[64];
                std::snprintf(part, sizeof(part), " %s=%.0fms", names[i], double(ns) / 1e6);
                waits += part;
            }
            std::fprintf(stderr, "[gsstats] producer waits (per 5 s)%s\n", waits.c_str());
        }
    }

    // Adds wall time to one category while in scope, excluding nested timers so categories sum to the total.
    thread_local uint64_t t_nestedNs = 0u;
    class GSStatTimer
    {
    public:
        explicit GSStatTimer(uint32_t category)
            : m_category(category), m_enabled(gsStatsEnabled())
        {
            if (!m_enabled)
                return;
            m_outerNested = t_nestedNs;
            t_nestedNs = 0u;
            m_start = std::chrono::steady_clock::now();
        }
        ~GSStatTimer()
        {
            if (!m_enabled)
                return;
            const uint64_t elapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - m_start).count());
            gsStats().timeNs[m_category].fetch_add(elapsed - std::min(elapsed, t_nestedNs), std::memory_order_relaxed);
            t_nestedNs = m_outerNested + elapsed;
        }

    private:
        uint32_t m_category;
        bool m_enabled;
        uint64_t m_outerNested = 0u;
        std::chrono::steady_clock::time_point m_start;
    };

    float fabsQ(float q)
    {
        return (std::fabs(q) > 1.0e-8f) ? q : 1.0f;
    }

    u16 Rgba8888ToRgba5551(u32 c)
    {
        uint32_t r = ((c >> 0) & 0xFF) >> 3;
        uint32_t g = ((c >> 8) & 0xFF) >> 3;
        uint32_t b = ((c >> 16) & 0xFF) >> 3;
        uint32_t a = ((c >> 24) & 0xFF) >> 7;

        return (r | (g << 5) | (b << 10) | (a << 15));
    }

    u32 Rgba5551ToRgba8888(u16 c)
    {
        u32 r = ((c >> 0) & 0x1F) << 3;
        u32 g = ((c >> 5) & 0x1F) << 3;
        u32 b = ((c >> 10) & 0x1F) << 3;
        u32 a = ((c >> 15) & 0x01) << 7;

        return (r | (g << 8) | (b << 16) | (a << 24));
    }

    u32 pack32(u8 r, u8 g, u8 b, u8 a)
    {
        return static_cast<u32>(r) | (g << 8) | (b << 16) | (a << 24);
    }

    uint32_t applyTexa(const GSTexaReg &texa, uint8_t psm, uint32_t texel)
    {
        if (psm == GS_PSM_CT32)
            return texel;

        const uint8_t r = static_cast<uint8_t>(texel & 0xFFu);
        const uint8_t g = static_cast<uint8_t>((texel >> 8) & 0xFFu);
        const uint8_t b = static_cast<uint8_t>((texel >> 16) & 0xFFu);
        const bool rgbZero = r == 0u && g == 0u && b == 0u;
        uint8_t a = static_cast<uint8_t>((texel >> 24) & 0xFFu);

        switch (psm)
        {
        case GS_PSM_CT24:
            a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
            if ((a & 0x80u) != 0u)
                a = texa.ta1;
            else
                a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        default:
            break;
        }

        return (texel & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24);
    }

    uint32_t addrPSMCT16Family(uint32_t basePtr, uint32_t width, uint8_t psm, uint32_t x, uint32_t y)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
            return GSPSMCT16::addrPSMCT16(basePtr, width, x, y);
        case GS_PSM_CT16S:
            return GSPSMCT16::addrPSMCT16S(basePtr, width, x, y);
        case GS_PSM_Z16:
            return GSPSMCT16::addrPSMZ16(basePtr, width, x, y);
        case GS_PSM_Z16S:
            return GSPSMCT16::addrPSMZ16S(basePtr, width, x, y);
        default:
            return 0u;
        }
    }


    // Conservative VRAM page sets, used to decide when the texture page cache must snapshot a page.
    constexpr uint32_t kVramPageCount = GSMem::MEMORY_SIZE / GSMem::TexturePageCache::kPageSize;

    struct PageSpan
    {
        uint32_t first = 0;
        uint32_t count = 0;
    };

    void psmPageShift(uint32_t psm, uint32_t &widthShift, uint32_t &heightShift)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
            widthShift = 6u;
            heightShift = 6u;
            break;
        case GS_PSM_T8:
            widthShift = 7u;
            heightShift = 6u;
            break;
        case GS_PSM_T4:
            widthShift = 7u;
            heightShift = 7u;
            break;
        default:
            widthShift = 6u;
            heightShift = 5u;
            break;
        }
    }

    // Pages a buffer can touch for pixels in [x, maxX] x [y, maxY]. A base block that is not page aligned
    // spills its swizzled blocks into the following page, so that page is included too.
    PageSpan pageSpan(uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t maxX, uint32_t maxY)
    {
        uint32_t widthShift = 6u;
        uint32_t heightShift = 5u;
        psmPageShift(psm, widthShift, heightShift);
        const uint64_t stride = (bw * 64u) >> widthShift;
        const uint64_t first = baseBlock / 32u + (y >> heightShift) * stride + (x >> widthShift);
        const uint64_t last = baseBlock / 32u + (maxY >> heightShift) * stride + (maxX >> widthShift) + ((baseBlock % 32u) != 0u ? 1u : 0u);
        PageSpan span{};
        span.first = static_cast<uint32_t>(first % kVramPageCount);
        span.count = static_cast<uint32_t>(std::min<uint64_t>(last - first + 1u, kVramPageCount));
        return span;
    }

    bool spanHasPage(const PageSpan &span, uint32_t page)
    {
        return ((page + kVramPageCount - span.first) % kVramPageCount) < span.count;
    }

    bool spansOverlap(const PageSpan &a, const PageSpan &b)
    {
        if (a.count == 0u || b.count == 0u)
            return false;
        return a.count + b.count > kVramPageCount || spanHasPage(a, b.first) || spanHasPage(b, a.first);
    }


    // Palette versions are unique across backends: expanded palettes are cached per thread, and a new
    // backend can reuse a destroyed one's address.
    uint64_t nextClutGeneration()
    {
        static std::atomic<uint64_t> generation{0};
        return generation.fetch_add(1u, std::memory_order_relaxed) + 1u;
    }

    std::atomic<uint32_t> s_debugPrimitiveCount{0};
    std::atomic<uint32_t> s_debugPixelCount{0};
    std::atomic<uint32_t> s_debugContext1PrimitiveCount{0};
    std::atomic<uint32_t> s_debugFbp150PixelCount{0};

    int wrapTextureCoordinate(int coordinate,
                              int textureSize,
                              uint8_t mode,
                              uint16_t regionMin,
                              uint16_t regionMax)
    {
        switch (mode & 0x3u)
        {
        case 0: // REPEAT
            return static_cast<int>(static_cast<uint32_t>(coordinate) & static_cast<uint32_t>(textureSize - 1));
        case 1: // CLAMP
            return clampInt(coordinate, 0, textureSize - 1);
        case 2: // REGION_CLAMP
            return std::min(std::max(coordinate, static_cast<int>(regionMin)), static_cast<int>(regionMax));
        case 3: // REGION_REPEAT
            return static_cast<int>((static_cast<uint32_t>(coordinate) & static_cast<uint32_t>(regionMin)) | static_cast<uint32_t>(regionMax));
        default:
            return coordinate;
        }
    }

    PS2_FORCE_INLINE bool passesAlphaTest(uint64_t testReg, uint8_t alpha)
    {
        if ((testReg & 0x1u) == 0u)
            return true;

        const uint8_t atst = static_cast<uint8_t>((testReg >> 1) & 0x7u);
        const uint8_t aref = static_cast<uint8_t>((testReg >> 4) & 0xFFu);

        switch (atst)
        {
        case 0:
            return false;
        case 1:
            return true;
        case 2:
            return alpha < aref;
        case 3:
            return alpha <= aref;
        case 4:
            return alpha == aref;
        case 5:
            return alpha >= aref;
        case 6:
            return alpha > aref;
        case 7:
            return alpha != aref;
        default:
            return true;
        }
    }

    struct PixelWriteMask
    {
        bool writeRgb = true;
        bool writeAlpha = true;
        bool writeDepth = true;

        bool writesFramebuffer() const
        {
            return writeRgb || writeAlpha;
        }

        bool writesAnything() const
        {
            return writesFramebuffer() || writeDepth;
        }
    };

    // Runs for every pixel; as a call it showed up on its own in raster profiles.
    PS2_FORCE_INLINE PixelWriteMask classifyAlphaTest(uint64_t testReg, uint8_t alpha, uint8_t framePsm)
    {
        const bool pass = passesAlphaTest(testReg, alpha);
        if (pass)
            return {};

        // TEST.AFAIL controls what happens when the alpha comparison fails.
        switch (static_cast<uint8_t>((testReg >> 12) & 0x3u))
        {
        case 1: // FB_ONLY
            return {true, true, false};
        case 2: // ZB_ONLY
            return {false, false, true};
        case 3: // RGB_ONLY
            // RGB_ONLY is only distinct for RGBA32. The GS treats it as
            // FB_ONLY for RGB24 and RGBA16 framebuffers.
            if (framePsm == GS_PSM_CT32)
                return {true, false, false};
            return {true, true, false};
        case 0: // KEEP
        default:
            return {false, false, false};
        }
    }

    bool passesDestinationAlphaTest(uint64_t testReg, uint8_t framePsm, uint32_t rawFramebufferPixel)
    {
        const bool date = ((testReg >> 14) & 0x1u) != 0u;
        if (!date)
            return true;

        const bool datm = ((testReg >> 15) & 0x1u) != 0u;
        switch (framePsm)
        {
        case GS_PSM_CT32:
            return (((rawFramebufferPixel >> 31) & 0x1u) != 0u) == datm;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
            return (((rawFramebufferPixel >> 15) & 0x1u) != 0u) == datm;
        case GS_PSM_CT24:
            // RGB24 has no destination alpha, so DATE always passes.
            return true;
        default:
            return true;
        }
    }

    struct TextureCombineResult
    {
        uint8_t r;
        uint8_t g;
        uint8_t b;
        uint8_t a;
    };

    TextureCombineResult combineTexture(const GSTex0Reg &tex,
                                        uint8_t vr,
                                        uint8_t vg,
                                        uint8_t vb,
                                        uint8_t va,
                                        uint8_t tr,
                                        uint8_t tg,
                                        uint8_t tb,
                                        uint8_t ta)
    {
        const bool textureHasAlpha = tex.tcc != 0u;
        TextureCombineResult out{tr, tg, tb, textureHasAlpha ? ta : va};

        switch (tex.tfx)
        {
        case 0: // MODULATE
            out.r = clampU8((tr * vr) >> 7);
            out.g = clampU8((tg * vg) >> 7);
            out.b = clampU8((tb * vb) >> 7);
            out.a = textureHasAlpha ? clampU8((ta * va) >> 7) : va;
            break;
        case 1: // DECAL
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        case 2: // HIGHLIGHT
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? clampU8(ta + va) : va;
            break;
        case 3: // HIGHLIGHT2
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? ta : va;
            break;
        default:
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        }

        return out;
    }

    uint32_t swizzleClutIndexCSM1(uint32_t index)
    {
        // CSM1 swaps address bits 3 and 4. Preserve the remaining bits:
        // 16-bit CLUTs expose a ninth address bit through CSA[4].
        return (index & ~0x18u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
    }

    bool isFourBitIndexedPsm(uint8_t psm)
    {
        return psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    bool isEightBitIndexedPsm(uint8_t psm)
    {
        return psm == GS_PSM_T8 || psm == GS_PSM_T8H;
    }

    uint8_t lerpChannel(uint8_t c00, uint8_t c10, uint8_t c01, uint8_t c11, float fx, float fy)
    {
        const float top = static_cast<float>(c00) + (static_cast<float>(c10) - static_cast<float>(c00)) * fx;
        const float bottom = static_cast<float>(c01) + (static_cast<float>(c11) - static_cast<float>(c01)) * fx;
        // Same as lround after the clamp: negative values clamp to 0 either way.
        return clampU8(static_cast<int>(top + (bottom - top) * fy + 0.5f));
    }

    // lerpChannel for all four channels at once. Only for weights in [0, 1], where every intermediate stays
    // within the channels' range and the vector rounding (fused multiply-adds, then round half away from
    // zero) gives what the scalar code computes.
    uint32_t lerpTexels(uint32_t c00, uint32_t c10, uint32_t c01, uint32_t c11, float fx, float fy)
    {
#if defined(__ARM_NEON)
        auto channels = [](uint32_t texel)
        {
            const uint8x8_t bytes = vreinterpret_u8_u32(vdup_n_u32(texel));
            return vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(bytes))));
        };
        const float32x4_t f00 = channels(c00);
        const float32x4_t f10 = channels(c10);
        const float32x4_t f01 = channels(c01);
        const float32x4_t f11 = channels(c11);
        const float32x4_t top = vfmaq_n_f32(f00, vsubq_f32(f10, f00), fx);
        const float32x4_t bottom = vfmaq_n_f32(f01, vsubq_f32(f11, f01), fx);
        const uint32x4_t rounded = vreinterpretq_u32_s32(vcvtaq_s32_f32(vfmaq_n_f32(top, vsubq_f32(bottom, top), fy)));
        const uint8x8_t packed = vmovn_u16(vcombine_u16(vmovn_u32(rounded), vdup_n_u16(0)));
        return vget_lane_u32(vreinterpret_u32_u8(packed), 0);
#else
        uint32_t out = 0u;
        for (uint32_t shift = 0; shift < 32u; shift += 8u)
            out |= static_cast<uint32_t>(lerpChannel(static_cast<uint8_t>(c00 >> shift), static_cast<uint8_t>(c10 >> shift),
                                                     static_cast<uint8_t>(c01 >> shift), static_cast<uint8_t>(c11 >> shift), fx, fy))
                   << shift;
        return out;
#endif
    }
}

namespace
{
    static constexpr uint32_t kDefaultDisplayWidth = 640u;
    static constexpr uint32_t kDefaultDisplayHeight = 448u;
    static constexpr uint32_t kHostFrameWidth = 640u;
    static constexpr uint32_t kHostFrameHeight = 512u;

    uint16_t encodeFramePixelPSMCT16(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        return static_cast<uint16_t>(((r >> 3) & 0x1Fu) |
                                     (((g >> 3) & 0x1Fu) << 5) |
                                     (((b >> 3) & 0x1Fu) << 10) |
                                     ((a >= 0x40u) ? 0x8000u : 0u));
    }

    void decodeDisplaySize(uint64_t display64, uint32_t &outWidth, uint32_t &outHeight)
    {
        const uint32_t dw = static_cast<uint32_t>((display64 >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display64 >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display64 >> 23) & 0x0Fu);

        outWidth = (dw + 1u) / (magh + 1u);
        outHeight = dh + 1u;
        if (outWidth < 64u || outHeight < 64u)
        {
            outWidth = kDefaultDisplayWidth;
            outHeight = kDefaultDisplayHeight;
        }
        outWidth = std::min<uint32_t>(outWidth, kHostFrameWidth);
        outHeight = std::min<uint32_t>(outHeight, kHostFrameHeight);
    }

    GSFrameReg decodeDisplayFrame(uint64_t dispfb64)
    {
        GSFrameReg frame{};
        frame.fbp = static_cast<uint32_t>(dispfb64 & 0x1FFu);
        frame.fbw = static_cast<uint32_t>((dispfb64 >> 9) & 0x3Fu);
        frame.psm = static_cast<uint8_t>((dispfb64 >> 15) & 0x1Fu);
        return frame;
    }

    struct GSDisplayReadOrigin
    {
        uint32_t x = 0u;
        uint32_t y = 0u;
    };

    GSDisplayReadOrigin decodeDisplayReadOrigin(uint64_t dispfb64)
    {
        return {
            static_cast<uint32_t>((dispfb64 >> 32) & 0x7FFu),
            static_cast<uint32_t>((dispfb64 >> 43) & 0x7FFu)};
    }

    bool hasDisplaySetup(uint64_t display64, const GSFrameReg &frame)
    {
        const uint32_t dw = static_cast<uint32_t>((display64 >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display64 >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display64 >> 23) & 0x0Fu);
        return frame.fbw != 0u || dw != 0u || dh != 0u || magh != 0u;
    }

    struct GSPmodeState
    {
        bool enableCrt1 = false;
        bool enableCrt2 = false;
        bool mmod = false;
        bool amod = false;
        bool slbg = false;
        uint8_t alp = 0u;
    };

    GSPmodeState decodePmode(uint64_t pmode64)
    {
        return {
            (pmode64 & 0x1ull) != 0ull,
            (pmode64 & 0x2ull) != 0ull,
            ((pmode64 >> 5) & 0x1ull) != 0ull,
            ((pmode64 >> 6) & 0x1ull) != 0ull,
            ((pmode64 >> 7) & 0x1ull) != 0ull,
            static_cast<uint8_t>((pmode64 >> 8) & 0xFFu)};
    }

    struct GSSmode2State
    {
        bool interlaced = false;
        bool frameMode = true;
    };

    GSSmode2State decodeSMode2(uint64_t smode2)
    {
        return {(smode2 & 0x1ull) != 0ull, ((smode2 >> 1) & 0x1ull) != 0ull};
    }

    void normalizePresentationAlpha(std::vector<uint8_t> &pixels, uint32_t width, uint32_t height)
    {
        for (uint32_t y = 0; y < height; ++y)
        {
            uint8_t *row = pixels.data() + y * kHostFrameWidth * 4u;
            for (uint32_t x = 0; x < width; ++x)
                row[x * 4u + 3u] = 255u;
        }
    }

    uint8_t blendPresentationChannel(uint8_t src, uint8_t dst, uint32_t factor)
    {
        const int delta = static_cast<int>(src) - static_cast<int>(dst);
        return GSInternal::clampU8(static_cast<int>(dst) + ((delta * static_cast<int>(factor)) / 255));
    }

    uint32_t countNonBlackPixels(const std::vector<uint8_t> &pixels, uint32_t width, uint32_t height)
    {
        uint32_t count = 0u;
        for (uint32_t y = 0; y < height; ++y)
        {
            const uint8_t *row = pixels.data() + y * kHostFrameWidth * 4u;
            for (uint32_t x = 0; x < width; ++x)
            {
                if (row[x * 4u] != 0u || row[x * 4u + 1u] != 0u || row[x * 4u + 2u] != 0u)
                    ++count;
            }
        }
        return count;
    }
}

GSCpuBackend::GSCpuBackend()
{
    using namespace GSMem;
    static std::once_flag lookupTablesOnce;
    std::call_once(lookupTablesOnce, []()
                   { InitLookupTables(); });
    for (size_t i = 0; i < kPsmHandlerCount; ++i)
    {
        switch (i)
        {
        case GS_PSM_CT32:
            m_readVramFuncs[i] = ReadCT32;
            m_writeVramFuncs[i] = WriteCT32;
            break;
        case GS_PSM_CT24:
            m_readVramFuncs[i] = ReadCT24;
            m_writeVramFuncs[i] = WriteCT24;
            break;
        case GS_PSM_CT16:
            m_readVramFuncs[i] = ReadCT16;
            m_writeVramFuncs[i] = WriteCT16;
            break;
        case GS_PSM_CT16S:
            m_readVramFuncs[i] = ReadCT16S;
            m_writeVramFuncs[i] = WriteCT16S;
            break;
        case GS_PSM_T8:
            m_readVramFuncs[i] = ReadP8;
            m_writeVramFuncs[i] = WriteP8;
            break;
        case GS_PSM_T8H:
            m_readVramFuncs[i] = ReadP8H;
            m_writeVramFuncs[i] = WriteP8H;
            break;
        case GS_PSM_T4:
            m_readVramFuncs[i] = ReadP4;
            m_writeVramFuncs[i] = WriteP4;
            break;
        case GS_PSM_T4HH:
            m_readVramFuncs[i] = ReadP4HH;
            m_writeVramFuncs[i] = WriteP4HH;
            break;
        case GS_PSM_T4HL:
            m_readVramFuncs[i] = ReadP4HL;
            m_writeVramFuncs[i] = WriteP4HL;
            break;
        case GS_PSM_Z32:
            m_readVramFuncs[i] = ReadZ32;
            m_writeVramFuncs[i] = WriteZ32;
            break;
        case GS_PSM_Z24:
            m_readVramFuncs[i] = ReadZ24;
            m_writeVramFuncs[i] = WriteZ24;
            break;
        case GS_PSM_Z16:
            m_readVramFuncs[i] = ReadZ16;
            m_writeVramFuncs[i] = WriteZ16;
            break;
        case GS_PSM_Z16S:
            m_readVramFuncs[i] = ReadZ16S;
            m_writeVramFuncs[i] = WriteZ16S;
            break;
        default:
            m_readVramFuncs[i] = ReadNull;
            m_writeVramFuncs[i] = WriteNull;
            break;
        }
    }
    Reset();
}



class GSCpuBackend::RasterWorkers
{
public:
    explicit RasterWorkers(uint32_t participants)
        : m_participants(participants)
    {
        for (uint32_t index = 1; index < participants; ++index)
            m_threads.emplace_back([this, index]() { loop(index); });
    }

    ~RasterWorkers()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_start.notify_all();
        for (std::thread &thread : m_threads)
            thread.join();
    }

    uint32_t participants() const { return m_participants; }

    // Starts job on the worker threads only; the caller joins it with finish(), which also runs it on the
    // calling thread so the caller helps with whatever is left instead of waiting.
    void start(const std::function<void(uint32_t)> *job)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_job = job;
            m_remaining = m_participants - 1u;
            ++m_generation;
        }
        m_start.notify_all();
    }

    void finish()
    {
        (*m_job)(0u);
        std::unique_lock<std::mutex> lock(m_mutex);
        m_done.wait(lock, [this]() { return m_remaining == 0u; });
        m_job = nullptr;
    }

    // Runs band(i) for i in [0, bands), each once, with every participant taking the next band as it
    // finishes one, so a band that was estimated low does not leave the others waiting.
    void runBands(uint32_t bands, const std::function<void(uint32_t)> &band)
    {
        std::atomic<uint32_t> next{0u};
        const std::function<void(uint32_t)> job = [&](uint32_t)
        {
            for (uint32_t i = next.fetch_add(1u, std::memory_order_relaxed); i < bands; i = next.fetch_add(1u, std::memory_order_relaxed))
                band(i);
        };
        run(job);
    }

    // Runs job(i) for every participant; the caller is participant 0.
    void run(const std::function<void(uint32_t)> &job)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_job = &job;
            m_remaining = m_participants - 1u;
            ++m_generation;
        }
        m_start.notify_all();
        job(0u);
        std::unique_lock<std::mutex> lock(m_mutex);
        m_done.wait(lock, [this]() { return m_remaining == 0u; });
        m_job = nullptr;
    }

private:
    void loop(uint32_t index)
    {
        uint64_t seen = 0;
        for (;;)
        {
            const std::function<void(uint32_t)> *job = nullptr;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_start.wait(lock, [&]() { return m_stop || m_generation != seen; });
                if (m_stop)
                    return;
                seen = m_generation;
                job = m_job;
            }
            (*job)(index);
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (--m_remaining == 0u)
                    m_done.notify_one();
            }
        }
    }

    uint32_t m_participants = 1;
    std::vector<std::thread> m_threads;
    std::mutex m_mutex;
    std::condition_variable m_start;
    std::condition_variable m_done;
    const std::function<void(uint32_t)> *m_job = nullptr;
    uint64_t m_generation = 0;
    uint32_t m_remaining = 0;
    bool m_stop = false;
};

namespace
{
    uint32_t defaultRasterParticipants()
    {
        static const uint32_t participants = []()
        {
            if (const char *value = std::getenv("PS2X_GS_THREADS"))
                return static_cast<uint32_t>(std::clamp(std::atoi(value), 1, 16));
            // The EE game thread and the host window each need a core; 3D scenes are fill-rate bound and
            // keep scaling with every raster thread up to that (20 -> 27 vblanks/s on 8 cores going 4 -> 6).
            const uint32_t cores = std::max(1u, std::thread::hardware_concurrency());
            return std::clamp(cores > 2u ? cores - 2u : 1u, 1u, 8u);
        }();
        return participants;
    }

    constexpr size_t kMaxPendingPrimitives = 8192u;
    // Row ranges per participant: pixel estimates are only bounding boxes, and a participant can run on a
    // slow core or be preempted, so ranges down to single 8-row groups taken on demand keep every participant
    // busy until the batch ends (4 per participant left workers 16% idle in 3D scenes).
    constexpr uint32_t kBandsPerWorker = 32u;
    constexpr uint64_t kMaxPendingPixels = 1u << 22u;
    // Below this, waking the workers costs more than drawing the batch on the calling thread.
    constexpr uint64_t kMinParallelPixels = 16384u;

    // T8H/T4HL/T4HH texels are the top byte of 32-bit words, which RGB24/Z24 writes never change, so such a
    // texture can share pages with a 24-bit colour or depth buffer without depending on what is drawn.
    bool readsTopByteOnly(uint32_t psm)
    {
        return psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    bool keepsTopByte(uint32_t psm)
    {
        return psm == GS_PSM_CT24 || psm == GS_PSM_Z24;
    }

    // Page spans are marked and tested a word at a time (PageMask); a span may wrap past page 511.
    void markPages(PageMask &pages, const PageSpan &span)
    {
        if (span.count == 0u)
            return;
        if (span.count >= 512u)
        {
            pages.set();
            return;
        }
        const uint32_t first = span.first & 511u;
        const uint32_t head = std::min(span.count, 512u - first);
        pages.setLinear(first, head);
        if (head < span.count)
            pages.setLinear(0u, span.count - head);
    }

    bool anyPage(const PageMask &pages, const PageSpan &span)
    {
        if (span.count == 0u)
            return false;
        if (span.count >= 512u)
            return pages.any();
        const uint32_t first = span.first & 511u;
        const uint32_t head = std::min(span.count, 512u - first);
        return pages.anyLinear(first, head) || (head < span.count && pages.anyLinear(0u, span.count - head));
    }

    struct PixelBounds
    {
        int x0 = 0;
        int y0 = 0;
        int x1 = -1;
        int y1 = -1;

        bool empty() const { return x1 < x0 || y1 < y0; }
        uint64_t area() const { return empty() ? 0u : static_cast<uint64_t>(x1 - x0 + 1) * static_cast<uint64_t>(y1 - y0 + 1); }
    };

    // Pixels a primitive can draw: its vertex box (rounded outwards, as every rasterizer stays inside it)
    // within the scissor.
    PixelBounds primitiveBounds(const GSPrimitiveBatch &batch)
    {
        const auto &ctx = batch.state.context;
        float minX = batch.vertices[0].x, maxX = minX, minY = batch.vertices[0].y, maxY = minY;
        for (uint32_t i = 1; i < std::min<uint32_t>(batch.vertexCount, 3u); ++i)
        {
            minX = std::min(minX, batch.vertices[i].x);
            maxX = std::max(maxX, batch.vertices[i].x);
            minY = std::min(minY, batch.vertices[i].y);
            maxY = std::max(maxY, batch.vertices[i].y);
        }
        auto toPixel = [](double value, int offset, int lo, int hi)
        {
            const double pixel = value - static_cast<double>(offset);
            if (!(pixel >= static_cast<double>(lo)))
                return lo;
            if (pixel > static_cast<double>(hi))
                return hi;
            return static_cast<int>(pixel);
        };
        const int ofx = static_cast<int>(ctx.xyoffset.ofx >> 4);
        const int ofy = static_cast<int>(ctx.xyoffset.ofy >> 4);
        const int sx0 = static_cast<int>(ctx.scissor.x0), sx1 = static_cast<int>(ctx.scissor.x1);
        const int sy0 = static_cast<int>(ctx.scissor.y0), sy1 = static_cast<int>(ctx.scissor.y1);
        PixelBounds bounds;
        if (std::isnan(minX) || std::isnan(maxX) || std::isnan(minY) || std::isnan(maxY))
            return {sx0, sy0, sx1, sy1};
        if (maxX - ofx < sx0 || minX - ofx > sx1 + 1 || maxY - ofy < sy0 || minY - ofy > sy1 + 1)
            return bounds;
        bounds.x0 = toPixel(std::floor(static_cast<double>(minX)), ofx, sx0, sx1);
        bounds.x1 = toPixel(std::ceil(static_cast<double>(maxX)), ofx, sx0, sx1);
        bounds.y0 = toPixel(std::floor(static_cast<double>(minY)), ofy, sy0, sy1);
        bounds.y1 = toPixel(std::ceil(static_cast<double>(maxY)), ofy, sy0, sy1);
        return bounds;
    }

    // Each row also costs some setup besides its pixels.
    constexpr uint64_t kRowCost = 8u;

    void addRowWeights(std::array<uint64_t, 256> &weights, const PixelBounds &bounds)
    {
        if (bounds.empty())
            return;
        const uint64_t width = static_cast<uint64_t>(bounds.x1 - bounds.x0 + 1) + kRowCost;
        for (int group = bounds.y0 >> 3; group <= (bounds.y1 >> 3) && group < 256; ++group)
        {
            const int rows = std::min(bounds.y1, group * 8 + 7) - std::max(bounds.y0, group * 8) + 1;
            weights[static_cast<size_t>(group)] += width * static_cast<uint64_t>(rows);
        }
    }
}

void GSCpuBackend::BalanceRows(const RowWeights &weights, uint32_t participants, std::vector<RowRange> &ranges)
{
    // Contiguous ranges keep each band's writes together; cuts fall between 8-row groups, which no
    // swizzled block straddles.
    ranges.assign(participants, RowRange{});
    uint64_t total = 0u;
    for (uint64_t weight : weights)
        total += weight;
    uint64_t sum = 0u;
    uint32_t band = 0u;
    int begin = std::numeric_limits<int>::min();
    for (uint32_t group = 0; group < kRowGroups && band + 1u < participants; ++group)
    {
        sum += weights[group];
        while (band + 1u < participants && sum * participants >= total * (band + 1u))
        {
            const int end = static_cast<int>((group + 1u) * 8u);
            ranges[band] = {begin, end};
            begin = end;
            ++band;
        }
    }
    ranges[band] = {begin, std::numeric_limits<int>::max()};
}

void GSCpuBackend::OrderBands(const RowWeights &weights, const std::vector<RowRange> &ranges, std::vector<uint32_t> &order)
{
    // Heaviest first: a heavy band taken last keeps every other participant waiting for it at the end of
    // the batch.
    std::vector<uint64_t> load(ranges.size(), 0u);
    for (size_t i = 0; i < ranges.size(); ++i)
    {
        const int64_t begin = std::max<int64_t>(ranges[i].begin, 0);
        const int64_t end = std::min<int64_t>(ranges[i].end, static_cast<int64_t>(kRowGroups) * 8);
        for (int64_t group = begin / 8; group < (end + 7) / 8; ++group)
            load[i] += weights[static_cast<size_t>(group)];
    }
    order.resize(ranges.size());
    for (uint32_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return load[a] > load[b]; });
}

GSCpuBackend::~GSCpuBackend()
{
    SetAsync(false);
    // Workers must not outlive the batch they draw, nor the batch the backend that owns it.
    std::lock_guard<std::mutex> lock(m_mutex);
    WaitInFlightUnlocked();
}

void GSCpuBackend::SetRasterThreads(uint32_t participants)
{
    WaitForQueue();
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Other);
    m_rasterParticipants = participants;
}

uint32_t GSCpuBackend::RasterParticipants() const
{
    return m_rasterParticipants != 0u ? m_rasterParticipants : defaultRasterParticipants();
}

namespace
{
    // Draws into a texture's pages retire its generated mipmaps only when asked: the game declares textures
    // larger than it uploads, so their page ranges reach into the frame buffers drawn every frame.
    bool autoMipTracksDraws()
    {
        static const bool on = std::getenv("PS2X_GS_AUTOMIP_DRAWS") != nullptr;
        return on;
    }
}

void GSCpuBackend::QueuePrimitive(const GSPrimitiveBatch &batch)
{
    const GSDrawState &state = batch.state;
    const auto &ctx = state.context;
    const uint32_t maxX = ctx.scissor.x1;
    const uint32_t maxY = ctx.scissor.y1;
    const uint32_t fbw = std::max<u32>(ctx.frame.fbw, 1u);
    const PageSpan frame = pageSpan(GSInternal::framePageBaseToBlock(ctx.frame.fbp), fbw, ctx.frame.psm, 0u, 0u, maxX, maxY);
    const PageSpan depth = pageSpan(GSInternal::framePageBaseToBlock(ctx.zbuf.zbp), fbw, ctx.zbuf.psm, 0u, 0u, maxX, maxY);
    PageSpan texture{};
    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const uint32_t extentU = (ctx.clamp & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureWidth, 1u);
        const uint32_t extentV = ((ctx.clamp >> 2) & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureHeight, 1u);
        texture = pageSpan(tex.tbp0, tex.tbw, tex.psm, 0u, 0u, extentU - 1u, extentV - 1u);
    }
    // T8H/T4HL/T4HH sample only the top byte of 32-bit words, which RGB24/Z24 writes leave alone, so
    // such reads do not depend on the order of those writes.
    const bool topReader = texture.count != 0u && readsTopByteOnly(ctx.tex0.psm);
    const PageSpan frameTop = keepsTopByte(ctx.frame.psm) ? PageSpan{} : frame;
    const PageSpan depthTop = keepsTopByte(ctx.zbuf.psm) ? PageSpan{} : depth;
    auto readsChanged = [&](const PageSpan &written, const PageSpan &writtenTop)
    {
        return topReader ? spansOverlap(texture, writtenTop) : spansOverlap(texture, written);
    };

    // A pixel's colour and depth must not share memory, and the primitive must not sample anything its
    // own writes change; otherwise it is drawn alone, in order.
    if (spansOverlap(frame, depth) || (texture.count != 0u && (readsChanged(frame, frameTop) || readsChanged(depth, depthTop))))
    {
        FlushPendingUnlocked(FlushReason::DrawAlone);
        GSStatTimer timer(kTimeAlone);
        if (gsStatsEnabled())
            gsStats().alonePrims.fetch_add(1u, std::memory_order_relaxed);
        DrawPrimitive(batch);
        return;
    }
    const bool selfAlias = texture.count != 0u && (spansOverlap(texture, frame) || spansOverlap(texture, depth));
    // Tracked batches log overwritten words through direct target addressing, and rely on every
    // primitive reading a texel before writing a pixel and on all of them writing the same pages.
    const bool samplesEveryPixel = state.prim.type == GS_PRIM_SPRITE || state.prim.type == GS_PRIM_TRIANGLE ||
                                   state.prim.type == GS_PRIM_TRISTRIP || state.prim.type == GS_PRIM_TRIFAN;
    const bool trackable = state.prim.tme && samplesEveryPixel && GSMem::TargetPixelOffset(ctx.frame.psm) && GSMem::TargetPixelOffset(ctx.zbuf.psm);
    if (selfAlias && !trackable)
    {
        FlushPendingUnlocked(FlushReason::DrawAlone);
        GSStatTimer timer(kTimeAlone);
        if (gsStatsEnabled())
            gsStats().alonePrims.fetch_add(1u, std::memory_order_relaxed);
        DrawPrimitive(batch);
        return;
    }

    // Every queued primitive must address colour and depth the same way, so a pixel's bytes stay on the
    // row range that owns the pixel.
    const uint64_t targetKey = (static_cast<uint64_t>(ctx.frame.fbp) << 0u) ^ (static_cast<uint64_t>(fbw) << 12u) ^
                               (static_cast<uint64_t>(ctx.frame.psm) << 20u) ^ (static_cast<uint64_t>(ctx.zbuf.zbp) << 28u) ^
                               (static_cast<uint64_t>(ctx.zbuf.psm) << 40u) ^ (1ull << 63u);
    const uint64_t spanKey = (static_cast<uint64_t>(frame.first) << 0u) | (static_cast<uint64_t>(frame.count) << 16u) |
                             (static_cast<uint64_t>(depth.first) << 32u) | (static_cast<uint64_t>(depth.count) << 48u);
    auto aliasesPending = [&]()
    {
        return selfAlias || anyPage(m_pendingWritePages, texture) || anyPage(m_pendingTexturePages, frame) ||
               anyPage(m_pendingTexturePages, depth);
    };
    if (!m_pending.empty())
    {
        const bool readsPendingWrites = topReader ? anyPage(m_pendingTopWritePages, texture) : anyPage(m_pendingWritePages, texture);
        const bool writesPendingReads = anyPage(m_pendingFullTexturePages, frame) || anyPage(m_pendingFullTexturePages, depth) ||
                                        anyPage(m_pendingTexturePages, frameTop) || anyPage(m_pendingTexturePages, depthTop);
        const bool tracked = m_pendingTracked || aliasesPending();
        // An untracked batch that already let a palette load read VRAM cannot become tracked (see LoadClutNow).
        const bool canTrack = m_pendingTrackable && trackable && spanKey == m_pendingSpanKey &&
                              (m_pendingTracked || m_pendingClutReadIndex == 0u);
        FlushReason reason = FlushReason::Count;
        if (targetKey != m_pendingTargetKey)
            reason = FlushReason::TargetChange;
        else if (anyPage(m_pendingDepthPages, frame) || anyPage(m_pendingFramePages, depth))
            reason = FlushReason::TargetOverlap;
        else if (readsPendingWrites)
            reason = FlushReason::ReadsPendingWrites;
        else if (writesPendingReads)
            reason = FlushReason::WritesPendingReads;
        else if (tracked && !canTrack)
            reason = FlushReason::TrackMismatch;
        if (reason != FlushReason::Count)
            FlushPendingAsyncUnlocked(reason);
    }
    if (m_pending.empty())
    {
        m_pendingSpanKey = spanKey;
        m_pendingTrackable = trackable;
    }
    m_pendingTrackable = m_pendingTrackable && trackable && spanKey == m_pendingSpanKey;
    if (!m_pendingTracked && aliasesPending())
    {
        m_pendingTracked = true;
        if (gsStatsEnabled())
        {
            GSStatCounters &stats = gsStats();
            stats.trackStart[selfAlias ? 0 : 1].fetch_add(1u, std::memory_order_relaxed);
            stats.trackSample[0] = ctx.frame.fbp;
            stats.trackSample[1] = ctx.frame.psm;
            stats.trackSample[2] = ctx.zbuf.zbp;
            stats.trackSample[3] = ctx.zbuf.psm;
            stats.trackSample[4] = ctx.tex0.tbp0;
            stats.trackSample[5] = ctx.tex0.psm;
            stats.trackSample[6] = state.prim.type;
        }
    }

    m_pendingTargetKey = targetKey;
    if (autoMipTracksDraws())
    {
        { const PageSpan hwSpan_ = frame; MarkVramWritten(hwSpan_.first, hwSpan_.count); }
        { const PageSpan hwSpan_ = depth; MarkVramWritten(hwSpan_.first, hwSpan_.count); }
    }
    markPages(m_pendingWritePages, frame);
    markPages(m_pendingWritePages, depth);
    markPages(m_pendingFramePages, frame);
    markPages(m_pendingDepthPages, depth);
    markPages(m_pendingTopWritePages, frameTop);
    markPages(m_pendingTopWritePages, depthTop);
    markPages(m_pendingTexturePages, texture);
    if (!topReader)
        markPages(m_pendingFullTexturePages, texture);
    int32_t clutIndex = -1;
    if (state.prim.tme && (isFourBitIndexedPsm(ctx.tex0.psm) || isEightBitIndexedPsm(ctx.tex0.psm)))
    {
        const uint64_t clutKey = (static_cast<uint64_t>(ctx.tex0.cpsm) << 0u) | (static_cast<uint64_t>(ctx.tex0.csm) << 8u) |
                                 (static_cast<uint64_t>(ctx.tex0.csa) << 16u) | (static_cast<uint64_t>(ctx.tex0.psm) << 24u) |
                                 (static_cast<uint64_t>(state.texa.ta0) << 32u) | (static_cast<uint64_t>(state.texa.ta1) << 40u) |
                                 (static_cast<uint64_t>(state.texa.aem ? 1u : 0u) << 48u);
        if (m_pendingCluts.empty() || m_pendingClutGeneration != m_clutGeneration || m_pendingClutKey != clutKey)
        {
            m_pendingCluts.emplace_back();
            ExpandClut(state, m_pendingCluts.back().data());
            m_pendingClutGeneration = m_clutGeneration;
            m_pendingClutKey = clutKey;
        }
        clutIndex = static_cast<int32_t>(m_pendingCluts.size() - 1u);
    }
    m_pendingClutIndex.push_back(clutIndex);
    m_pendingAutoMip.push_back(LookupAutoMip(batch, clutIndex));
    m_pending.push_back(batch);
    const PixelBounds bounds = primitiveBounds(batch);
    // A row of slack on each side: bands only use this to skip primitives that cannot reach them.
    m_pendingRows.push_back(bounds.empty() ? RowRange{0, -1} : RowRange{bounds.y0 - 1, bounds.y1 + 1});
    addRowWeights(m_pendingRowWeights, bounds);
    m_pendingPixels += bounds.area();
    if (m_pending.size() >= kMaxPendingPrimitives || m_pendingPixels >= kMaxPendingPixels)
        FlushPendingAsyncUnlocked(FlushReason::Full);
}

void GSCpuBackend::ClearPendingUnlocked()
{
    m_pending.clear();
    m_pendingCluts.clear();
    m_pendingClutIndex.clear();
    m_pendingAutoMip.clear();
    m_lastAutoMipClutIndex = -2;
    m_pendingRows.clear();
    m_pendingClutGeneration = UINT64_MAX;
    m_pendingClutReadIndex = 0u;
    m_pendingWritePages.reset();
    m_pendingTexturePages.reset();
    m_pendingFramePages.reset();
    m_pendingDepthPages.reset();
    m_pendingFullTexturePages.reset();
    m_pendingTopWritePages.reset();
    m_pendingTracked = false;
    m_pendingTrackable = true;
    m_pendingPixels = 0u;
    m_pendingRowWeights.fill(0u);
}

void GSCpuBackend::AddRasterStats(const RasterStats &stats)
{
    GSStatCounters &s = gsStats();
    s.boxPixels.fetch_add(stats.boxPixels, std::memory_order_relaxed);
    s.insidePixels.fetch_add(stats.insidePixels, std::memory_order_relaxed);
    s.writtenPixels.fetch_add(stats.writtenPixels, std::memory_order_relaxed);
    s.texSamples.fetch_add(stats.texSamples, std::memory_order_relaxed);
    s.bigBoxPixels.fetch_add(stats.bigBoxPixels, std::memory_order_relaxed);
    s.bigInsidePixels.fetch_add(stats.bigInsidePixels, std::memory_order_relaxed);
}

void GSCpuBackend::FlushPendingUnlocked(FlushReason reason)
{
    FlushPendingAsyncUnlocked(reason);
    WaitInFlightUnlocked();
    // Nothing queued or in flight can still sample a retired mipmap set.
    FreeRetiredAutoMips();
}

void GSCpuBackend::WaitInFlightUnlocked()
{
    if (!m_inflight.active)
        return;
    InFlight &f = m_inflight;
    if (!f.inlineBand)
    {
        GSStatTimer timer(f.tracked ? kTimeTracked : kTimeUntracked);
        m_workers->finish();
    }
    f.active = false;
    for (uint32_t i = 0; i < f.bandStats.size(); ++i)
    {
        AddRasterStats(f.bandStats[i]);
        if (f.tracked)
            gsStats().undoEntries.fetch_add(m_undoLogs[i].size(), std::memory_order_relaxed);
    }
    if (f.tracked)
        FinishTracked();
    else
        FinishUntracked();
}

void GSCpuBackend::FlushPendingAsyncUnlocked(FlushReason reason)
{
    if (m_gpu)
    {
        // CPU accesses ask the GPU rasterizer for exactly the pages they need (GpuBeforeRead/Write);
        // only an explicit sync starts the queued batch.
        if (reason == FlushReason::Readback)
            m_gpu->Flush();
        return;
    }
    // One batch in flight at a time: the next one may sample what this one draws.
    WaitInFlightUnlocked();
    if (m_pending.empty())
        return;
    const bool statsEnabled = gsStatsEnabled();
    if (statsEnabled)
        gsStats().flushes[static_cast<size_t>(reason)].fetch_add(1u, std::memory_order_relaxed);

    bool parallel = m_pendingPixels >= kMinParallelPixels && RasterParticipants() > 1u;
    // A tracked batch too small to wake the workers is still drawn as a band, on this thread: drawn serially
    // it would get palette loads queued in between wrong (see LoadClutNow).
    bool inlineBand = false;
    uint32_t livePage = 0u;
    if (m_pendingTracked && m_texturePageCache.MatchesVram(m_vram))
    {
        // Bands read pages in place; the serial cache state is rebuilt afterwards from VRAM.
        inlineBand = !parallel;
        parallel = true;
    }
    else if (parallel && m_pendingTracked)
    {
        parallel = false;
    }
    else if (parallel && !m_texturePageCache.LivePage(livePage) && m_texturePageCache.CachedPage(livePage))
    {
        // Workers read pages in place, which matches a copied page only if VRAM still holds the same bytes.
        if (!m_texturePageCache.MatchesVram(m_vram))
            parallel = false;
        else
            m_texturePageCache.MakeLive();
    }

    const int kind = parallel ? (m_pendingTracked ? 0 : 1) : 2;
    if (statsEnabled)
    {
        GSStatCounters &stats = gsStats();
        stats.batches[kind].fetch_add(1u, std::memory_order_relaxed);
        stats.batchPrims[kind].fetch_add(m_pending.size(), std::memory_order_relaxed);
        stats.batchPixels[kind].fetch_add(m_pendingPixels, std::memory_order_relaxed);
    }
    GSStatTimer timer(kind == 0 ? kTimeTracked : kind == 1 ? kTimeUntracked : kTimeSerialBatch);
    if (parallel)
    {
        LaunchInFlight(m_pendingTracked, inlineBand);
    }
    else
    {
        for (size_t i = 0; i < m_pending.size(); ++i)
        {
            const int32_t clutIndex = m_pendingClutIndex[i];
            DrawPrimitive(m_pending[i], clutIndex >= 0 ? m_pendingCluts[static_cast<size_t>(clutIndex)].data() : nullptr);
        }
    }
    ClearPendingUnlocked();
}

void GSCpuBackend::LaunchInFlight(bool tracked, bool inlineBand)
{
    InFlight &f = m_inflight;
    // The page cached before the batch keeps whatever a sequential draw would leave in it: a page about to
    // be drawn over is snapshotted first, exactly as PrepareTexturePageCache does for the first writer.
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        m_pendingWritePages.test((livePage / GSMem::TexturePageCache::kPageSize) % 512u))
        m_texturePageCache.Snapshot(m_vram);
    f.cachedBefore = UINT32_MAX;
    m_texturePageCache.CachedPage(f.cachedBefore);

    if (!inlineBand && (!m_workers || m_workers->participants() != RasterParticipants()))
        m_workers = std::make_unique<RasterWorkers>(RasterParticipants());
    const uint32_t bands = inlineBand ? 1u : m_workers->participants() * kBandsPerWorker;
    BalanceRows(m_pendingRowWeights, bands, f.bands);
    OrderBands(m_pendingRowWeights, f.bands, f.order);
    f.tracked = tracked;
    f.kept = m_pendingTexturePages & m_pendingWritePages;
    // Grown only: one-band batches alternate with full ones, and each cache holds an 8 KB page.
    if (m_bandCaches.size() < bands)
        m_bandCaches.resize(bands);
    for (uint32_t i = 0; i < bands; ++i)
        m_bandCaches[i].ResetForBand(tracked);
    if (tracked)
    {
        if (m_undoLogs.size() < bands)
            m_undoLogs.resize(bands);
        for (std::vector<UndoEntry> &log : m_undoLogs)
            log.clear();
    }
    else
    {
        f.traces.assign(bands, RasterTrace{});
    }
    f.bandStats.assign(gsStatsEnabled() ? bands : 0u, RasterStats{});
    // The batch leaves the pending state, which the caller refills while the workers draw this one.
    f.prims.swap(m_pending);
    f.cluts.swap(m_pendingCluts);
    f.clutIndex.swap(m_pendingClutIndex);
    f.autoMip.swap(m_pendingAutoMip);
    f.primRows.swap(m_pendingRows);
    f.clutReadIndex = m_pendingClutReadIndex;
    f.next.store(0u, std::memory_order_relaxed);
    f.job = [this, bands](uint32_t)
    {
        for (uint32_t i = m_inflight.next.fetch_add(1u, std::memory_order_relaxed); i < bands;
             i = m_inflight.next.fetch_add(1u, std::memory_order_relaxed))
            RasterizeInFlightBand(m_inflight.order[i]);
    };
    f.active = true;
    f.inlineBand = inlineBand;
    if (inlineBand)
        RasterizeInFlightBand(0u);
    else
        m_workers->start(&f.job);
}

void GSCpuBackend::RasterizeInFlightBand(uint32_t index)
{
    const InFlight &f = m_inflight;
    RasterContext raster{};
    raster.rowBegin = f.bands[index].begin;
    raster.rowEnd = f.bands[index].end;
    raster.cache = &m_bandCaches[index];
    raster.batched = true;
    if (f.tracked)
    {
        raster.trackReads = true;
        raster.undo = &m_undoLogs[index];
        raster.undoPages = &f.kept;
    }
    else
    {
        raster.trace = const_cast<RasterTrace *>(&f.traces[index]);
    }
    raster.stats = f.bandStats.empty() ? nullptr : const_cast<RasterStats *>(&f.bandStats[index]);
    for (size_t i = 0; i < f.prims.size(); ++i)
    {
        // Most primitives miss a given band; skipping them here avoids each one's setup per band.
        if (f.primRows[i].end < raster.rowBegin || f.primRows[i].begin >= raster.rowEnd)
            continue;
        raster.primitive = static_cast<uint32_t>(i);
        const int32_t clutIndex = f.clutIndex[i];
        raster.clut = clutIndex >= 0 ? f.cluts[static_cast<size_t>(clutIndex)].data() : nullptr;
        raster.autoMip = i < f.autoMip.size() ? f.autoMip[i] : nullptr;
        DrawPrimitiveRows(f.prims[i], raster);
    }
}

void GSCpuBackend::FinishTracked()
{
    // Every primitive samples only top bytes of the pages the batch draws into with RGB24/Z24, so every
    // pixel comes out the same drawn in any order. What a serial draw also leaves behind is the texture
    // cache: it copies a drawn-over page when loading it, so the page it ends on can hold words as they
    // were mid-batch.
    const InFlight &f = m_inflight;
    const std::vector<GSMem::TexturePageCache> &caches = m_bandCaches;
    const uint32_t bands = static_cast<uint32_t>(f.bands.size());
    const PageMask &kept = f.kept;
    const uint32_t cachedBefore = f.cachedBefore;

    // The page of the last texel read in serial order is where the cache ends.
    GSMem::TexturePageCache::ReadPosition lastRead{};
    uint32_t lastPage = UINT32_MAX;
    for (uint32_t i = 0; i < bands; ++i)
    {
        if (caches[i].Track().last.after(lastRead))
        {
            lastRead = caches[i].Track().last;
            lastPage = caches[i].Track().lastPage;
        }
    }
    // A palette load from VRAM between queued primitives also read through the cache (a page the batch
    // does not write); it ran before the batch was drawn and left the cache where it ends if nothing
    // after it samples.
    GSMem::TexturePageCache::ReadPosition clutRead{};
    if (f.clutReadIndex > 0u)
        clutRead = {static_cast<uint32_t>(f.clutReadIndex), std::numeric_limits<int>::min(), std::numeric_limits<int>::min(), 0u, true};
    if (!lastRead.after(clutRead))
        return;
    if (!kept.test(lastPage / GSMem::TexturePageCache::kPageSize))
    {
        // Not drawn over: the serial cache reads it in place.
        m_texturePageCache.SetLivePage(lastPage);
        return;
    }

    // The serial cache copied lastPage when it read it right after its latest read of any other page.
    GSMem::TexturePageCache::ReadPosition switchRead{};
    bool switchInsidePixel = false;
    for (uint32_t i = 0; i < bands; ++i)
    {
        const auto &track = caches[i].Track();
        if (!track.last.valid)
            continue;
        // A band ending on another page read that page last; one ending on lastPage read others before.
        const GSMem::TexturePageCache::ReadPosition candidate = track.lastPage != lastPage ? track.last : track.other;
        if (candidate.after(switchRead))
        {
            switchRead = candidate;
            switchInsidePixel = track.lastPage == lastPage && track.switchedInsidePixel;
        }
    }
    if (clutRead.after(switchRead))
    {
        switchRead = clutRead;
        switchInsidePixel = false;
    }
    // With no switch in the batch, a cache already holding the page keeps its copy (snapshotted above if
    // it was read in place); otherwise the page was copied on the batch's first read, before any write.
    if (!switchRead.valid && cachedBefore == lastPage)
        return;

    // Take what VRAM holds now and undo, newest first, every write to the page made after the copy. Each
    // word belongs to one pixel, which one band drew in serial order.
    auto drawnBeforeCopy = [&](const UndoEntry &entry)
    {
        if (!switchRead.valid)
            return false;
        if (entry.primitive != switchRead.primitive)
            return entry.primitive < switchRead.primitive;
        if (entry.y != switchRead.y)
            return entry.y < switchRead.y;
        return switchInsidePixel ? entry.x < switchRead.x : entry.x <= switchRead.x;
    };
    m_pageRebuildScratch.resize(GSMem::TexturePageCache::kPageSize);
    std::memcpy(m_pageRebuildScratch.data(), m_vram + lastPage, GSMem::TexturePageCache::kPageSize);
    for (const std::vector<UndoEntry> &log : m_undoLogs)
        for (auto entry = log.rbegin(); entry != log.rend(); ++entry)
            if (entry->offset - lastPage < GSMem::TexturePageCache::kPageSize && !drawnBeforeCopy(*entry))
                std::memcpy(m_pageRebuildScratch.data() + (entry->offset - lastPage), &entry->old, sizeof(entry->old));
    m_texturePageCache.SetCopy(m_pageRebuildScratch.data(), lastPage);
}

void GSCpuBackend::FinishUntracked()
{
    // Sequentially, the cache would end on the page of the last texel read: the last sampled pixel in
    // primitive then raster order, which lies on exactly one band.
    const InFlight &f = m_inflight;
    const std::vector<RasterTrace> &traces = f.traces;
    int best = -1;
    for (uint32_t i = 0; i < traces.size(); ++i)
    {
        const RasterTrace &trace = traces[i];
        if (!trace.sampled)
            continue;
        if (best < 0)
        {
            best = static_cast<int>(i);
            continue;
        }
        const RasterTrace &current = traces[static_cast<size_t>(best)];
        if (trace.primitive > current.primitive ||
            (trace.primitive == current.primitive && (trace.y > current.y || (trace.y == current.y && trace.x > current.x))))
            best = static_cast<int>(i);
    }
    uint32_t lastPage = 0u;
    if (best >= 0 && traces[static_cast<size_t>(best)].primitive >= f.clutReadIndex &&
        m_bandCaches[static_cast<size_t>(best)].CachedPage(lastPage))
        m_texturePageCache.SetLivePage(lastPage);
}

// ---- GS thread -------------------------------------------------------------------------------------

namespace
{
    // Bounds the backlog: the producer waits rather than queueing several frames of geometry.
    constexpr size_t kMaxQueuedCommands = 2048u;
}

void GSCpuBackend::SetAsync(bool enabled)
{
    if (enabled == m_async)
        return;
    if (enabled)
    {
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            m_queueStop = false;
        }
        m_async = true;
        m_gsThread = std::thread([this]() { RunQueue(); });
        return;
    }
    WaitForQueue();
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_queueStop = true;
    }
    m_queueReady.notify_all();
    m_gsThread.join();
    m_async = false;
}

void GSCpuBackend::SetDisplayRegisters(const GSRegisters *regs)
{
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_displayRegs = regs;
    m_lastQueuedVSync = regs ? regs->vsyncTick.load(std::memory_order_acquire) : 0u;
}

void GSCpuBackend::Enqueue(Command &&command)
{
    bool shouldNotify = false;
    {
        std::unique_lock<std::mutex> lock(m_queueMutex);
        if (m_queue.size() >= kMaxQueuedCommands)
        {
            GsWaitTimer timer(0);
            m_queueProgress.wait(lock, [this]() { return m_queue.size() < kMaxQueuedCommands; });
        }
        const bool wasEmpty = m_queue.empty();
        const bool queuedCapture = QueueCaptureIfDueLocked();
        const bool isSubmit = (command.kind == Command::Kind::Submit);
        m_queue.push_back(std::move(command));
        ++m_queueSubmitted;
        // Batch wakes for Submit bursts so the GS thread doesn't sleep/wake every primitive.
        shouldNotify = queuedCapture || !isSubmit || (wasEmpty && m_queue.size() >= 32u) || m_queue.size() == 32u;
        m_queueWoken = m_queueWoken || shouldNotify;
    }
    if (shouldNotify)
        m_queueReady.notify_one();
}

void GSCpuBackend::QueueVblankCapture(uint64_t tick)
{
    if (!m_async || !m_displayRegs)
        return;
    {
        std::unique_lock<std::mutex> lock(m_queueMutex);
        if (m_queue.size() >= kMaxQueuedCommands)
        {
            GsWaitTimer timer(0);
            m_queueProgress.wait(lock, [this]() { return m_queue.size() < kMaxQueuedCommands; });
        }
        m_inOrderCaptures = true;
        QueueCaptureLocked(tick);
        m_queueWoken = true;
    }
    m_queueReady.notify_one();
}

// Without QueueVblankCapture: the screen capture for the latest vblank, at the first stream position after it.
bool GSCpuBackend::QueueCaptureIfDueLocked()
{
    if (!m_displayRegs || m_inOrderCaptures)
        return false;
    const uint64_t tick = m_displayRegs->vsyncTick.load(std::memory_order_acquire);
    if (tick == m_lastQueuedVSync)
        return false;
    QueueCaptureLocked(tick);
    return true;
}

void GSCpuBackend::QueueCaptureLocked(uint64_t tick)
{
    m_lastQueuedVSync = tick;
    Command capture{};
    capture.kind = Command::Kind::CaptureFrame;
    capture.display.pmode = m_displayRegs->pmode;
    capture.display.smode2 = m_displayRegs->smode2;
    capture.display.dispfb1 = m_displayRegs->dispfb1;
    capture.display.display1 = m_displayRegs->display1;
    capture.display.dispfb2 = m_displayRegs->dispfb2;
    capture.display.display2 = m_displayRegs->display2;
    capture.display.bgcolor = m_displayRegs->bgcolor;
    capture.display.vsyncTick = tick;
    m_queue.push_back(std::move(capture));
    ++m_queueSubmitted;
}

void GSCpuBackend::WaitForQueue() const
{
    if (!m_async)
        return;
    std::unique_lock<std::mutex> lock(m_queueMutex);
    const uint64_t target = m_queueSubmitted;
    // Fewer than 32 primitives lie in the queue without the GS thread having been called (see Enqueue). Whoever waits for them has to call
    // it: the game thread, waiting here, sends nothing more, not even the vblank, and both slept for good (black picture after a mission).
    if (!m_queue.empty() && !m_queueWoken)
    {
        static const bool never = std::getenv("PS2X_TEST_NOWAKE") != nullptr; // as it was, for living_skies/tests/loadloop.sh
        static uint32_t count = 0;
        if (m_queueAsleep && (++count <= 5u || count % 100u == 0u))
            std::fprintf(stderr, "[gs] called for a waiting reader, %zu in the queue (%u times)\n", m_queue.size(), count);
        if (!never)
        {
            m_queueWoken = true;
            m_queueReady.notify_one();
        }
    }
    m_queueProgress.wait(lock, [this, target]() { return m_queueCompleted >= target; });
}

void GSCpuBackend::RunQueue()
{
    ThreadNaming::SetCurrentThreadName("GSThread");
    if (const char *e = std::getenv("PS2X_SAMPLE_HOST"); e && e[0] == '3')
    {
        extern void ps2HostSamplerStartForCurrentThread();
        ps2HostSamplerStartForCurrentThread(); // profile the GS thread
    }
    std::vector<Command> work;
    work.reserve(1024);
    // PS2X_PERF_LOG: share of real time this thread is busy, and how long producers waited for room in the queue.
    static const bool perfLog = std::getenv("PS2X_PERF_LOG") != nullptr;
    int64_t perfIdleNs = 0;
    auto perfWindow = std::chrono::steady_clock::now();
    for (;;)
    {
        work.clear();
        if (perfLog)
        {
            const auto now = std::chrono::steady_clock::now();
            const double windowMs = std::chrono::duration<double, std::milli>(now - perfWindow).count();
            if (windowMs >= 5000.0)
            {
                const double busyMs = windowMs - perfIdleNs / 1e6;
                std::fprintf(stderr, "[perf] GS thread busy %.0f%% (%.1f ms per 16.7 ms vblank); producers waited %.0f ms per 5 s for a full queue\n",
                             100.0 * busyMs / windowMs, busyMs / windowMs * 16.683,
                             g_gsWaitNs[0].exchange(0u, std::memory_order_relaxed) / 1e6 * 5000.0 / windowMs);
                perfIdleNs = 0;
                perfWindow = now;
            }
        }
        {
            std::unique_lock<std::mutex> lock(m_queueMutex);
            GSStatTimer idleTimer(kTimeIdle);
            const auto idle0 = perfLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            m_queueAsleep = true;
            m_queueReady.wait(lock, [this]() { return m_queueStop || !m_queue.empty(); });
            m_queueAsleep = false;
            if (perfLog)
                perfIdleNs += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - idle0).count();
            if (m_queue.empty())
                return;
            work.swap(m_queue);
            m_queueWoken = false;
        }
        m_queueProgress.notify_all();
        uint64_t doneUncounted = 0;
        // Runs of triangles are drawn under one lock, at most 64: locking for each cost 5 % of this thread.
        const bool timed = gsStatsEnabled();
        std::unique_lock<std::mutex> drawing(m_mutex, std::defer_lock);
        for (Command &command : work)
        {
            const bool triangle = command.kind == Command::Kind::Submit && !timed;
            if (triangle && !drawing.owns_lock())
                drawing.lock();
            else if (!triangle && drawing.owns_lock())
                drawing.unlock();
            try
            {
                if (triangle)
                    SubmitLocked(command.batch);
                else
                    Execute(command);
            }
            catch (const std::exception &error)
            {
                // Nothing on this thread may unwind past the queue, or readers would wait forever.
                std::cerr << "[GS] command " << static_cast<int>(command.kind) << " failed on the GS thread: " << error.what() << std::endl;
            }
            // Readers wait on completed commands, so batches still queued would hold them up needlessly. Counted
            // in groups: locking per command fought the producer (the VU1 worker locks per command too) for the
            // mutex, ~15% of this thread in busy scenes.
            if (++doneUncounted >= 64u || command.kind != Command::Kind::Submit)
            {
                if (drawing.owns_lock())
                    drawing.unlock();
                std::lock_guard<std::mutex> lock(m_queueMutex);
                m_queueCompleted += doneUncounted;
                doneUncounted = 0;
            }
        }
        if (drawing.owns_lock())
            drawing.unlock();
        if (doneUncounted != 0u)
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            m_queueCompleted += doneUncounted;
        }
        bool idle = false;
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            idle = m_queue.empty();
        }
        m_queueProgress.notify_all();
        // Nothing else to do: rasterize what is batched now instead of when someone next reads. A batch too
        // small for the raster workers first waits briefly for more commands: a producer feeding the queue a
        // few commands at a time (the VU1 worker) otherwise splits frames into thousands of tiny batches drawn
        // serially on this thread. Readers that need the pixels flush themselves (SyncNow), so this only
        // delays work nobody is waiting for.
        if (idle)
        {
            bool smallBatch = false;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                smallBatch = !m_pending.empty() && m_pendingPixels < kMinParallelPixels;
            }
            if (smallBatch)
            {
                std::unique_lock<std::mutex> lock(m_queueMutex);
                const auto idle0 = perfLog ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                const bool more = m_queueReady.wait_for(lock, std::chrono::milliseconds(2),
                                                        [this]() { return m_queueStop || !m_queue.empty(); });
                if (perfLog)
                    perfIdleNs += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - idle0).count();
                if (more)
                    continue;
            }
            FlushNow();
        }
        if (gsStatsEnabled())
            printGsStatsIfDue();
        if (m_gpu)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_gpu->PrintStatsIfDue();
        }
    }
}

void GSCpuBackend::Execute(Command &command)
{
    uint32_t category = kTimeOther;
    switch (command.kind)
    {
    case Command::Kind::Submit:
        category = kTimeSubmitOther;
        break;
    case Command::Kind::LoadClut:
        category = kTimeClut;
        break;
    case Command::Kind::BeginTransfer:
        category = kTimeTransfer;
        break;
    case Command::Kind::UploadImage:
        category = kTimeUpload;
        break;
    case Command::Kind::CaptureFrame:
        category = kTimeCapture;
        break;
    case Command::Kind::ClearFramebuffer:
        category = kTimeClear;
        break;
    default:
        break;
    }
    GSStatTimer timer(category);
    switch (command.kind)
    {
    case Command::Kind::Submit:
        SubmitNow(command.batch);
        break;
    case Command::Kind::LoadClut:
        LoadClutNow(command.tex0, command.texclut);
        break;
    case Command::Kind::BeginTransfer:
        BeginTransferNow(command.transfer);
        break;
    case Command::Kind::UploadImage:
        UploadImageNow(command.data.data(), static_cast<uint32_t>(command.data.size()));
        break;
    case Command::Kind::TextureFlush:
        TextureFlushNow();
        break;
    case Command::Kind::ClearFramebuffer:
        (void)ClearFramebufferNow(command.context, command.args[0]);
        break;
    case Command::Kind::WriteVram:
        WriteVramNow(command.args[0], command.args[1], command.args[2], command.args[3], command.args[4], command.args[5]);
        break;
    case Command::Kind::CaptureFrame:
        CaptureFrameNow(command.display);
        break;
    case Command::Kind::Vu746c:
        if (HwActive() && command.data.size() >= sizeof(GSHwVu746cParams))
        {
            GSHwVu746cParams params{};
            std::memcpy(&params, command.data.data(), sizeof(params));
            const size_t expected = sizeof(params) + static_cast<size_t>(params.count) * sizeof(GSHwVu746cVertex);
            if (command.data.size() >= expected)
            {
                const auto *verts = reinterpret_cast<const GSHwVu746cVertex *>(command.data.data() + sizeof(params));
                m_hw->DrawVu746c(command.batch.state, HwTextureFor(command.batch.state), params, verts);
            }
        }
        break;
    }
}

void GSCpuBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    WaitForQueue();
    InitializeNow(vram, vramSize);
}

void GSCpuBackend::Reset()
{
    WaitForQueue();
    ResetNow();
}

void GSCpuBackend::Submit(const GSPrimitiveBatch &batch)
{
    if (!m_async)
    {
        SubmitNow(batch);
        return;
    }
    if (batch.vertexCount == 0u)
        return;
    Command command;
    command.kind = Command::Kind::Submit;
    command.batch = batch;
    Enqueue(std::move(command));
}

void GSCpuBackend::SubmitVu746c(const GSDrawState &state, const void *data, size_t bytes)
{
    if (!data || bytes < sizeof(GSHwVu746cParams))
        return;
    if (!m_async)
    {
        if (HwActive())
        {
            GSHwVu746cParams params{};
            std::memcpy(&params, data, sizeof(params));
            const size_t expected = sizeof(params) + static_cast<size_t>(params.count) * sizeof(GSHwVu746cVertex);
            if (bytes >= expected)
            {
                const auto *verts = reinterpret_cast<const GSHwVu746cVertex *>(static_cast<const uint8_t *>(data) + sizeof(params));
                m_hw->DrawVu746c(state, HwTextureFor(state), params, verts);
            }
        }
        return;
    }
    Command command;
    command.kind = Command::Kind::Vu746c;
    command.batch.vertexCount = 0u;
    command.batch.state = state;
    command.data.resize(bytes);
    std::memcpy(command.data.data(), data, bytes);
    Enqueue(std::move(command));
}

void GSCpuBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    if (!m_async)
    {
        LoadClutNow(tex0, texclut);
        return;
    }
    Command command{};
    command.kind = Command::Kind::LoadClut;
    command.tex0 = tex0;
    command.texclut = texclut;
    Enqueue(std::move(command));
}

void GSCpuBackend::BeginTransfer(const GSTransferCommand &transfer)
{
    if (!m_async)
    {
        BeginTransferNow(transfer);
        return;
    }
    Command command{};
    command.kind = Command::Kind::BeginTransfer;
    command.transfer = transfer;
    Enqueue(std::move(command));
}

void GSCpuBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    if (!m_async)
    {
        UploadImageNow(data, sizeBytes);
        return;
    }
    if (!data || sizeBytes == 0u)
        return;
    Command command{};
    command.kind = Command::Kind::UploadImage;
    command.data.assign(data, data + sizeBytes);
    Enqueue(std::move(command));
}

void GSCpuBackend::Flush()
{
    // Queued commands are already on their way and the GS thread rasterizes batches when it runs dry;
    // waiting is left to Sync and to the readers.
    if (!m_async)
        FlushNow();
}

void GSCpuBackend::TextureFlush()
{
    if (!m_async)
    {
        TextureFlushNow();
        return;
    }
    Command command{};
    command.kind = Command::Kind::TextureFlush;
    Enqueue(std::move(command));
}

void GSCpuBackend::Sync(GSSyncReason reason)
{
    // Presentation shows whatever has been drawn; holding the host thread until the guest's backlog
    // drains would only stall the window.
    if (m_async && reason == GSSyncReason::Presentation)
        return;
    GsWaitTimer timer(1 + std::min<int>(static_cast<int>(reason), 4));
    WaitForQueue();
    SyncNow(reason);
}

bool GSCpuBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    if (!m_async)
        return ClearFramebufferNow(context, rgba);
    // The result depends only on the target format, so the clear itself can run later.
    const uint8_t psm = context.frame.psm;
    const bool clears = m_vram && context.frame.fbw != 0u &&
                        (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S);
    Command command{};
    command.kind = Command::Kind::ClearFramebuffer;
    command.context = context;
    command.args[0] = rgba;
    Enqueue(std::move(command));
    return clears;
}

uint32_t GSCpuBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    GsWaitTimer waitTimer(6);
    WaitForQueue();
    return ConsumeLocalToHostBytesNow(dst, maxBytes);
}

uint32_t GSCpuBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    GsWaitTimer waitTimer(6);
    WaitForQueue();
    return ReadVramNow(psm, base, bw, x, y);
}

void GSCpuBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (!m_async)
    {
        WriteVramNow(psm, base, bw, x, y, value);
        return;
    }
    Command command{};
    command.kind = Command::Kind::WriteVram;
    command.args[0] = psm;
    command.args[1] = base;
    command.args[2] = bw;
    command.args[3] = x;
    command.args[4] = y;
    command.args[5] = value;
    Enqueue(std::move(command));
}

void GSCpuBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    WaitForQueue();
    SnapshotVramNow(out);
}

GSTransferSnapshot GSCpuBackend::GetTransferSnapshot() const
{
    GsWaitTimer waitTimer(6);
    WaitForQueue();
    return GetTransferSnapshotNow();
}

void GSCpuBackend::InitializeNow(uint8_t *vram, uint32_t vramSize)
{
    if (vram && vramSize < GSMem::MEMORY_SIZE)
        throw std::invalid_argument("GS CPU backend requires at least 4 MiB of VRAM");

    std::lock_guard<std::mutex> lock(m_mutex);
    // A new VRAM binding makes queued primitives meaningless; nothing may still refer to the old memory.
    WaitInFlightUnlocked();
    ClearPendingUnlocked();
    m_vram = vram;
    m_vramSize = vramSize;
    if (m_gpu)
        m_gpu->Rebind(vram);
    ResetUnlocked();
}

void GSCpuBackend::ResetNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Other);
    if (m_gpu)
    {
        GpuSyncAll();
        m_gpu->Reset();
    }
    if (m_hw)
        m_hw->Reset();
    ResetUnlocked();
}

void GSCpuBackend::ResetUnlocked()
{
    m_clut.fill(0u);
    m_clutCbp.fill(0u);
    m_clutGeneration = nextClutGeneration();
    m_texturePageCache.Invalidate();
    m_transfer = {};
    m_transfer.direction = 3u;
    m_transferState = {};
    m_transferState.direction = 3u;
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    m_uploadCarryBytes = 0u;
    m_vramDirtyPages.set(); // every generated mipmap set is verified at its next use
    m_autoMipSlotBuilds.clear();
}

namespace
{
    bool autoMipEnabled()
    {
        static const bool on = []()
        {
            const char *e = std::getenv("PS2X_GS_AUTOMIP");
            return !(e && e[0] == '0');
        }();
        return on;
    }

    // log2 within ~0.005; LOD only picks and blends mipmap levels.
    inline float fastLog2(float x)
    {
        uint32_t bits;
        std::memcpy(&bits, &x, 4);
        const float e = static_cast<float>(static_cast<int>((bits >> 23) & 0xFFu) - 127);
        bits = (bits & 0x007FFFFFu) | 0x3F800000u;
        float m;
        std::memcpy(&m, &bits, 4);
        const float t = m - 1.0f;
        return e + t * (1.3466f - 0.3466f * t);
    }

    uint32_t lerpColor(uint32_t a, uint32_t b, float f)
    {
        const int w = static_cast<int>(f * 256.0f + 0.5f);
        uint32_t out = 0u;
        for (uint32_t sh = 0; sh < 32u; sh += 8u)
        {
            const int ca = static_cast<int>((a >> sh) & 0xFFu);
            const int cb = static_cast<int>((b >> sh) & 0xFFu);
            out |= static_cast<uint32_t>((ca * 256 + (cb - ca) * w + 128) >> 8) << sh;
        }
        return out;
    }
}

void GSCpuBackend::RetireAutoMip(std::unique_ptr<AutoMip> &entry)
{
    if (!entry)
        return;
    if (m_lastAutoMip == entry.get())
        m_lastAutoMip = nullptr;
    m_autoMipRetired.push_back(std::move(entry));
}

void GSCpuBackend::FreeRetiredAutoMips()
{
    m_autoMipRetired.clear();
}

void GSCpuBackend::CheckAutoMipPages()
{
    if (!m_vramDirtyPages.any())
        return;
    const bool touched = (m_vramDirtyPages & m_autoMipPages).any();
    const PageMask dirty = m_vramDirtyPages;
    m_vramDirtyPages.reset();
    if (!touched)
        return;
    // Games re-upload the same textures every frame: an entry is only checked against its fingerprint
    // when next used, and rebuilt only if the bytes really changed.
    for (auto &e : m_autoMips)
        if ((e.second->pages & dirty).any())
            e.second->stale = true;
}

uint64_t GSCpuBackend::HashAutoMipPages(const PageMask &pages) const
{
    __m128i acc0 = _mm_setzero_si128(), acc1 = _mm_set1_epi32(0x9E3779B9), acc2 = _mm_setzero_si128(), acc3 = _mm_set1_epi32(0x85EBCA6B);
    const __m128i mul = _mm_set1_epi32(0x01000193);
    for (uint32_t page = 0; page < 512u; ++page)
    {
        if (!pages.test(page))
            continue;
        const __m128i *p = reinterpret_cast<const __m128i *>(m_vram + static_cast<size_t>(page) * GSMem::TexturePageCache::kPageSize);
        const __m128i salt = _mm_set1_epi32(static_cast<int>(page));
        for (uint32_t i = 0; i < GSMem::TexturePageCache::kPageSize / 16u; i += 4u)
        {
            acc0 = _mm_add_epi32(_mm_mullo_epi32(_mm_xor_si128(acc0, _mm_loadu_si128(p + i)), mul), salt);
            acc1 = _mm_add_epi32(_mm_mullo_epi32(_mm_xor_si128(acc1, _mm_loadu_si128(p + i + 1)), mul), salt);
            acc2 = _mm_add_epi32(_mm_mullo_epi32(_mm_xor_si128(acc2, _mm_loadu_si128(p + i + 2)), mul), salt);
            acc3 = _mm_add_epi32(_mm_mullo_epi32(_mm_xor_si128(acc3, _mm_loadu_si128(p + i + 3)), mul), salt);
        }
    }
    alignas(16) uint32_t lanes[16];
    _mm_store_si128(reinterpret_cast<__m128i *>(lanes), acc0);
    _mm_store_si128(reinterpret_cast<__m128i *>(lanes + 4), acc1);
    _mm_store_si128(reinterpret_cast<__m128i *>(lanes + 8), acc2);
    _mm_store_si128(reinterpret_cast<__m128i *>(lanes + 12), acc3);
    uint64_t hsh = 1469598103934665603ull;
    for (uint32_t v : lanes)
        hsh = (hsh ^ v) * 1099511628211ull;
    return hsh;
}

const GSCpuBackend::AutoMip *GSCpuBackend::LookupAutoMip(const GSPrimitiveBatch &batch, int32_t clutIndex)
{
    const GSDrawState &state = batch.state;
    if (!state.prim.tme || !autoMipEnabled())
        return nullptr;
    const uint32_t type = state.prim.type;
    if (type != GS_PRIM_TRIANGLE && type != GS_PRIM_TRISTRIP && type != GS_PRIM_TRIFAN)
        return nullptr;
    const auto &ctx = state.context;
    const uint64_t tex1 = ctx.tex1;
    const uint32_t mxl = static_cast<uint32_t>((tex1 >> 2) & 0x7u);
    const uint32_t mmin = static_cast<uint32_t>((tex1 >> 6) & 0x7u);
    if (mxl > 0u && mmin >= 2u && mmin <= 5u)
        return nullptr; // the game supplies its own mipmaps
    const uint32_t texW = std::max<uint32_t>(state.textureWidth, 1u);
    const uint32_t texH = std::max<uint32_t>(state.textureHeight, 1u);
    if ((texW < 8u && texH < 8u) || texW * texH > (1u << 20))
        return nullptr;

    // Worth it only where the triangle shows more than about one texel per pixel somewhere.
    float tu[3], tv[3], qmin = 1.0f, qmax = 1.0f;
    for (int i = 0; i < 3; ++i)
    {
        const GSVertex &vx = batch.vertices[i];
        if (state.prim.fst)
        {
            tu[i] = static_cast<float>(vx.u) / 16.0f;
            tv[i] = static_cast<float>(vx.v) / 16.0f;
        }
        else
        {
            const float q = std::fabs(vx.q);
            if (!(q > 1.0e-20f))
                return nullptr;
            tu[i] = vx.s / q * static_cast<float>(texW);
            tv[i] = vx.t / q * static_cast<float>(texH);
            qmin = i == 0 ? q : std::min(qmin, q);
            qmax = i == 0 ? q : std::max(qmax, q);
        }
    }
    const GSVertex &a = batch.vertices[0], &b = batch.vertices[1], &c = batch.vertices[2];
    const float texArea = std::fabs((tu[1] - tu[0]) * (tv[2] - tv[0]) - (tu[2] - tu[0]) * (tv[1] - tv[0]));
    const float scrArea = std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    const float qr = std::min((qmax / qmin) * (qmax / qmin), 64.0f);
    if (!(texArea * qr > 1.5f * std::max(scrArea, 0.25f)))
        return nullptr;

    const auto &tex = ctx.tex0;
    const uint64_t key0 = static_cast<uint64_t>(tex.tbp0) | (static_cast<uint64_t>(tex.tbw) << 14u) |
                          (static_cast<uint64_t>(tex.psm) << 20u) | (static_cast<uint64_t>(texW) << 32u) |
                          (static_cast<uint64_t>(texH) << 48u);
    if (clutIndex != m_lastAutoMipClutIndex)
    {
        m_lastAutoMipClutIndex = clutIndex;
        uint64_t hsh = 1469598103934665603ull;
        if (clutIndex >= 0)
            for (uint32_t e : m_pendingCluts[static_cast<size_t>(clutIndex)])
                hsh = (hsh ^ e) * 1099511628211ull;
        m_lastAutoMipClutHash = clutIndex >= 0 ? hsh : 0ull;
    }
    const uint64_t key1 = (static_cast<uint64_t>(state.texa.ta0) | (static_cast<uint64_t>(state.texa.ta1) << 8u) |
                           (static_cast<uint64_t>(state.texa.aem ? 1u : 0u) << 16u)) ^
                          m_lastAutoMipClutHash;

    CheckAutoMipPages();
    ++m_autoMipClock;
    auto verify = [&](AutoMip *e) -> bool
    {
        if (!e->stale)
            return true;
        WaitInFlightUnlocked(); // bands may still be writing: fingerprint the settled bytes
        ++m_autoMipVerifies;
        if (HashAutoMipPages(e->pages) != e->contentHash)
            return false;
        e->stale = false;
        return true;
    };
    if (m_lastAutoMip && key0 == m_lastAutoMipKey0 && key1 == m_lastAutoMipKey1 && verify(const_cast<AutoMip *>(m_lastAutoMip)))
    {
        const_cast<AutoMip *>(m_lastAutoMip)->lastUse = m_autoMipClock;
        return m_lastAutoMip;
    }
    const uint64_t slot = (key0 * 0x9E3779B97F4A7C15ull) ^ key1;
    AutoMip *found = nullptr;
    auto it = m_autoMips.find(slot);
    if (it != m_autoMips.end())
    {
        if (it->second->key0 == key0 && it->second->key1 == key1 && verify(it->second.get()))
            found = it->second.get();
        else
        {
            RetireAutoMip(it->second);
            m_autoMips.erase(it);
        }
    }
    if (!found)
    {
        uint32_t &slotBuilds = m_autoMipSlotBuilds[key0];
        if (slotBuilds >= 12u)
        {
            m_lastAutoMip = nullptr;
            return nullptr; // streamed slot: regenerating would cost more than it shows
        }
        ++slotBuilds;
        found = const_cast<AutoMip *>(BuildAutoMip(batch, clutIndex >= 0 ? m_pendingCluts[static_cast<size_t>(clutIndex)].data() : nullptr, key0, key1));
        if (!found)
            return nullptr;
        // Bounded: the least recently used sets go first.
        while (m_autoMips.size() > 64u)
        {
            auto victim = m_autoMips.begin();
            for (auto j = m_autoMips.begin(); j != m_autoMips.end(); ++j)
                if (j->second->lastUse < victim->second->lastUse)
                    victim = j;
            if (victim->second.get() == found)
                break;
            RetireAutoMip(victim->second);
            m_autoMips.erase(victim);
        }
        m_autoMipPages.reset();
        for (auto &e : m_autoMips)
            m_autoMipPages |= e.second->pages;
    }
    found->lastUse = m_autoMipClock;
    m_lastAutoMip = found;
    m_lastAutoMipKey0 = key0;
    m_lastAutoMipKey1 = key1;
    return found;
}

const GSCpuBackend::AutoMip *GSCpuBackend::BuildAutoMip(const GSPrimitiveBatch &batch, const uint32_t *clut, uint64_t key0, uint64_t key1)
{
    // The texture must be read as this primitive would see it: nothing in flight may still be drawing.
    WaitInFlightUnlocked();
    const GSDrawState &state = batch.state;
    GSMem::TexturePageCache cache;
    const TextureSampler s = MakeTextureSampler(state, cache, clut);
    const int W = std::max(s.texW, 1), H = std::max(s.texH, 1);
    auto entry = std::make_unique<AutoMip>();
    entry->key0 = key0;
    entry->key1 = key1;
    std::vector<uint32_t> cur(static_cast<size_t>(W) * static_cast<size_t>(H));
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            cur[static_cast<size_t>(y) * W + x] = SampleTexel(s, x, y);
    int w = W, h = H, L = 0;
    const std::vector<uint32_t> *prev = &cur;
    while ((w > 1 || h > 1) && L < 11)
    {
        const int nw = std::max(w >> 1, 1), nh = std::max(h >> 1, 1);
        std::vector<uint32_t> next(static_cast<size_t>(nw) * static_cast<size_t>(nh));
        const uint32_t *p = prev->data();
        for (int y = 0; y < nh; ++y)
        {
            const int y0 = std::min(2 * y, h - 1), y1 = std::min(2 * y + 1, h - 1);
            for (int x = 0; x < nw; ++x)
            {
                const int x0 = std::min(2 * x, w - 1), x1 = std::min(2 * x + 1, w - 1);
                const uint32_t c[4] = {p[y0 * w + x0], p[y0 * w + x1], p[y1 * w + x0], p[y1 * w + x1]};
                uint32_t out = 0u;
                for (uint32_t sh = 0; sh < 32u; sh += 8u)
                {
                    const uint32_t sum = ((c[0] >> sh) & 0xFFu) + ((c[1] >> sh) & 0xFFu) + ((c[2] >> sh) & 0xFFu) + ((c[3] >> sh) & 0xFFu);
                    out |= ((sum + 2u) >> 2) << sh;
                }
                next[static_cast<size_t>(y) * nw + x] = out;
            }
        }
        ++L;
        entry->w[L] = nw;
        entry->h[L] = nh;
        entry->data[L] = std::move(next);
        prev = &entry->data[L];
        w = nw;
        h = nh;
    }
    entry->levels = L;
    if (L == 0)
        return nullptr;
    const auto &tex = state.context.tex0;
    markPages(entry->pages, pageSpan(tex.tbp0, std::max<uint32_t>(tex.tbw, 1u), tex.psm, 0u, 0u,
                                     static_cast<uint32_t>(W - 1), static_cast<uint32_t>(H - 1)));
    entry->contentHash = HashAutoMipPages(entry->pages);
    ++m_autoMipBuilds;
    static const bool log = std::getenv("PS2X_GS_AUTOMIP_LOG") != nullptr;
    static const bool logAll = log && std::getenv("PS2X_GS_AUTOMIP_LOG")[0] == '2';
    if (log && (logAll || m_autoMipBuilds < 64u || (m_autoMipBuilds & 1023u) == 0u))
        std::fprintf(stderr, "[automip] build #%llu tbp=%u psm=0x%x %dx%d levels=%d live=%zu verifies=%llu\n",
                     static_cast<unsigned long long>(m_autoMipBuilds), tex.tbp0, tex.psm, W, H, L, m_autoMips.size(),
                     static_cast<unsigned long long>(m_autoMipVerifies));
    const uint64_t slot = (key0 * 0x9E3779B97F4A7C15ull) ^ key1;
    AutoMip *raw = entry.get();
    m_autoMips[slot] = std::move(entry);
    return raw;
}

uint32_t GSCpuBackend::SampleAutoMip(const AutoMip &m, const TextureSampler &s, uint32_t level0, float lod, float u, float v)
{
    auto level = [&](int L) -> uint32_t
    {
        const int w = m.w[L], h = m.h[L];
        const float sc = 1.0f / static_cast<float>(1 << L);
        auto axis = [&](float coord, int size, uint8_t mode, uint16_t rmin, uint16_t rmax, int &i0, int &i1, float &f)
        {
            float sm = coord * sc - 0.5f;
            sm = std::min(std::max(sm, -1.0e6f), 1.0e6f);
            const float fl = std::floor(sm);
            f = sm - fl;
            const int c0 = static_cast<int>(fl);
            int lo = 0, hi = size - 1;
            if (mode == 2u)
            {
                lo = std::min<int>(rmin >> L, size - 1);
                hi = std::max(lo, std::min<int>(rmax >> L, size - 1));
            }
            auto wrap = [&](int x)
            {
                if (mode == 0u || mode == 3u)
                    return x & (size - 1);
                return x < lo ? lo : (x > hi ? hi : x);
            };
            i0 = wrap(c0);
            i1 = wrap(c0 + 1);
        };
        int x0, x1, y0, y1;
        float fx, fy;
        axis(u, w, s.wrapU, s.minU, s.maxU, x0, x1, fx);
        axis(v, h, s.wrapV, s.minV, s.maxV, y0, y1, fy);
        const uint32_t *d = m.data[L].data();
        return lerpTexels(d[y0 * w + x0], d[y0 * w + x1], d[y1 * w + x0], d[y1 * w + x1], fx, fy);
    };
    const int L = static_cast<int>(lod);
    const float f = lod - static_cast<float>(L);
    if (L >= m.levels)
        return level(m.levels);
    const uint32_t a = L == 0 ? level0 : level(L);
    return lerpColor(a, level(L + 1), f);
}

std::atomic<long long> g_gsTexDumpUntilMs{0};
extern std::atomic<unsigned long long> g_dbgVu1Hash;
extern std::atomic<unsigned> g_dbgVu1Pc;

namespace
{
    long long steadyNowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
}

bool GSCpuBackend::EnableGpu(std::string &error)
{
    WaitForQueue();
    std::lock_guard<std::mutex> lock(m_mutex);
    WaitInFlightUnlocked();
    if (!m_pending.empty())
    {
        error = "primitives are queued";
        return false;
    }
    m_gpu = GSGpuRaster::Create(m_vram, error);
    return m_gpu != nullptr;
}

void GSCpuBackend::GpuBeforeRead(uint32_t firstPage, uint32_t pageCount)
{
    // Pages read back from the GPU replace what the texture page cache may hold a copy of.
    if (m_gpu && m_gpu->BeforeCpuRead({firstPage, pageCount}))
        m_texturePageCache.Invalidate();
}

void GSCpuBackend::GpuBeforeWrite(uint32_t firstPage, uint32_t pageCount)
{
    if (m_gpu && m_gpu->BeforeCpuWrite({firstPage, pageCount}))
        m_texturePageCache.Invalidate();
}

void GSCpuBackend::GpuSyncAll()
{
    if (m_gpu && m_gpu->SyncAll())
        m_texturePageCache.Invalidate();
}

void GSCpuBackend::GpuQueuePrimitive(const GSPrimitiveBatch &batch)
{
    const GSDrawState &state = batch.state;
    const auto &ctx = state.context;
    const uint32_t maxX = ctx.scissor.x1;
    const uint32_t maxY = ctx.scissor.y1;
    const uint32_t fbw = std::max<u32>(ctx.frame.fbw, 1u);
    const PageSpan frame = pageSpan(GSInternal::framePageBaseToBlock(ctx.frame.fbp), fbw, ctx.frame.psm, 0u, 0u, maxX, maxY);
    const PageSpan depth = pageSpan(GSInternal::framePageBaseToBlock(ctx.zbuf.zbp), fbw, ctx.zbuf.psm, 0u, 0u, maxX, maxY);
    PageSpan texture{};
    const uint32_t *clut = nullptr;
    uint64_t clutKey = 0u;
    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        // Region modes reach exactly as far as their bounds: clamp to [min, max], repeat to (c & min) | max.
        auto extent = [](uint32_t mode, uint32_t size, uint32_t minC, uint32_t maxC) -> uint32_t
        {
            if (mode == 2u)
                return std::max<uint32_t>(size, maxC + 1u);
            if (mode == 3u)
                return std::max<uint32_t>(size, (minC | maxC) + 1u);
            return std::max<uint32_t>(size, 1u);
        };
        const uint64_t clamp = ctx.clamp;
        const uint32_t clampU = static_cast<uint32_t>(clamp & 3u);
        const uint32_t clampV = static_cast<uint32_t>((clamp >> 2) & 3u);
        const uint32_t extentU = std::min<uint32_t>(extent(clampU, state.textureWidth, (clamp >> 4) & 0x3FFu, (clamp >> 14) & 0x3FFu), 1024u);
        const uint32_t extentV = std::min<uint32_t>(extent(clampV, state.textureHeight, (clamp >> 24) & 0x3FFu, (clamp >> 34) & 0x3FFu), 1024u);
        uint32_t tx0 = 0u, ty0 = 0u, tx1 = extentU - 1u, ty1 = extentV - 1u;
        if (batch.vertexCount > 0u && clampU <= 1u && clampV <= 1u && state.textureWidth > 0u && state.textureHeight > 0u)
        {
            const float fw = static_cast<float>(state.textureWidth);
            const float fh = static_cast<float>(state.textureHeight);
            float fminU = fw, fmaxU = 0.0f, fminV = fh, fmaxV = 0.0f;
            bool ok = true;
            for (uint32_t vi = 0u; vi < batch.vertexCount; ++vi)
            {
                const auto &vtx = batch.vertices[vi];
                float u = 0.0f, v = 0.0f;
                if (state.prim.fst)
                {
                    u = static_cast<float>(vtx.u) * (1.0f / 16.0f);
                    v = static_cast<float>(vtx.v) * (1.0f / 16.0f);
                }
                else
                {
                    if (!(vtx.q > 1.0e-6f) || !std::isfinite(vtx.s) || !std::isfinite(vtx.t) || !std::isfinite(vtx.q))
                    {
                        ok = false;
                        break;
                    }
                    u = (vtx.s / vtx.q) * fw;
                    v = (vtx.t / vtx.q) * fh;
                }
                if (u < 0.0f || u >= fw || v < 0.0f || v >= fh)
                {
                    ok = false;
                    break;
                }
                if (u < fminU) fminU = u;
                if (u > fmaxU) fmaxU = u;
                if (v < fminV) fminV = v;
                if (v > fmaxV) fmaxV = v;
            }
            if (ok)
            {
                const int iu0 = static_cast<int>(std::floor(fminU)) - 1;
                const int iv0 = static_cast<int>(std::floor(fminV)) - 1;
                const int iu1 = static_cast<int>(std::floor(fmaxU)) + 1;
                const int iv1 = static_cast<int>(std::floor(fmaxV)) + 1;
                if (iu0 >= 0 && iv0 >= 0 && iu1 < static_cast<int>(extentU) && iv1 < static_cast<int>(extentV))
                {
                    tx0 = static_cast<uint32_t>(iu0);
                    ty0 = static_cast<uint32_t>(iv0);
                    tx1 = static_cast<uint32_t>(iu1);
                    ty1 = static_cast<uint32_t>(iv1);
                }
            }
        }
        texture = pageSpan(tex.tbp0, tex.tbw, tex.psm, tx0, ty0, tx1, ty1);
        if (isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm))
        {
            const uint64_t key = (static_cast<uint64_t>(tex.cpsm) << 0u) | (static_cast<uint64_t>(tex.csm) << 8u) |
                                 (static_cast<uint64_t>(tex.csa) << 16u) | (static_cast<uint64_t>(tex.psm) << 24u) |
                                 (static_cast<uint64_t>(state.texa.ta0) << 32u) | (static_cast<uint64_t>(state.texa.ta1) << 40u) |
                                 (static_cast<uint64_t>(state.texa.aem ? 1u : 0u) << 48u);
            if (m_gpuClutGeneration != m_clutGeneration || m_gpuClutKey != key)
            {
                ExpandClut(state, m_gpuClut.data());
                m_gpuClutGeneration = m_clutGeneration;
                m_gpuClutKey = key;
                ++m_gpuClutSerial;
            }
            clut = m_gpuClut.data();
            clutKey = m_gpuClutSerial;
        }
        static const bool gsStatsP210 = []() { const char *e = std::getenv("PS2X_GS_STATS"); return e && e[0] != '0'; }();
        static uint32_t s_p210PrimLogs = 0;
        if (gsStatsP210 && s_p210PrimLogs < 5u && spanHasPage(texture, 210u))
        {
            ++s_p210PrimLogs;
            std::fprintf(stderr, "[p210] PRIM tbp0=0x%x(p%u) tbw=%u psm=0x%x w=%u h=%u ext=%ux%u cbp=0x%x(p%u) texSpan=p%u+%u fbp=%u zbp=%u\n",
                         tex.tbp0, tex.tbp0 >> 5, tex.tbw, tex.psm, state.textureWidth, state.textureHeight, extentU, extentV,
                         tex.cbp, tex.cbp >> 5, texture.first, texture.count, ctx.frame.fbp, ctx.zbuf.zbp);
        }
    }
    {
        // TEMP RECON (PS2X_GS_RECON=1): render targets and textures per 5 s.
        static const bool recon = std::getenv("PS2X_GS_RECON") != nullptr;
        if (recon)
        {
            static std::map<uint64_t, uint64_t> s_tg; static std::map<uint64_t, uint64_t> s_tx;
            static auto s_t0 = std::chrono::steady_clock::now();
            const uint64_t tk = (uint64_t(ctx.frame.fbp) << 40) | (uint64_t(ctx.frame.fbw) << 32) | (uint64_t(ctx.frame.psm) << 24) |
                                (uint64_t(ctx.zbuf.zbp) << 8) | (state.prim.tme ? 1u : 0u) | (((ctx.test >> 16) & 1u) ? 2u : 0u);
            ++s_tg[tk];
            {
                // Feature histogram: one key per distinct pipeline configuration.
                static std::map<std::string, uint64_t> s_feat;
                static auto s_f0 = std::chrono::steady_clock::now();
                char key[320];
                const auto &pr = state.prim;
                std::snprintf(key, sizeof(key),
                              "prim=%u iip=%u tme=%u fge=%u abe=%u aa1=%u fst=%u | alpha=%010llx pabe=%u fba=%llu | test=%05llx | "
                              "tfx=%u tcc=%u psm=%x cpsm=%x | tex1=%llx clamp=%u/%u lin=%u | fbmsk=%x fpsm=%x zpsm=%x zmsk=%u | dthe=%llu colclamp=%llu",
                              unsigned(pr.type), pr.iip, pr.tme, pr.fge, pr.abe, pr.aa1, pr.fst,
                              (unsigned long long)(pr.abe ? ctx.alpha : 0ull), state.pabe, (unsigned long long)ctx.fba,
                              (unsigned long long)(ctx.test & 0x7FFFFull),
                              pr.tme ? ctx.tex0.tfx : 0u, pr.tme ? ctx.tex0.tcc : 0u, pr.tme ? ctx.tex0.psm : 0u, pr.tme ? ctx.tex0.cpsm : 0u,
                              (unsigned long long)(pr.tme ? ctx.tex1 : 0ull), unsigned(ctx.clamp & 3u), unsigned((ctx.clamp >> 2) & 3u),
                              state.linearFilter, ctx.frame.fbmsk, ctx.frame.psm, ctx.zbuf.psm, ctx.zbuf.zmask,
                              (unsigned long long)state.dthe, (unsigned long long)state.colclamp);
                ++s_feat[key];
                if (std::chrono::steady_clock::now() - s_f0 > std::chrono::seconds(20))
                {
                    s_f0 = std::chrono::steady_clock::now();
                    for (auto &kv : s_feat)
                        std::fprintf(stderr, "[feat] %8llu  %s\n", (unsigned long long)kv.second, kv.first.c_str());
                    std::fprintf(stderr, "[feat] ----\n");
                    s_feat.clear();
                }
            }
            if (state.prim.tme)
                ++s_tx[(uint64_t(ctx.tex0.tbp0) << 32) | (uint64_t(ctx.tex0.tbw) << 16) | (uint64_t(ctx.tex0.psm) << 8) |
                       (uint64_t(ctx.frame.fbp))];
            if (std::chrono::steady_clock::now() - s_t0 > std::chrono::seconds(5))
            {
                s_t0 = std::chrono::steady_clock::now();
                std::fprintf(stderr, "[recon] ---- targets (fbp fbw psm zbp tme|zte : prims)\n");
                for (auto &kv : s_tg)
                    std::fprintf(stderr, "[recon] T fbp=%u fbw=%u psm=0x%x zbp=%u fl=%u : %llu\n", unsigned(kv.first >> 40),
                                 unsigned((kv.first >> 32) & 0xFF), unsigned((kv.first >> 24) & 0xFF), unsigned((kv.first >> 8) & 0xFFFF),
                                 unsigned(kv.first & 3), (unsigned long long)kv.second);
                for (auto &kv : s_tx)
                {
                    const uint32_t tbp = uint32_t(kv.first >> 32);
                    if (kv.second > 0)
                        std::fprintf(stderr, "[recon] X tbp=0x%x(fbp-units %u) tbw=%u psm=0x%x -> fbp=%u : %llu\n", tbp, tbp / 32u,
                                     unsigned((kv.first >> 16) & 0xFFFF), unsigned((kv.first >> 8) & 0xFF), unsigned(kv.first & 0xFF),
                                     (unsigned long long)kv.second);
                }
                s_tg.clear(); s_tx.clear();
            }
        }
    }
    m_gpu->AddPrimitive(batch, clut, clutKey, {frame.first, frame.count}, {depth.first, depth.count},
                        {texture.first, texture.count});
}

void GSCpuBackend::SubmitNow(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    SubmitLocked(batch);
}

void GSCpuBackend::SubmitLocked(const GSPrimitiveBatch &batch)
{
    if (!m_vram || batch.vertexCount == 0u)
        return;
    {
        const GSDrawState &state = batch.state;
        const auto &ctx = state.context;
    {
        // PS2X_GS_SKIP=<alpha hex>: debug, drop untextured blended triangles with that ALPHA register.
        static const long long skipAlpha = []() { const char *e = std::getenv("PS2X_GS_SKIP"); return e ? std::strtoll(e, nullptr, 16) : -1LL; }();
        if (skipAlpha >= 0 && !state.prim.tme && state.prim.abe && static_cast<long long>(ctx.alpha) == skipAlpha)
            return;
        // PS2X_GS_SKIP_TBP=a,b,c: debug, drop primitives (textured or not) whose TEX0.TBP0 is listed; prefix 'f' for FRAME.FBP.
        static const std::vector<long long> skipList = []() {
            std::vector<long long> v;
            if (const char *e = std::getenv("PS2X_GS_SKIP_TBP"))
                for (const char *p = e; *p;)
                {
                    const bool isFrame = *p == 'f';
                    if (isFrame) ++p;
                    char *end = nullptr;
                    const long long n = std::strtoll(p, &end, 10);
                    v.push_back(isFrame ? -(n + 1) : n);
                    p = (*end == ',') ? end + 1 : end;
                    if (end == p && *p != 0) break;
                }
            return v;
        }();
        for (long long k : skipList)
            if ((k >= 0 && static_cast<long long>(ctx.tex0.tbp0) == k) || (k < 0 && static_cast<long long>(ctx.frame.fbp) == -k - 1))
                return;
    }
    if (const long long until = g_gsTexDumpUntilMs.load(std::memory_order_relaxed); until != 0 && until > steadyNowMs()) // for every triangle: no clock unless a dump was asked for
    {
        if (state.prim.tme)
            DumpTextureForDebug(state, nullptr);
        if (batch.vertexCount == 3 && (state.prim.type == GS_PRIM_TRIANGLE || state.prim.type == GS_PRIM_TRISTRIP || state.prim.type == GS_PRIM_TRIFAN))
        {
            const float ox = static_cast<float>(ctx.xyoffset.ofx) / 16.0f, oy = static_cast<float>(ctx.xyoffset.ofy) / 16.0f;
            float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
            for (const auto &v : batch.vertices)
            {
                mnx = std::min(mnx, v.x - ox); mxx = std::max(mxx, v.x - ox);
                mny = std::min(mny, v.y - oy); mxy = std::max(mxy, v.y - oy);
            }
            static std::atomic<uint32_t> bigCount{0}, allCount{0};
            const bool big = (mxx - mnx) > 900.0f || (mxy - mny) > 500.0f;
            const uint32_t n = big ? bigCount.fetch_add(1) : allCount.fetch_add(1);
            if ((big && n < 3000u) || (!big && (n % 200u) == 0u && n < 400000u))
            {
                if (FILE *f = std::fopen(big ? "texdump/bigtris.txt" : "texdump/sometris.txt", "a"))
                {
                    std::fprintf(f, "vu=%06llx@%04x ", g_dbgVu1Hash.load() >> 40, g_dbgVu1Pc.load());
                    std::fprintf(f, "type=%u tme=%u abe=%u tbp=%u fbp=%u test=0x%llx off=(%.1f,%.1f) bbox=(%.1f,%.1f)-(%.1f,%.1f)",
                                 (unsigned)state.prim.type, (unsigned)state.prim.tme, (unsigned)state.prim.abe, ctx.tex0.tbp0, ctx.frame.fbp,
                                 (unsigned long long)ctx.test, ox, oy, mnx, mny, mxx, mxy);
                    for (const auto &v : batch.vertices)
                        std::fprintf(f, " | xy=(%.2f,%.2f) z=%.0f stq=(%g,%g,%g) rgba=(%u,%u,%u,%u)", v.x - ox, v.y - oy, v.z, v.s, v.t, v.q,
                                     (unsigned)v.r, (unsigned)v.g, (unsigned)v.b, (unsigned)v.a);
                    std::fprintf(f, "\n");
                    std::fclose(f);
                }
            }
        }
        static std::mutex logMtx;
        static std::string lastLine;
        static uint32_t repeat = 0, lines = 0;
        char line[512];
        std::snprintf(line, sizeof(line),
                      "type=%u tme=%u abe=%u fge=%u iip=%u fst=%u tbp=%u psm=0x%x tfx=%u tcc=%u cbp=%u | fbp=%u fpsm=0x%x fbmsk=0x%x | zbp=%u zpsm=0x%x zmsk=%u | test=0x%llx alpha=0x%llx fba=%llu pabe=%u texa=(%u,%u,%u) dthe=%llu colclamp=%llu",
                      (unsigned)state.prim.type, (unsigned)state.prim.tme, (unsigned)state.prim.abe, (unsigned)state.prim.fge,
                      (unsigned)state.prim.iip, (unsigned)state.prim.fst, ctx.tex0.tbp0, (unsigned)ctx.tex0.psm, (unsigned)ctx.tex0.tfx,
                      (unsigned)ctx.tex0.tcc, ctx.tex0.cbp, ctx.frame.fbp, (unsigned)ctx.frame.psm, ctx.frame.fbmsk, ctx.zbuf.zbp,
                      (unsigned)ctx.zbuf.psm, (unsigned)ctx.zbuf.zmask, (unsigned long long)ctx.test, (unsigned long long)ctx.alpha,
                      (unsigned long long)ctx.fba, (unsigned)state.pabe, (unsigned)state.texa.ta0, (unsigned)state.texa.aem,
                      (unsigned)state.texa.ta1, (unsigned long long)state.dthe, (unsigned long long)state.colclamp);
        std::lock_guard<std::mutex> lock(logMtx);
        if (lastLine == line)
            ++repeat;
        else
        {
            if (lines < 20000u)
            {
                if (FILE *f = std::fopen("texdump/prims.txt", "a"))
                {
                    if (!lastLine.empty())
                        std::fprintf(f, "x%u %s\n", repeat, lastLine.c_str());
                    std::fclose(f);
                }
                ++lines;
            }
            lastLine = line;
            repeat = 1;
        }
    }
    }
    if (gsStatsEnabled())
    {
        gsStats().prims[batch.state.prim.type & 7u].fetch_add(1u, std::memory_order_relaxed);
        if (batch.state.prim.tme)
            gsStats().texturedPrims.fetch_add(1u, std::memory_order_relaxed);
    }
    if (ClipBehindCamera(batch))
        return;
    if (HwActive())
    {
        if (m_hwDrawnPages == m_pageGenCounter && m_hwDrawnClut == m_clutGeneration && m_hw->DrawSame(batch))
            return;
        m_hw->Draw(batch, HwTextureFor(batch.state, true, &batch));
        m_hwDrawnPages = m_pageGenCounter;
        m_hwDrawnClut = m_clutGeneration;
        static const bool hwDual = std::getenv("PS2X_HW_DUAL") != nullptr;
        if (!hwDual)
            return;
    }
    if (m_gpu)
    {
        GpuQueuePrimitive(batch);
        return;
    }
    if (RasterParticipants() > 1u)
        QueuePrimitive(batch);
    else
        DrawPrimitive(batch);
}

// A triangle with vertices on both sides of the camera (Q of opposite signs) projects to a wedge that
// spans the screen with exploding texture coordinates; hardware never receives such triangles from a
// correctly clipped mesh. Clip it in homogeneous space (W = 1/Q) against a plane just in front of the
// camera and draw the clipped part. x*W, y*W, z*W and s*W are linear in clip space for the game's
// projection, so interpolating them and dividing by the new W gives the true clipped vertex.
bool GSCpuBackend::ClipBehindCamera(const GSPrimitiveBatch &batch)
{
    // Opt-in safety net (PS2X_GS_NEARCLIP=1); the VU1 translation bug that produced these triangles is fixed.
    static const bool disabled = std::getenv("PS2X_GS_NEARCLIP") == nullptr;
    const GSDrawState &state = batch.state;
    if (disabled || batch.vertexCount != 3u || state.prim.fst)
        return false;
    if (state.prim.type != GS_PRIM_TRIANGLE && state.prim.type != GS_PRIM_TRISTRIP && state.prim.type != GS_PRIM_TRIFAN)
        return false;
    int neg = 0, pos = 0;
    float maxW = 0.0f;
    for (const GSVertex &v : batch.vertices)
    {
        if (!(v.q > 0.0f))
            ++neg;
        else
        {
            ++pos;
            maxW = std::max(maxW, 1.0f / v.q);
        }
    }
    if (neg == 0)
        return false;
    if (pos == 0)
        return state.prim.tme; // entirely behind the camera; untextured Q may be stale, so leave those alone
    if (!(maxW > 0.0f) || !std::isfinite(maxW))
        return false;

    struct H
    {
        double w, x, y, z, s, t, r, g, b, a, f;
    };
    auto toH = [](const GSVertex &v) -> H
    {
        H h{};
        const double q = static_cast<double>(v.q);
        h.w = (q != 0.0) ? 1.0 / q : -1.0e30;
        double z = v.z;
        if (q < 0.0 && z >= 8388608.0) // the projected depth went negative and wrapped
            z -= (z < 16777216.0) ? 16777216.0 : 4294967296.0;
        h.x = v.x * h.w;
        h.y = v.y * h.w;
        h.z = z * h.w;
        h.s = v.s * h.w;
        h.t = v.t * h.w;
        h.r = v.r; h.g = v.g; h.b = v.b; h.a = v.a; h.f = v.fog;
        return h;
    };
    const double wn = static_cast<double>(maxW) * 0.02;
    H in[3] = {toH(batch.vertices[0]), toH(batch.vertices[1]), toH(batch.vertices[2])};
    for (const H &h : in)
        if (!std::isfinite(h.w) || std::fabs(h.w) > 1.0e20)
            return true; // degenerate projection: drop rather than draw garbage
    H out[4];
    int n = 0;
    for (int i = 0; i < 3; ++i)
    {
        const H &a = in[i];
        const H &b = in[(i + 1) % 3];
        const bool ain = a.w >= wn, bin = b.w >= wn;
        if (ain)
            out[n++] = a;
        if (ain != bin)
        {
            const double t = (wn - a.w) / (b.w - a.w);
            auto L = [t](double p, double q) { return p + (q - p) * t; };
            H m{L(a.w, b.w), L(a.x, b.x), L(a.y, b.y), L(a.z, b.z), L(a.s, b.s), L(a.t, b.t),
                L(a.r, b.r), L(a.g, b.g), L(a.b, b.b), L(a.a, b.a), L(a.f, b.f)};
            m.w = wn;
            out[n++] = m;
        }
    }
    if (n < 3)
        return true;
    const GSVertex &provoking = batch.vertices[2];
    auto toV = [&](const H &h) -> GSVertex
    {
        GSVertex v = provoking;
        const double iw = 1.0 / h.w;
        v.x = static_cast<float>(h.x * iw);
        v.y = static_cast<float>(h.y * iw);
        v.z = std::clamp(h.z * iw, 0.0, 4294967295.0);
        v.q = static_cast<float>(iw);
        v.s = static_cast<float>(h.s * iw);
        v.t = static_cast<float>(h.t * iw);
        auto c8 = [](double c) { return static_cast<uint8_t>(std::clamp(std::lround(c), 0L, 255L)); };
        if (state.prim.iip)
        {
            v.r = c8(h.r); v.g = c8(h.g); v.b = c8(h.b); v.a = c8(h.a);
        }
        v.fog = c8(h.f);
        return v;
    };
    GSPrimitiveBatch sub = batch;
    sub.state.prim.type = GS_PRIM_TRIANGLE;
    for (int i = 1; i + 1 < n; ++i)
    {
        sub.vertices[0] = toV(out[0]);
        sub.vertices[1] = toV(out[i]);
        sub.vertices[2] = toV(out[i + 1]);
        if (RasterParticipants() > 1u)
            QueuePrimitive(sub);
        else
            DrawPrimitive(sub);
    }
    return true;
}

void GSCpuBackend::LoadClutNow(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    // The load reads VRAM through the texture cache, which a batch in flight still draws and settles.
    WaitInFlightUnlocked();
    if (!m_pending.empty())
    {
        // Queued primitives captured their palettes, so the load can run now unless it reads memory they
        // will draw, or a stale cached page would make it read differently than after drawing them.
        const uint32_t sourceWidth = tex0.csm == 0u ? 1u : std::max<uint32_t>(texclut.cbw, 1u);
        const uint32_t maxX = tex0.csm == 0u ? 15u : (static_cast<uint32_t>(texclut.cou) << 4u) + 255u;
        const uint32_t maxY = tex0.csm == 0u ? 15u : texclut.cov;
        if (anyPage(m_pendingWritePages, pageSpan(tex0.cbp, sourceWidth, tex0.cpsm, 0u, 0u, maxX, maxY)) ||
            !m_texturePageCache.MatchesVram(m_vram))
            FlushPendingUnlocked(FlushReason::Clut);
    }
    if (!m_vram || (!isFourBitIndexedPsm(tex0.psm) && !isEightBitIndexedPsm(tex0.psm)))
        return;

    switch (tex0.cld)
    {
    case 0u:
    case 6u:
    case 7u:
        return;
    case 1u:
        break;
    case 2u:
        m_clutCbp[0] = tex0.cbp;
        break;
    case 3u:
        m_clutCbp[1] = tex0.cbp;
        break;
    case 4u:
        if (m_clutCbp[0] == tex0.cbp)
            return;
        m_clutCbp[0] = tex0.cbp;
        break;
    case 5u:
        if (m_clutCbp[1] == tex0.cbp)
            return;
        m_clutCbp[1] = tex0.cbp;
        break;
    default:
        return;
    }

    // LoadClutUnlocked reads VRAM (moving the texture page cache) only for 16- and 32-bit palettes. A tracked
    // batch accounts for that read when it is drawn by bands (in parallel, or as one band on this thread when
    // small), which it will be while the cache stays a faithful copy; otherwise it is drawn before the load.
    // Drawing small tracked batches before every load ended them after about 4 primitives in 3D scenes.
    const bool readsVram = tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S || tex0.cpsm == GS_PSM_CT32 || tex0.cpsm == GS_PSM_CT24;
    if (m_gpu && readsVram)
    {
        // The exact pages of the palette's entries: the conservative span spills a page past an unaligned
        // base, which for a palette in the last page wraps onto the framebuffer at page 0 and would read
        // the GPU's drawing back at every load.
        const uint32_t sourceWidth = tex0.csm == 0u ? 1u : std::max<uint32_t>(texclut.cbw, 1u);
        const GSMem::PixelOffsetFn offsetOf = GSMem::TargetPixelOffset(tex0.cpsm);
        uint32_t lastPage = UINT32_MAX;
        const uint32_t entries = isFourBitIndexedPsm(tex0.psm) ? 16u : 256u;
        for (uint32_t entry = 0; entry < entries && offsetOf; ++entry)
        {
            uint32_t x, y;
            if (tex0.csm == 0u)
            {
                const uint32_t sourceIndex = swizzleClutIndexCSM1(entry);
                x = sourceIndex & 0x0Fu;
                y = sourceIndex >> 4u;
            }
            else
            {
                x = (static_cast<uint32_t>(texclut.cou) << 4u) + entry;
                y = texclut.cov;
            }
            const uint32_t page = offsetOf(tex0.cbp, sourceWidth, x, y) / GSMem::TexturePageCache::kPageSize;
            if (page != lastPage)
            {
                GpuBeforeRead(page, 1u);
                lastPage = page;
            }
        }
        if (!offsetOf)
        {
            const uint32_t maxX = tex0.csm == 0u ? 15u : (static_cast<uint32_t>(texclut.cou) << 4u) + 255u;
            const uint32_t maxY = tex0.csm == 0u ? 15u : texclut.cov;
            const PageSpan span = pageSpan(tex0.cbp, sourceWidth, tex0.cpsm, 0u, 0u, maxX, maxY);
            GpuBeforeRead(span.first, span.count);
        }
    }
    if (readsVram && m_pendingTracked && !m_texturePageCache.MatchesVram(m_vram))
        FlushPendingUnlocked(FlushReason::Clut);
    LoadClutUnlocked(tex0, texclut);
    if (readsVram)
        m_pendingClutReadIndex = m_pending.size();
}

void GSCpuBackend::LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    const bool fourBit = isFourBitIndexedPsm(tex0.psm);
    const bool sixteenBit = tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S;
    const bool thirtyTwoBit = tex0.cpsm == GS_PSM_CT32 || tex0.cpsm == GS_PSM_CT24;
    if (!sixteenBit && !thirtyTwoBit)
        return;

    m_clutGeneration = nextClutGeneration();
    const uint32_t entryCount = fourBit ? 16u : 256u;
    const uint32_t csaMask = sixteenBit ? 0x1Fu : 0x0Fu;
    const uint32_t destinationBase = (static_cast<uint32_t>(tex0.csa) & csaMask) << 4u;

    const bool loadCsm1Suffix = tex0.csm == 0u && thirtyTwoBit && !fourBit;
    const uint32_t firstEntry = loadCsm1Suffix ? destinationBase : 0u;

    for (uint32_t entry = firstEntry; entry < entryCount; ++entry)
    {
        uint32_t sourceX = 0u;
        uint32_t sourceY = 0u;
        uint32_t sourceWidth = 1u;

        if (tex0.csm == 0u)
        {
            const uint32_t sourceIndex = swizzleClutIndexCSM1(entry);
            sourceX = sourceIndex & 0x0Fu;
            sourceY = sourceIndex >> 4u;
        }
        else
        {
            sourceWidth = texclut.cbw != 0u ? static_cast<uint32_t>(texclut.cbw) : 1u;
            sourceX = (static_cast<uint32_t>(texclut.cou) << 4u) + entry;
            sourceY = static_cast<uint32_t>(texclut.cov);
        }

        const uint32_t raw = ReadTextureVramUnlocked(tex0.cpsm, tex0.cbp, sourceWidth, sourceX, sourceY); 
        const uint32_t destination = (loadCsm1Suffix ? entry : destinationBase + entry) & (sixteenBit ? 0x1FFu : 0x0FFu);
        if (sixteenBit)
        {
            m_clut[destination] = static_cast<uint16_t>(raw);
        }
        else
        {
            m_clut[destination] = static_cast<uint16_t>(raw & 0xFFFFu);
            m_clut[destination + 256u] = static_cast<uint16_t>(raw >> 16u);
        }
    }
}

void GSCpuBackend::FlushNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Idle);
}

void GSCpuBackend::TextureFlushNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::TextureFlush);
    m_texturePageCache.Invalidate();
}

void GSCpuBackend::SyncNow(GSSyncReason)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Readback);
}

uint32_t GSCpuBackend::ReadVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (m_gpu)
    {
        const PageSpan span = pageSpan(base, std::max<uint32_t>(bw, 1u), psm, x, y, x, y);
        const_cast<GSCpuBackend *>(this)->GpuBeforeRead(span.first, span.count);
    }
    return ReadVramUnlocked(psm, base, bw, x, y);
}

uint32_t GSCpuBackend::ReadVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    if (!m_vram)
        return 0u;
    return m_readVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y);
}

uint32_t GSCpuBackend::ReadTextureVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y)
{
    if (!m_vram)
        return 0u;

    return GSMem::ReadTexture(m_texturePageCache, m_vram, psm, base, bw, x, y);
}

void GSCpuBackend::WriteVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (m_gpu)
    {
        const PageSpan span = pageSpan(base, std::max<uint32_t>(bw, 1u), psm, x, y, x, y);
        GpuBeforeWrite(span.first, span.count);
    }
    WriteVramUnlocked(psm, base, bw, x, y, value);
}

void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (!m_vram)
        return;
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        spanHasPage(pageSpan(base, bw, psm, x, y, x, y), livePage / GSMem::TexturePageCache::kPageSize))
        m_texturePageCache.Snapshot(m_vram);
    { const PageSpan hwSpan_ = pageSpan(base, bw, psm, x, y, x, y); MarkVramWritten(hwSpan_.first, hwSpan_.count); }
    m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);
}

void GSCpuBackend::SnapshotVramNow(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    const_cast<GSCpuBackend *>(this)->GpuSyncAll();
    if (!m_vram || m_vramSize == 0u)
    {
        out.clear();
        return;
    }
    out.resize(m_vramSize);
    std::memcpy(out.data(), m_vram, m_vramSize);
}

void GSCpuBackend::CaptureFrameNow(const GSPresentationRequest &display)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        FlushPendingUnlocked(FlushReason::Capture);
        if (!m_vram || m_vramSize == 0u)
            return;
        HwCaptureUnlocked(display);
        static const bool hwDual = std::getenv("PS2X_HW_DUAL") != nullptr;
        if (HwActive() && !hwDual)
            return;
        if (m_gpu)
        {
            // The GPU copies local memory at this vblank without stalling; the copy taken at the previous
            // vblank (long finished by now) becomes the presented capture, one vblank behind.
            m_captureScratch.resize(m_vramSize);
            const bool resolved = m_gpuCapturePending && m_gpu->ResolveCapture(m_captureScratch.data());
            const GSPresentationRequest previous = m_gpuCaptureDisplay;
            m_gpu->BeginCapture();
            m_gpuCaptureDisplay = display;
            m_gpuCapturePending = true;
            if (!resolved)
                return;
            std::lock_guard<std::mutex> captureLock(m_captureMutex);
            m_capturedVram.swap(m_captureScratch);
            m_capturedDisplay = previous;
            return;
        }
        m_captureScratch.resize(m_vramSize);
        std::memcpy(m_captureScratch.data(), m_vram, m_vramSize);
    }
    std::lock_guard<std::mutex> lock(m_captureMutex);
    m_capturedVram.swap(m_captureScratch);
    m_capturedDisplay = display;
}

GSTransferSnapshot GSCpuBackend::GetTransferSnapshotNow() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    GSTransferSnapshot result = m_transferState;
    result.localToHostPendingBytes = m_localToHostReadPos < m_localToHostBuffer.size()
                                         ? m_localToHostBuffer.size() - m_localToHostReadPos
                                         : 0u;
    return result;
}

void GSCpuBackend::PrepareTexturePageCache(const GSDrawState &state)
{
    const auto &ctx = state.context;
    const uint32_t maxX = ctx.scissor.x1;
    const uint32_t maxY = ctx.scissor.y1;
    const uint32_t fbw = std::max<u32>(ctx.frame.fbw, 1u);
    const PageSpan frame = pageSpan(GSInternal::framePageBaseToBlock(ctx.frame.fbp), fbw, ctx.frame.psm, 0u, 0u, maxX, maxY);
    const PageSpan depth = pageSpan(GSInternal::framePageBaseToBlock(ctx.zbuf.zbp), fbw, ctx.zbuf.psm, 0u, 0u, maxX, maxY);
    if (autoMipTracksDraws())
    {
        { const PageSpan hwSpan_ = frame; MarkVramWritten(hwSpan_.first, hwSpan_.count); }
        { const PageSpan hwSpan_ = depth; MarkVramWritten(hwSpan_.first, hwSpan_.count); }
    }

    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage))
    {
        const uint32_t page = livePage / GSMem::TexturePageCache::kPageSize;
        if (spanHasPage(frame, page) || spanHasPage(depth, page))
            m_texturePageCache.Snapshot(m_vram);
    }

    // A primitive sampling pages it also writes must see each page as of its load, so copy on miss.
    bool copyOnMiss = false;
    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const uint32_t extentU = (ctx.clamp & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureWidth, 1u);
        const uint32_t extentV = ((ctx.clamp >> 2) & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureHeight, 1u);
        const PageSpan texture = pageSpan(tex.tbp0, tex.tbw, tex.psm, 0u, 0u, extentU - 1u, extentV - 1u);
        copyOnMiss = spansOverlap(texture, frame) || spansOverlap(texture, depth);
    }
    m_texturePageCache.SetCopyOnMiss(copyOnMiss, frame.first, frame.count, depth.first, depth.count);
}

// F9 texture dump (see ps2_runtime.cpp): while steady-clock ms < this deadline, every distinct texture a
// primitive samples is written to texdump/ as decoded by the sampler, plus an index line with its registers.

void GSCpuBackend::DumpTextureForDebug(const GSDrawState &state, const uint32_t *clut)
{
    static std::mutex mtx;
    static std::set<std::string> seen;
    static int fileIndex = 0;
    const auto &ctx = state.context;
    const auto &tex = ctx.tex0;
    char key[256];
    std::snprintf(key, sizeof(key), "%u_%u_%u_%u_%u_%u_%u_%u", tex.tbp0, (unsigned)tex.tbw, (unsigned)tex.psm,
                  (unsigned)state.textureWidth, (unsigned)state.textureHeight, tex.cbp, (unsigned)tex.cpsm, (unsigned)tex.csa);
    std::lock_guard<std::mutex> lock(mtx);
    if (seen.size() >= 600u || !seen.insert(key).second)
        return;
    std::error_code ec;
    std::filesystem::create_directories("texdump", ec);
    GSMem::TexturePageCache cache;
    cache.Invalidate();
    TextureSampler sampler = MakeTextureSampler(state, cache, clut);
    const int w = std::min<int>(sampler.texW, 1024), h = std::min<int>(sampler.texH, 1024);
    char path[128];
    std::snprintf(path, sizeof(path), "texdump/tex_%04d.tga", fileIndex);
    if (FILE *f = std::fopen(path, "wb"))
    {
        uint8_t hdr[18]{};
        hdr[2] = 2;
        hdr[12] = static_cast<uint8_t>(w & 0xFF); hdr[13] = static_cast<uint8_t>(w >> 8);
        hdr[14] = static_cast<uint8_t>(h & 0xFF); hdr[15] = static_cast<uint8_t>(h >> 8);
        hdr[16] = 32; hdr[17] = 0x28;
        std::fwrite(hdr, 1, 18, f);
        std::vector<uint8_t> row(static_cast<size_t>(w) * 4u);
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                const uint32_t c = SampleTexel(sampler, x, y);
                row[x * 4 + 0] = static_cast<uint8_t>(c >> 16);
                row[x * 4 + 1] = static_cast<uint8_t>(c >> 8);
                row[x * 4 + 2] = static_cast<uint8_t>(c);
                row[x * 4 + 3] = static_cast<uint8_t>(std::min<uint32_t>((c >> 24) * 2u, 255u));
            }
            std::fwrite(row.data(), 1, row.size(), f);
        }
        std::fclose(f);
    }
    if (FILE *f = std::fopen("texdump/index.txt", "a"))
    {
        std::fprintf(f, "tex_%04d tbp0=%u tbw=%u psm=0x%x tw=%d th=%d cbp=%u cpsm=0x%x csm=%u csa=%u tfx=%u tcc=%u clamp=0x%llx tex1=0x%llx miptbp1=0x%llx prim=%u fst=%u fbp=%u\n",
                     fileIndex, tex.tbp0, (unsigned)tex.tbw, (unsigned)tex.psm, w, h, tex.cbp, (unsigned)tex.cpsm, (unsigned)tex.csm,
                     (unsigned)tex.csa, (unsigned)tex.tfx, (unsigned)tex.tcc, (unsigned long long)ctx.clamp,
                     (unsigned long long)ctx.tex1, (unsigned long long)ctx.miptbp1, (unsigned)state.prim.type,
                     (unsigned)state.prim.fst, (unsigned)ctx.frame.fbp);
        std::fclose(f);
    }
    ++fileIndex;
}

void GSCpuBackend::DrawPrimitive(const GSPrimitiveBatch &batch, const uint32_t *clut)
{
    const GSDrawState &state = batch.state;
    const auto &ctx = state.context;
    PS2_IF_AGRESSIVE_LOGS({
        const uint32_t primitiveIndex = s_debugPrimitiveCount.fetch_add(1u, std::memory_order_relaxed);
        if (primitiveIndex < 64u)
        {
            std::cout << "[gs:prim] idx=" << primitiveIndex
                      << " type=" << static_cast<uint32_t>(state.prim.type)
                      << " tme=" << static_cast<uint32_t>(state.prim.tme)
                      << " abe=" << static_cast<uint32_t>(state.prim.abe)
                      << " fst=" << static_cast<uint32_t>(state.prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(state.prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tw=" << static_cast<uint32_t>(ctx.tex0.tw)
                      << " th=" << static_cast<uint32_t>(ctx.tex0.th)
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(state.texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(state.texclut.cou)
                      << " cov=" << state.texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec
                      << " v0=(" << batch.vertices[0].x << "," << batch.vertices[0].y << ")"
                      << " uv0=(" << (batch.vertices[0].u >> 4) << "," << (batch.vertices[0].v >> 4) << ")"
                      << " stq0=(" << batch.vertices[0].s << "," << batch.vertices[0].t << "," << batch.vertices[0].q << ")"
                      << " v1=(" << batch.vertices[1].x << "," << batch.vertices[1].y << ")"
                      << " uv1=(" << (batch.vertices[1].u >> 4) << "," << (batch.vertices[1].v >> 4) << ")"
                      << " stq1=(" << batch.vertices[1].s << "," << batch.vertices[1].t << "," << batch.vertices[1].q << ")"
                      << " v2=(" << batch.vertices[2].x << "," << batch.vertices[2].y << ")"
                      << " uv2=(" << (batch.vertices[2].u >> 4) << "," << (batch.vertices[2].v >> 4) << ")"
                      << " stq2=(" << batch.vertices[2].s << "," << batch.vertices[2].t << "," << batch.vertices[2].q << ")"
                      << " rgba0=(" << static_cast<uint32_t>(batch.vertices[0].r) << ","
                      << static_cast<uint32_t>(batch.vertices[0].g) << ","
                      << static_cast<uint32_t>(batch.vertices[0].b) << ","
                      << static_cast<uint32_t>(batch.vertices[0].a) << ")"
                      << " rgba1=(" << static_cast<uint32_t>(batch.vertices[1].r) << ","
                      << static_cast<uint32_t>(batch.vertices[1].g) << ","
                      << static_cast<uint32_t>(batch.vertices[1].b) << ","
                      << static_cast<uint32_t>(batch.vertices[1].a) << ")"
                      << " rgba2=(" << static_cast<uint32_t>(batch.vertices[2].r) << ","
                      << static_cast<uint32_t>(batch.vertices[2].g) << ","
                      << static_cast<uint32_t>(batch.vertices[2].b) << ","
                      << static_cast<uint32_t>(batch.vertices[2].a) << ")"
                      << std::endl;
        }
    });

    PS2_IF_AGRESSIVE_LOGS({
        if ((state.prim.ctxt != 0u || ctx.frame.fbp == 150u) &&
            s_debugContext1PrimitiveCount.fetch_add(1u, std::memory_order_relaxed) < 32u)
        {
            std::cout << "[gs:copy-prim]"
                      << " type=" << static_cast<uint32_t>(state.prim.type)
                      << " tme=" << static_cast<uint32_t>(state.prim.tme)
                      << " abe=" << static_cast<uint32_t>(state.prim.abe)
                      << " fst=" << static_cast<uint32_t>(state.prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(state.prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(state.texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(state.texclut.cou)
                      << " cov=" << state.texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec << std::endl;
        }
    });

    PrepareTexturePageCache(state);
    struct CopyOnMissReset
    {
        GSMem::TexturePageCache &cache;
        ~CopyOnMissReset() { cache.SetCopyOnMiss(false); }
    } copyOnMissReset{m_texturePageCache};

    RasterContext raster{};
    raster.cache = &m_texturePageCache;
    raster.clut = clut;
    RasterStats stats;
    if (gsStatsEnabled())
        raster.stats = &stats;
    DrawPrimitiveRows(batch, raster);
    if (raster.stats)
        AddRasterStats(stats);
}

void GSCpuBackend::DrawPrimitiveRows(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    switch (state.prim.type)
    {
    case GS_PRIM_SPRITE:
        DrawSprite(batch, raster);
        break;
    case GS_PRIM_TRIANGLE:
    case GS_PRIM_TRISTRIP:
    case GS_PRIM_TRIFAN:
        DrawTriangle(batch, raster);
        break;
    case GS_PRIM_LINE:
    case GS_PRIM_LINESTRIP:
        DrawLine(batch, raster);
        break;
    case GS_PRIM_POINT:
    {
        const GSVertex &v = batch.vertices[0];
        const auto &ctx = state.context;
        int px = static_cast<int>(v.x) - (ctx.xyoffset.ofx >> 4);
        int py = static_cast<int>(v.y) - (ctx.xyoffset.ofy >> 4);
        if (raster.ownsRow(py))
            WritePixel(state, px, py, static_cast<u32>(v.z), v.r, v.g, v.b, v.a, v.fog);
        break;
    }
    default:
        break;
    }
}

namespace
{
    template <uint32_t Value>
    using FormatTag = std::integral_constant<uint32_t, Value>;

    // Calls write(frameTag, depthTag) with the target formats as compile-time constants for the
    // combinations 3D scenes draw with, and as GSCpuBackend::kAnyTarget otherwise.
    template <typename Write>
    PS2_FORCE_INLINE void dispatchTargetFormats(uint32_t fpsm, uint32_t zpsm, Write &&write)
    {
        constexpr uint32_t kAny = 0xFFu;
        auto withDepth = [&](auto frameTag)
        {
            switch (zpsm)
            {
            case GS_PSM_Z32:
                write(frameTag, FormatTag<GS_PSM_Z32>{});
                return;
            case GS_PSM_Z24:
                write(frameTag, FormatTag<GS_PSM_Z24>{});
                return;
            case GS_PSM_Z16S:
                write(frameTag, FormatTag<GS_PSM_Z16S>{});
                return;
            default:
                write(FormatTag<kAny>{}, FormatTag<kAny>{});
                return;
            }
        };
        switch (fpsm)
        {
        case GS_PSM_CT32:
            withDepth(FormatTag<GS_PSM_CT32>{});
            return;
        case GS_PSM_CT24:
            withDepth(FormatTag<GS_PSM_CT24>{});
            return;
        default:
            write(FormatTag<kAny>{}, FormatTag<kAny>{});
            return;
        }
    }
}

struct GSCpuBackend::PixelPipeline
{
    const GSDrawState *state = nullptr;
    bool fge = false;
    u32 fbp = 0;
    u32 fbw = 1;
    u32 fpsm = 0;
    u32 zbp = 0;
    u32 zpsm = 0;
    uint32_t ztestMethod = 0;
    bool destinationAlphaTestNeedsRead = false;
    bool framebuffer16 = false;
    bool fbaSetsAlpha = false;
    uint8_t asel = 0;
    uint8_t bsel = 0;
    uint8_t csel = 0;
    uint8_t dsel = 0;
    uint8_t fix = 0;
    // Direct addressing for colour and depth; null falls back to the generic VRAM accessors.
    GSMem::PixelOffsetFn frameOffset = nullptr;
    GSMem::PixelOffsetFn depthOffset = nullptr;
    // Set in tracked batches: words overwritten in undoPages are logged for the pixel being drawn.
    std::vector<UndoEntry> *undo = nullptr;
    const PageMask *undoPages = nullptr;
    uint32_t primitive = 0;
};

void GSCpuBackend::WritePixel(const GSDrawState &state, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    WritePixel(MakePixelPipeline(state), x, y, z, r, g, b, a, fog);
}

namespace
{
    inline uint32_t readTarget(uint32_t psm, const uint8_t *pixel)
    {
        switch (psm)
        {
        case GS_PSM_CT24:
        case GS_PSM_Z24:
        {
            uint32_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value & 0x00FFFFFFu;
        }
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
        {
            uint16_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value;
        }
        default:
        {
            uint32_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value;
        }
        }
    }

    inline void writeTarget(uint32_t psm, uint8_t *pixel, uint32_t value)
    {
        switch (psm)
        {
        case GS_PSM_CT24:
        case GS_PSM_Z24:
        {
            uint32_t old;
            std::memcpy(&old, pixel, sizeof(old));
            value = (old & 0xFF000000u) | (value & 0x00FFFFFFu);
            std::memcpy(pixel, &value, sizeof(value));
            break;
        }
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
        {
            const uint16_t half = static_cast<uint16_t>(value);
            std::memcpy(pixel, &half, sizeof(half));
            break;
        }
        default:
            std::memcpy(pixel, &value, sizeof(value));
            break;
        }
    }
}

// Runs for most pixels of a tracked batch; as a call it cost about 5% of their raster time.
PS2_FORCE_INLINE void GSCpuBackend::RecordUndo(const PixelPipeline &pipe, const uint8_t *pixel, int x, int y)
{
    // Only RGB24/Z24 targets write tracked pages, so the whole word is the pixel's.
    const uint32_t offset = static_cast<uint32_t>(pixel - m_vram);
    if (!pipe.undoPages->test(offset / GSMem::TexturePageCache::kPageSize))
        return;
    UndoEntry entry;
    entry.primitive = pipe.primitive;
    entry.y = y;
    entry.x = x;
    entry.offset = offset;
    std::memcpy(&entry.old, pixel, sizeof(entry.old));
    pipe.undo->push_back(entry);
}

PS2_FORCE_INLINE bool GSCpuBackend::WritePixel(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    return WritePixelFor<kAnyTarget, kAnyTarget>(pipe, x, y, z, r, g, b, a, fog);
}

template <uint32_t FramePsm, uint32_t DepthPsm>
PS2_FORCE_INLINE bool GSCpuBackend::WritePixelFor(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    // With the formats fixed, the format switches below fold away and addressing inlines.
    constexpr bool knownFrame = FramePsm != kAnyTarget;
    constexpr bool knownDepth = DepthPsm != kAnyTarget;
    const GSDrawState &state = *pipe.state;
    const auto &ctx = state.context;
    if (x < ctx.scissor.x0 || x > ctx.scissor.x1 || y < ctx.scissor.y0 || y > ctx.scissor.y1)
        return false;

    if (pipe.fge)
    {
        const uint32_t inverseFog = 255u - fog;
        auto applyFog = [&](uint8_t input, uint8_t fogColor) -> uint8_t
        {
            return static_cast<uint8_t>(((static_cast<uint32_t>(fog) * input) >> 8) + ((inverseFog * fogColor) >> 8));
        };

        r = applyFog(r, state.fogR);
        g = applyFog(g, state.fogG);
        b = applyFog(b, state.fogB);
    }

    const u32 fbp = pipe.fbp;
    const u32 fbw = pipe.fbw;
    const u32 fpsm = knownFrame ? FramePsm : pipe.fpsm;
    const u32 zbp = pipe.zbp;
    const u32 zpsm = knownDepth ? DepthPsm : pipe.zpsm;
    auto frameOffset = [&]() -> u32
    {
        if constexpr (knownFrame)
            return GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(FramePsm)>(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        else
            return pipe.frameOffset(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    };
    auto depthOffset = [&]() -> u32
    {
        if constexpr (knownDepth)
            return GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(DepthPsm)>(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        else
            return pipe.depthOffset(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    };
    const bool hasFrameOffset = knownFrame || pipe.frameOffset != nullptr;
    const bool hasDepthOffset = knownDepth || pipe.depthOffset != nullptr;
    const bool framebuffer16 = knownFrame ? bitsPerPixel(FramePsm) == 16 : pipe.framebuffer16;

    const PixelWriteMask writeMask = classifyAlphaTest(ctx.test, a, static_cast<uint8_t>(fpsm));
    if (!writeMask.writesAnything())
    {
        return false;
    }

    const uint32_t ztestMethod = pipe.ztestMethod;
    const bool alphaBlendEnabled = state.prim.abe;
    const bool preserveDestinationAlpha = writeMask.writeRgb && !writeMask.writeAlpha && fpsm == GS_PSM_CT32;
    const bool destinationAlphaTestNeedsRead = pipe.destinationAlphaTestNeedsRead;

    // small optimization, avoid reading the framebuffer for simple draws
    // TODO: only one address lookup for rmw
    const bool frmw = destinationAlphaTestNeedsRead || (writeMask.writesFramebuffer() && ((ctx.frame.fbmsk != 0) || alphaBlendEnabled || preserveDestinationAlpha));

    u32 rawFramebufferPixel = 0;
    u32 fbrgba = 0;
    uint8_t *framePixel = nullptr;
    if (frmw)
    {
        if (hasFrameOffset)
        {
            framePixel = m_vram + frameOffset();
            rawFramebufferPixel = readTarget(fpsm, framePixel);
        }
        else
        {
            rawFramebufferPixel = ReadVramUnlocked(fpsm, fbp, fbw, x, y);
        }
        fbrgba = rawFramebufferPixel;

        if (framebuffer16)
        {
            fbrgba = Rgba5551ToRgba8888(fbrgba);
        }
        else if (fpsm == GS_PSM_CT24)
        {
            // The GS supplies 0x80 as destination alpha for RGB24 blending.
            fbrgba |= 0x80000000u;
        }
    }

    if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))
    {
        return false;
    }

    // The GS clamps depth to the Z buffer format before testing and writing (Z24: 24 bits, Z16: 16 bits).
    if (zpsm == GS_PSM_Z24 || zpsm == GS_PSM_CT24)
        z = static_cast<int>(std::min<uint32_t>(static_cast<uint32_t>(z), 0xFFFFFFu));
    else if (zpsm == GS_PSM_Z16 || zpsm == GS_PSM_Z16S || zpsm == GS_PSM_CT16 || zpsm == GS_PSM_CT16S)
        z = static_cast<int>(std::min<uint32_t>(static_cast<uint32_t>(z), 0xFFFFu));

    bool zpass = false;
    uint32_t storedZ = 0u;
    uint8_t *depthPixel = nullptr;
    auto readDepth = [&]() -> uint32_t
    {
        if (!hasDepthOffset)
            return ReadVramUnlocked(zpsm, zbp, fbw, x, y);
        depthPixel = m_vram + depthOffset();
        return readTarget(zpsm, depthPixel);
    };
    switch (ztestMethod)
    {
    case 0:
        zpass = false;
        break;
    case 1:
        zpass = true;
        break;
    case 2:
        storedZ = readDepth();
        zpass = static_cast<uint32_t>(z) >= storedZ;
        break;
    case 3:
        storedZ = readDepth();
        zpass = static_cast<uint32_t>(z) > storedZ;
        break;
    }

    if (!zpass)
    {
        return false;
    }

    if (writeMask.writesFramebuffer())
    {
        const u8 srcR = r;
        const u8 srcG = g;
        const u8 srcB = b;

        if (state.prim.abe)
        {
            uint8_t dr = fbrgba & 0xFF;
            uint8_t dg = (fbrgba >> 8) & 0xFF;
            uint8_t db = (fbrgba >> 16) & 0xFF;
            uint8_t da = (fbrgba >> 24) & 0xFF;

            // PABE disables alpha blending when the source alpha MSB is clear.
            if (!(state.pabe && (a & 0x80u) == 0u))
            {
                const uint8_t asel = pipe.asel;
                const uint8_t bsel = pipe.bsel;
                const uint8_t csel = pipe.csel;
                const uint8_t dsel = pipe.dsel;
                const uint8_t fix = pipe.fix;

                auto pickRGB = [&](uint8_t sel, int cs, int cd) -> int
                {
                    if (sel == 0)
                        return cs;
                    if (sel == 1)
                        return cd;
                    return 0;
                };
                int cAlpha = (csel == 0) ? a : (csel == 1) ? da
                                                           : fix;

                r = clampU8(((pickRGB(asel, r, dr) - pickRGB(bsel, r, dr)) * cAlpha >> 7) + pickRGB(dsel, r, dr));
                g = clampU8(((pickRGB(asel, g, dg) - pickRGB(bsel, g, dg)) * cAlpha >> 7) + pickRGB(dsel, g, dg));
                b = clampU8(((pickRGB(asel, b, db) - pickRGB(bsel, b, db)) * cAlpha >> 7) + pickRGB(dsel, b, db));
            }
            else
            {
                r = srcR;
                g = srcG;
                b = srcB;
            }
        }

        if (writeMask.writeAlpha && pipe.fbaSetsAlpha)
        {
            a = static_cast<uint8_t>(a | 0x80u);
        }

        u32 pixel = pack32(r, g, b, a);

        if (ctx.frame.fbmsk != 0)
        {
            pixel = (pixel & ~ctx.frame.fbmsk) | (fbrgba & ctx.frame.fbmsk);
        }

        if (preserveDestinationAlpha)
        {
            pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
        }

        // format conversion
        if (framebuffer16)
        {
            pixel = Rgba8888ToRgba5551(pixel);
        }

        // PrepareTexturePageCache already made the texture page cache safe for this primitive's writes.
        if (hasFrameOffset)
        {
            if (!framePixel)
                framePixel = m_vram + frameOffset();
            if (pipe.undo)
                RecordUndo(pipe, framePixel, x, y);
            writeTarget(fpsm, framePixel, pixel);
        }
        else
        {
            m_writeVramFuncs[fpsm & 0x3Fu](m_vram, fbp, fbw, x, y, pixel);
        }
    }

    if (writeMask.writeDepth && !ctx.zbuf.zmask)
    {
        if (hasDepthOffset)
        {
            if (!depthPixel)
                depthPixel = m_vram + depthOffset();
            if (pipe.undo)
                RecordUndo(pipe, depthPixel, x, y);
            writeTarget(zpsm, depthPixel, static_cast<uint32_t>(z));
        }
        else
        {
            m_writeVramFuncs[zpsm & 0x3Fu](m_vram, zbp, fbw, x, y, z);
        }
    }
    return true;
}

template <uint32_t FramePsm, uint32_t DepthPsm>
uint32_t GSCpuBackend::WriteSpanFor(const PixelPipeline &pipe, int y, SpanPixels &span)
{
    // WritePixelFor pixel by pixel waits on each pixel's address lookups and loads before the next pixel
    // starts. A batched primitive's pixels in one row are distinct colour and depth words that nothing else
    // in the chunk touches (colour and depth never share pages in a batch), so the addresses and loads of
    // the whole span go first and only the stores keep their order.
    const GSDrawState &state = *pipe.state;
    const auto &ctx = state.context;
    const int n = span.count;
    constexpr uint32_t fpsm = FramePsm;
    constexpr uint32_t zpsm = DepthPsm;
    const u32 fbp = pipe.fbp;
    const u32 fbw = pipe.fbw;
    const u32 zbp = pipe.zbp;
    const bool rowInScissor = y >= ctx.scissor.y0 && y <= ctx.scissor.y1;

    uint32_t frameOff[SpanPixels::kMax];
    uint32_t depthOff[SpanPixels::kMax];
    uint32_t frameRaw[SpanPixels::kMax];
    uint32_t depthRaw[SpanPixels::kMax];
    uint8_t mask[SpanPixels::kMax]; // bit0 rgb, bit1 alpha, bit2 depth; 0 skips the pixel
    for (int i = 0; i < n; ++i)
    {
        const int x = span.x[i];
        if (pipe.fge)
        {
            const uint8_t fog = span.fog[i];
            const uint32_t inverseFog = 255u - fog;
            auto applyFog = [&](uint8_t input, uint8_t fogColor) -> uint8_t
            {
                return static_cast<uint8_t>(((static_cast<uint32_t>(fog) * input) >> 8) + ((inverseFog * fogColor) >> 8));
            };
            span.r[i] = applyFog(span.r[i], state.fogR);
            span.g[i] = applyFog(span.g[i], state.fogG);
            span.b[i] = applyFog(span.b[i], state.fogB);
        }
        const PixelWriteMask writeMask = classifyAlphaTest(ctx.test, span.a[i], static_cast<uint8_t>(fpsm));
        const bool inside = rowInScissor && x >= ctx.scissor.x0 && x <= ctx.scissor.x1;
        mask[i] = inside ? static_cast<uint8_t>((writeMask.writeRgb ? 1u : 0u) | (writeMask.writeAlpha ? 2u : 0u) | (writeMask.writeDepth ? 4u : 0u)) : 0u;
        frameOff[i] = GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(FramePsm)>(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        depthOff[i] = GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(DepthPsm)>(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    }
    for (int i = 0; i < n; ++i)
    {
        frameRaw[i] = readTarget(fpsm, m_vram + frameOff[i]);
        depthRaw[i] = readTarget(zpsm, m_vram + depthOff[i]);
    }

    // Blended colour for every pixel, as if it passes and blends; the ordered loop below decides which
    // pixels use it. Integer arithmetic only, so lanes compute exactly what the scalar formula does.
    uint8_t blendR[SpanPixels::kMax];
    uint8_t blendG[SpanPixels::kMax];
    uint8_t blendB[SpanPixels::kMax];
    const bool blends = state.prim.abe;
    if (blends)
    {
        int i = 0;
#if defined(__ARM_NEON)
        auto selectMasks = [](uint8_t sel, int32x4_t &source, int32x4_t &dest)
        {
            source = vdupq_n_s32(sel == 0 ? -1 : 0);
            dest = vdupq_n_s32(sel == 1 ? -1 : 0);
        };
        int32x4_t aS, aD, bS, bD, dS, dD;
        selectMasks(pipe.asel, aS, aD);
        selectMasks(pipe.bsel, bS, bD);
        selectMasks(pipe.dsel, dS, dD);
        const int32x4_t zero = vdupq_n_s32(0);
        const int32x4_t max = vdupq_n_s32(255);
        auto pick = [](int32x4_t s, int32x4_t d, int32x4_t cs, int32x4_t cd)
        {
            return vorrq_s32(vandq_s32(s, cs), vandq_s32(d, cd));
        };
        auto widen = [](const uint8_t *p)
        {
            const uint32_t word = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                                  (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
            return vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(word))))));
        };
        for (; i + 4 <= n; i += 4)
        {
            const uint32x4_t fb = vld1q_u32(frameRaw + i);
            // Destination channels as WritePixelFor sees them (RGB24 reads alpha as 0x80).
            const int32x4_t dr = vreinterpretq_s32_u32(vandq_u32(fb, vdupq_n_u32(0xFFu)));
            const int32x4_t dg = vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(fb, 8), vdupq_n_u32(0xFFu)));
            const int32x4_t db = vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(fb, 16), vdupq_n_u32(0xFFu)));
            const int32x4_t da = fpsm == GS_PSM_CT24 ? vdupq_n_s32(0x80) : vreinterpretq_s32_u32(vshrq_n_u32(fb, 24));
            const int32x4_t sr = widen(span.r + i);
            const int32x4_t sg = widen(span.g + i);
            const int32x4_t sb = widen(span.b + i);
            const int32x4_t sa = widen(span.a + i);
            const int32x4_t cAlpha = pipe.csel == 0 ? sa : pipe.csel == 1 ? da : vdupq_n_s32(pipe.fix);
            auto channel = [&](int32x4_t cs, int32x4_t cd)
            {
                const int32x4_t a = pick(aS, aD, cs, cd);
                const int32x4_t b = pick(bS, bD, cs, cd);
                const int32x4_t d = pick(dS, dD, cs, cd);
                const int32x4_t v = vaddq_s32(vshrq_n_s32(vmulq_s32(vsubq_s32(a, b), cAlpha), 7), d);
                return vminq_s32(vmaxq_s32(v, zero), max);
            };
            const int32x4_t br = channel(sr, dr);
            const int32x4_t bg = channel(sg, dg);
            const int32x4_t bb = channel(sb, db);
            const uint16x4_t r16 = vmovn_u32(vreinterpretq_u32_s32(br));
            const uint16x4_t g16 = vmovn_u32(vreinterpretq_u32_s32(bg));
            const uint16x4_t b16 = vmovn_u32(vreinterpretq_u32_s32(bb));
            uint16_t rr[4], gg[4], bbv[4];
            vst1_u16(rr, r16);
            vst1_u16(gg, g16);
            vst1_u16(bbv, b16);
            for (int k = 0; k < 4; ++k)
            {
                blendR[i + k] = static_cast<uint8_t>(rr[k]);
                blendG[i + k] = static_cast<uint8_t>(gg[k]);
                blendB[i + k] = static_cast<uint8_t>(bbv[k]);
            }
        }
#endif
        for (; i < n; ++i)
        {
            const u32 fbrgba = fpsm == GS_PSM_CT24 ? (frameRaw[i] | 0x80000000u) : frameRaw[i];
            const int dr = static_cast<int>(fbrgba & 0xFF);
            const int dg = static_cast<int>((fbrgba >> 8) & 0xFF);
            const int db = static_cast<int>((fbrgba >> 16) & 0xFF);
            const int da = static_cast<int>((fbrgba >> 24) & 0xFF);
            auto pickRGB = [](uint8_t sel, int cs, int cd) -> int
            {
                if (sel == 0)
                    return cs;
                if (sel == 1)
                    return cd;
                return 0;
            };
            const int a = span.a[i];
            const int cAlpha = (pipe.csel == 0) ? a : (pipe.csel == 1) ? da : pipe.fix;
            blendR[i] = clampU8(((pickRGB(pipe.asel, span.r[i], dr) - pickRGB(pipe.bsel, span.r[i], dr)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.r[i], dr));
            blendG[i] = clampU8(((pickRGB(pipe.asel, span.g[i], dg) - pickRGB(pipe.bsel, span.g[i], dg)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.g[i], dg));
            blendB[i] = clampU8(((pickRGB(pipe.asel, span.b[i], db) - pickRGB(pipe.bsel, span.b[i], db)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.b[i], db));
        }
    }

    uint32_t written = 0u;
    const uint32_t ztestMethod = pipe.ztestMethod;
    for (int i = 0; i < n; ++i)
    {
        if (mask[i] == 0u)
            continue;
        const bool writeRgb = (mask[i] & 1u) != 0u;
        const bool writeAlpha = (mask[i] & 2u) != 0u;
        const bool writeDepth = (mask[i] & 4u) != 0u;
        const bool writesFramebuffer = writeRgb || writeAlpha;
        const int x = span.x[i];
        int z = span.z[i];
        if constexpr (zpsm == GS_PSM_Z24 || zpsm == GS_PSM_CT24)
            z = static_cast<int>(std::min<uint32_t>(static_cast<uint32_t>(z), 0xFFFFFFu));
        else if constexpr (zpsm == GS_PSM_Z16 || zpsm == GS_PSM_Z16S || zpsm == GS_PSM_CT16 || zpsm == GS_PSM_CT16S)
            z = static_cast<int>(std::min<uint32_t>(static_cast<uint32_t>(z), 0xFFFFu));
        uint8_t r = span.r[i], g = span.g[i], b = span.b[i], a = span.a[i];
        const bool preserveDestinationAlpha = writeRgb && !writeAlpha && fpsm == GS_PSM_CT32;
        const bool frmw = pipe.destinationAlphaTestNeedsRead ||
                          (writesFramebuffer && ((ctx.frame.fbmsk != 0) || state.prim.abe || preserveDestinationAlpha));
        u32 rawFramebufferPixel = 0;
        u32 fbrgba = 0;
        if (frmw)
        {
            rawFramebufferPixel = frameRaw[i];
            fbrgba = rawFramebufferPixel;
            if (fpsm == GS_PSM_CT24)
                fbrgba |= 0x80000000u;
        }
        if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))
            continue;
        bool zpass = false;
        switch (ztestMethod)
        {
        case 0:
            zpass = false;
            break;
        case 1:
            zpass = true;
            break;
        case 2:
            zpass = static_cast<uint32_t>(z) >= depthRaw[i];
            break;
        case 3:
            zpass = static_cast<uint32_t>(z) > depthRaw[i];
            break;
        }
        if (!zpass)
            continue;

        if (writesFramebuffer)
        {
            // A blending primitive reads the frame (frmw), so the blend above used this pixel's destination.
            if (blends && !(state.pabe && (a & 0x80u) == 0u))
            {
                r = blendR[i];
                g = blendG[i];
                b = blendB[i];
            }
            if (writeAlpha && pipe.fbaSetsAlpha)
                a = static_cast<uint8_t>(a | 0x80u);
            u32 pixel = pack32(r, g, b, a);
            if (ctx.frame.fbmsk != 0)
                pixel = (pixel & ~ctx.frame.fbmsk) | (fbrgba & ctx.frame.fbmsk);
            if (preserveDestinationAlpha)
                pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
            uint8_t *framePixel = m_vram + frameOff[i];
            if (pipe.undo)
                RecordUndo(pipe, framePixel, x, y);
            writeTarget(fpsm, framePixel, pixel);
        }
        if (writeDepth && !ctx.zbuf.zmask)
        {
            uint8_t *depthPixel = m_vram + depthOff[i];
            if (pipe.undo)
                RecordUndo(pipe, depthPixel, x, y);
            writeTarget(zpsm, depthPixel, static_cast<uint32_t>(z));
        }
        ++written;
    }
    return written;
}

GSCpuBackend::PixelPipeline GSCpuBackend::MakePixelPipeline(const GSDrawState &state, const RasterContext &raster)
{
    PixelPipeline pipe = MakePixelPipeline(state);
    pipe.undo = raster.undo;
    pipe.undoPages = raster.undoPages;
    pipe.primitive = raster.primitive;
    return pipe;
}

GSCpuBackend::PixelPipeline GSCpuBackend::MakePixelPipeline(const GSDrawState &state)
{
    const auto &ctx = state.context;
    PixelPipeline pipe{};
    pipe.state = &state;
    pipe.fge = state.prim.fge;
    pipe.fbp = GSInternal::framePageBaseToBlock(ctx.frame.fbp);
    pipe.fbw = std::max<u32>(ctx.frame.fbw, 1u);
    pipe.fpsm = ctx.frame.psm;
    pipe.zbp = GSInternal::framePageBaseToBlock(ctx.zbuf.zbp);
    pipe.zpsm = ctx.zbuf.psm;
    pipe.ztestMethod = static_cast<uint32_t>((ctx.test >> 17) & 3u);
    pipe.destinationAlphaTestNeedsRead = ((ctx.test >> 14) & 0x1u) != 0u &&
                                         (pipe.fpsm == GS_PSM_CT32 || pipe.fpsm == GS_PSM_CT16 || pipe.fpsm == GS_PSM_CT16S);
    pipe.framebuffer16 = bitsPerPixel(pipe.fpsm) == 16;
    pipe.fbaSetsAlpha = (ctx.fba & 0x1ull) != 0ull && ctx.frame.psm != GS_PSM_CT24;
    const uint64_t alphaReg = ctx.alpha;
    pipe.asel = alphaReg & 3;
    pipe.bsel = (alphaReg >> 2) & 3;
    pipe.csel = (alphaReg >> 4) & 3;
    pipe.dsel = (alphaReg >> 6) & 3;
    pipe.fix = static_cast<uint8_t>((alphaReg >> 32) & 0xFF);
    pipe.frameOffset = GSMem::TargetPixelOffset(pipe.fpsm);
    pipe.depthOffset = GSMem::TargetPixelOffset(pipe.zpsm);
    return pipe;
}

uint32_t GSCpuBackend::LookupCLUT(const GSDrawState &state,
                                  uint8_t index,
                                  uint8_t cpsm,
                                  uint8_t csm,
                                  uint8_t csa,
                                  uint8_t sourcePsm)
{
    const bool sixteenBit = cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
    const uint32_t csaMask = sixteenBit ? 0x1Fu : 0x0Fu;
    const uint32_t clutBase = (static_cast<uint32_t>(csa) & csaMask) << 4u;
    const uint32_t sourceIndex = isFourBitIndexedPsm(sourcePsm)
                                     ? (static_cast<uint32_t>(index) & 0x0Fu)
                                     : static_cast<uint32_t>(index);

    uint32_t clutIndex = (clutBase + sourceIndex) & (sixteenBit ? 0x1FFu : 0x0FFu);
    if (!sixteenBit && csm == 0u && isEightBitIndexedPsm(sourcePsm))
    {
        const uint32_t block = std::min((sourceIndex & 0xF0u) + clutBase, 240u);
        clutIndex = block + (sourceIndex & 0x0Fu);
    }

    switch (cpsm)
    {
    case GS_PSM_CT32:
    {
        const uint32_t raw = static_cast<uint32_t>(m_clut[clutIndex]) | (static_cast<uint32_t>(m_clut[clutIndex + 256u]) << 16u);
        return applyTexa(state.texa, cpsm, raw);
    }
    case GS_PSM_CT24:
    {
        const uint32_t raw = static_cast<uint32_t>(m_clut[clutIndex]) | (static_cast<uint32_t>(m_clut[clutIndex + 256u]) << 16u);
        return applyTexa(state.texa, cpsm, raw & 0x00FFFFFFu);
    }
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
        return applyTexa(state.texa, cpsm, Rgba5551ToRgba8888(m_clut[clutIndex]));
    default:
        break;
    }

    return 0xFFFF00FFu;
}

void GSCpuBackend::ExpandClut(const GSDrawState &state, uint32_t *rgba)
{
    const auto &tex = state.context.tex0;
    for (uint32_t index = 0; index < 256u; ++index)
        rgba[index] = LookupCLUT(state, static_cast<u8>(index), tex.cpsm, tex.csm, tex.csa, tex.psm);
}

GSCpuBackend::TextureSampler GSCpuBackend::MakeTextureSampler(const GSDrawState &state, GSMem::TexturePageCache &cache, const uint32_t *clut)
{
    const auto &ctx = state.context;
    const auto &tex = ctx.tex0;
    TextureSampler sampler{};
    sampler.state = &state;
    sampler.psm = tex.psm;
    sampler.tbp0 = tex.tbp0;
    sampler.tbw = tex.tbw;
    sampler.texW = state.textureWidth;
    sampler.texH = state.textureHeight;
    const uint64_t clamp = ctx.clamp;
    sampler.wrapU = static_cast<uint8_t>(clamp & 0x3u);
    sampler.wrapV = static_cast<uint8_t>((clamp >> 2) & 0x3u);
    sampler.minU = static_cast<uint16_t>((clamp >> 4) & 0x3FFu);
    sampler.maxU = static_cast<uint16_t>((clamp >> 14) & 0x3FFu);
    sampler.minV = static_cast<uint16_t>((clamp >> 24) & 0x3FFu);
    sampler.maxV = static_cast<uint16_t>((clamp >> 34) & 0x3FFu);
    sampler.linear = state.linearFilter;
    sampler.cache = &cache;
    sampler.fetch = GSMem::TextureFetcher(tex.psm);
    sampler.fetchQuad = GSMem::TextureQuadFetcher(tex.psm);

    {
        const uint64_t tex1 = ctx.tex1;
        sampler.lcm = (tex1 & 0x1u) != 0u;
        sampler.mxl = static_cast<uint8_t>(std::min<uint64_t>((tex1 >> 2) & 0x7u, 6u));
        sampler.mmag = ((tex1 >> 5) & 0x1u) != 0u;
        sampler.mmin = static_cast<uint8_t>((tex1 >> 6) & 0x7u);
        const bool mtba = ((tex1 >> 9) & 0x1u) != 0u;
        sampler.lodScale = static_cast<float>(1u << ((tex1 >> 19) & 0x3u));
        int32_t k = static_cast<int32_t>((tex1 >> 32) & 0xFFFu);
        if (k & 0x800)
            k -= 0x1000;
        sampler.lodK = static_cast<float>(k) / 16.0f;
        sampler.mip = sampler.mxl > 0u && sampler.mmin >= 2u && sampler.mmin <= 5u;
        sampler.levelTbp[0] = tex.tbp0;
        sampler.levelTbw[0] = tex.tbw;
        if (sampler.mip)
        {
            if (mtba)
            {
                // MTBA: levels 1-3 are packed after level 0.
                uint32_t bpp = 32u;
                switch (tex.psm)
                {
                case GS_PSM_CT16: case GS_PSM_CT16S: case GS_PSM_Z16: case GS_PSM_Z16S: bpp = 16u; break;
                case GS_PSM_T8: case GS_PSM_T8H: bpp = 8u; break;
                case GS_PSM_T4: case GS_PSM_T4HL: case GS_PSM_T4HH: bpp = 4u; break;
                default: break;
                }
                uint32_t bp = tex.tbp0, bw = std::max<uint32_t>(tex.tbw, 1u);
                uint32_t w = static_cast<uint32_t>(sampler.texW), h = static_cast<uint32_t>(sampler.texH);
                for (int i = 1; i <= 3; ++i)
                {
                    bp += std::max<uint32_t>((w * h * bpp / 8u) / 256u, 1u);
                    bw = std::max<uint32_t>(bw / 2u, 1u);
                    w = std::max<uint32_t>(w / 2u, 1u);
                    h = std::max<uint32_t>(h / 2u, 1u);
                    sampler.levelTbp[i] = bp;
                    sampler.levelTbw[i] = bw;
                }
            }
            else
            {
                for (int i = 0; i < 3; ++i)
                {
                    sampler.levelTbp[1 + i] = static_cast<uint32_t>((ctx.miptbp1 >> (20 * i)) & 0x3FFFu);
                    sampler.levelTbw[1 + i] = static_cast<uint32_t>((ctx.miptbp1 >> (20 * i + 14)) & 0x3Fu);
                }
            }
            for (int i = 0; i < 3; ++i)
            {
                sampler.levelTbp[4 + i] = static_cast<uint32_t>((ctx.miptbp2 >> (20 * i)) & 0x3FFFu);
                sampler.levelTbw[4 + i] = static_cast<uint32_t>((ctx.miptbp2 >> (20 * i + 14)) & 0x3Fu);
            }
        }
    }

    if (clut && (isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm)))
    {
        sampler.clut = clut;
    }
    else if (isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm))
    {
        // LookupCLUT depends only on these inputs and m_clut; expanding all 256 indices once lets the
        // per-texel path index a table. Kept per thread so concurrent rasterizers never share it.
        struct ExpandedClut
        {
            uint64_t generation = UINT64_MAX;
            uint8_t cpsm = 0, csm = 0, csa = 0, psm = 0, ta0 = 0, ta1 = 0;
            bool aem = false;
            std::array<uint32_t, 256> rgba{};
        };
        thread_local ExpandedClut expanded;
        if (expanded.generation != m_clutGeneration || expanded.cpsm != tex.cpsm ||
            expanded.csm != tex.csm || expanded.csa != tex.csa || expanded.psm != tex.psm ||
            expanded.ta0 != state.texa.ta0 || expanded.ta1 != state.texa.ta1 || expanded.aem != state.texa.aem)
        {
            expanded.generation = m_clutGeneration;
            expanded.cpsm = tex.cpsm;
            expanded.csm = tex.csm;
            expanded.csa = tex.csa;
            expanded.psm = tex.psm;
            expanded.ta0 = state.texa.ta0;
            expanded.ta1 = state.texa.ta1;
            expanded.aem = state.texa.aem;
            ExpandClut(state, expanded.rgba.data());
        }
        sampler.clut = expanded.rgba.data();
    }
    return sampler;
}

// The triangle rasterizer has a batched path and a per-pixel path that must write the same pixels, and
// row-band parallel drawing must match serial drawing. Fast floating-point math lets the compiler round
// the same interpolation differently in each path, so these functions keep strict IEEE semantics.
#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#endif

uint32_t GSCpuBackend::SampleTextureLod(const TextureSampler &sampler, float texUf, float texVf, float q)
{
    // GS LOD: LCM=0 -> (log2(1/|Q|) << L) + K, LCM=1 -> K.
    float lod = sampler.lodK;
    if (!sampler.lcm)
        lod += -std::log2(std::max(fabsQ(q), 1.0e-30f)) * sampler.lodScale;
    int level = 0;
    bool linear;
    if (lod <= 0.0f)
        linear = sampler.mmag;
    else
    {
        linear = sampler.mmin == 1u || sampler.mmin >= 4u;
        if (sampler.mmin >= 2u)
            level = std::min(static_cast<int>(lod + 0.5f), static_cast<int>(sampler.mxl));
    }
    if (level == 0)
    {
        TextureSampler s0 = sampler;
        s0.linear = linear;
        return SampleTextureAxes(s0,
                                 PrepareTextureAxis(texUf, sampler.texW, sampler.wrapU, sampler.minU, sampler.maxU, linear),
                                 PrepareTextureAxis(texVf, sampler.texH, sampler.wrapV, sampler.minV, sampler.maxV, linear));
    }
    TextureSampler sl = sampler;
    sl.linear = linear;
    sl.tbp0 = sampler.levelTbp[level];
    sl.tbw = std::max<uint32_t>(sampler.levelTbw[level], 1u);
    const int w = std::max(sampler.texW >> level, 1);
    const int h = std::max(sampler.texH >> level, 1);
    const float scale = 1.0f / static_cast<float>(1 << level);
    return SampleTextureAxes(sl,
                             PrepareTextureAxis(texUf * scale, w, sampler.wrapU, static_cast<uint16_t>(sampler.minU >> level), static_cast<uint16_t>(sampler.maxU >> level), linear),
                             PrepareTextureAxis(texVf * scale, h, sampler.wrapV, static_cast<uint16_t>(sampler.minV >> level), static_cast<uint16_t>(sampler.maxV >> level), linear));
}

uint32_t GSCpuBackend::SampleTexture(const TextureSampler &sampler, float s, float t, float q, uint16_t u, uint16_t v)
{
    const int texW = sampler.texW;
    const int texH = sampler.texH;

    float texUf, texVf;
    if (sampler.state->prim.fst)
    {
        texUf = static_cast<float>(u) / 16.0f;
        texVf = static_cast<float>(v) / 16.0f;
    }
    else
    {
        const float invQ = 1.0f / fabsQ(q);
        texUf = s * invQ * static_cast<float>(texW);
        texVf = t * invQ * static_cast<float>(texH);
    }

    if (sampler.mip)
        return SampleTextureLod(sampler, texUf, texVf, sampler.state->prim.fst ? 1.0f : q);
    return SampleTextureAxes(sampler,
                             PrepareTextureAxis(texUf, texW, sampler.wrapU, sampler.minU, sampler.maxU, sampler.linear),
                             PrepareTextureAxis(texVf, texH, sampler.wrapV, sampler.minV, sampler.maxV, sampler.linear));
}

GSCpuBackend::TextureAxis GSCpuBackend::PrepareTextureAxis(float coordinate, int size, uint8_t mode, uint16_t regionMin, uint16_t regionMax, bool linear)
{
    TextureAxis axis{};
    if (!linear)
    {
        axis.c0 = wrapTextureCoordinate(static_cast<int>(coordinate), size, mode, regionMin, regionMax);
        return axis;
    }
    const float sample = coordinate - 0.5f;
    const int c0 = static_cast<int>(std::floor(sample));
    axis.frac = sample - static_cast<float>(c0);
    axis.c0 = wrapTextureCoordinate(c0, size, mode, regionMin, regionMax);
    axis.c1 = wrapTextureCoordinate(c0 + 1, size, mode, regionMin, regionMax);
    return axis;
}

PS2_FORCE_INLINE uint32_t GSCpuBackend::SampleTexel(const TextureSampler &sampler, int u, int v)
{
    return ConvertTexel(sampler, sampler.fetch(*sampler.cache, m_vram, sampler.tbp0, sampler.tbw, static_cast<u32>(u), static_cast<u32>(v)));
}

PS2_FORCE_INLINE uint32_t GSCpuBackend::ConvertTexel(const TextureSampler &sampler, uint32_t out)
{
    if (sampler.clut)
        return sampler.clut[static_cast<u8>(out)];

    switch (sampler.psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_Z32:
    case GS_PSM_CT24:
    case GS_PSM_Z24:
        return applyTexa(sampler.state->texa, static_cast<uint8_t>(sampler.psm), out);
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return applyTexa(sampler.state->texa, static_cast<uint8_t>(sampler.psm), Rgba5551ToRgba8888(out));
    }

    return 0xFFFF00FFu;
}

uint32_t GSCpuBackend::SampleTextureAxes(const TextureSampler &sampler, const TextureAxis &u, const TextureAxis &v)
{
    if (!sampler.linear)
    {
        return SampleTexel(sampler, u.c0, v.c0);
    }

    const float fx = u.frac;
    const float fy = v.frac;
    uint32_t quad[4];
    sampler.fetchQuad(*sampler.cache, m_vram, sampler.tbp0, sampler.tbw, static_cast<u32>(u.c0), static_cast<u32>(u.c1),
                      static_cast<u32>(v.c0), static_cast<u32>(v.c1), quad);
    const uint32_t c00 = ConvertTexel(sampler, quad[0]);
    const uint32_t c10 = ConvertTexel(sampler, quad[1]);
    const uint32_t c01 = ConvertTexel(sampler, quad[2]);
    const uint32_t c11 = ConvertTexel(sampler, quad[3]);
    if (fx >= 0.0f && fx <= 1.0f && fy >= 0.0f && fy <= 1.0f)
        return lerpTexels(c00, c10, c01, c11, fx, fy);

    const uint8_t r = lerpChannel(static_cast<uint8_t>(c00 & 0xFFu),
                                  static_cast<uint8_t>(c10 & 0xFFu),
                                  static_cast<uint8_t>(c01 & 0xFFu),
                                  static_cast<uint8_t>(c11 & 0xFFu),
                                  fx, fy);
    const uint8_t g = lerpChannel(static_cast<uint8_t>((c00 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 8) & 0xFFu),
                                  fx, fy);
    const uint8_t b = lerpChannel(static_cast<uint8_t>((c00 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 16) & 0xFFu),
                                  fx, fy);
    const uint8_t a = lerpChannel(static_cast<uint8_t>((c00 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 24) & 0xFFu),
                                  fx, fy);

    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

void GSCpuBackend::DrawSprite(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const auto &ctx = state.context;

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;
    u32 z1 = static_cast<u32>(v1.z);

    if (x0 > x1)
        std::swap(x0, x1);
    if (y0 > y1)
        std::swap(y0, y1);

    const int unclippedX0 = x0;
    const int unclippedY0 = y0;
    const int spanX = std::max(1, x1 - x0);
    const int spanY = std::max(1, y1 - y0);
    const int unclippedX1 = unclippedX0 + spanX - 1;
    const int unclippedY1 = unclippedY0 + spanY - 1;

    // If the sprite rectangle is fully outside scissor, nothing should render.
    if (unclippedX1 < ctx.scissor.x0 || unclippedX0 > ctx.scissor.x1 ||
        unclippedY1 < ctx.scissor.y0 || unclippedY0 > ctx.scissor.y1)
        return;

    const int drawX0 = clampInt(unclippedX0, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY0 = clampInt(unclippedY0, ctx.scissor.y0, ctx.scissor.y1);
    const int drawX1 = clampInt(unclippedX1, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY1 = clampInt(unclippedY1, ctx.scissor.y0, ctx.scissor.y1);
    if (raster.firstRow(drawY0) > raster.lastRow(drawY1))
        return;

    const uint64_t alphaReg = ctx.alpha;
    const uint8_t alphaMode = static_cast<uint8_t>(alphaReg & 0xFFu);
    const uint8_t alphaFix = static_cast<uint8_t>((alphaReg >> 32) & 0xFFu);

    uint8_t r = v1.r, g = v1.g, b = v1.b, a = v1.a;
    uint64_t writtenPixels = 0u;

    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const int texW = state.textureWidth;
        const int texH = state.textureHeight;

        float u0f, v0f, u1f, v1f;
        if (state.prim.fst)
        {
            u0f = static_cast<float>(v0.u >> 4);
            v0f = static_cast<float>(v0.v >> 4);
            u1f = static_cast<float>(v1.u >> 4);
            v1f = static_cast<float>(v1.v >> 4);
        }
        else
        {
            const float q0 = fabsQ(v0.q);
            const float q1 = fabsQ(v1.q);
            u0f = (v0.s / q0) * static_cast<float>(texW);
            v0f = (v0.t / q0) * static_cast<float>(texH);
            u1f = (v1.s / q1) * static_cast<float>(texW);
            v1f = (v1.t / q1) * static_cast<float>(texH);
        }

        float spriteW = static_cast<float>(spanX);
        float spriteH = static_cast<float>(spanY);
        if (spriteW < 1.0f)
            spriteW = 1.0f;
        if (spriteH < 1.0f)
            spriteH = 1.0f;

        // Texel coordinates depend only on the column or the row, so wrap them once per axis
        // with exactly the arithmetic SampleTexture applies to each pixel.
        const uint64_t clamp = ctx.clamp;
        const uint8_t wrapU = static_cast<uint8_t>(clamp & 0x3u);
        const uint8_t wrapV = static_cast<uint8_t>((clamp >> 2) & 0x3u);
        const uint16_t minU = static_cast<uint16_t>((clamp >> 4) & 0x3FFu);
        const uint16_t maxU = static_cast<uint16_t>((clamp >> 14) & 0x3FFu);
        const uint16_t minV = static_cast<uint16_t>((clamp >> 24) & 0x3FFu);
        const uint16_t maxV = static_cast<uint16_t>((clamp >> 34) & 0x3FFu);
        auto axisCoordinate = [&](float texF, int size) -> float
        {
            if (state.prim.fst)
            {
                const int fixed = static_cast<int>((texF * 16.0f) + 0.5f);
                const uint16_t sample = static_cast<uint16_t>(clampInt(fixed, 0, 0xFFFF));
                return static_cast<float>(sample) / 16.0f;
            }
            const float normalized = texF / static_cast<float>(size);
            const float invQ = 1.0f / fabsQ(1.0f);
            return normalized * invQ * static_cast<float>(size);
        };

        thread_local std::vector<TextureAxis> columns;
        columns.resize(static_cast<size_t>(drawX1 - drawX0 + 1));
        for (int x = drawX0; x <= drawX1; ++x)
        {
            float tx = (static_cast<float>(x - unclippedX0) + 0.5f) / spriteW;
            float texUf = u0f + (u1f - u0f) * tx;
            columns[static_cast<size_t>(x - drawX0)] =
                PrepareTextureAxis(axisCoordinate(texUf, texW), texW, wrapU, minU, maxU, state.linearFilter);
        }

        const PixelPipeline pipe = MakePixelPipeline(state, raster);
        const TextureSampler sampler = MakeTextureSampler(state, *raster.cache, raster.clut);
        for (int y = raster.firstRow(drawY0); y <= raster.lastRow(drawY1); ++y)
        {
            float ty = (static_cast<float>(y - unclippedY0) + 0.5f) / spriteH;
            float texVf = v0f + (v1f - v0f) * ty;
            const TextureAxis row = PrepareTextureAxis(axisCoordinate(texVf, texH), texH, wrapV, minV, maxV, state.linearFilter);

            if (raster.batched)
            {
                // As for batched triangles: a chunk is sampled, then written as one span.
                auto writeRow = [&](auto frameFormat, auto depthFormat)
                {
                    constexpr uint32_t kFrame = decltype(frameFormat)::value;
                    constexpr uint32_t kDepth = decltype(depthFormat)::value;
                    SpanPixels span;
                    for (int chunkX = drawX0; chunkX <= drawX1; chunkX += SpanPixels::kMax)
                    {
                        const int count = std::min(SpanPixels::kMax, drawX1 - chunkX + 1);
                        uint32_t texels[SpanPixels::kMax];
                        for (int i = 0; i < count; ++i)
                        {
                            const int x = chunkX + i;
                            raster.beginSample(y, x);
                            texels[i] = SampleTextureAxes(sampler, columns[static_cast<size_t>(x - drawX0)], row);
                            raster.sampled(y, x);
                        }
                        span.count = count;
                        for (int i = 0; i < count; ++i)
                        {
                            const uint32_t texel = texels[i];
                            const TextureCombineResult color = combineTexture(tex, r, g, b, a,
                                                                              static_cast<uint8_t>(texel & 0xFF), static_cast<uint8_t>((texel >> 8) & 0xFF),
                                                                              static_cast<uint8_t>((texel >> 16) & 0xFF), static_cast<uint8_t>((texel >> 24) & 0xFF));
                            if constexpr (kFrame != kAnyTarget && kDepth != kAnyTarget)
                            {
                                span.x[i] = chunkX + i;
                                span.z[i] = static_cast<int>(z1);
                                span.r[i] = color.r;
                                span.g[i] = color.g;
                                span.b[i] = color.b;
                                span.a[i] = color.a;
                                span.fog[i] = v1.fog;
                            }
                            else
                            {
                                writtenPixels += WritePixelFor<kFrame, kDepth>(pipe, chunkX + i, y, z1, color.r, color.g, color.b, color.a, v1.fog) ? 1u : 0u;
                            }
                        }
                        if constexpr (kFrame != kAnyTarget && kDepth != kAnyTarget)
                            writtenPixels += WriteSpanFor<kFrame, kDepth>(pipe, y, span);
                    }
                };
                dispatchTargetFormats(pipe.fpsm, pipe.zpsm, writeRow);
                continue;
            }

            for (int x = drawX0; x <= drawX1; ++x)
            {
                raster.beginSample(y, x);
                const uint32_t texel = SampleTextureAxes(sampler, columns[static_cast<size_t>(x - drawX0)], row);
                raster.sampled(y, x);

                uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                const TextureCombineResult color = combineTexture(tex, r, g, b, a, tr, tg, tb, ta);
                writtenPixels += WritePixel(pipe, x, y, z1, color.r, color.g, color.b, color.a, v1.fog) ? 1u : 0u;
            }
        }
    }
    else
    {
        const PixelPipeline pipe = MakePixelPipeline(state, raster);
        for (int y = raster.firstRow(drawY0); y <= raster.lastRow(drawY1); ++y)
        {
            for (int x = drawX0; x <= drawX1; ++x)
                writtenPixels += WritePixel(pipe, x, y, z1, r, g, b, a, v1.fog) ? 1u : 0u;
        }
    }
    if (raster.stats)
    {
        const uint64_t box = static_cast<uint64_t>(raster.lastRow(drawY1) - raster.firstRow(drawY0) + 1) *
                             static_cast<uint64_t>(drawX1 - drawX0 + 1);
        raster.stats->boxPixels += box;
        raster.stats->insidePixels += box;
        raster.stats->writtenPixels += writtenPixels;
        if (state.prim.tme)
            raster.stats->texSamples += box;
    }
}

void GSCpuBackend::DrawTriangle(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const GSVertex &v2 = batch.vertices[2];
    const auto &ctx = state.context;

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    float fx0 = v0.x - static_cast<float>(ofx);
    float fy0 = v0.y - static_cast<float>(ofy);
    float fx1 = v1.x - static_cast<float>(ofx);
    float fy1 = v1.y - static_cast<float>(ofy);
    float fx2 = v2.x - static_cast<float>(ofx);
    float fy2 = v2.y - static_cast<float>(ofy);

    int minX = static_cast<int>(std::floor(std::min({fx0, fx1, fx2})));
    int maxX = static_cast<int>(std::ceil(std::max({fx0, fx1, fx2})));
    int minY = static_cast<int>(std::floor(std::min({fy0, fy1, fy2})));
    int maxY = static_cast<int>(std::ceil(std::max({fy0, fy1, fy2})));

    minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);
    maxX = clampInt(maxX, ctx.scissor.x0, ctx.scissor.x1);
    minY = clampInt(minY, ctx.scissor.y0, ctx.scissor.y1);
    maxY = clampInt(maxY, ctx.scissor.y0, ctx.scissor.y1);
    if (raster.firstRow(minY) > raster.lastRow(maxY))
        return;
    const PixelPipeline pipe = MakePixelPipeline(state, raster);
    const TextureSampler sampler = state.prim.tme ? MakeTextureSampler(state, *raster.cache, raster.clut) : TextureSampler{};

    float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
    if (std::fabs(denom) < 0.001f)
        return;

    const float winding = (denom < 0.0f) ? -1.0f : 1.0f;
    const float invAbsDenom = 1.0f / std::fabs(denom);
    constexpr float kEdgeEpsilon = 1.0e-4f;

    // Exact coverage: GS vertices are 12.4 fixed point, so the edge functions are evaluated in integers
    // (1/16 pixel units) with the top-left rule. Pixels on an edge shared by two triangles are drawn once.
    const int64_t X0 = std::llround(static_cast<double>(fx0) * 16.0), Y0 = std::llround(static_cast<double>(fy0) * 16.0);
    const int64_t X1 = std::llround(static_cast<double>(fx1) * 16.0), Y1 = std::llround(static_cast<double>(fy1) * 16.0);
    const int64_t X2 = std::llround(static_cast<double>(fx2) * 16.0), Y2 = std::llround(static_cast<double>(fy2) * 16.0);
    const int64_t wsgn = denom < 0.0f ? -1 : 1;
    const int64_t EA0 = (Y1 - Y2) * wsgn, EB0 = (X2 - X1) * wsgn;
    const int64_t EA1 = (Y2 - Y0) * wsgn, EB1 = (X0 - X2) * wsgn;
    const int64_t EA2 = (Y0 - Y1) * wsgn, EB2 = (X1 - X0) * wsgn;
    const int64_t bias0 = (EA0 > 0 || (EA0 == 0 && EB0 > 0)) ? 0 : 1;
    const int64_t bias1 = (EA1 > 0 || (EA1 == 0 && EB1 > 0)) ? 0 : 1;
    const int64_t bias2 = (EA2 > 0 || (EA2 == 0 && EB2 > 0)) ? 0 : 1;
    // Twice the signed area in (1/16 px)^2; the three edge values at any point sum to it.
    const int64_t edgeSum = EA0 * (X0 - X2) + EB0 * (Y0 - Y2);
    const double invEdgeSum = edgeSum != 0 ? 1.0 / static_cast<double>(edgeSum) : 0.0;
    // Coverage plus depth from the exact edge values: depth no longer depends on float barycentric rounding
    // or vertex order, so multi-pass geometry drawn with ZTST=GEQUAL over itself matches pass to pass.
    auto coverDepth = [&](int x, int y, double &z) -> bool
    {
        const int64_t PX = static_cast<int64_t>(x) * 16 + 8;
        const int64_t PY = static_cast<int64_t>(y) * 16 + 8;
        const int64_t e0 = EA0 * (PX - X2) + EB0 * (PY - Y2);
        const int64_t e1 = EA1 * (PX - X2) + EB1 * (PY - Y2);
        const int64_t e2 = EA2 * (PX - X0) + EB2 * (PY - Y0);
        if (e0 - bias0 < 0 || e1 - bias1 < 0 || e2 - bias2 < 0)
            return false;
        z = (v0.z * static_cast<double>(e0) + v1.z * static_cast<double>(e1) + v2.z * static_cast<double>(e2)) * invEdgeSum;
        return true;
    };

    // Each weight is linear in px along a row. Solving the three edge tests in double, widened by more than
    // the float evaluation can be off, bounds the columns worth testing; the exact per-pixel test below still
    // decides coverage, so the drawn pixels are unchanged while most of the bounding box is skipped.
    struct EdgeBound
    {
        double a = 0.0;   // weight change per pixel
        double b = 0.0;   // weight at px = 0 for the current row
        double err = 0.0; // bound on the float evaluation error of the weight
    };
    const double scale = static_cast<double>(winding) * static_cast<double>(invAbsDenom);
    const double extentX = static_cast<double>(std::max(std::fabs(static_cast<double>(minX) - fx2), std::fabs(static_cast<double>(maxX) + 1.0 - fx2)));
    auto rowEdge = [&](double A, double B, double py) -> EdgeBound
    {
        const double C = B * (py - fy2);
        EdgeBound edge;
        edge.a = A * scale;
        edge.b = (C - A * fx2) * scale;
        edge.err = (std::fabs(A) * extentX + std::fabs(C) + 1.0) * 1.0e-6 * std::fabs(scale) + 1.0e-6;
        return edge;
    };
    // Narrows [lo, hi] to the columns where a*px + b >= -eps could hold, px = x + 0.5.
    auto clipToEdge = [&](const EdgeBound &edge, int &lo, int &hi)
    {
        const double threshold = -static_cast<double>(kEdgeEpsilon) - edge.err - edge.b;
        if (std::fabs(edge.a) < 1.0e-12)
        {
            if (threshold > 0.0)
                hi = lo - 1;
            return;
        }
        const double boundary = threshold / edge.a - 0.5;
        if (!(std::fabs(boundary) < 1.0e9))
        {
            // Beyond any column: the whole row is on one side of this edge.
            if ((edge.a > 0.0) == (boundary > 0.0))
                hi = lo - 1;
            return;
        }
        const double margin = 2.0;
        if (edge.a > 0.0)
            lo = std::max(lo, static_cast<int>(std::floor(boundary - margin)));
        else
            hi = std::min(hi, static_cast<int>(std::ceil(boundary + margin)));
    };

    // Generated mipmaps: screen-space derivatives of S, T, Q (or U, V) give each pixel's level of detail.
    const AutoMip *const autoMip = (raster.batched && state.prim.tme) ? raster.autoMip : nullptr;
    float amSx = 0.0f, amSy = 0.0f, amTx = 0.0f, amTy = 0.0f, amQx = 0.0f, amQy = 0.0f, amFstLod = 0.0f;
    if (autoMip)
    {
        const float k = winding * invAbsDenom;
        const float d0x = (fy1 - fy2) * k, d1x = (fy2 - fy0) * k, d2x = -(d0x + d1x);
        const float d0y = (fx2 - fx1) * k, d1y = (fx0 - fx2) * k, d2y = -(d0y + d1y);
        if (state.prim.fst)
        {
            const float dudx = (v0.u * d0x + v1.u * d1x + v2.u * d2x) / 16.0f;
            const float dvdx = (v0.v * d0x + v1.v * d1x + v2.v * d2x) / 16.0f;
            const float dudy = (v0.u * d0y + v1.u * d1y + v2.u * d2y) / 16.0f;
            const float dvdy = (v0.v * d0y + v1.v * d1y + v2.v * d2y) / 16.0f;
            amFstLod = 0.5f * fastLog2(std::max(std::max(dudx * dudx + dvdx * dvdx, dudy * dudy + dvdy * dvdy), 1.0e-30f));
        }
        else
        {
            amSx = v0.s * d0x + v1.s * d1x + v2.s * d2x;
            amSy = v0.s * d0y + v1.s * d1y + v2.s * d2y;
            amTx = v0.t * d0x + v1.t * d1x + v2.t * d2x;
            amTy = v0.t * d0y + v1.t * d1y + v2.t * d2y;
            amQx = v0.q * d0x + v1.q * d1x + v2.q * d2x;
            amQy = v0.q * d0y + v1.q * d1y + v2.q * d2y;
        }
    }

    uint64_t insidePixels = 0u;
    uint64_t writtenPixels = 0u;
    uint64_t testedPixels = 0u;
    for (int y = raster.firstRow(minY); y <= raster.lastRow(maxY); ++y)
    {
        float py = static_cast<float>(y) + 0.5f;
        int spanX0 = minX;
        int spanX1 = maxX;
        {
            const double pyd = static_cast<double>(py);
            const EdgeBound e0 = rowEdge(static_cast<double>(fy1 - fy2), static_cast<double>(fx2 - fx1), pyd);
            const EdgeBound e1 = rowEdge(static_cast<double>(fy2 - fy0), static_cast<double>(fx0 - fx2), pyd);
            EdgeBound e2;
            e2.a = -(e0.a + e1.a);
            e2.b = 1.0 - e0.b - e1.b;
            e2.err = e0.err + e1.err + 1.0e-6;
            clipToEdge(e0, spanX0, spanX1);
            clipToEdge(e1, spanX0, spanX1);
            clipToEdge(e2, spanX0, spanX1);
        }
        if (spanX0 > spanX1)
            continue;
        testedPixels += static_cast<uint64_t>(spanX1 - spanX0 + 1);
        if (raster.batched && state.prim.tme)
        {
            // Pixel by pixel, every texel waits on its own interpolation, division and fetch, and the write
            // waits on the texel: one long dependency chain per pixel. Running each stage over a chunk of the
            // row lets independent pixels overlap. Batched primitives never sample anything their batch's
            // writes change, so sampling a chunk before writing it reads the same texels, in the same order.
            constexpr int kChunk = 32;
            int xs[kChunk];
            float w0s[kChunk];
            float w1s[kChunk];
            float w2s[kChunk];
            double zs[kChunk];
            uint32_t texels[kChunk];
            TextureAxis axesU[kChunk];
            TextureAxis axesV[kChunk];
            float texUs[kChunk];
            float texVs[kChunk];
            for (int chunkX = spanX0; chunkX <= spanX1; chunkX += kChunk)
            {
                const int chunkEnd = std::min(spanX1, chunkX + kChunk - 1);
                int count = 0;
                for (int x = chunkX; x <= chunkEnd; ++x)
                {
                    float px = static_cast<float>(x) + 0.5f;
                    float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
                    float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
                    float w2 = 1.0f - w0 - w1;
                    xs[count] = x;
                    w0s[count] = w0;
                    w1s[count] = w1;
                    w2s[count] = w2;
                    count += coverDepth(x, y, zs[count]) ? 1 : 0;
                }
                insidePixels += static_cast<uint64_t>(count);
                // Texel coordinates exactly as SampleTexture derives them.
                const float texWf = static_cast<float>(sampler.texW);
                const float texHf = static_cast<float>(sampler.texH);
                for (int i = 0; i < count; ++i)
                {
                    const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                    float texUf, texVf;
                    if (state.prim.fst)
                    {
                        const uint16_t iu = static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2);
                        const uint16_t iv = static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2);
                        texUf = static_cast<float>(iu) / 16.0f;
                        texVf = static_cast<float>(iv) / 16.0f;
                    }
                    else
                    {
                        const float is = v0.s * w0 + v1.s * w1 + v2.s * w2;
                        const float it = v0.t * w0 + v1.t * w1 + v2.t * w2;
                        const float iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                        const float invQ = 1.0f / fabsQ(iq);
                        texUf = is * invQ * texWf;
                        texVf = it * invQ * texHf;
                    }
                    axesU[i] = PrepareTextureAxis(texUf, sampler.texW, sampler.wrapU, sampler.minU, sampler.maxU, sampler.linear);
                    axesV[i] = PrepareTextureAxis(texVf, sampler.texH, sampler.wrapV, sampler.minV, sampler.maxV, sampler.linear);
                    texUs[i] = texUf;
                    texVs[i] = texVf;
                }
                if (sampler.mip)
                {
                    for (int i = 0; i < count; ++i)
                    {
                        const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                        float tu, tv, q = 1.0f;
                        if (state.prim.fst)
                        {
                            tu = static_cast<float>(static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2)) / 16.0f;
                            tv = static_cast<float>(static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2)) / 16.0f;
                        }
                        else
                        {
                            q = v0.q * w0 + v1.q * w1 + v2.q * w2;
                            const float invQ = 1.0f / fabsQ(q);
                            tu = (v0.s * w0 + v1.s * w1 + v2.s * w2) * invQ * texWf;
                            tv = (v0.t * w0 + v1.t * w1 + v2.t * w2) * invQ * texHf;
                        }
                        raster.beginSample(y, xs[i]);
                        texels[i] = SampleTextureLod(sampler, tu, tv, q);
                        raster.sampled(y, xs[i]);
                    }
                }
                else
                for (int i = 0; i < count; ++i)
                {
                    raster.beginSample(y, xs[i]);
                    texels[i] = SampleTextureAxes(sampler, axesU[i], axesV[i]);
                    raster.sampled(y, xs[i]);
                }
                if (autoMip)
                {
                    for (int i = 0; i < count; ++i)
                    {
                        float lod = amFstLod;
                        if (!state.prim.fst)
                        {
                            const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                            const float iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                            const float aq = std::fabs(iq);
                            if (!(aq > 1.0e-30f))
                                continue;
                            const float un = (v0.s * w0 + v1.s * w1 + v2.s * w2) / iq;
                            const float vn = (v0.t * w0 + v1.t * w1 + v2.t * w2) / iq;
                            const float inv = 1.0f / aq;
                            const float dudx = (amSx - un * amQx) * inv * texWf, dvdx = (amTx - vn * amQx) * inv * texHf;
                            const float dudy = (amSy - un * amQy) * inv * texWf, dvdy = (amTy - vn * amQy) * inv * texHf;
                            lod = 0.5f * fastLog2(std::max(std::max(dudx * dudx + dvdx * dvdx, dudy * dudy + dvdy * dvdy), 1.0e-30f));
                        }
                        if (lod > 0.0f)
                            texels[i] = SampleAutoMip(*autoMip, sampler, texels[i], lod, texUs[i], texVs[i]);
                    }
                }
                auto writeChunk = [&](auto frameFormat, auto depthFormat)
                {
                constexpr uint32_t kFrame = decltype(frameFormat)::value;
                constexpr uint32_t kDepth = decltype(depthFormat)::value;
                constexpr bool staged = kFrame != kAnyTarget && kDepth != kAnyTarget;
                SpanPixels span;
                span.count = 0;
                for (int i = 0; i < count; ++i)
                {
                    const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                    const double z = zs[i];
                    uint8_t r, g, b, a;
                    if (state.prim.iip)
                    {
                        r = clampU8(static_cast<int>(v0.r * w0 + v1.r * w1 + v2.r * w2));
                        g = clampU8(static_cast<int>(v0.g * w0 + v1.g * w1 + v2.g * w2));
                        b = clampU8(static_cast<int>(v0.b * w0 + v1.b * w1 + v2.b * w2));
                        a = clampU8(static_cast<int>(v0.a * w0 + v1.a * w1 + v2.a * w2));
                    }
                    else
                    {
                        r = v2.r;
                        g = v2.g;
                        b = v2.b;
                        a = v2.a;
                    }
                    const uint32_t texel = texels[i];
                    const TextureCombineResult color = combineTexture(ctx.tex0, r, g, b, a,
                                                                      static_cast<uint8_t>(texel & 0xFF), static_cast<uint8_t>((texel >> 8) & 0xFF),
                                                                      static_cast<uint8_t>((texel >> 16) & 0xFF), static_cast<uint8_t>((texel >> 24) & 0xFF));
                    const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
                    if constexpr (staged)
                    {
                        const int k = span.count++;
                        span.x[k] = xs[i];
                        span.z[k] = static_cast<int>(static_cast<u32>(z + 0.5));
                        span.r[k] = color.r;
                        span.g[k] = color.g;
                        span.b[k] = color.b;
                        span.a[k] = color.a;
                        span.fog[k] = fog;
                    }
                    else
                    {
                        writtenPixels += WritePixelFor<kFrame, kDepth>(pipe, xs[i], y, static_cast<u32>(z + 0.5), color.r, color.g, color.b,
                                                                       color.a, fog) ? 1u : 0u;
                    }
                }
                if constexpr (staged)
                    writtenPixels += WriteSpanFor<kFrame, kDepth>(pipe, y, span);
                };
                dispatchTargetFormats(pipe.fpsm, pipe.zpsm, writeChunk);
            }
            continue;
        }
        for (int x = spanX0; x <= spanX1; ++x)
        {
            float px = static_cast<float>(x) + 0.5f;

            float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
            float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
            float w2 = 1.0f - w0 - w1;

            double z = 0.0;
            if (!coverDepth(x, y, z))
                continue;
            ++insidePixels;

            uint8_t r, g, b, a;
            if (state.prim.iip)
            {
                r = clampU8(static_cast<int>(v0.r * w0 + v1.r * w1 + v2.r * w2));
                g = clampU8(static_cast<int>(v0.g * w0 + v1.g * w1 + v2.g * w2));
                b = clampU8(static_cast<int>(v0.b * w0 + v1.b * w1 + v2.b * w2));
                a = clampU8(static_cast<int>(v0.a * w0 + v1.a * w1 + v2.a * w2));
            }
            else
            {
                r = v2.r;
                g = v2.g;
                b = v2.b;
                a = v2.a;
            }

            if (state.prim.tme)
            {
                float is, it, iq;
                uint16_t iu, iv;
                if (state.prim.fst)
                {
                    iu = static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2);
                    iv = static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2);
                    is = 0.0f;
                    it = 0.0f;
                    iq = 1.0f;
                }
                else
                {
                    // The GS DDA interpolates the homogeneous S, T and Q
                    // values. Texel coordinates are calculated from S/Q and
                    // T/Q only after interpolation.
                    is = v0.s * w0 + v1.s * w1 + v2.s * w2;
                    it = v0.t * w0 + v1.t * w1 + v2.t * w2;
                    iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                    iu = 0;
                    iv = 0;
                }

                raster.beginSample(y, x);
                uint32_t texel = SampleTexture(sampler, is, it, iq, iu, iv);
                raster.sampled(y, x);

                uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                const auto &tex = ctx.tex0;
                const uint8_t shadeR = r;
                const uint8_t shadeG = g;
                const uint8_t shadeB = b;
                const uint8_t shadeA = a;
                const TextureCombineResult color = combineTexture(tex, shadeR, shadeG, shadeB, shadeA, tr, tg, tb, ta);

                r = color.r;
                g = color.g;
                b = color.b;
                a = color.a;
            }

            const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
            writtenPixels += WritePixel(pipe, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog) ? 1u : 0u;
        }
    }
    if (raster.stats)
    {
        // Pixels the edge test ran on, after the per-row column bounds.
        const uint64_t box = testedPixels;
        raster.stats->boxPixels += box;
        raster.stats->insidePixels += insidePixels;
        raster.stats->writtenPixels += writtenPixels;
        if (state.prim.tme)
            raster.stats->texSamples += insidePixels;
        if (static_cast<uint64_t>(maxY - minY + 1) * static_cast<uint64_t>(maxX - minX + 1) >= 65536u)
        {
            raster.stats->bigBoxPixels += box;
            raster.stats->bigInsidePixels += insidePixels;
        }
    }
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

void GSCpuBackend::DrawLine(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const auto &ctx = state.context;
    const PixelPipeline pipe = MakePixelPipeline(state, raster);

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;

    int dx = std::abs(x1 - x0);
    int dy = -std::abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    int totalSteps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    if (totalSteps == 0)
        totalSteps = 1;
    int step = 0;

    for (;;)
    {
        float t = static_cast<float>(step) / static_cast<float>(totalSteps);
        uint8_t r, g, b, a;
        if (state.prim.iip)
        {
            r = clampU8(static_cast<int>(v0.r + (v1.r - v0.r) * t));
            g = clampU8(static_cast<int>(v0.g + (v1.g - v0.g) * t));
            b = clampU8(static_cast<int>(v0.b + (v1.b - v0.b) * t));
            a = clampU8(static_cast<int>(v0.a + (v1.a - v0.a) * t));
        }
        else
        {
            r = v1.r;
            g = v1.g;
            b = v1.b;
            a = v1.a;
        }

        double z = (v0.z + (v1.z - v0.z) * t);
        const uint8_t fog = clampU8(static_cast<int>(v0.fog + (v1.fog - v0.fog) * t));
        if (raster.ownsRow(y0))
            WritePixel(pipe, x0, y0, static_cast<u32>(z), r, g, b, a, fog);

        if (x0 == x1 && y0 == y1)
            break;

        int e2 = 2 * err;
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

void GSCpuBackend::BeginTransferNow(const GSTransferCommand &command)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Transfer);
    m_transfer = command;
    m_transferState.x = command.trxpos.dsax;
    m_transferState.y = command.trxpos.dsay;
    m_transferState.totalPixels = static_cast<uint32_t>(command.trxreg.rrw) * static_cast<uint32_t>(command.trxreg.rrh);
    m_transferState.copiedPixels = 0u;
    m_transferState.direction = command.direction;
    m_transferState.localToHostPendingBytes = 0u;
    m_uploadCarryBytes = 0u;

    if (m_gpu && (command.direction == 1u || command.direction == 2u) && command.trxreg.rrw != 0u && command.trxreg.rrh != 0u)
    {
        const uint32_t rrw = command.trxreg.rrw, rrh = command.trxreg.rrh;
        const PageSpan source = pageSpan(command.bitbltbuf.sbp, std::max<uint32_t>(command.bitbltbuf.sbw, 1u), command.bitbltbuf.spsm,
                                         command.trxpos.ssax, command.trxpos.ssay, command.trxpos.ssax + rrw - 1u,
                                         command.trxpos.ssay + rrh - 1u);
        GpuBeforeRead(source.first, source.count);
        if (command.direction == 2u)
        {
            const PageSpan dest = pageSpan(command.bitbltbuf.dbp, std::max<uint32_t>(command.bitbltbuf.dbw, 1u), command.bitbltbuf.dpsm,
                                           command.trxpos.dsax, command.trxpos.dsay, command.trxpos.dsax + rrw - 1u,
                                           command.trxpos.dsay + rrh - 1u);
            GpuBeforeWrite(dest.first, dest.count);
        }
    }

    if (command.direction == 2u)
        PerformLocalToLocalTransfer();
    else if (command.direction == 1u)
        PerformLocalToHostTransfer();
}

void GSCpuBackend::UploadImageNow(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Transfer);
    if (!data || sizeBytes == 0u || !m_vram || m_transferState.direction != 0u)
        return;
    if (m_transfer.trxreg.rrw == 0u || m_transfer.trxreg.rrh == 0u || m_transferState.totalPixels == 0u)
        return;

    const uint32_t dbp = m_transfer.bitbltbuf.dbp;
    const uint32_t dbw = std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u);
    const uint8_t dpsm = m_transfer.bitbltbuf.dpsm;
    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t dsax = m_transfer.trxpos.dsax;
    const PageSpan uploadSpan = pageSpan(dbp, dbw, dpsm, dsax, m_transfer.trxpos.dsay, dsax + rrw - 1u,
                                         m_transfer.trxpos.dsay + m_transfer.trxreg.rrh - 1u);
    if (m_gpu)
    {
        static const bool gsStatsP210 = []() { const char *e = std::getenv("PS2X_GS_STATS"); return e && e[0] != '0'; }();
        static uint32_t s_p210UpLogs = 0;
        if (gsStatsP210 && s_p210UpLogs < 8u && spanHasPage(uploadSpan, 210u))
        {
            ++s_p210UpLogs;
            std::fprintf(stderr, "[p210] UP dbp=0x%x(p%u) dbw=%u dpsm=0x%x pos=(%u,%u) reg=%ux%u size=%u span=p%u+%u\n",
                         dbp, dbp >> 5, dbw, dpsm, dsax, m_transfer.trxpos.dsay, rrw, m_transfer.trxreg.rrh, sizeBytes,
                         uploadSpan.first, uploadSpan.count);
        }
        GpuBeforeWrite(uploadSpan.first, uploadSpan.count);
    }
    { const PageSpan hwSpan_ = uploadSpan; MarkVramWritten(hwSpan_.first, hwSpan_.count); }
    // Per-pixel WriteVramUnlocked repeated the page bookkeeping above for every pixel. Done once for the
    // whole rectangle instead: a live cached page is snapshotted before the first write (nothing else writes
    // VRAM in between, so it holds the same bytes as a snapshot taken at the first overlapping pixel).
    {
        uint32_t livePage = 0u;
        if (m_texturePageCache.LivePage(livePage) &&
            spanHasPage(uploadSpan, livePage / GSMem::TexturePageCache::kPageSize))
            m_texturePageCache.Snapshot(m_vram);
    }
    const auto writeRaw = m_writeVramFuncs[dpsm & 0x3Fu];
    uint32_t offset = 0u;
    // Track the column/row of copiedPixels incrementally; a divide per uploaded pixel showed up in movie playback.
    uint32_t column = m_transferState.copiedPixels % rrw;
    uint32_t row = m_transferState.copiedPixels / rrw;

    auto advancePixel = [&](uint32_t count)
    {
        const uint32_t totalPixels = m_transferState.totalPixels;
        m_transferState.copiedPixels =
            std::min<uint32_t>(totalPixels, m_transferState.copiedPixels + count);

        if (m_transferState.copiedPixels >= totalPixels)
        {
            m_transferState.direction = 3u;
            m_transferState.totalPixels = 0u;
            return;
        }

        column += count;
        while (column >= rrw)
        {
            column -= rrw;
            ++row;
        }
        m_transferState.x = dsax + column;
        m_transferState.y = m_transfer.trxpos.dsay + row;
    };

    uint32_t bytesPerPixel = 0u;
    switch (dpsm)
    {
    case GS_PSM_CT32:
    case GS_PSM_Z32:
        bytesPerPixel = 4u;
        break;
    case GS_PSM_CT24:
    case GS_PSM_Z24:
        bytesPerPixel = 3u;
        break;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        bytesPerPixel = 2u;
        break;
    default:
        break;
    }

    if (bytesPerPixel != 0u)
    {
        auto writeDirectPixel = [&](const uint8_t *bytes)
        {
            uint32_t value = 0u;
            std::memcpy(&value, bytes, bytesPerPixel);
            writeRaw(m_vram, dbp, dbw, m_transferState.x, m_transferState.y, value);
            advancePixel(1u);
        };

        if (m_uploadCarryBytes != 0u)
        {
            const uint32_t take = std::min<uint32_t>(bytesPerPixel - m_uploadCarryBytes, sizeBytes);
            std::memcpy(m_uploadCarry.data() + m_uploadCarryBytes, data, take);
            m_uploadCarryBytes += take;
            offset = take;
            if (m_uploadCarryBytes < bytesPerPixel)
                return;
            m_uploadCarryBytes = 0u;
            writeDirectPixel(m_uploadCarry.data());
        }

        // A row at a time: the position bookkeeping per pixel cost more than the write itself.
        while (m_transferState.direction == 0u && sizeBytes - offset >= bytesPerPixel)
        {
            const uint32_t left = m_transferState.totalPixels - m_transferState.copiedPixels;
            const uint32_t run = std::min<uint32_t>(std::min<uint32_t>(rrw - column, (sizeBytes - offset) / bytesPerPixel), left);
            const uint32_t px = m_transferState.x, py = m_transferState.y;
            if (dpsm == GS_PSM_CT32)
            {
                GSMem::WriteRowCT32(m_vram, dbp, dbw, px, py, data + offset, run);
                offset += run * 4u;
            }
            else
            for (uint32_t i = 0; i < run; ++i)
            {
                uint32_t value = 0u;
                std::memcpy(&value, data + offset, bytesPerPixel);
                writeRaw(m_vram, dbp, dbw, px + i, py, value);
                offset += bytesPerPixel;
            }
            advancePixel(run);
        }
        if (m_transferState.direction == 3u)
            HwUploadDone();

        if (m_transferState.direction == 0u && offset < sizeBytes)
        {
            m_uploadCarryBytes = sizeBytes - offset;
            std::memcpy(m_uploadCarry.data(), data + offset, m_uploadCarryBytes);
        }
        return;
    }

    while (offset < sizeBytes && m_transferState.direction == 0u)
    {
        switch (dpsm)
        {
        case GS_PSM_T8:
        case GS_PSM_T8H:
            writeRaw(m_vram, dbp, dbw, m_transferState.x, m_transferState.y, data[offset++]);
            advancePixel(1u);
            break;
        case GS_PSM_T4:
        case GS_PSM_T4HL:
        case GS_PSM_T4HH:
        {
            const uint8_t packed = data[offset++];
            const uint32_t firstPixel = m_transferState.copiedPixels;
            writeRaw(m_vram, dbp, dbw,
                     dsax + column,
                     m_transfer.trxpos.dsay + row,
                     packed & 0x0Fu);
            if (firstPixel + 1u < m_transferState.totalPixels)
            {
                const bool wraps = column + 1u >= rrw;
                writeRaw(m_vram, dbp, dbw,
                         dsax + (wraps ? column + 1u - rrw : column + 1u),
                         m_transfer.trxpos.dsay + (wraps ? row + 1u : row),
                         (packed >> 4u) & 0x0Fu);
            }
            advancePixel(std::min<uint32_t>(2u, m_transferState.totalPixels - firstPixel));
            break;
        }
        default:
            return;
        }
    }
    if (m_transferState.direction == 3u)
        HwUploadDone();
}

void GSCpuBackend::PerformLocalToLocalTransfer()
{
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t total = rrw * rrh;
    if (total == 0u)
    {
        m_transferState.direction = 3u;
        return;
    }
    { const PageSpan hwSpan_ = pageSpan(m_transfer.bitbltbuf.dbp, std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u),
                                         m_transfer.bitbltbuf.dpsm, m_transfer.trxpos.dsax, m_transfer.trxpos.dsay,
                                         m_transfer.trxpos.dsax + rrw - 1u, m_transfer.trxpos.dsay + rrh - 1u); MarkVramWritten(hwSpan_.first, hwSpan_.count); }

    m_hwCopying = true;
    for (uint32_t pixel = 0; pixel < total; ++pixel)
    {
        uint32_t x = pixel % rrw;
        uint32_t y = pixel / rrw;
        if ((m_transfer.trxpos.dir & 0x2u) != 0u)
            x = rrw - x - 1u;
        if ((m_transfer.trxpos.dir & 0x1u) != 0u)
            y = rrh - y - 1u;

        const uint32_t value = ReadVramUnlocked(m_transfer.bitbltbuf.spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u),
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        WriteVramUnlocked(m_transfer.bitbltbuf.dpsm,
                          m_transfer.bitbltbuf.dbp,
                          std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u),
                          x + m_transfer.trxpos.dsax,
                          y + m_transfer.trxpos.dsay,
                          value);
    }

    m_hwCopying = false;
    // The PC renderer's picture is not in the PS2's video memory: it makes the copy of its own.
    const auto isColour = [](uint32_t psm) { return psm == GS_PSM_CT32 || psm == GS_PSM_CT24; };
    if (m_hw && isColour(m_transfer.bitbltbuf.spsm) && isColour(m_transfer.bitbltbuf.dpsm) && m_transfer.trxpos.dsay == 0u)
        m_hw->CopyScreen(m_transfer.bitbltbuf.sbp, m_transfer.bitbltbuf.sbw, m_transfer.trxpos.ssax, m_transfer.trxpos.ssay,
                         m_transfer.bitbltbuf.dbp, std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u), m_transfer.trxpos.dsax, rrw, rrh);

    m_transferState.copiedPixels = total;
    m_transferState.direction = 3u;
}

void GSCpuBackend::PerformLocalToHostTransfer()
{
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t sbw = std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u);
    const uint8_t spsm = m_transfer.bitbltbuf.spsm;
    const uint32_t bpp = static_cast<uint32_t>(GSMem::BitsPerPixel(static_cast<GSMem::PixelStorageMode>(spsm)));
    const uint32_t total = rrw * rrh;
    m_localToHostBuffer.reserve((static_cast<size_t>(total) * bpp + 7u) / 8u);

    for (uint32_t pixel = 0u; pixel < total; ++pixel)
    {
        const uint32_t x = pixel % rrw;
        const uint32_t y = pixel / rrw;
        const uint32_t value = ReadVramUnlocked(spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                sbw,
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        switch (bpp)
        {
        case 32:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 16u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 24u));
            break;
        case 24:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 16u));
            break;
        case 16:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            break;
        case 8:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            break;
        case 4:
        {
            if ((pixel & 1u) != 0u)
                break;
            uint32_t next = 0u;
            if (pixel + 1u < total)
            {
                const uint32_t nextPixel = pixel + 1u;
                const uint32_t nextX = nextPixel % rrw;
                const uint32_t nextY = nextPixel / rrw;
                next = ReadVramUnlocked(spsm, m_transfer.bitbltbuf.sbp, sbw,
                                        nextX + m_transfer.trxpos.ssax,
                                        nextY + m_transfer.trxpos.ssay);
            }
            m_localToHostBuffer.push_back(static_cast<uint8_t>((value & 0x0Fu) | ((next & 0x0Fu) << 4u)));
            break;
        }
        default:
            break;
        }
    }

    m_transferState.copiedPixels = total;
    m_transferState.localToHostPendingBytes = m_localToHostBuffer.size();
}

uint32_t GSCpuBackend::ConsumeLocalToHostBytesNow(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!dst || maxBytes == 0u || m_localToHostReadPos >= m_localToHostBuffer.size())
        return 0u;
    const size_t count = std::min<size_t>(maxBytes, m_localToHostBuffer.size() - m_localToHostReadPos);
    std::memcpy(dst, m_localToHostBuffer.data() + m_localToHostReadPos, count);
    m_localToHostReadPos += count;
    m_transferState.localToHostPendingBytes = m_localToHostBuffer.size() - m_localToHostReadPos;
    return static_cast<uint32_t>(count);
}

bool GSCpuBackend::ClearFramebufferNow(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Other);
    if (!m_vram || context.frame.fbw == 0u)
        return false;

    const uint32_t x0 = context.scissor.x0;
    const uint32_t x1 = std::max<uint32_t>(x0, context.scissor.x1);
    const uint32_t y0 = context.scissor.y0;
    const uint32_t y1 = std::max<uint32_t>(y0, context.scissor.y1);
    uint8_t r = static_cast<uint8_t>(rgba);
    uint8_t g = static_cast<uint8_t>(rgba >> 8u);
    uint8_t b = static_cast<uint8_t>(rgba >> 16u);
    uint8_t a = static_cast<uint8_t>(rgba >> 24u);
    if ((context.fba & 1ull) != 0ull && context.frame.psm != GS_PSM_CT24)
        a |= 0x80u;

    if (HwActive())
    {
        m_hw->Clear(context, (static_cast<uint32_t>(a) << 24u) | (rgba & 0x00FFFFFFu));
        static const bool hwDual = std::getenv("PS2X_HW_DUAL") != nullptr;
        if (!hwDual)
        {
            const uint32_t fbp = GSInternal::framePageBaseToBlock(context.frame.fbp);
            const uint32_t fbw = std::max<uint32_t>(context.frame.fbw, 1u);
            const PageSpan hwSpan_ = pageSpan(fbp, fbw, context.frame.psm, x0, y0, x1, y1);
            MarkVramWritten(hwSpan_.first, hwSpan_.count);
            return true;
        }
    }
    const uint32_t fbp = GSInternal::framePageBaseToBlock(context.frame.fbp);
    const uint32_t fbw = std::max<uint32_t>(context.frame.fbw, 1u);
    { const PageSpan hwSpan_ = pageSpan(fbp, fbw, context.frame.psm, x0, y0, x1, y1); MarkVramWritten(hwSpan_.first, hwSpan_.count); }
    if (context.frame.psm != GS_PSM_CT32 && context.frame.psm != GS_PSM_CT24 && context.frame.psm != GS_PSM_CT16 &&
        context.frame.psm != GS_PSM_CT16S)
        return false;
    // WriteVramUnlocked snapshots the texture cache's live page before the first write to it. A row writes
    // exactly the pages of its span and the live page keeps its bytes until then, so checking every row up
    // front is the same, and leaves the rows free to be written directly and in parallel.
    for (uint32_t y = y0; y <= y1; ++y)
    {
        uint32_t livePage = 0u;
        if (!m_texturePageCache.LivePage(livePage))
            break;
        if (spanHasPage(pageSpan(fbp, fbw, context.frame.psm, x0, y, x1, y), livePage / GSMem::TexturePageCache::kPageSize))
            m_texturePageCache.Snapshot(m_vram);
    }
    const WriteVramFunc write = m_writeVramFuncs[context.frame.psm & 0x3Fu];
    const ReadVramFunc read = m_readVramFuncs[context.frame.psm & 0x3Fu];
    const bool sixteen = context.frame.psm == GS_PSM_CT16 || context.frame.psm == GS_PSM_CT16S;
    const uint32_t mask = sixteen ? static_cast<uint16_t>(context.frame.fbmsk) : context.frame.fbmsk;
    const uint32_t source = sixteen ? encodeFramePixelPSMCT16(r, g, b, a)
                                    : static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
                                          (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
    if (m_gpu)
    {
        const PageSpan span = pageSpan(fbp, fbw, context.frame.psm, x0, y0, x1, y1);
        m_gpu->AddClear(fbp, fbw, context.frame.psm, x0, y0, x1, y1, sixteen ? (source & 0xFFFFu) : source, mask,
                        {span.first, span.count});
        return true;
    }
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        for (uint32_t y = first; y <= last; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
            {
                uint32_t pixel = source;
                if (mask != 0u)
                    pixel = (pixel & ~mask) | (read(m_vram, fbp, fbw, x, y) & mask);
                write(m_vram, fbp, fbw, x, y, sixteen ? (pixel & 0xFFFFu) : pixel);
            }
    };
    const uint64_t pixels = static_cast<uint64_t>(y1 - y0 + 1u) * static_cast<uint64_t>(x1 - x0 + 1u);
    if (pixels < kMinParallelPixels || RasterParticipants() <= 1u)
    {
        clearRows(y0, y1);
        return true;
    }
    // A pixel's bytes belong to its row alone, so rows clear independently.
    if (!m_workers || m_workers->participants() != RasterParticipants())
        m_workers = std::make_unique<RasterWorkers>(RasterParticipants());
    const uint32_t chunks = (y1 - y0) / 8u + 1u;
    m_workers->runBands(chunks, [&](uint32_t chunk)
                        { clearRows(y0 + chunk * 8u, std::min(y1, y0 + chunk * 8u + 7u)); });
    return true;
}

bool GSCpuBackend::CopyFrameToHostRgba(const GSFrameReg &frame,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outPixels,
                                       bool preserveAlpha,
                                       bool useLocalMemoryLayout,
                                       bool frameBaseIsPages,
                                       uint32_t sourceOriginX,
                                       uint32_t sourceOriginY) const
{
    if (!m_vram || m_vramSize == 0u)
        return false;

    outPixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
    const uint32_t baseBytes = frameBaseIsPages ? frame.fbp * 8192u : frame.fbp * 256u;
    const uint32_t basePtr = frameBaseIsPages ? GSInternal::framePageBaseToBlock(frame.fbp) : frame.fbp;
    const uint32_t fbw = frame.fbw ? frame.fbw : kHostFrameWidth / 64u;
    const uint32_t bytesPerPixel = (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S) ? 2u : 4u;
    const uint32_t stride = fbw * 64u * bytesPerPixel;

    for (uint32_t y = 0; y < height; ++y)
    {
        uint8_t *dst = outPixels.data() + y * kHostFrameWidth * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t sx = sourceOriginX + x;
            const uint32_t sy = sourceOriginY + y;
            if (frame.psm == GS_PSM_CT32 || frame.psm == GS_PSM_CT24)
            {
                uint32_t color = 0u;
                if (useLocalMemoryLayout)
                    color = ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy);
                else
                {
                    const uint32_t pixelBytes = frame.psm == GS_PSM_CT24 ? 3u : 4u;
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * pixelBytes;
                    if (offset + pixelBytes > m_vramSize)
                        return false;
                    color = m_vram[offset] | (static_cast<uint32_t>(m_vram[offset + 1u]) << 8u) |
                            (static_cast<uint32_t>(m_vram[offset + 2u]) << 16u);
                    if (pixelBytes == 4u)
                        color |= static_cast<uint32_t>(m_vram[offset + 3u]) << 24u;
                }
                dst[x * 4u] = static_cast<uint8_t>(color);
                dst[x * 4u + 1u] = static_cast<uint8_t>(color >> 8u);
                dst[x * 4u + 2u] = static_cast<uint8_t>(color >> 16u);
                dst[x * 4u + 3u] = preserveAlpha && frame.psm != GS_PSM_CT24 ? static_cast<uint8_t>(color >> 24u) : 255u;
            }
            else if (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S)
            {
                uint16_t color = 0u;
                if (useLocalMemoryLayout)
                    color = static_cast<uint16_t>(ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy));
                else
                {
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * 2u;
                    if (offset + 2u > m_vramSize)
                        return false;
                    std::memcpy(&color, m_vram + offset, sizeof(color));
                }
                const uint32_t r = color & 31u;
                const uint32_t g = (color >> 5u) & 31u;
                const uint32_t b = (color >> 10u) & 31u;
                dst[x * 4u] = static_cast<uint8_t>((r << 3u) | (r >> 2u));
                dst[x * 4u + 1u] = static_cast<uint8_t>((g << 3u) | (g >> 2u));
                dst[x * 4u + 2u] = static_cast<uint8_t>((b << 3u) | (b >> 2u));
                dst[x * 4u + 3u] = preserveAlpha ? ((color & 0x8000u) ? 0x80u : 0u) : 255u;
            }
            else
            {
                outPixels.clear();
                return false;
            }
        }
    }
    return true;
}

PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    // Snapshot local memory under the backend lock, then perform the expensive
    // display conversion without holding the producer-side raster lock.
    thread_local std::vector<uint8_t> snapshot;
    GSPresentationRequest shown = request;
    bool behind = false;
    if (m_async)
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        behind = m_queueCompleted < m_queueSubmitted;
    }
    bool captured = false;
    {
        // The capture taken at this vblank pairs the display registers with the memory the game had
        // finished drawing by then. Live memory races the EE: between building the request and copying
        // VRAM, the game can clear the buffer DISPFB still names (it clears the next draw buffer before
        // moving DISPFB off it), which showed as a black frame every few seconds in Mana Khemia's maps.
        // Only when nothing was queued since the vblank is live memory still the vblank state, unless
        // the GS thread is behind, in which case the previous capture is the newest consistent frame.
        std::lock_guard<std::mutex> lock(m_captureMutex);
        const bool captureIsCurrent = !m_capturedVram.empty() && m_capturedDisplay.vsyncTick == request.vsyncTick;
        // The GPU rasterizer's captures always trail by a vblank; reading live memory would stall on the GPU.
        if (!m_capturedVram.empty() && (captureIsCurrent || behind || m_gpu))
        {
            snapshot = m_capturedVram;
            shown.pmode = m_capturedDisplay.pmode;
            shown.smode2 = m_capturedDisplay.smode2;
            shown.dispfb1 = m_capturedDisplay.dispfb1;
            shown.display1 = m_capturedDisplay.display1;
            shown.dispfb2 = m_capturedDisplay.dispfb2;
            shown.display2 = m_capturedDisplay.display2;
            shown.bgcolor = m_capturedDisplay.bgcolor;
            shown.vsyncTick = m_capturedDisplay.vsyncTick;
            captured = true;
        }
    }
    if (!captured)
        SnapshotVramNow(snapshot);
    if (snapshot.empty())
        return {};

    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size()));
    return snapshotBackend.PresentFromLocalMemory(shown);
}

PresentationFrame GSCpuBackend::PresentFromLocalMemory(const GSPresentationRequest &request)
{
    PresentationFrame result{};
    const GSPmodeState pmode = decodePmode(request.pmode);
    const GSSmode2State smode2 = decodeSMode2(request.smode2);
    // In interlaced FIELD mode (SMODE2 INT=1, FFMD=0) each field reads alternate lines of the same
    // full-height buffer, so the host presents the whole buffer.
    // In interlaced FRAME mode (SMODE2 INT=1, FFMD=1) each field scans all lines of a half-height
    // buffer (e.g. 640x224 for DH=447), so read height/2 lines from VRAM and line-double to height.
    const bool lineDoubleInterlacedFrame = smode2.interlaced && smode2.frameMode;
    const GSFrameReg displayFrame1 = decodeDisplayFrame(request.dispfb1);
    const GSFrameReg displayFrame2 = decodeDisplayFrame(request.dispfb2);
    const GSDisplayReadOrigin origin1 = decodeDisplayReadOrigin(request.dispfb1);
    const GSDisplayReadOrigin origin2 = decodeDisplayReadOrigin(request.dispfb2);
    uint32_t width1 = 0u, height1 = 0u, width2 = 0u, height2 = 0u;
    decodeDisplaySize(request.display1, width1, height1);
    decodeDisplaySize(request.display2, width2, height2);
    const bool valid1 = pmode.enableCrt1 && hasDisplaySetup(request.display1, displayFrame1);
    const bool valid2 = pmode.enableCrt2 && hasDisplaySetup(request.display2, displayFrame2);
    if (!valid1 && !valid2)
        return result;

    auto lineDoubleRows = [](std::vector<uint8_t> &pixels, uint32_t width, uint32_t srcHeight, uint32_t dstHeight)
    {
        if (srcHeight == 0u || dstHeight <= srcHeight || pixels.empty())
            return;
        const size_t rowStride = static_cast<size_t>(kHostFrameWidth) * 4u;
        const size_t copyBytes = static_cast<size_t>(width) * 4u;
        if (static_cast<size_t>(dstHeight) * rowStride > pixels.size())
            return;
        for (int32_t y = static_cast<int32_t>(dstHeight) - 1; y >= 0; --y)
        {
            const uint32_t sy = std::min<uint32_t>(static_cast<uint32_t>(y) / 2u, srcHeight - 1u);
            if (sy != static_cast<uint32_t>(y))
            {
                std::memcpy(pixels.data() + static_cast<size_t>(y) * rowStride,
                            pixels.data() + static_cast<size_t>(sy) * rowStride,
                            copyBytes);
            }
        }
    };

    auto copySource = [&](const GSFrameReg &displayFrame,
                          const GSDisplayReadOrigin &origin,
                          uint32_t width,
                          uint32_t height,
                          bool allowPreferred,
                          bool preserveAlpha,
                          GSFrameReg &selected,
                          std::vector<uint8_t> &pixels,
                          bool &usedPreferred) -> bool
    {
        const bool doLineDouble = lineDoubleInterlacedFrame && height >= 256u;
        const uint32_t readHeight = doLineDouble ? (height / 2u) : height;
        selected = displayFrame;
        pixels.clear();
        usedPreferred = false;
        if (allowPreferred && request.hasPreferredSource && request.preferredDestFbp == displayFrame.fbp &&
            (request.preferredSource.fbw != 0u || request.preferredSource.fbp != displayFrame.fbp) &&
            CopyFrameToHostRgba(request.preferredSource, width, readHeight, pixels, preserveAlpha, true, false, 0u, 0u))
        {
            selected = request.preferredSource;
            usedPreferred = true;
        }
        if (pixels.empty() && !CopyFrameToHostRgba(displayFrame, width, readHeight, pixels, preserveAlpha, true, true, origin.x, origin.y))
            return false;

        if (!usedPreferred && displayFrame.fbp == 0u && countNonBlackPixels(pixels, width, readHeight) == 0u)
        {
            for (const GSFrameReg &candidate : request.contextFrames)
            {
                if (candidate.fbp == selected.fbp && candidate.fbw == selected.fbw && candidate.psm == selected.psm)
                    continue;
                std::vector<uint8_t> candidatePixels;
                if (!CopyFrameToHostRgba(candidate, width, readHeight, candidatePixels, preserveAlpha, true, true, 0u, 0u))
                    continue;
                if (countNonBlackPixels(candidatePixels, width, readHeight) == 0u)
                    continue;
                selected = candidate;
                pixels.swap(candidatePixels);
                break;
            }
        }
        if (doLineDouble)
        {
            lineDoubleRows(pixels, width, readHeight, height);
        }
        return true;
    };

    if (valid1 && valid2)
    {
        GSFrameReg selected1{}, selected2{};
        std::vector<uint8_t> crt1, crt2;
        bool preferred1 = false, preferred2 = false;
        if (copySource(displayFrame1, origin1, width1, height1, false, true, selected1, crt1, preferred1) &&
            copySource(displayFrame2, origin2, width2, height2, false, true, selected2, crt2, preferred2))
        {
            result.width = std::max(width1, width2);
            result.height = std::max(height1, height2);
            result.pixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
            const uint8_t bgR = static_cast<uint8_t>(request.bgcolor);
            const uint8_t bgG = static_cast<uint8_t>(request.bgcolor >> 8u);
            const uint8_t bgB = static_cast<uint8_t>(request.bgcolor >> 16u);
            for (uint32_t y = 0; y < result.height; ++y)
                for (uint32_t x = 0; x < result.width; ++x)
                {
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    dst[0] = bgR;
                    dst[1] = bgG;
                    dst[2] = bgB;
                    dst[3] = pmode.alp;
                }
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u, crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            for (uint32_t y = 0; y < height1; ++y)
                for (uint32_t x = 0; x < width1; ++x)
                {
                    const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    const uint32_t factor = pmode.mmod ? pmode.alp : std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                    dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                    dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                    dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                    dst[3] = pmode.amod ? dst[3] : src[3];
                }
            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            return result;
        }
    }

    const GSFrameReg &displayFrame = valid1 ? displayFrame1 : displayFrame2;
    const GSDisplayReadOrigin &origin = valid1 ? origin1 : origin2;
    result.width = valid1 ? width1 : width2;
    result.height = valid1 ? height1 : height2;
    GSFrameReg selected = displayFrame;
    if (!copySource(displayFrame, origin, result.width, result.height, true, false, selected, result.pixels, result.usedPreferred))
        return {};
    normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    return result;
}

// ---------------------------------------------------------------------------------------------
// PC renderer (phase 1): the GS-side half. The renderer itself is in gs_hw_renderer.inl.
// ---------------------------------------------------------------------------------------------
extern std::atomic<int> g_ps2xHwRenderer; // 0 PS2, 1 PC (ps2_present.inl)
extern std::atomic<int> g_ps2xHwScale;
extern std::atomic<int> g_ps2xHwMsaa;
extern std::atomic<int> g_ps2xHwTexFilter;
extern std::atomic<float> g_ps2xHwHudLine;
extern std::atomic<bool> g_ps2xHwHdTextures;
extern std::atomic<float> g_ps2xHwGroundDetail;
extern std::atomic<float> g_ps2xHwHaze;
extern std::atomic<float> g_ps2xHwGroundLight;
extern std::atomic<float> g_ps2xHwSky;
extern std::atomic<float> g_ps2xHwClouds;
extern std::atomic<float> g_ps2xHwCloudWind;
extern std::atomic<float> g_ps2xHwAirLife;
extern std::atomic<bool> g_ps2xHwRocks;
extern std::atomic<float> g_ps2xHwCloudShadows;
extern std::atomic<bool> g_ps2xWidescreenActive;
extern std::atomic<bool> g_ps2xWidescreenWanted;

bool GSCpuBackend::HwActive() const
{
    return m_hw && g_ps2xHwRenderer.load(std::memory_order_relaxed) == 1;
}

void GSCpuBackend::HwCaptureUnlocked(const GSPresentationRequest &display)
{
    if (g_ps2xHwRenderer.load(std::memory_order_relaxed) != 1)
        return;
    if (!m_hw)
    {
        if (m_hwFailed)
            return;
        std::string error;
        m_hw = GSHwRenderer::Create(error);
        if (!m_hw)
        {
            m_hwFailed = true;
            std::fprintf(stderr, "[hw] disabled: %s\n", error.c_str());
            return;
        }
        std::fprintf(stderr, "[hw] device ok\n");
    }
    const GSPmodeState pmode = decodePmode(display.pmode);
    const GSSmode2State smode2 = decodeSMode2(display.smode2);
    const GSFrameReg frame1 = decodeDisplayFrame(display.dispfb1);
    const GSFrameReg frame2 = decodeDisplayFrame(display.dispfb2);
    uint32_t w1 = 0u, h1 = 0u, w2 = 0u, h2 = 0u;
    decodeDisplaySize(display.display1, w1, h1);
    decodeDisplaySize(display.display2, w2, h2);
    const bool valid1 = pmode.enableCrt1 && hasDisplaySetup(display.display1, frame1);
    const bool valid2 = pmode.enableCrt2 && hasDisplaySetup(display.display2, frame2);
    // Interlaced FRAME mode: the game draws half-height fields that the display line-doubles; the PC
    // renderer draws them at double vertical scale instead (see PresentFromLocalMemory).
    const uint32_t shownHeight = valid1 ? h1 : h2;
    const bool lineDouble = smode2.interlaced && smode2.frameMode && shownHeight >= 256u;
    m_hw->SetOptions(static_cast<uint32_t>(std::max(1, g_ps2xHwMsaa.load(std::memory_order_relaxed))),
                     static_cast<uint32_t>(std::max(0, g_ps2xHwTexFilter.load(std::memory_order_relaxed))));
    const float hudLine = g_ps2xHwHudLine.load(std::memory_order_relaxed);
    m_hw->SetRemaster(hudLine > 0.0f, hudLine, g_ps2xHwHdTextures.load(std::memory_order_relaxed));
    m_hw->SetScenery(g_ps2xHwGroundDetail.load(std::memory_order_relaxed), g_ps2xHwHaze.load(std::memory_order_relaxed),
                     g_ps2xHwGroundLight.load(std::memory_order_relaxed), g_ps2xHwCloudShadows.load(std::memory_order_relaxed),
                     g_ps2xHwSky.load(std::memory_order_relaxed), g_ps2xHwClouds.load(std::memory_order_relaxed),
                     g_ps2xHwCloudWind.load(std::memory_order_relaxed), g_ps2xHwAirLife.load(std::memory_order_relaxed),
                     g_ps2xHwRocks.load(std::memory_order_relaxed));
    m_hw->SetScale(static_cast<uint32_t>(std::max(1, g_ps2xHwScale.load(std::memory_order_relaxed))), lineDouble ? 2u : 1u,
                   g_ps2xWidescreenWanted.load(std::memory_order_relaxed), !g_ps2xWidescreenActive.load(std::memory_order_relaxed));
    if (valid1)
        m_hw->Capture(frame1.fbp, w1, lineDouble ? h1 / 2u : h1);
    else if (valid2)
        m_hw->Capture(frame2.fbp, w2, lineDouble ? h2 / 2u : h2);
    m_hw->PrintStatsIfDue();
}

// The renderer itself (gs_hw_renderer.inl) is compiled in gs_gpu_raster.cpp, which already builds with windows.h.

void GSCpuBackend::MarkVramWritten(uint32_t first, uint32_t count)
{
    markPages(m_vramDirtyPages, PageSpan{first, count});
    if (count == 0u)
        return;
    if (m_hw && !m_hwCopying)
        m_hw->NoteWritten(first, count);
    const uint64_t gen = ++m_pageGenCounter;
    const uint32_t n = std::min<uint32_t>(count, 512u);
    for (uint32_t i = 0; i < n; ++i)
        m_pageGen[(first + i) & 511u] = gen;
}

uint64_t GSCpuBackend::HwPageHash(uint32_t page) const
{
    if (!m_pageHashValid[page] || m_pageHashGen[page] != m_pageGen[page])
    {
        const uint64_t *words = reinterpret_cast<const uint64_t *>(m_vram + static_cast<size_t>(page) * 8192u);
        uint64_t a = 0x9E3779B97F4A7C15ull, b = 0xC2B2AE3D27D4EB4Full;
        for (uint32_t wi = 0; wi < 1024u; wi += 2u)
        {
            a = (a ^ words[wi]) * 0x100000001B3ull;
            b = (b ^ words[wi + 1u]) * 0x100000001B3ull;
            a ^= a >> 29;
            b ^= b >> 31;
        }
        m_pageHash[page] = a ^ (b * 0x9E3779B97F4A7C15ull);
        m_pageHashGen[page] = m_pageGen[page];
        m_pageHashValid[page] = true;
    }
    return m_pageHash[page];
}

// Describes the texture of a textured primitive for the PC renderer: a key that changes whenever the texels the
// GS would read change (address, format, size, palette contents, TEXA, any write to its pages), and a decoder.
const GSHwTexture &GSCpuBackend::HwTextureFor(const GSDrawState &state, bool allowSubRect, const GSPrimitiveBatch *batch)
{
    static const GSHwTexture none;
    if (!state.prim.tme)
        return none;
    const auto &tex = state.context.tex0;
    const uint32_t w = std::max<uint32_t>(state.textureWidth, 1u);
    const uint32_t h = std::max<uint32_t>(state.textureHeight, 1u);
    const uint32_t tbw = std::max<uint32_t>(tex.tbw, 1u);
    const bool indexed = isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm);

    // Reuse the previous key when nothing that feeds it changed (the common case: runs of primitives).
    const uint64_t clutKey = indexed ? ((static_cast<uint64_t>(tex.cpsm)) | (static_cast<uint64_t>(tex.csm) << 8u) |
                                        (static_cast<uint64_t>(tex.csa) << 16u) | (static_cast<uint64_t>(tex.psm) << 24u) |
                                        (static_cast<uint64_t>(state.texa.ta0) << 32u) |
                                        (static_cast<uint64_t>(state.texa.ta1) << 40u) |
                                        (static_cast<uint64_t>(state.texa.aem ? 1u : 0u) << 48u))
                                     : 0ull;
    const uint64_t texa = (static_cast<uint64_t>(state.texa.ta0)) | (static_cast<uint64_t>(state.texa.ta1) << 8u) |
                          (static_cast<uint64_t>(state.texa.aem ? 1u : 0u) << 16u);
    // A palettised texture drawn with REGION_CLAMP on both axes is decoded as just its window. The game keeps
    // HUD and effect images in one 1024x1024 8-bit sheet and draws pieces of a few dozen texels this way; each
    // new palette or rewrite of the sheet decoded and uploaded all of it (~5 ms), several times in a frame when
    // targeting brought up new markers.
    uint32_t rx0 = 0u, ry0 = 0u, rw = w, rh = h;
    {
        const uint64_t cl = state.context.clamp;
        const uint32_t minu = static_cast<uint32_t>((cl >> 4) & 0x3FFu), maxu = static_cast<uint32_t>((cl >> 14) & 0x3FFu);
        const uint32_t minv = static_cast<uint32_t>((cl >> 24) & 0x3FFu), maxv = static_cast<uint32_t>((cl >> 34) & 0x3FFu);
        static const bool subRectOn = []() { const char *e = std::getenv("PS2X_TEX_SUBRECT"); return !e || e[0] != '0'; }();
        if (subRectOn && allowSubRect && indexed && (cl & 3u) == 2u && ((cl >> 2) & 3u) == 2u && minu <= maxu && maxu < w &&
            minv <= maxv && maxv < h && static_cast<uint64_t>(maxu - minu + 1u) * (maxv - minv + 1u) * 4u <= static_cast<uint64_t>(w) * h)
        {
            rx0 = minu;
            ry0 = minv;
            rw = maxu - minu + 1u;
            rh = maxv - minv + 1u;
        }
        // A sprite in texel coordinates reading a small part of a big texture: just the texels it reads, plus one
        // around them for filtering. Full-screen effects copy a 640x480 picture out of a 1024x1024 32-bit view of
        // VRAM; decoding all of it cost ~6 ms in each frame the effect ran.
        if (subRectOn && allowSubRect && batch && rw == w && rh == h && state.prim.fst && state.prim.type == GS_PRIM_SPRITE &&
            batch->vertexCount >= 2u && static_cast<uint64_t>(w) * h >= 512u * 512u)
        {
            const GSVertex &a = batch->vertices[0], &b = batch->vertices[1];
            const uint32_t u0 = std::min(a.u, b.u), u1 = std::max(a.u, b.u), v0 = std::min(a.v, b.v), v1 = std::max(a.v, b.v);
            // Within one copy of the texture (no tiling); coordinates are 1/16 texel.
            if (u1 <= w * 16u && v1 <= h * 16u)
            {
                const uint32_t x0 = u0 / 16u > 0u ? u0 / 16u - 1u : 0u, y0 = v0 / 16u > 0u ? v0 / 16u - 1u : 0u;
                const uint32_t x1 = std::min(w - 1u, (u1 + 15u) / 16u + 1u), y1 = std::min(h - 1u, (v1 + 15u) / 16u + 1u);
                if (x0 <= x1 && y0 <= y1 && static_cast<uint64_t>(x1 - x0 + 1u) * (y1 - y0 + 1u) * 2u <= static_cast<uint64_t>(w) * h)
                {
                    rx0 = x0;
                    ry0 = y0;
                    rw = x1 - x0 + 1u;
                    rh = y1 - y0 + 1u;
                }
            }
        }
    }
    const uint64_t rect = rw == w && rh == h ? 0ull
                                             : (static_cast<uint64_t>(rx0) | (static_cast<uint64_t>(ry0) << 16u) |
                                                (static_cast<uint64_t>(rw) << 32u) | (static_cast<uint64_t>(rh) << 48u));
    HwTexMemo &memo = m_hwTexMemo;
    const bool sameInputs = memo.valid && memo.tbp0 == tex.tbp0 && memo.tbw == tbw && memo.psm == tex.psm && memo.w == w &&
                            memo.h == h && memo.rect == rect && memo.clutKey == clutKey && memo.texa == texa &&
                            memo.clutGeneration == m_clutGeneration && memo.pageGenCounter == m_pageGenCounter;
    if (sameInputs)
        return m_hwTexture; // runs of triangles: tens of thousands a picture
    {
        if (indexed && (!m_hwClutValid || m_hwClutGeneration != m_clutGeneration || m_hwClutKey != clutKey))
        {
            ExpandClut(state, m_hwClut.data());
            m_hwClutGeneration = m_clutGeneration;
            m_hwClutKey = clutKey;
            m_hwClutValid = true;
            uint64_t hc = 1469598103934665603ull;
            for (uint32_t c : m_hwClut)
                hc = (hc ^ c) * 1099511628211ull;
            m_hwClutHash = hc;
        }
        // Content, not write time: the game re-uploads the same textures every frame, so a key on the pages'
        // write generation missed on nearly every draw. Each page's content hash is recomputed only when the
        // page was written since it was last hashed.
        const PageSpan span = pageSpan(tex.tbp0, tbw, tex.psm, rx0, ry0, rx0 + rw - 1u, ry0 + rh - 1u);
        uint64_t k = 1469598103934665603ull;
        for (uint64_t v : {static_cast<uint64_t>(tex.tbp0), static_cast<uint64_t>(tbw), static_cast<uint64_t>(tex.psm),
                           static_cast<uint64_t>(w), static_cast<uint64_t>(h), indexed ? m_hwClutHash : texa, rect})
            k = (k ^ v) * 1099511628211ull;
        const uint32_t n = std::min<uint32_t>(span.count, 512u);
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint32_t page = (span.first + i) & 511u;
            k = (k ^ HwPageHash(page)) * 1099511628211ull;
        }
        memo = HwTexMemo{true, tex.tbp0, tbw, tex.psm, w, h, clutKey, texa, m_clutGeneration, m_pageGenCounter, k | 1ull, rect};
    }
    m_hwTexture = GSHwTexture{};
    GSHwTexture &out = m_hwTexture;
    out.key = memo.key;
    out.tbp0 = tex.tbp0;
    out.psm = tex.psm;
    out.width = rw;
    out.height = rh;
    if (rect != 0ull)
    {
        out.fullWidth = w;
        out.fullHeight = h;
        out.x0 = rx0;
        out.y0 = ry0;
    }
    const uint32_t tbp0 = tex.tbp0, psm = tex.psm;
    if (psm == GS_PSM_T8)
    {
        out.tbw = tbw;
        out.pictures = this;
    }
    const GSTexaReg ta = state.texa;
    out.decode = [this, tbp0, tbw, psm, rx0, ry0, w = rw, h = rh, ta, indexed](uint32_t *rgba)
    {
        const ReadVramFunc read = m_readVramFuncs[psm & 0x3Fu];
        static bool s_warned[64] = {};
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x)
            {
                const uint32_t raw = read(m_vram, tbp0, tbw, x + rx0, y + ry0);
                uint32_t c;
                if (indexed)
                    c = m_hwClut[raw & 0xFFu];
                else if (psm == GS_PSM_CT32)
                    c = raw;
                else if (psm == GS_PSM_CT24)
                {
                    const uint32_t rgb = raw & 0x00FFFFFFu;
                    c = rgb | (static_cast<uint32_t>((ta.aem && rgb == 0u) ? 0u : ta.ta0) << 24u);
                }
                else if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S)
                {
                    const uint32_t r = (raw & 0x1Fu) << 3u, g = ((raw >> 5) & 0x1Fu) << 3u, b = ((raw >> 10) & 0x1Fu) << 3u;
                    const bool hi = (raw & 0x8000u) != 0u;
                    const uint32_t a = hi ? ta.ta1 : ((ta.aem && (raw & 0x7FFFu) == 0u) ? 0u : ta.ta0);
                    c = r | (g << 8u) | (b << 16u) | (a << 24u);
                }
                else
                {
                    if (!s_warned[psm & 63u])
                    {
                        s_warned[psm & 63u] = true;
                        std::fprintf(stderr, "[hw] texture format psm=0x%x decoded as CT32\n", psm);
                    }
                    c = raw;
                }
                rgba[y * w + x] = c;
            }
    };
    return out;
}

bool GSCpuBackend::PlanePlace(uint32_t bp, uint32_t bw, uint32_t &x, uint32_t &y)
{
    const uint32_t perRow = bw / 2u, page = bp >> 5u, block = bp & 31u;
    if (perRow == 0u || (bw & 1u) || (block != 0u && block != 16u)) // block 16 starts the right half of a page
        return false;
    x = page % perRow * 128u + block * 4u;
    y = page / perRow * 64u;
    return true;
}

void GSCpuBackend::NoteHwPicture(uint32_t dbp, uint32_t dbw, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t px, py;
    if (!PlanePlace(dbp, dbw, px, py))
        return;
    x += px;
    y += py;
    ++m_hwPictureSerial;
    // Wide pictures come in columns of 128 texels, one after the other.
    if (!m_hwPictures.empty())
        if (HwPicture &last = m_hwPictures.back(); last.serial + 1u == m_hwPictureSerial && last.dbw == dbw && last.y == y && last.h == h &&
                                                   last.w % 128u == 0u && last.x + last.w == x)
        {
            last.w += w;
            last.serial = m_hwPictureSerial;
            return;
        }
    std::erase_if(m_hwPictures, [&](const HwPicture &p) { return p.dbw == dbw && p.x < x + w && x < p.x + p.w && p.y < y + h && y < p.y + p.h; });
    if (m_hwPictures.size() >= 2000u)
        m_hwPictures.erase(m_hwPictures.begin(), m_hwPictures.begin() + 1000);
    m_hwPictures.push_back({dbw, x, y, w, h, m_hwPictureSerial});
}

uint32_t GSCpuBackend::FindPictures(const GSHwTexture &texture, GSPicture *pictures, uint32_t most) const
{
    uint32_t ox, oy;
    if (!PlanePlace(texture.tbp0, texture.tbw, ox, oy))
        return 0u;
    const uint32_t x0 = ox + texture.x0, y0 = oy + texture.y0, x1 = x0 + texture.width, y1 = y0 + texture.height;
    static std::vector<std::pair<uint64_t, const HwPicture *>> found; // texels it covers
    found.clear();
    for (const HwPicture &p : m_hwPictures)
        if (p.dbw == texture.tbw && p.x < x1 && p.y < y1 && p.x + p.w > x0 && p.y + p.h > y0)
            found.emplace_back(static_cast<uint64_t>(std::min(x1, p.x + p.w) - std::max(x0, p.x)) * (std::min(y1, p.y + p.h) - std::max(y0, p.y)), &p);
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    const uint32_t count = std::min<uint32_t>(most, static_cast<uint32_t>(found.size()));
    for (uint32_t n = 0; n < count; ++n)
    {
        const HwPicture &p = *found[n].second;
        GSPicture &out = pictures[n];
        out.x = static_cast<int32_t>(p.x) - static_cast<int32_t>(ox);
        out.y = static_cast<int32_t>(p.y) - static_cast<int32_t>(oy);
        out.w = p.w;
        out.h = p.h;
        out.dbp = 0u;
        out.dbw = p.dbw;
        out.px = p.x;
        out.py = p.y;
        uint64_t k = 1469598103934665603ull;
        for (uint64_t v : {m_hwClutHash, static_cast<uint64_t>(p.x), static_cast<uint64_t>(p.y), static_cast<uint64_t>(p.w), static_cast<uint64_t>(p.h),
                           static_cast<uint64_t>(p.dbw)})
            k = (k ^ v) * 1099511628211ull;
        const PageSpan span = pageSpan(0u, p.dbw, GS_PSM_T8, p.x, p.y, p.x + p.w - 1u, p.y + p.h - 1u);
        for (uint32_t i = 0; i < std::min<uint32_t>(span.count, 512u); ++i)
            k = (k ^ HwPageHash((span.first + i) & 511u)) * 1099511628211ull;
        out.key = k | 1ull;
    }
    return count;
}

void GSCpuBackend::DecodePicture(const GSPicture &picture, uint32_t first, uint32_t rows, uint32_t *rgba) const
{
    const ReadVramFunc read = m_readVramFuncs[GS_PSM_T8];
    for (uint32_t y = 0; y < rows; ++y)
        for (uint32_t x = 0; x < picture.w; ++x)
            *rgba++ = m_hwClut[read(m_vram, picture.dbp, picture.dbw, picture.px + x, picture.py + first + y) & 0xFFu];
}

// A host-to-local transfer of a frame format finished: hand the rectangle to the PC renderer, which copies it
// into its screen buffer when the destination is one (movies, loading screens drawn by the CPU).
void GSCpuBackend::HwUploadDone()
{
    static const bool log = std::getenv("PS2X_PICTURE_LOG") != nullptr;
    if (log && m_transfer.trxreg.rrw * m_transfer.trxreg.rrh > 1024u)
        std::fprintf(stderr, "[picture] upload dbp=0x%x dbw=%u psm=0x%x at %u,%u size %ux%u active=%d\n", m_transfer.bitbltbuf.dbp, m_transfer.bitbltbuf.dbw, m_transfer.bitbltbuf.dpsm,
                     m_transfer.trxpos.dsax, m_transfer.trxpos.dsay, m_transfer.trxreg.rrw, m_transfer.trxreg.rrh, HwActive() ? 1 : 0);
    if (!HwActive())
        return;
    const uint32_t dbp = m_transfer.bitbltbuf.dbp;
    const uint32_t dbw = std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u);
    const uint32_t psm = m_transfer.bitbltbuf.dpsm;
    const uint32_t x0 = m_transfer.trxpos.dsax, y0 = m_transfer.trxpos.dsay;
    const uint32_t w = m_transfer.trxreg.rrw, h = m_transfer.trxreg.rrh;
    if (w == 0u || h == 0u || w > 2048u || h > 2048u)
        return;
    if (psm == GS_PSM_T8)
        NoteHwPicture(dbp, dbw, x0, y0, w, h);
    else if (psm == GS_PSM_CT32) // four 8-bit texels at once: the pages and blocks lie the same way
        NoteHwPicture(dbp, dbw * 2u, x0 * 2u, y0 * 2u, w * 2u, h * 2u);
    if (psm != GS_PSM_CT32 && psm != GS_PSM_CT24 && psm != GS_PSM_CT16 && psm != GS_PSM_CT16S)
        return;
    // Texture uploads (most of them) do not land on a render target: reading them back was wasted work, a
    // few % of the GS thread in scenes that upload every frame (mission 4 waterfalls).
    if (!m_hw->WantsUpload(dbp, dbw, psm))
        return;
    const ReadVramFunc read = m_readVramFuncs[psm & 0x3Fu];
    m_hwUpload.resize(static_cast<size_t>(w) * h);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
        {
            const uint32_t raw = read(m_vram, dbp, dbw, x0 + x, y0 + y);
            uint32_t c = raw;
            if (psm == GS_PSM_CT24)
                c = (raw & 0x00FFFFFFu) | 0x80000000u;
            else if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S)
                c = ((raw & 0x1Fu) << 3u) | (((raw >> 5) & 0x1Fu) << 11u) | (((raw >> 10) & 0x1Fu) << 19u) |
                    ((raw & 0x8000u) ? 0x80000000u : 0u);
            m_hwUpload[static_cast<size_t>(y) * w + x] = c;
        }
    m_hw->Upload(dbp, dbw, psm, x0, y0, w, h, m_hwUpload.data());
}
