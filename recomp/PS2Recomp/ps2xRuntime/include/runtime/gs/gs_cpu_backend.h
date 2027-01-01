#pragma once

#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_texture_page_cache.h"
#include "runtime/gs/gs_hw_renderer.h"

#include <array>
#include <atomic>
#include <bitset>

// 512 GS memory pages as eight 64-bit words. Replaces PageMask, whose shifts made building span
// masks a large part of the GS thread's time. Same subset of the bitset interface.
struct PageMask
{
    uint64_t w[8] = {};

    PageMask &set() { for (uint64_t &x : w) x = ~0ull; return *this; }
    PageMask &set(uint32_t i) { w[(i >> 6) & 7u] |= 1ull << (i & 63u); return *this; }
    PageMask &reset() { for (uint64_t &x : w) x = 0ull; return *this; }
    bool test(uint32_t i) const { return (w[(i >> 6) & 7u] >> (i & 63u)) & 1ull; }
    bool any() const { uint64_t a = 0; for (uint64_t x : w) a |= x; return a != 0ull; }
    PageMask &operator|=(const PageMask &o) { for (int i = 0; i < 8; ++i) w[i] |= o.w[i]; return *this; }
    PageMask operator&(const PageMask &o) const { PageMask r; for (int i = 0; i < 8; ++i) r.w[i] = w[i] & o.w[i]; return r; }

    // Pages [first, first + count) of the linear range 0..511 (no wrap).
    void setLinear(uint32_t first, uint32_t count)
    {
        uint32_t end = first + count;
        while (first < end)
        {
            const uint32_t word = first >> 6, bit = first & 63u;
            const uint32_t n = (end - first < 64u - bit) ? end - first : 64u - bit;
            w[word] |= (n == 64u ? ~0ull : ((1ull << n) - 1ull)) << bit;
            first += n;
        }
    }
    bool anyLinear(uint32_t first, uint32_t count) const
    {
        uint32_t end = first + count;
        while (first < end)
        {
            const uint32_t word = first >> 6, bit = first & 63u;
            const uint32_t n = (end - first < 64u - bit) ? end - first : 64u - bit;
            if (w[word] & ((n == 64u ? ~0ull : ((1ull << n) - 1ull)) << bit))
                return true;
            first += n;
        }
        return false;
    }
};
#include <condition_variable>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <string>
#include <vector>

struct GSRegisters;
class GSGpuRaster;

class GSCpuBackend final : public GSRasterBackend, private GSPictureSource
{
public:
    GSCpuBackend();
    ~GSCpuBackend() override;

    // Threads (including the caller) that rasterize batched primitives; 0 picks the default
    // (PS2X_GS_THREADS, else all cores but two). 1 draws every primitive immediately.
    void SetRasterThreads(uint32_t participants);

    // Runs commands that only change local memory on a GS thread, in submission order, while the caller
    // continues; anything that reads local memory or transfer state first waits for the queue to drain,
    // except presentation, which shows the frame captured at the latest vblank the GS thread has reached.
    void SetAsync(bool enabled);

    // The guest's privileged GS registers. While the GS thread lags behind the EE, DISPFB already names a
    // buffer it is still clearing or drawing; local memory and the display registers are captured in
    // stream order at each vblank so presentation shows a frame the guest had finished.
    void SetDisplayRegisters(const GSRegisters *regs);

    void Initialize(uint8_t *vram, uint32_t vramSize) override;
    void Reset() override;

    void Submit(const GSPrimitiveBatch &batch) override;
    void SubmitVu746c(const GSDrawState &state, const void *data, size_t bytes);
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override;
    void BeginTransfer(const GSTransferCommand &command) override;
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override;

    void Flush() override;
    void TextureFlush() override;
    void Sync(GSSyncReason reason) override;
    PresentationFrame Present(const GSPresentationRequest &request) override;

    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override;
    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override;

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override;
    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override;
    void SnapshotVram(std::vector<uint8_t> &out) const override;
    GSTransferSnapshot GetTransferSnapshot() const override;

    // Draws primitives with the Direct3D 11 compute rasterizer (see gs_gpu_raster.h). False, with the
    // reason in error, when it is unavailable; the CPU rasterizer is used then.
    bool EnableGpu(std::string &error);

private:
    struct Command
    {
        enum class Kind : uint8_t
        {
            Submit,
            LoadClut,
            BeginTransfer,
            UploadImage,
            TextureFlush,
            ClearFramebuffer,
            WriteVram,
            CaptureFrame,
            Vu746c,
        };
        Kind kind;
        union
        {
            GSPrimitiveBatch batch;
            struct
            {
                GSTex0Reg tex0;
                GSTexClutReg texclut;
            };
            GSTransferCommand transfer;
            struct
            {
                GSContext context;
                uint32_t args[6];
            };
            GSPresentationRequest display;
        };
        std::vector<uint8_t> data;

        Command() noexcept {}
        Command(Command &&o) noexcept : kind(o.kind), data(std::move(o.data))
        {
            std::memcpy(&batch, &o.batch, sizeof(batch));
        }
        Command &operator=(Command &&o) noexcept
        {
            if (this != &o)
            {
                kind = o.kind;
                std::memcpy(&batch, &o.batch, sizeof(batch));
                data = std::move(o.data);
            }
            return *this;
        }
        Command(const Command &o) : kind(o.kind), data(o.data)
        {
            std::memcpy(&batch, &o.batch, sizeof(batch));
        }
        Command &operator=(const Command &o)
        {
            if (this != &o)
            {
                kind = o.kind;
                std::memcpy(&batch, &o.batch, sizeof(batch));
                data = o.data;
            }
            return *this;
        }
        ~Command() = default;
    };

    void Enqueue(Command &&command);
    bool QueueCaptureIfDueLocked(); // with m_queueMutex held
    void QueueCaptureLocked(uint64_t tick); // with m_queueMutex held
    bool m_inOrderCaptures = false; // QueueVblankCapture is in use: no captures inserted at vblank-tick changes
public:
    void QueueVblankCapture(uint64_t tick) override;
private:
    void WaitForQueue() const;
    void RunQueue();
    void Execute(Command &command);

    void InitializeNow(uint8_t *vram, uint32_t vramSize);
    void ResetNow();
    void SubmitNow(const GSPrimitiveBatch &batch);
    void SubmitLocked(const GSPrimitiveBatch &batch); // m_mutex is held
    void GpuQueuePrimitive(const GSPrimitiveBatch &batch);
    void GpuBeforeRead(uint32_t firstPage, uint32_t pageCount);
    void GpuBeforeWrite(uint32_t firstPage, uint32_t pageCount);
    void GpuSyncAll();
    void LoadClutNow(const GSTex0Reg &tex0, const GSTexClutReg &texclut);
    void BeginTransferNow(const GSTransferCommand &command);
    void UploadImageNow(const uint8_t *data, uint32_t sizeBytes);
    void FlushNow();
    void TextureFlushNow();
    void SyncNow(GSSyncReason reason);
    bool ClearFramebufferNow(const GSContext &context, uint32_t rgba);
    uint32_t ConsumeLocalToHostBytesNow(uint8_t *dst, uint32_t maxBytes);
    uint32_t ReadVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const;
    void WriteVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value);
    void SnapshotVramNow(std::vector<uint8_t> &out) const;
    void CaptureFrameNow(const GSPresentationRequest &display);
    GSTransferSnapshot GetTransferSnapshotNow() const;

    void ResetUnlocked();
    void LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut);
    uint32_t ReadVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const;
    uint32_t ReadTextureVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y);
    void WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value);

    // Where a rasterizer pass writes and samples: all rows, or one band (a contiguous range of rows).
    struct RasterTrace
    {
        uint32_t primitive = 0;
        int y = -1;
        int x = -1;
        bool sampled = false;
    };
    // A word a tracked batch overwrote in a page it also samples, with the pixel that overwrote it.
    struct UndoEntry
    {
        uint32_t primitive = 0;
        int y = 0;
        int x = 0;
        uint32_t offset = 0;
        uint32_t old = 0;
    };
    // PS2X_GS_STATS counters a rasterizer pass keeps locally and adds to the totals once it ends.
    struct RasterStats
    {
        uint64_t boxPixels = 0;
        uint64_t insidePixels = 0;
        uint64_t writtenPixels = 0;
        uint64_t texSamples = 0;
        // Triangles whose clipped bounding box is at least 64K pixels.
        uint64_t bigBoxPixels = 0;
        uint64_t bigInsidePixels = 0;
    };
    static void AddRasterStats(const RasterStats &stats);
    // Why queued primitives were rasterized; indexes the PS2X_GS_STATS flush counters.
    enum class FlushReason : uint8_t
    {
        Full,
        TargetChange,
        TargetOverlap,
        ReadsPendingWrites,
        WritesPendingReads,
        TrackMismatch,
        DrawAlone,
        Clut,
        Transfer,
        TextureFlush,
        Capture,
        Idle,
        Readback,
        Other,
        Count,
    };
    // Mipmaps generated by the renderer for a texture the game draws minified without mipmaps of its own
    // (TEX1.MXL = 0): sampling every texel of level 0 at a distance aliases into grain and moire. Level L
    // (1..levels) holds the RGBA (palette and TEXA applied) box-filtered from level L-1. Immutable once built.
    struct AutoMip
    {
        uint64_t key0 = 0, key1 = 0;
        int levels = 0;
        int w[12]{}, h[12]{};
        std::vector<uint32_t> data[12];
        PageMask pages;
        bool stale = false;  // its pages were written: verify the fingerprint before the next use
        uint64_t contentHash = 0;
        uint64_t lastUse = 0;
    };
    struct RasterContext
    {
        // Generated mipmaps for the primitive's texture, or null.
        const struct AutoMip *autoMip = nullptr;
        int rowBegin = std::numeric_limits<int>::min();
        int rowEnd = std::numeric_limits<int>::max();
        GSMem::TexturePageCache *cache = nullptr;
        RasterTrace *trace = nullptr;
        uint32_t primitive = 0;
        // The palette as it was when a queued primitive was submitted; null uses the current CLUT.
        const uint32_t *clut = nullptr;
        // Set when the band's cache records read positions (see RasterizeTrackedInParallel).
        bool trackReads = false;
        // Where a tracked batch logs what it overwrites in undoPages, so a cached copy can be rebuilt.
        std::vector<UndoEntry> *undo = nullptr;
        const PageMask *undoPages = nullptr;
        RasterStats *stats = nullptr;
        // Set for a band of a queued batch, whose primitives never sample memory the batch writes.
        bool batched = false;

        bool ownsRow(int y) const
        {
            return y >= rowBegin && y < rowEnd;
        }
        int firstRow(int y) const
        {
            return y > rowBegin ? y : rowBegin;
        }
        int lastRow(int y) const
        {
            return y < rowEnd - 1 ? y : rowEnd - 1;
        }
        void beginSample(int y, int x) const
        {
            if (trackReads)
                cache->BeginPixel(primitive, y, x);
        }
        void sampled(int y, int x) const
        {
            if (trace)
            {
                trace->primitive = primitive;
                trace->y = y;
                trace->x = x;
                trace->sampled = true;
            }
        }
    };
    class RasterWorkers;
    // Estimated pixels per group of 8 rows, which is the unit row ranges are split at.
    static constexpr uint32_t kRowGroups = 256u;
    using RowWeights = std::array<uint64_t, kRowGroups>;
    struct RowRange
    {
        int begin = 0;
        int end = 0;
    };
    static void BalanceRows(const RowWeights &weights, uint32_t participants, std::vector<RowRange> &ranges);
    // Band indices in the order participants should take them.
    static void OrderBands(const RowWeights &weights, const std::vector<RowRange> &ranges, std::vector<uint32_t> &order);

    void DrawPrimitive(const GSPrimitiveBatch &batch, const uint32_t *clut = nullptr);
    void DrawPrimitiveRows(const GSPrimitiveBatch &batch, const RasterContext &raster);
    void PrepareTexturePageCache(const GSDrawState &state);
    void QueuePrimitive(const GSPrimitiveBatch &batch);
    bool ClipBehindCamera(const GSPrimitiveBatch &batch);
    // Rasterizes everything queued and waits for it, so VRAM and the texture cache are current.
    void FlushPendingUnlocked(FlushReason reason = FlushReason::Other);
    // Hands the queued batch to the raster workers and returns while they draw it, leaving the caller free
    // to queue the next batch; anything that touches VRAM or the texture cache waits first.
    void FlushPendingAsyncUnlocked(FlushReason reason);
    void WaitInFlightUnlocked();
    void LaunchInFlight(bool tracked, bool inlineBand);
    void RasterizeInFlightBand(uint32_t index);
    void FinishTracked();
    void FinishUntracked();
    void ClearPendingUnlocked();
    uint32_t RasterParticipants() const;
    void DrawSprite(const GSPrimitiveBatch &batch, const RasterContext &raster);
    void DrawTriangle(const GSPrimitiveBatch &batch, const RasterContext &raster);
    void DrawLine(const GSPrimitiveBatch &batch, const RasterContext &raster);
    // Per-primitive register decoding hoisted out of the per-pixel path.
    struct PixelPipeline;
    // A wrapped texel coordinate along one axis (plus its neighbour and weight when filtering).
    struct TextureAxis
    {
        int c0 = 0;
        int c1 = 0;
        float frac = 0.0f;
    };

    static PixelPipeline MakePixelPipeline(const GSDrawState &state);
    static PixelPipeline MakePixelPipeline(const GSDrawState &state, const RasterContext &raster);
    void RecordUndo(const PixelPipeline &pipe, const uint8_t *pixel, int x, int y);
    void WritePixel(const GSDrawState &state, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog);
    // True when the pixel passed every test and something was stored.
    bool WritePixel(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog);
    // WritePixel for colour and depth formats fixed at compile time; kAnyTarget reads them from the pipeline.
    static constexpr uint32_t kAnyTarget = 0xFFu;
    template <uint32_t FramePsm, uint32_t DepthPsm>
    bool WritePixelFor(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog);
    // Pixels of one row of a batched primitive, as WritePixelFor writes them one by one; returns how many
    // were stored.
    struct SpanPixels
    {
        static constexpr int kMax = 32;
        int count = 0;
        int x[kMax];
        int z[kMax];
        uint8_t r[kMax];
        uint8_t g[kMax];
        uint8_t b[kMax];
        uint8_t a[kMax];
        uint8_t fog[kMax];
    };
    template <uint32_t FramePsm, uint32_t DepthPsm>
    uint32_t WriteSpanFor(const PixelPipeline &pipe, int y, SpanPixels &span);
    // Texture registers decoded once per primitive, with the CLUT expanded to RGBA for indexed formats.
    struct TextureSampler
    {
        const GSDrawState *state = nullptr;
        uint32_t psm = 0;
        uint32_t tbp0 = 0;
        uint32_t tbw = 0;
        const uint32_t *clut = nullptr;
        GSMem::TexturePageCache *cache = nullptr;
        GSMem::TextureFetchFn fetch = nullptr;
        GSMem::TextureQuadFetchFn fetchQuad = nullptr;
        int texW = 1;
        int texH = 1;
        uint8_t wrapU = 0;
        uint8_t wrapV = 0;
        uint16_t minU = 0;
        uint16_t maxU = 0;
        uint16_t minV = 0;
        uint16_t maxV = 0;
        bool linear = false;
        // Mipmapping (TEX1/MIPTBP1/MIPTBP2). Only used when mip is true.
        bool mip = false;
        bool lcm = false;
        bool mmag = false;
        uint8_t mmin = 0;
        uint8_t mxl = 0;
        float lodScale = 1.0f; // 2^L
        float lodK = 0.0f;
        uint32_t levelTbp[7]{};
        uint32_t levelTbw[7]{};
    };
    uint32_t SampleTextureLod(const TextureSampler &sampler, float texUf, float texVf, float q);
    static uint32_t SampleAutoMip(const AutoMip &mip, const TextureSampler &sampler, uint32_t level0, float lod, float u, float v);
    void DumpTextureForDebug(const GSDrawState &state, const uint32_t *clut);
    TextureSampler MakeTextureSampler(const GSDrawState &state, GSMem::TexturePageCache &cache, const uint32_t *clut = nullptr);
    void ExpandClut(const GSDrawState &state, uint32_t *rgba);
    uint32_t SampleTexture(const TextureSampler &sampler, float s, float t, float q, uint16_t u, uint16_t v);
    static TextureAxis PrepareTextureAxis(float coordinate, int size, uint8_t mode, uint16_t regionMin, uint16_t regionMax, bool linear);
    uint32_t SampleTexel(const TextureSampler &sampler, int u, int v);
    static uint32_t ConvertTexel(const TextureSampler &sampler, uint32_t raw);
    uint32_t SampleTextureAxes(const TextureSampler &sampler, const TextureAxis &u, const TextureAxis &v);
    uint32_t LookupCLUT(const GSDrawState &state, uint8_t index, uint8_t cpsm, uint8_t csm, uint8_t csa, uint8_t sourcePsm);

    void PerformLocalToLocalTransfer();
    void PerformLocalToHostTransfer();
    PresentationFrame PresentFromLocalMemory(const GSPresentationRequest &request);
    bool CopyFrameToHostRgba(const GSFrameReg &frame,
                             uint32_t width,
                             uint32_t height,
                             std::vector<uint8_t> &outPixels,
                             bool preserveAlpha,
                             bool useLocalMemoryLayout,
                             bool frameBaseIsPages,
                             uint32_t sourceOriginX,
                             uint32_t sourceOriginY) const;

    using WriteVramFunc = void (*)(uint8_t *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    using ReadVramFunc = uint32_t (*)(uint8_t *, uint32_t, uint32_t, uint32_t, uint32_t);

    static constexpr size_t kPsmHandlerCount = 1u << 6u;
    mutable std::mutex m_mutex;
    uint8_t *m_vram = nullptr;
    uint32_t m_vramSize = 0;
    std::array<ReadVramFunc, kPsmHandlerCount> m_readVramFuncs{};
    std::array<WriteVramFunc, kPsmHandlerCount> m_writeVramFuncs{};
    std::array<uint16_t, 512> m_clut{};
    std::array<uint32_t, 2> m_clutCbp{};
    // Bumped whenever m_clut changes so expanded palettes cached per thread are rebuilt.
    uint64_t m_clutGeneration = 0;
    std::unique_ptr<GSGpuRaster> m_gpu;
    // PC renderer (gs_hw_renderer.h): created at the first vblank the "PC" renderer is selected.
    std::unique_ptr<GSHwRenderer> m_hw;
    bool m_hwFailed = false;
    bool HwActive() const;
    void HwCaptureUnlocked(const GSPresentationRequest &display);
    // Every CPU-side write to local memory: marks m_vramDirtyPages and stamps the pages' write generation,
    // which the PC renderer's texture keys include.
    void MarkVramWritten(uint32_t first, uint32_t count);
    // Valid until the next call.
    const GSHwTexture &HwTextureFor(const GSDrawState &state, bool allowSubRect = false, const GSPrimitiveBatch *batch = nullptr);
    void HwUploadDone();
    // Pictures (8 bits a texel) the game put into video memory, newest last. For one buffer width all of video memory is one
    // plane of pages (128 x 64 texels); x, y are places in it, so pictures compare whatever address they were uploaded to.
    struct HwPicture
    {
        uint32_t dbw, x, y, w, h;
        uint64_t serial;
    };
    std::vector<HwPicture> m_hwPictures;
    uint64_t m_hwPictureSerial = 0;
    static bool PlanePlace(uint32_t bp, uint32_t bw, uint32_t &x, uint32_t &y);
    void NoteHwPicture(uint32_t dbp, uint32_t dbw, uint32_t x, uint32_t y, uint32_t w, uint32_t h);
    uint32_t FindPictures(const GSHwTexture &texture, GSPicture *pictures, uint32_t most) const override;
    void DecodePicture(const GSPicture &picture, uint32_t first, uint32_t rows, uint32_t *rgba) const override;
    uint64_t HwPageHash(uint32_t page) const;
    std::vector<uint32_t> m_hwUpload;
    uint64_t m_pageGen[512] = {};
    uint64_t m_pageGenCounter = 0;
    bool m_hwCopying = false; // a copy inside video memory is reported to the PC renderer once, not for every pixel
    mutable uint64_t m_pageHash[512] = {};
    mutable uint64_t m_pageHashGen[512] = {};
    mutable bool m_pageHashValid[512] = {};
    std::array<uint32_t, 256> m_hwClut{};
    uint64_t m_hwClutGeneration = 0, m_hwClutKey = 0, m_hwClutHash = 0;
    bool m_hwClutValid = false;
    struct HwTexMemo
    {
        bool valid = false;
        uint32_t tbp0 = 0, tbw = 0, psm = 0, w = 0, h = 0;
        uint64_t clutKey = 0, texa = 0, clutGeneration = 0, pageGenCounter = 0, key = 0, rect = 0;
    } m_hwTexMemo;
    uint64_t m_hwDrawnPages = ~0ull, m_hwDrawnClut = ~0ull; // m_pageGenCounter and m_clutGeneration at the last Draw: see DrawSame
    GSHwTexture m_hwTexture; // the description that belongs to m_hwTexMemo
    std::array<uint32_t, 256> m_gpuClut{};
    uint64_t m_gpuClutGeneration = UINT64_MAX;
    uint64_t m_gpuClutKey = 0;
    uint64_t m_gpuClutSerial = 0;
    GSMem::TexturePageCache m_texturePageCache;

    GSTransferCommand m_transfer{};
    GSTransferSnapshot m_transferState{};
    std::vector<uint8_t> m_localToHostBuffer;
    size_t m_localToHostReadPos = 0;
    // Host->local data is one byte stream across IMAGE packets and HWREG writes; a CT24/CT16 pixel can
    // straddle two of them, so the leading bytes of a split pixel wait here for the rest.
    std::array<uint8_t, 4> m_uploadCarry{};
    uint32_t m_uploadCarryBytes = 0;

    // Primitives that touch disjoint memory from each other's texture reads are batched and rasterized by
    // row bands on worker threads; anything that reads or writes VRAM otherwise flushes the batch first.
    std::vector<GSPrimitiveBatch> m_pending;
    // Indexed textures keep the palette they were queued with: CLUT loads run immediately.
    std::vector<std::array<uint32_t, 256>> m_pendingCluts;
    std::vector<int32_t> m_pendingClutIndex;
    std::vector<const AutoMip *> m_pendingAutoMip;
    // Generated mipmaps by texture; an entry whose pages are written is retired and freed once no queued or
    // in-flight primitive can still use it.
    std::unordered_map<uint64_t, std::unique_ptr<AutoMip>> m_autoMips;
    std::vector<std::unique_ptr<AutoMip>> m_autoMipRetired;
    PageMask m_autoMipPages;   // union of the live entries' pages
    PageMask m_vramDirtyPages; // pages written since the entries were last checked
    uint64_t m_autoMipClock = 0;
    const AutoMip *m_lastAutoMip = nullptr;
    uint64_t m_lastAutoMipKey0 = 0, m_lastAutoMipKey1 = 0;
    int32_t m_lastAutoMipClutIndex = -2;
    uint64_t m_lastAutoMipClutHash = 0;
    uint64_t m_autoMipBuilds = 0;
    const AutoMip *LookupAutoMip(const GSPrimitiveBatch &batch, int32_t clutIndex);
    const AutoMip *BuildAutoMip(const GSPrimitiveBatch &batch, const uint32_t *clut, uint64_t key0, uint64_t key1);
    void CheckAutoMipPages();
    uint64_t HashAutoMipPages(const PageMask &pages) const;
    uint64_t m_autoMipVerifies = 0;
    // Builds per texture slot (key0); a slot whose contents keep changing gets no generated mipmaps.
    std::unordered_map<uint64_t, uint32_t> m_autoMipSlotBuilds;
    void RetireAutoMip(std::unique_ptr<AutoMip> &entry);
    void FreeRetiredAutoMips();
    // Rows each queued primitive can draw (inclusive, padded), so bands skip the others cheaply.
    std::vector<RowRange> m_pendingRows;
    uint64_t m_pendingClutGeneration = UINT64_MAX;
    uint64_t m_pendingClutKey = 0;
    // First queued primitive after the latest CLUT load; earlier samples no longer decide the cached page.
    size_t m_pendingClutReadIndex = 0;
    PageMask m_pendingWritePages;
    PageMask m_pendingTexturePages;
    PageMask m_pendingFramePages;
    PageMask m_pendingDepthPages;
    // Pages sampled whole (not just the top byte of 32-bit words), and pages written in formats that
    // change that top byte.
    PageMask m_pendingFullTexturePages;
    PageMask m_pendingTopWritePages;
    // A tracked batch samples pages it also draws (top bytes under RGB24/Z24 writes only), so it records
    // reads and overwritten words to leave the texture page cache exactly as a serial draw would.
    bool m_pendingTracked = false;
    // Every queued primitive could join a tracked batch: textured sprites or triangles writing the same pages.
    bool m_pendingTrackable = true;
    uint64_t m_pendingSpanKey = 0;
    uint64_t m_pendingTargetKey = 0;
    uint64_t m_pendingPixels = 0;
    RowWeights m_pendingRowWeights{};
    std::unique_ptr<RasterWorkers> m_workers;

    bool m_async = false;
    std::thread m_gsThread;
    mutable std::mutex m_queueMutex;
    mutable std::condition_variable m_queueReady;
    mutable bool m_queueWoken = false; // the GS thread has been called for what is in the queue
    bool m_queueAsleep = false;        // it waits for that call
    mutable std::condition_variable m_queueProgress;
    std::vector<Command> m_queue;
    uint64_t m_queueSubmitted = 0;
    uint64_t m_queueCompleted = 0;
    bool m_queueStop = false;
    const GSRegisters *m_displayRegs = nullptr;
    uint64_t m_lastQueuedVSync = 0;
    // Written by the GS thread at each vblank in the stream, read by presentation.
    mutable std::mutex m_captureMutex;
    std::vector<uint8_t> m_capturedVram;
    GSPresentationRequest m_capturedDisplay{};
    GSPresentationRequest m_gpuCaptureDisplay{};
    bool m_gpuCapturePending = false;
    std::vector<uint8_t> m_captureScratch;
    uint32_t m_rasterParticipants = 0;
    // Rebuilds the texture cache's copied page after a parallel draw into the page it holds.
    std::vector<uint8_t> m_pageRebuildScratch;
    std::vector<std::vector<UndoEntry>> m_undoLogs;
    // One texture page cache per band, kept between batches: each holds an 8 KB page copy.
    std::vector<GSMem::TexturePageCache> m_bandCaches;
    // The batch the workers are drawing, moved out of the pending state so the next one can queue.
    struct InFlight
    {
        bool active = false;
        bool tracked = false;
        // Already drawn as one band on the launching thread: nothing to wait for.
        bool inlineBand = false;
        std::vector<GSPrimitiveBatch> prims;
        std::vector<std::array<uint32_t, 256>> cluts;
        std::vector<int32_t> clutIndex;
        std::vector<const AutoMip *> autoMip;
        std::vector<RowRange> primRows;
        size_t clutReadIndex = 0;
        uint32_t cachedBefore = UINT32_MAX;
        std::vector<RowRange> bands;
        std::vector<uint32_t> order;
        PageMask kept;
        std::vector<RasterTrace> traces;
        std::vector<RasterStats> bandStats;
        std::atomic<uint32_t> next{0u};
        std::function<void(uint32_t)> job;
    };
    InFlight m_inflight;
};
