// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Our own settings: options > setup gets a fifth row, "Living Lethal Skies Options", under the game's own
// controller / sound volume / screen / effect. Choosing it opens a page with four tabs (kTabs) drawn in the style of
// the game's "screen" page. Replaces the old F2 overlay for players (the ImGui panel stays in F10).
// The same page is reachable during a mission: START pauses, and the pause menu reads RESUME / OPTIONS / ABORT
// (see "in-flight pause menu" below).
//
// Included by ps2_debug_panel.cpp after ps2_graphics_menu.inl (same translation unit as the dev menu).
//
// How it fits into the game (SLUS_203.86, gp = 0x49EC70):
//   DualOptionMenuSel 0x1FDA80   the setup list: one loop that waits a frame per pass (the runtime resumes it
//                                mid-function, so it cannot be wrapped). Selected row in gp-0x53CC (0x4998A4).
//                                UP/DOWN wrap; confirm = 0x440, cancel = 0x210 in the US build. Row count from
//                                MenuNumGet 0x1FFC78. Our per-frame hook is its call to DualDestCountryGet
//                                0x1CF808 right after the frame wait (return address 0x1FDB74).
//   DualOptionMenuSelInit 0x1FDA58  runs when the list is (re)entered.
//   DualOptionModeGet_func 0x1FFE28 menu-script callback: the row the list script highlights. Writing 255
//                                makes the script draw every row collapsed (nothing highlighted), which is
//                                what the list must look like while our row or page has the cursor.
//   0x4670EC (u16)               menu pad bits for this frame (press + auto-repeat): 0x1000 up, 0x4000 down,
//                                0x8000 left, 0x2000 right, 0x40 cross, 0x10 triangle.
// The game's list is a packed menu-script, so the extra row and the page are drawn by the runtime, into the
// game frame before post-processing (ps2xOptionsOverlay, called from presentGameFrame). They are scaled,
// graded and filtered exactly like the game's own menu.
// The game's move sound is reused: we hand the game one UP press and then put its cursor back.

#include "rlgl.h"
#include "../hdpack/hd_pack.h"
#include "ps2_places.h"

extern std::atomic<bool> g_ps2xKeysTaken; // ps2_pad.cpp
extern std::atomic<bool> g_ps2xPauseInner;
extern std::atomic<long long> g_ps2xQuitMs;
std::atomic<bool> g_ps2xPausePage{false}; // the options lie over the pause menu: its map has no frame then (gs_hw_renderer.inl)
std::atomic<long long> g_ps2xPauseLiveMs{0}; // when the pause menu was last drawn (steady clock), for ps2_remote.inl
extern void (*g_ps2xOptionsOverlay)(const Texture2D &frame, int frameW, int frameH, const Rectangle &target);

uint16_t ps2xPad0Buttons(); // Kernel/Stubs/Pad.cpp

namespace ls_optgfx
{
    constexpr uint32_t fnCountryGet = 0x001CF808u; // DualDestCountryGet, a leaf
    constexpr uint32_t kMenuFrameRa = 0x001FDB74u; // its call in DualOptionMenuSel's loop, after the frame wait
    constexpr uint32_t fnMenuSelInit = 0x001FDA58u;
    constexpr uint32_t fnModeGetFunc = 0x001FFE28u;
    constexpr uint32_t fnMenuNumGet = 0x001FFC78u;
    constexpr uint32_t kSelIndex = 0x004998A4u; // gp-0x53CC
    constexpr uint32_t kPadBits = 0x004670ECu;  // 0x4670E0 + 0xC

    constexpr uint16_t kUp = 0x1000u, kDown = 0x4000u, kLeft = 0x8000u, kRight = 0x2000u;
    constexpr uint16_t kConfirm = 0x0440u, kCancel = 0x0210u, kTabBack = 0x0004u, kTabNext = 0x0008u; // the last two: L1, R1

    enum Mode : int
    {
        kGame = 0, // the game's cursor is in its own list
        kRow = 1,  // our row has the cursor
        kPage = 2, // one of our pages is open (s_page)
    };

    PS2Runtime::RecompiledFunction s_origCountryGet = nullptr;
    PS2Runtime::RecompiledFunction s_origSelInit = nullptr;
    PS2Runtime::RecompiledFunction s_origModeGet = nullptr;
    PS2Runtime::RecompiledFunction s_origNumGet = nullptr;

    std::atomic<int> s_mode{kGame};
    std::atomic<int> s_page{0};            // 0 the options, 1 the keys of mouse and keyboard, 2 the HD textures
    std::atomic<bool> s_pageInside{false}; // that page was opened from the options: back goes there
    std::atomic<long long> s_lastSelMs{0};  // last frame the setup list ran
    std::atomic<long long> s_enterMs{0};    // when the list was entered
    std::atomic<long long> s_leaveMs{0};    // cancel / confirm seen in the game list: fade our row out
    std::atomic<int> s_rowCount{4};
    std::atomic<int> s_gameSel{0};
    std::atomic<bool> s_soundReq{false};     // window thread asks for a move sound
    std::atomic<bool> s_openReq{false};      // page just opened: window thread resets its cursor
    std::mutex s_eventMutex;
    std::vector<uint16_t> s_events;          // page input, consumed on the window thread

    uint16_t rd16(const uint8_t *rdram, uint32_t addr)
    {
        uint16_t v = 0;
        std::memcpy(&v, rdram + (addr & PS2_RAM_MASK), sizeof(v));
        return v;
    }

    void wr16(uint8_t *rdram, uint32_t addr, uint16_t v)
    {
        std::memcpy(rdram + (addr & PS2_RAM_MASK), &v, sizeof(v));
    }

    bool listLive()
    {
        return ls_dev::nowMs() - s_lastSelMs.load(std::memory_order_relaxed) < 150;
    }

    // ---- game thread ----

    // Back from a page. True: the options, from which this one was opened, is there again.
    bool pageBack()
    {
        if (s_page.load() == 0 || !s_pageInside.exchange(false))
            return false;
        s_page.store(0);
        return true;
    }

    int s_restoreIdx = -1; // game thread: put the game's cursor back at the next frame

    // Runs once a frame inside DualOptionMenuSel's loop, right after its frame wait: the call to
    // DualDestCountryGet at 0x1FDB6C, whose delay slot has just loaded this frame's pad bits into $s0.
    // The loop then tests confirm on $s0 and, at its top, cancel / up / down on the same bits in memory.
    void menuFrame(uint8_t *rdram, R5900Context *ctx)
    {
        const long long now = ls_dev::nowMs();
        if (now - s_lastSelMs.load() > 500) // the list was not running: start in the game's list
        {
            s_mode.store(kGame);
            s_restoreIdx = -1;
        }
        s_lastSelMs.store(now);
        if (s_restoreIdx >= 0)
        {
            ls_dev::wr32(rdram, kSelIndex, static_cast<uint32_t>(s_restoreIdx));
            s_restoreIdx = -1;
        }

        const uint16_t bits = static_cast<uint16_t>(GPR_U32(ctx, 16));
        const int count = std::clamp(s_rowCount.load(), 1, 16);
        const int idx = static_cast<int>(ls_dev::rd32(rdram, kSelIndex));
        const int mode = s_mode.load();
        int newMode = mode;
        uint16_t feed = bits;

        static const bool log = std::getenv("PS2X_OPTIONS_LOG") != nullptr;
        if (log && bits)
            std::fprintf(stderr, "[options] sel=%d mode=%d bits=%04x count=%d\n", idx, mode, bits, count);

        // Hand the game one UP press (it moves its cursor and plays its move sound), then undo the move.
        auto moveSound = [&]()
        {
            feed = kUp;
            s_restoreIdx = idx;
        };

        switch (mode)
        {
        case kGame:
            if ((bits & kDown) && !(bits & (kUp | kConfirm | kCancel)) && idx == count - 1)
            {
                // Down from the last game row: the game wraps to its first row with its sound; we take the cursor.
                feed = kDown;
                s_restoreIdx = count - 1;
                newMode = kRow;
            }
            else if ((bits & kUp) && !(bits & (kDown | kConfirm | kCancel)) && idx == 0)
            {
                feed = kUp; // the game wraps to its last row (and plays the sound); the cursor is ours
                newMode = kRow;
            }
            else if (bits & (kConfirm | kCancel))
            {
                s_leaveMs.store(now);
            }
            break;

        case kRow:
            if (bits & kCancel)
            {
                ls_dev::wr32(rdram, kSelIndex, static_cast<uint32_t>(count - 1));
                feed = bits & kCancel; // the game backs out to the options row as usual
                newMode = kGame;
                s_leaveMs.store(now);
            }
            else if (bits & kUp)
            {
                ls_dev::wr32(rdram, kSelIndex, 0u);
                feed = kUp; // wraps to the last game row, with the sound
                newMode = kGame;
            }
            else if (bits & kDown)
            {
                ls_dev::wr32(rdram, kSelIndex, static_cast<uint32_t>(count - 1));
                feed = kDown; // wraps to the first game row, with the sound
                newMode = kGame;
            }
            else if (bits & kConfirm)
            {
                newMode = kPage;
                s_page.store(0);
                s_pageInside.store(false);
                s_openReq.store(true);
                moveSound();
            }
            else
            {
                feed = 0;
            }
            break;

        case kPage:
            feed = 0;
            if (!g_ps2xKeysTaken.load() && (bits & kCancel))
            {
                if (!pageBack())
                    newMode = kRow;
                moveSound();
            }
            else
            {
                const uint16_t ours = bits & (kUp | kDown | kLeft | kRight | kConfirm | kTabBack | kTabNext | (g_ps2xKeysTaken.load() ? kCancel : 0));
                if (ours)
                {
                    std::lock_guard<std::mutex> lock(s_eventMutex);
                    if (s_events.size() < 32u)
                        s_events.push_back(ours);
                }
            }
            break;
        }
        if (newMode != kGame && feed == 0 && s_soundReq.exchange(false))
            moveSound();
        if (newMode == kGame)
            s_soundReq.store(false);

        s_mode.store(newMode); // the list script asks ModeGet which row to highlight
        wr16(rdram, kPadBits, feed);
        SET_GPR_U32(ctx, 16, feed);
    }

    // ---- QUIT GAME ----
    bool quitting() { return g_ps2xQuitMs.load(std::memory_order_relaxed) != 0; }
    void quitGame()
    {
        std::fprintf(stderr, "[options] quit game\n");
        g_ps2xQuitMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    // The title's list (DualTitleTitleMenuSel 0x1DCF50): NEW / LOAD, and CONTINUE when there is a save. It keeps the number of rows in $fp and the
    // cursor in $s1, so one row more in $fp gives it a last row with the game's own moving and sound; the choice of that row must not reach the game.
    constexpr uint32_t kTitleFrameRa = 0x001DD070u; // its call of DualDestCountryGet once a frame; the delay slot loaded the pad bits into $s0
    constexpr uint32_t kTitleHasSave = 0x0045862Cu;
    std::atomic<long long> s_titleMs{0};                  // last frame of the list
    std::atomic<int> s_titleStep{0}, s_titleGlow{0};      // its frames since it came up, and since the cursor moved
    std::atomic<int> s_titleRows{3}, s_titleSel{0};       // the game's own rows; the cursor

    void titleFrame(uint8_t *rdram, R5900Context *ctx)
    {
        const long long now = ls_dev::nowMs();
        if (now - s_titleMs.exchange(now) > 300)
            s_titleStep.store(0), s_titleGlow.store(0);
        const int rows = ls_dev::rd32(rdram, kTitleHasSave) ? 3 : 2, sel = static_cast<int>(GPR_U32(ctx, 17));
        SET_GPR_U32(ctx, 30, static_cast<uint32_t>(rows + 1));
        s_titleRows.store(rows);
        s_titleStep.fetch_add(1);
        s_titleGlow.fetch_add(1);
        if (s_titleSel.exchange(sel) != sel)
            s_titleGlow.store(0);
        if (sel >= rows && (GPR_U32(ctx, 16) & kConfirm) && !quitting())
        {
            quitGame();
        }
        if (sel >= rows || quitting())
            SET_GPR_U32(ctx, 16, GPR_U32(ctx, 16) & ~static_cast<uint32_t>(kConfirm));
    }

    // The main menu (DualMainMenuMainMenuSel 0x1F9110, campaign / training / replay / options) has a way back to the title, which only its makers could
    // take: DualDebugCheck(4), and one more button held. Now "back" alone does it, so QUIT GAME can be reached from there.
    constexpr uint32_t fnDebugCheck = 0x001CF7D8u;
    constexpr uint32_t kMainBackRa = 0x001F9148u;
    constexpr uint32_t kPadHeld = 0x004670EAu;
    PS2Runtime::RecompiledFunction s_origDebugCheck = nullptr;

    void hookDebugCheck(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const bool mainMenu = GPR_U32(ctx, 31) == kMainBackRa;
        s_origDebugCheck(rdram, ctx, rt);
        if (mainMenu && (rd16(rdram, kPadBits) & kCancel))
        {
            wr16(rdram, kPadHeld, rd16(rdram, kPadHeld) | 0x100u);
            SET_GPR_U32(ctx, 2, 1u);
        }
    }

    void hookCountryGet(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (GPR_U32(ctx, 31) == kTitleFrameRa)
            titleFrame(rdram, ctx);
        if (GPR_U32(ctx, 31) == kMenuFrameRa) // front-end only: the in-flight pause menu is PauseFunction
            menuFrame(rdram, ctx);
        s_origCountryGet(rdram, ctx, rt);
    }

    void hookMenuSelInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        s_mode.store(kGame);
        s_enterMs.store(ls_dev::nowMs());
        s_leaveMs.store(0);
        s_origSelInit(rdram, ctx, rt);
    }

    void hookModeGet(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t obj = GPR_U32(ctx, 4);
        s_origModeGet(rdram, ctx, rt);
        if (s_mode.load(std::memory_order_relaxed) != kGame && listLive())
            rdram[(obj + 0xA0u) & PS2_RAM_MASK] = 0xFFu;
    }

    void hookNumGet(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        s_origNumGet(rdram, ctx, rt);
        const int n = static_cast<int>(GPR_U32(ctx, 2));
        if (n >= 1 && n <= 16)
            s_rowCount.store(n);
    }

    // ---- in-flight pause menu: RESUME / OPTIONS / ABORT / QUIT GAME ----
    // PauseFunction 0x1395E8 runs once a frame during a mission (paused or not) and returns. While paused it draws
    // PAUSED, the map, and RESUME / ABORT with polyFontPut 0x1596C8 in the game's chrome lettering, and moves
    // between the two with left / right. We add OPTIONS between them and QUIT GAME behind, drawn by the game's own polyFontPut, and
    // steer the game's input through its edge word: a set bit there means "already handled, wait for release".
    constexpr uint32_t fnPause = 0x001395E8u;
    constexpr uint32_t fnFontPut = 0x001596C8u; // polyFontPut(str, pos {+0x30 x, +0x34 y, +0x38 size}, font, colour)
    constexpr uint32_t fnSound = 0x00184E60u;   // (id, 0x7F, 0x2000, 0x40): 0x1B confirm, 0x1C move, 0x1D cancel
    constexpr uint32_t kPauseEdge = 0x00499090u;  // gp-0x5BE0
    constexpr uint32_t kPauseSel = 0x004991CCu;   // gp-0x5AA4: 0 RESUME, 1 ABORT
    constexpr uint32_t kPauseDlg = 0x00498FC8u;   // gp-0x5CA8: nonzero while ABORT's YES / NO question is up
    constexpr uint32_t kPadButtons = 0x002EA820u; // pad 0x2EA7D8 + 0x48: held buttons, two bytes (pressed = 1)
    constexpr uint32_t kOptionsText = 0x000FFF00u; // "OPTIONS" for polyFontPut: unused memory below the program
    constexpr uint32_t kQuitText = 0x000FFF10u;    // "QUIT GAME", likewise
    constexpr uint32_t raAskWhat = 0x0013A020u;    // the question's "ABORT", before YES / NO
    constexpr uint32_t raPausedTitle = 0x00139D30u;
    constexpr uint32_t raHighlight = 0x00139E98u; // the selected entry, drawn again growing and fading
    constexpr uint32_t raResume = 0x00139ECCu;
    constexpr uint32_t raAbort = 0x00139EFCu;
    constexpr uint32_t kEdgeNav = 0x0000C00Cu;     // left (bits 2, 14) and right (bits 3, 15)
    constexpr uint32_t kEdgeConfirm = 0x01000000u; // bit 24; bit 25 is cancel (resume)

    // Pad bits as read from kPadButtons (little-endian u16): low byte = shapes, high byte = select / start / d-pad.
    constexpr uint16_t pStart = 0x0800u, pUp = 0x1000u, pRight = 0x2000u, pDown = 0x4000u, pLeft = 0x8000u;
    constexpr uint16_t pTriangle = 0x0010u, pCircle = 0x0020u, pCross = 0x0040u;

    // Entry layout: x is the centre of the text in 640-wide game units (the game's own two sit at 213 and 436).
    // The size value works like a distance (the text is drawn in 3D): larger is smaller. 1.22 = 82% size.
    constexpr float kPauseX[4] = {105.0f, 245.0f, 372.0f, 520.0f};
    constexpr float kPauseScale = 1.4f;

    PS2Runtime::RecompiledFunction s_origPause = nullptr;
    PS2Runtime::RecompiledFunction s_origFontPut = nullptr;
    PS2Runtime::RecompiledFunction s_sound = nullptr;

    std::atomic<long long> s_pauseLiveMs{0}; // last frame the pause menu drew its title
    std::atomic<int> s_pauseSel{0};          // 0 RESUME, 1 OPTIONS, 2 ABORT, 3 QUIT GAME
    std::atomic<bool> s_quitAsk{false};      // the YES / NO question is about QUIT GAME, not ABORT
    std::atomic<bool> s_pausePage{false};    // the graphics page is open over the pause menu
    uint16_t s_padPrev = 0;
    long long s_repeatAt = 0;

    bool pauseLive() { return ls_dev::nowMs() - s_pauseLiveMs.load(std::memory_order_relaxed) < 200; }

    float rdf(const uint8_t *rdram, uint32_t a)
    {
        float f;
        std::memcpy(&f, rdram + (a & PS2_RAM_MASK), 4);
        return f;
    }
    void wrf(uint8_t *rdram, uint32_t a, float f) { std::memcpy(rdram + (a & PS2_RAM_MASK), &f, 4); }

    void playSound(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, uint32_t id)
    {
        __m128i saved[8];
        for (int i = 0; i < 8; ++i)
            saved[i] = ctx->r[i];
        const __m128i ra = ctx->r[31];
        const uint32_t pc = ctx->pc;
        SET_GPR_U32(ctx, 4, id);
        SET_GPR_U32(ctx, 5, 0x7Fu);
        SET_GPR_U32(ctx, 6, 0x2000u);
        SET_GPR_U32(ctx, 7, 0x40u);
        s_sound(rdram, ctx, rt);
        for (int i = 0; i < 8; ++i)
            ctx->r[i] = saved[i];
        ctx->r[31] = ra;
        ctx->pc = pc;
    }

    void hookPause(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const long long now = ls_dev::nowMs();
        uint16_t held = 0;
        std::memcpy(&held, rdram + kPadButtons, 2);
        uint16_t press = held & ~s_padPrev;
        // Held directions repeat on the page (after 380 ms, every 110 ms).
        const uint16_t dirs = held & (pUp | pDown | pLeft | pRight);
        if (press & dirs)
            s_repeatAt = now + 380;
        else if (dirs && s_pausePage.load() && now >= s_repeatAt)
        {
            press |= dirs;
            s_repeatAt = now + 110;
        }
        s_padPrev = held;

        const bool live = pauseLive(), ask = ls_dev::rd32(rdram, kPauseDlg) != 0;
        g_ps2xPauseInner.store(live && (ask || s_pausePage.load()));
        if (live && ask && s_quitAsk.load())
        {
            // The game's own question: it draws and moves between YES and NO, the answer is ours.
            const bool yes = ls_dev::rd32(rdram, kPauseSel) == 0;
            uint32_t say = 0;
            if (!quitting() && (press & pCross) && yes)
            {
                quitGame();
                say = 0x1B;
            }
            else if (!quitting() && (press & (pCross | pTriangle | pStart)))
            {
                s_quitAsk.store(false);
                s_pauseSel.store(3);
                ls_dev::wr32(rdram, kPauseDlg, 0u);
                ls_dev::wr32(rdram, kPauseSel, 1u);
                say = 0x1D;
            }
            ls_dev::wr32(rdram, kPauseEdge, quitting() || say ? 0xFFFFFFFFu : ls_dev::rd32(rdram, kPauseEdge) | kEdgeConfirm | (kEdgeConfirm << 1));
            if (say)
                playSound(rdram, ctx, rt, say);
            s_origPause(rdram, ctx, rt);
            return;
        }
        if (!live || ask)
        {
            if (!live)
            {
                s_quitAsk.store(false);
                s_pauseSel.store(0);
                s_pausePage.store(false);
            }
            s_origPause(rdram, ctx, rt);
            return;
        }
        std::memcpy(rdram + kOptionsText, "OPTIONS", 8);
        std::memcpy(rdram + kQuitText, "QUIT GAME", 10);

        uint32_t edge = ls_dev::rd32(rdram, kPauseEdge);
        int sel = s_pauseSel.load();
        if (sel != 1 && sel != 3) // the game may have moved or reset its own cursor
            sel = ls_dev::rd32(rdram, kPauseSel) ? 2 : 0;
        uint32_t sound = 0;

        if (s_pausePage.load())
        {
            edge = 0xFFFFFFFFu; // the page has every button
            if (!g_ps2xKeysTaken.load() && (press & (pTriangle | pStart)))
            {
                if (!pageBack())
                    s_pausePage.store(false);
                sound = 0x1D;
            }
            else
            {
                uint16_t ev = 0;
                if (press & pUp) ev |= kUp;
                if (press & pDown) ev |= kDown;
                if (press & pLeft) ev |= kLeft;
                if (press & pRight) ev |= kRight;
                if (press & pCross) ev |= kConfirm;
                ev |= press & (kTabBack | kTabNext); // the same bits here
                if (press & pTriangle) ev |= kCancel; // while a key is waited for
                if (ev)
                {
                    std::lock_guard<std::mutex> lock(s_eventMutex);
                    if (s_events.size() < 32u)
                        s_events.push_back(ev);
                }
                if (s_soundReq.exchange(false))
                    sound = 0x1C;
            }
        }
        else if (sel == 1)
        {
            if (press & pStart) // START resumes, as it does from RESUME
            {
                sel = 0;
                ls_dev::wr32(rdram, kPauseSel, 0u);
            }
            else
            {
                edge |= kEdgeNav | kEdgeConfirm; // triangle still resumes
                if (press & pLeft)
                {
                    sel = 0;
                    ls_dev::wr32(rdram, kPauseSel, 0u);
                    sound = 0x1C;
                }
                else if (press & pRight)
                {
                    sel = 2;
                    ls_dev::wr32(rdram, kPauseSel, 1u);
                    sound = 0x1C;
                }
                else if (press & pCross)
                {
                    s_pausePage.store(true);
                    s_page.store(0);
                    s_pageInside.store(false);
                    s_openReq.store(true);
                    s_soundReq.store(false);
                    sound = 0x1B;
                }
            }
        }
        else if (sel == 3)
        {
            if (press & pStart)
            {
                sel = 0;
                ls_dev::wr32(rdram, kPauseSel, 0u);
            }
            else
            {
                edge |= kEdgeNav | kEdgeConfirm;
                if (press & pLeft)
                {
                    sel = 2; // the game's cursor has stayed on ABORT
                    ls_dev::wr32(rdram, kPauseSel, 1u);
                    sound = 0x1C;
                }
                else if (press & pCross)
                {
                    s_quitAsk.store(true);
                    ls_dev::wr32(rdram, kPauseSel, 1u); // NO first, as with ABORT
                    ls_dev::wr32(rdram, kPauseDlg, 10u);
                    edge = 0xFFFFFFFFu;
                    sound = 0x1B;
                }
            }
        }
        else if (sel == 2 && (press & pRight) && !(press & pLeft))
        {
            edge |= kEdgeNav;
            sel = 3;
            sound = 0x1C;
        }
        else if ((sel == 0 && (press & pRight) && !(press & pLeft)) || (sel == 2 && (press & pLeft) && !(press & pRight)))
        {
            edge |= kEdgeNav; // the game would jump straight across: stop on OPTIONS instead
            sel = 1;
            sound = 0x1C;
        }
        s_pauseSel.store(sel);
        ls_dev::wr32(rdram, kPauseEdge, edge);
        if (sound)
            playSound(rdram, ctx, rt, sound);
        s_origPause(rdram, ctx, rt);
    }

    void hookFontPut(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        if (ra == raPausedTitle)
        {
            s_pauseLiveMs.store(ls_dev::nowMs());
            g_ps2xPausePage.store(s_pausePage.load());
            g_ps2xPauseLiveMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            if (s_pausePage.load()) // the page has its own header
                ctx->pc = ra;
            else
                s_origFontPut(rdram, ctx, rt);
            return;
        }
        if (ra == raAskWhat && s_quitAsk.load())
        {
            const uint32_t at = GPR_U32(ctx, 5);
            const float x = rdf(rdram, at + 0x30);
            SET_GPR_U32(ctx, 4, kQuitText);
            wrf(rdram, at + 0x30, x - 48.0f);
            s_origFontPut(rdram, ctx, rt);
            wrf(rdram, at + 0x30, x);
            return;
        }
        if (ra != raHighlight && ra != raResume && ra != raAbort)
        {
            s_origFontPut(rdram, ctx, rt);
            return;
        }
        if (s_pausePage.load()) // the page is open: the entries step aside
        {
            ctx->pc = ra;
            return;
        }
        const int sel = s_pauseSel.load();
        const uint32_t pos = GPR_U32(ctx, 5);
        const float x0 = rdf(rdram, pos + 0x30), size0 = rdf(rdram, pos + 0x38);
        wrf(rdram, pos + 0x38, size0 * kPauseScale);
        if (ra == raAbort)
        {
            // OPTIONS and QUIT GAME first, with ABORT's arguments.
            __m128i saved[8];
            for (int i = 0; i < 8; ++i)
                saved[i] = ctx->r[i];
            for (const int k : {1, 3})
            {
                SET_GPR_U32(ctx, 4, k == 1 ? kOptionsText : kQuitText);
                wrf(rdram, pos + 0x30, kPauseX[k]);
                s_origFontPut(rdram, ctx, rt);
                for (int i = 0; i < 8; ++i)
                    ctx->r[i] = saved[i];
                ctx->r[31] = _mm_set_epi32(0, 0, 0, static_cast<int>(ra));
                wrf(rdram, pos + 0x38, size0 * kPauseScale);
            }
            wrf(rdram, pos + 0x30, kPauseX[2]);
        }
        else if (ra == raResume)
            wrf(rdram, pos + 0x30, kPauseX[0]);
        else if (sel == 1 || sel == 3)
        {
            SET_GPR_U32(ctx, 4, sel == 1 ? kOptionsText : kQuitText);
            wrf(rdram, pos + 0x30, kPauseX[sel]);
        }
        else
            wrf(rdram, pos + 0x30, kPauseX[sel == 2 ? 2 : 0]);
        s_origFontPut(rdram, ctx, rt);
        wrf(rdram, pos + 0x30, x0);
        wrf(rdram, pos + 0x38, size0);
    }

    void registerOverlay(); // after the drawing code below
    void hookCreditsSkip(uint8_t *rdram, R5900Context *ctx, PS2Runtime *);

    void apply(PS2Runtime &rt)
    {
        const uint32_t fns[] = {fnCountryGet, fnMenuSelInit, fnModeGetFunc, fnMenuNumGet};
        for (uint32_t f : fns)
            if (!rt.hasFunction(f))
            {
                std::fprintf(stderr, "[options] guest function 0x%x missing, in-game graphics page disabled\n", f);
                return;
            }
        s_origCountryGet = rt.lookupFunction(fnCountryGet);
        s_origSelInit = rt.lookupFunction(fnMenuSelInit);
        s_origModeGet = rt.lookupFunction(fnModeGetFunc);
        s_origNumGet = rt.lookupFunction(fnMenuNumGet);
        rt.replaceFunction(fnCountryGet, &hookCountryGet);
        rt.replaceFunction(fnMenuSelInit, &hookMenuSelInit);
        rt.replaceFunction(fnModeGetFunc, &hookModeGet);
        rt.replaceFunction(fnMenuNumGet, &hookNumGet);
        if (rt.hasFunction(fnDebugCheck))
        {
            s_origDebugCheck = rt.lookupFunction(fnDebugCheck);
            rt.replaceFunction(fnDebugCheck, &hookDebugCheck);
        }
        registerOverlay();
        if (rt.hasFunction(0x263870u)) // DualStaffRollSkipChk_func
            rt.replaceFunction(0x263870u, &hookCreditsSkip);
        if (rt.hasFunction(fnPause) && rt.hasFunction(fnFontPut) && rt.hasFunction(fnSound) &&
            rt.memory().getRDRAM() && ls_dev::rd32(rt.memory().getRDRAM(), kOptionsText) == 0u && ls_dev::rd32(rt.memory().getRDRAM(), kQuitText) == 0u)
        {
            s_origPause = rt.lookupFunction(fnPause);
            s_origFontPut = rt.lookupFunction(fnFontPut);
            s_sound = rt.lookupFunction(fnSound);
            rt.replaceFunction(fnPause, &hookPause);
            rt.replaceFunction(fnFontPut, &hookFontPut);
            std::fprintf(stderr, "[options] pause > options installed\n");
        }
        std::fprintf(stderr, "[options] options > setup > Living Lethal Skies Options installed\n");
    }

    // ---- settings model (window thread) ----

    struct Row
    {
        const char *label;
        const char *help;
        bool action; // changes only on confirm
    };

    enum RowId
    {
        rFlight, rControls, rKeys, rButtons,                                                    // Gameplay
        rHd, rDisplay, rWindow, rAspect, rVsync, rFrameRate, rInteger, rFps,                         // Display
        rPreset, rRenderer, rScale, rMsaa, rFxaa, rTexFilter, rUpscale, rDefaults,              // Graphics
        rBrightness, rContrast, rSaturation, rGamma, rSharpen, rBloom, rVignette, rScanlines,   // Image
        kRowCount
    };

    struct Tab
    {
        const char *name;
        const char *help;
        int first, last; // its rows
    };
    const Tab kTabs[] = {
        {"Gameplay", "Flight model, controls and button icons.", rFlight, rButtons},
        {"Display", "HD textures, window, screen and frame rate.", rHd, rFps},
        {"Graphics", "Quality of the 3D picture.", rPreset, rDefaults},
        {"Image", "Colors and effects on the finished picture.", rBrightness, rScanlines},
    };
    constexpr int kTabCount = 4;

    const Row kRows[kRowCount] = {
        {"Flight Model", "Arcade: quicker turns. Brake + throttle (AC: {!l1} + {!r1}): tight turn.", false},
        {"Controls", "", false}, // help: see rowHelp
        {"Mouse & Keyboard Layout", "Press {x} to see and change the keys.", true},
        {"Button Icons", "Which buttons the game shows. Automatic: those of what you used last.", false},

        {"HD Textures", "Press {x} to download or install the optional HD Texture Pack.", true},
        {"Display Mode", "Borderless uses the desktop resolution. Fullscreen sets the monitor's.", false},
        // (Window size is dimmed in fullscreen: borderless fullscreen always uses the desktop resolution.)
        {"Window Size", "Size of the game window.", false},
        {"Aspect Ratio", "16:9 widens the view in flight and the menus.", false},
        {"VSync", "Locks frames to your monitor's refresh rate.", false},
        {"Frame Rate", "Monitor: new frames show at the next refresh. 60 FPS cap: smoothest with G-SYNC.", false},
        {"Integer Scaling", "Sharpest scaling. May add borders.", false},
        {"FPS Counter", "Shows game speed (60 is full speed), window frame rate and slowest frame.", false},

        {"Preset", "Press {x} to apply a preset. The Gameplay and Display tabs are kept.", true},
        {"Renderer", "PC draws the game on your graphics card in high definition.", false},
        {"Resolution", "Internal resolution (PC renderer). 4x suits 1440p, 5x and 6x are for 4K.", false},
        {"Anti-Aliasing", "Smooths jagged edges (PC renderer).", false},
        {"FXAA", "Extra edge smoothing on the final picture.", false},
        {"Texture Filtering", "Anisotropic keeps distant ground and sea sharp.", false},
        {"Upscaling", "How the picture is scaled up to the window.", false},
        {"Restore Defaults", "Press {x} to reset Display, Graphics and Image. Gameplay is kept.", true},

        {"Brightness", "Picture brightness.", false},
        {"Contrast", "Picture contrast.", false},
        {"Saturation", "Color intensity.", false},
        {"Gamma", "Brightens or darkens mid tones.", false},
        {"Sharpening", "Restores detail lost when scaling up.", false},
        {"Bloom", "Glow around the sun, afterburners and explosions.", false},
        {"Vignette", "Darkens the corners of the picture.", false},
        {"Scanlines", "The look of an old TV.", false},
    };

    struct WindowSize
    {
        int w, h;
    };
    const WindowSize kWindowSizes[] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160},
                                       {960, 720},  {1280, 960}, {1440, 1080}, {1600, 1200}};
    constexpr int kWindowSizeCount = static_cast<int>(sizeof(kWindowSizes) / sizeof(kWindowSizes[0]));
    const char *const kPresetNames[] = {"PS2 Original", "PC Enhanced", "Cinematic", "Retro CRT"};

    const char *rowLabel(int r)
    {
        return r == rWindow && ps2xGraphics().displayMode == 2 ? "Screen Resolution" : kRows[r].label;
    }
    const char *rowHelp(int r)
    {
        if (r == rControls)
        {
            static const char *n[] = {"{!r1} {!l1} speed, {!l2} {!r2} yaw, {!x} gun, {!o} missile, {!s} target, {!t} weapon.",
                                      "{!r2} {!l2} speed, {!l1} {!r1} yaw, {!x} gun, {!o} missile, {!t} target, {!s} weapon.",
                                      "Mouse steers. {k:0} gun, {k:1} missile, {k:4} {k:5} speed, {k:6} {k:7} yaw."};
            return n[std::clamp(ps2xGraphics().controls, 0, 2)];
        }
        if (r == rWindow)
        {
            const int m = ps2xGraphics().displayMode;
            return m == 2 ? "Any but the desktop's own makes the monitor switch." : m == 1 ? "Borderless uses the desktop resolution."
                                                                          : "Size of the game window.";
        }
        return kRows[r].help;
    }

    // ---- drawing (window thread, into the game frame; coordinates in 640x448 game pixels) ----

    struct Fonts
    {
        Font label{}; // bold: row names, page title, pill text
        Font text{};  // regular: descriptions
        int px = 0;
        bool ok = false;
    } s_fonts;

    Font loadFirst(const char *const *files, int n, int px)
    {
        for (int i = 0; i < n; ++i)
            if (FileExists(files[i]))
            {
                Font f = LoadFontEx(files[i], px, nullptr, 0);
                if (IsFontValid(f) && f.texture.id != 0)
                {
                    GenTextureMipmaps(&f.texture);
                    SetTextureFilter(f.texture, TEXTURE_FILTER_TRILINEAR);
                    return f;
                }
            }
        return GetFontDefault();
    }

    void ensureFonts(int frameH)
    {
        // Glyphs at about the size they cover on screen at this internal resolution (re-made if it changes).
        const int px = std::clamp(static_cast<int>(28.0f * static_cast<float>(frameH) / 448.0f), 24, 160);
        if (s_fonts.ok && s_fonts.px == px)
            return;
        if (s_fonts.ok)
        {
            if (s_fonts.label.texture.id != GetFontDefault().texture.id)
                UnloadFont(s_fonts.label);
            if (s_fonts.text.texture.id != GetFontDefault().texture.id)
                UnloadFont(s_fonts.text);
        }
        static const char *bold[] = {"C:/Windows/Fonts/GOTHICB.TTF", "C:/Windows/Fonts/segoeuib.ttf",
                                     "C:/Windows/Fonts/arialbd.ttf"};
        static const char *regular[] = {"C:/Windows/Fonts/GOTHIC.TTF", "C:/Windows/Fonts/segoeui.ttf",
                                        "C:/Windows/Fonts/arial.ttf"};
        s_fonts.label = loadFirst(bold, 3, px);
        s_fonts.text = loadFirst(regular, 3, px);
        s_fonts.px = px;
        s_fonts.ok = true;
    }

    Color rgba(int r, int g, int b, float a) { return Color{(unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)std::clamp(a * 255.0f, 0.0f, 255.0f)}; }

    // Text with its baseline at y (Century Gothic: ascent is ~0.82 of the pixel size).
    void text(const Font &f, const char *s, float x, float baseline, float size, float spacing, Color c)
    {
        DrawTextEx(f, s, Vector2{x, baseline - 0.82f * size}, size, spacing, c);
    }

    // The game's description lettering is heavier than Century Gothic regular: draw it twice, a hair apart.
    void textMedium(const Font &f, const char *s, float x, float baseline, float size, float spacing, Color c)
    {
        text(f, s, x, baseline, size, spacing, c);
        text(f, s, x + 0.04f * size, baseline, size, spacing, c);
    }

    float textWidth(const Font &f, const char *s, float size, float spacing)
    {
        return MeasureTextEx(f, s, size, spacing).x;
    }

    // The game's double separator line: light over dark.
    void separator(float x0, float x1, float y, float a)
    {
        DrawRectangleRec(Rectangle{x0, y - 1.3f, x1 - x0, 1.3f}, rgba(16, 98, 214, 0.75f * a));
        DrawRectangleRec(Rectangle{x0, y, x1 - x0, 1.3f}, rgba(92, 186, 255, 0.85f * a));
    }

    constexpr float kLabelX = 91.0f;
    constexpr float kLabelSize = 22.5f;

    int s_tab = 0;
    int s_cursor = 0;       // a row of that tab
    bool s_onTabs = false;  // the cursor is on the tabs themselves
    int s_presetChoice = 1;
    long long s_flashMs = 0; // an action row was applied

    bool rowEnabled(int r)
    {
        const Ps2xGraphicsSettings &g = ps2xGraphics();
        switch (r)
        {
        case rScale:
        case rMsaa:
        case rTexFilter:
            return g.renderer == 1;
        case rWindow:
            return g.displayMode != 1; // borderless always uses the desktop resolution
        default:
            return true;
        }
    }

    int windowSizeIndex()
    {
        const Ps2xGraphicsSettings &g = ps2xGraphics();
        for (int i = 0; i < kWindowSizeCount; ++i)
            if (kWindowSizes[i].w == g.windowWidth && kWindowSizes[i].h == g.windowHeight)
                return i;
        return -1;
    }

    std::string pct(float v) { return std::to_string(static_cast<int>(std::lround(v * 100.0f))) + "%"; }

    // The HD textures in one word, for the pill.
    std::string hdShort()
    {
        const hdpack::Status s = hdpack::status();
        switch (s.state)
        {
        case hdpack::State::notInstalled: return "Not installed";
        case hdpack::State::updateAvailable: return "Update";
        case hdpack::State::incomplete: return "Not complete";
        case hdpack::State::installed: return "Installed";
        case hdpack::State::restartNeeded: return "Restart needed";
        case hdpack::State::failed: return "Failed";
        default: return s.total || s.from > 0.0f ? std::to_string(static_cast<int>(s.part() * 100.0f)) + "%" : "Working";
        }
    }

    std::string valueText(int r)
    {
        const Ps2xGraphicsSettings &g = ps2xGraphics();
        char b[48];
        switch (r)
        {
        case rPreset: return kPresetNames[s_presetChoice];
        case rRenderer: return g.renderer == 1 ? "PC (HD)" : "PS2 Original";
        case rScale:
            std::snprintf(b, sizeof(b), "%dx (%dp)", g.renderScale, 448 * g.renderScale);
            return b;
        case rMsaa: return g.msaa >= 2 ? std::to_string(g.msaa) + "x MSAA" : "Off";
        case rTexFilter:
        {
            static const char *n[] = {"PS2", "Trilinear", "Anisotropic"};
            return n[std::clamp(g.texFilter, 0, 2)];
        }
        case rAspect:
        {
            static const char *n[] = {"4:3", "16:9", "Stretch", "Raw Pixels"};
            return n[std::clamp(g.aspect, 0, 3)];
        }
        case rDisplay:
        {
            static const char *n[] = {"Windowed", "Borderless", "Fullscreen"};
            return n[std::clamp(g.displayMode, 0, 2)];
        }
        case rWindow:
            if (g.displayMode == 2)
            {
                const Ps2xScreenMode m = ps2xFullscreenSize();
                std::snprintf(b, sizeof(b), "%d x %d", m.w, m.h);
            }
            else
                std::snprintf(b, sizeof(b), "%d x %d", g.windowWidth, g.windowHeight);
            return b;
        case rFlight: return g.flightModel == 1 ? "Arcade" : "Original";
        case rControls:
        {
            static const char *n[] = {"Original", "AC Controls", "Mouse & Keyboard"};
            return n[std::clamp(g.controls, 0, 2)];
        }
        case rKeys: return "Change";
        case rButtons:
        {
            static const char *n[] = {"Automatic", "Xbox", "PlayStation", "Keyboard"};
            return n[std::clamp(g.buttons, 0, 3)];
        }
        case rVsync: return g.vsync ? "On" : "Off";
        case rFrameRate: return g.frameRate == 1 ? "60 FPS Cap" : "Monitor";
        case rFps: return g.fpsCounter ? "On" : "Off";
        case rHd: return hdShort();
        case rUpscale:
        {
            static const char *n[] = {"Nearest", "Bilinear", "Bicubic", "Sharp Bilinear"};
            return n[std::clamp(g.upscaler, 0, 3)];
        }
        case rInteger: return g.integerScale ? "On" : "Off";
        case rFxaa: return g.fxaa ? "On" : "Off";
        case rSharpen: return pct(g.sharpen);
        case rBloom: return pct(g.bloom);
        case rBrightness:
        {
            const int v = static_cast<int>(std::lround(g.brightness * 100.0f));
            std::snprintf(b, sizeof(b), "%s%d", v > 0 ? "+" : "", v);
            return b;
        }
        case rContrast: return pct(g.contrast);
        case rSaturation: return pct(g.saturation);
        case rGamma:
            std::snprintf(b, sizeof(b), "%.2f", g.gamma);
            return b;
        case rScanlines: return pct(g.scanlines);
        case rVignette: return pct(g.vignette);
        case rDefaults: return "Restore";
        }
        return "";
    }

    float stepF(float v, int dir, float step, float mn, float mx)
    {
        const float n = std::round((v + dir * step) / step) * step;
        return std::clamp(n, mn, mx);
    }

    int cycle(int v, int dir, int n) { return ((v + dir) % n + n) % n; }

    // Changes the value of row r by one step (dir -1 / +1). Returns true when something changed.
    bool changeValue(int r, int dir)
    {
        Ps2xGraphicsSettings &g = ps2xGraphics();
        const Ps2xGraphicsSettings before = g;
        switch (r)
        {
        case rPreset: s_presetChoice = cycle(s_presetChoice, dir, 4); return true;
        case rRenderer: g.renderer = g.renderer == 1 ? 0 : 1; break;
        case rScale: g.renderScale = std::clamp(g.renderScale + dir, 1, 6); break;
        case rMsaa:
        {
            static const int steps[] = {1, 2, 4, 8};
            int i = g.msaa >= 8 ? 3 : g.msaa >= 4 ? 2 : g.msaa >= 2 ? 1 : 0;
            g.msaa = steps[std::clamp(i + dir, 0, 3)];
            break;
        }
        case rTexFilter: g.texFilter = std::clamp(g.texFilter + dir, 0, 2); break;
        case rAspect: g.aspect = cycle(g.aspect, dir, 4); break;
        case rDisplay:
            g.displayMode = cycle(g.displayMode, dir, 3);
            ps2xGraphicsApplyWindow();
            break;
        case rWindow:
            if (g.displayMode == 2)
            {
                const std::vector<Ps2xScreenMode> &modes = ps2xScreenModes();
                const Ps2xScreenMode cur = ps2xFullscreenSize();
                int i = -1;
                for (int k = 0; k < static_cast<int>(modes.size()); ++k)
                    if (modes[k].w == cur.w && modes[k].h == cur.h)
                        i = k;
                const int n = static_cast<int>(modes.size());
                i = i < 0 ? n - 1 : std::clamp(i + dir, 0, n - 1);
                g.fullscreenWidth = modes[i].w;
                g.fullscreenHeight = modes[i].h;
                ps2xGraphicsApplyWindow();
                break;
            }
        {
            const int i = windowSizeIndex();
            const int n = i < 0 ? (dir > 0 ? 0 : kWindowSizeCount - 1) : cycle(i, dir, kWindowSizeCount);
            g.windowWidth = kWindowSizes[n].w;
            g.windowHeight = kWindowSizes[n].h;
            ps2xGraphicsApplyWindow();
            break;
        }
        case rFlight: g.flightModel = 1 - g.flightModel; break;
        case rControls: g.controls = cycle(g.controls, dir, 3); break;
        case rButtons: g.buttons = cycle(g.buttons, dir, 4); break;
        case rVsync:
            g.vsync = !g.vsync;
            ps2xGraphicsApplyWindow();
            break;
        case rFrameRate:
            g.frameRate = 1 - g.frameRate;
            ps2xGraphicsApplyWindow();
            break;
        case rUpscale: g.upscaler = cycle(g.upscaler, dir, 4); break;
        case rInteger: g.integerScale = !g.integerScale; break;
        case rFps: g.fpsCounter = !g.fpsCounter; break;
        case rFxaa: g.fxaa = !g.fxaa; break;
        case rSharpen: g.sharpen = stepF(g.sharpen, dir, 0.05f, 0.0f, 1.0f); break;
        case rBloom: g.bloom = stepF(g.bloom, dir, 0.05f, 0.0f, 1.0f); break;
        case rBrightness: g.brightness = stepF(g.brightness, dir, 0.05f, -0.5f, 0.5f); break;
        case rContrast: g.contrast = stepF(g.contrast, dir, 0.05f, 0.5f, 1.5f); break;
        case rSaturation: g.saturation = stepF(g.saturation, dir, 0.05f, 0.0f, 2.0f); break;
        case rGamma: g.gamma = stepF(g.gamma, dir, 0.05f, 0.5f, 2.0f); break;
        case rScanlines: g.scanlines = stepF(g.scanlines, dir, 0.05f, 0.0f, 1.0f); break;
        case rVignette: g.vignette = stepF(g.vignette, dir, 0.05f, 0.0f, 1.0f); break;
        default: return false;
        }
        if (std::memcmp(&before, &g, sizeof(g)) == 0)
            return false;
        ls_gfx::changed();
        return true;
    }

#include "ps2_options_keys.inl"
#include "ps2_options_textures.inl"

    bool confirmRow(int r)
    {
        Ps2xGraphicsSettings &g = ps2xGraphics();
        if (r == rPreset)
        {
            ls_gfx::applyPreset(s_presetChoice);
            s_flashMs = ls_dev::nowMs();
            return true;
        }
        if (r == rKeys)
        {
            s_keyCursor = 0;
            s_pageInside.store(true);
            s_page.store(1);
            return true;
        }
        if (r == rHd)
        {
            openTextures();
            s_pageInside.store(true);
            s_page.store(2);
            return true;
        }
        if (r == rDefaults)
        {
            const Ps2xGraphicsSettings was = g;
            const int flight = g.flightModel, controls = g.controls;
            const Ps2xArcadeTuning arcade = g.arcade;
            g = ps2xGraphicsDefaults();
            g.flightModel = flight;
            g.controls = controls;
            g.buttons = was.buttons;
            std::copy(&was.keys[0][0], &was.keys[0][0] + kActCount * 2, &g.keys[0][0]);
            g.arcade = arcade;
            ps2xGraphicsApplyWindow();
            ls_gfx::changed();
            s_flashMs = ls_dev::nowMs();
            return true;
        }
        if (kRows[r].action)
            return false;
        return changeValue(r, +1); // X on a value row steps it forward, like right
    }

    // Up and down through the rows of the tab and, between its last and its first, the tabs themselves.
    void moveCursor(int dir)
    {
        const Tab &t = kTabs[s_tab];
        int c = s_onTabs ? (dir > 0 ? t.first - 1 : t.last + 1) : s_cursor;
        do
            c += dir;
        while (c >= t.first && c <= t.last && !rowEnabled(c));
        s_onTabs = c < t.first || c > t.last;
        if (!s_onTabs)
            s_cursor = c;
    }

    void openTab(int tab)
    {
        s_tab = cycle(tab, 0, kTabCount);
        s_cursor = kTabs[s_tab].first;
    }

    bool pageOpen() { return (s_mode.load() == kPage && listLive()) || (s_pausePage.load() && pauseLive()); }

    void processEvents()
    {
        if (s_openReq.exchange(false))
        {
            openTab(0);
            s_onTabs = false;
            s_keyCursor = 0;
            s_keyNote.clear();
        }
        std::vector<uint16_t> ev;
        {
            std::lock_guard<std::mutex> lock(s_eventMutex);
            ev.swap(s_events);
        }
        const bool keys = pageOpen() && s_page.load() == 1;
        const bool listening = s_listen != 0;
        bool cancel = false;
        for (uint16_t b : ev)
            cancel = cancel || (b & kCancel);
        keysListen(keys, cancel);
        if (!pageOpen())
            return;
        if (keys)
        {
            for (uint16_t b : ev)
                if (!listening && s_listen == 0 && !(b & kCancel) && keysEvent(b))
                    s_soundReq.store(true);
            return;
        }
        if (s_page.load() == 2)
        {
            for (uint16_t b : ev)
                if (!(b & kCancel) && texturesEvent(b))
                    s_soundReq.store(true);
            return;
        }
        if (!s_onTabs && !rowEnabled(s_cursor))
            moveCursor(+1);
        for (uint16_t b : ev)
        {
            bool sound = false;
            const int before = s_onTabs ? -1 : s_cursor;
            if (b & (kTabBack | kTabNext))
            {
                openTab(s_tab + (b & kTabNext ? 1 : -1));
                s_soundReq.store(true);
                continue;
            }
            if (b & kUp)
                moveCursor(-1);
            else if (b & kDown)
                moveCursor(+1);
            sound |= (s_onTabs ? -1 : s_cursor) != before;
            if (s_onTabs)
            {
                if (b & (kLeft | kRight))
                    openTab(s_tab + (b & kRight ? 1 : -1)), sound = true;
                else if (b & kConfirm)
                    moveCursor(+1), sound = true;
            }
            else if (b & kLeft)
                sound |= changeValue(s_cursor, -1);
            else if (b & kRight)
                sound |= changeValue(s_cursor, +1);
            else if (b & kConfirm)
                sound |= confirmRow(s_cursor);
            if (sound)
                s_soundReq.store(true);
        }
    }

    // Row label in the list (bold, like "sound volume"): dim when not selected, white when selected.
    // The game keeps "effect" in the same slot whether one of its rows is expanded or none is (with none,
    // every row drops by one bar height), so our row always sits one slot below it.
    constexpr float kRowBaseline = 247.0f;   // our row's label baseline
    constexpr float kSeparatorAbove = 27.2f;  // the separator between "effect" and our row, above our baseline

    void drawListRow(float baseline, const char *name, const char *what, bool selected, float a)
    {
        const Font &lf = s_fonts.label;
        separator(67.0f, 601.0f, baseline - kSeparatorAbove, a);
        if (!selected)
        {
            // Unselected labels are pale, like the game's.
            text(lf, name, kLabelX, baseline, kLabelSize, 0.4f, rgba(255, 255, 255, 0.5f * a));
            return;
        }
        text(lf, name, kLabelX, baseline, kLabelSize, 0.4f, rgba(255, 255, 255, a));
        // The description bar below a selected row ("Controller Settings").
        const Rectangle bar{74.0f, baseline + 4.0f, 508.0f, 33.0f};
        DrawRectangleRounded(bar, 0.42f, 10, rgba(13, 112, 232, 0.96f * a));
        DrawRectangleRounded(Rectangle{bar.x, bar.y, bar.width, 3.0f}, 1.0f, 4, rgba(6, 70, 150, 0.85f * a));
        DrawRectangleRounded(Rectangle{bar.x + 2.0f, bar.y + bar.height - 2.2f, bar.width - 4.0f, 2.2f}, 1.0f, 4,
                             rgba(60, 150, 250, 0.7f * a));
        textMedium(s_fonts.text, what, 107.0f, bar.y + 22.2f, 20.5f, 1.6f, rgba(255, 255, 255, a));
    }

    void drawPill(const Rectangle &r, const char *s, bool selected, bool enabled, bool arrows, float a)
    {
        const float ea = enabled ? a : 0.45f * a;
        DrawRectangleRounded(r, 0.5f, 10, rgba(80, 148, 240, ea));
        DrawRectangleRounded(Rectangle{r.x + 2.0f, r.y + r.height * 0.55f, r.width - 4.0f, r.height * 0.42f}, 0.5f, 8,
                             rgba(104, 168, 252, 0.8f * ea));
        DrawRectangleRoundedLinesEx(r, 0.5f, 10, 0.9f, rgba(40, 92, 180, 0.9f * ea));
        const float size = 15.5f;
        const float w = textWidth(s_fonts.label, s, size, 0.3f);
        text(s_fonts.label, s, r.x + (r.width - w) * 0.5f, r.y + r.height * 0.5f + 5.2f, size, 0.3f,
             rgba(22, 24, 34, enabled ? a : 0.6f * a));
        if (selected)
        {
            DrawRectangleRoundedLinesEx(Rectangle{r.x - 1.2f, r.y - 1.2f, r.width + 2.4f, r.height + 2.4f}, 0.55f, 10,
                                        2.4f, rgba(255, 255, 255, a));
            if (!arrows)
                return;
            const float cy = r.y + r.height * 0.5f;
            const Color ac = rgba(22, 24, 34, 0.85f * a);
            DrawTriangle(Vector2{r.x + 6.0f, cy}, Vector2{r.x + 11.0f, cy + 4.5f}, Vector2{r.x + 11.0f, cy - 4.5f}, ac);
            DrawTriangle(Vector2{r.x + r.width - 6.0f, cy}, Vector2{r.x + r.width - 11.0f, cy - 4.5f},
                         Vector2{r.x + r.width - 11.0f, cy + 4.5f}, ac);
        }
    }

    void drawPage(const Texture2D &frame, int frameW, int frameH, float a)
    {
        (void)frame;
        (void)frameW;
        (void)frameH;
        if (s_page.load() == 1)
        {
            drawKeysPage(a);
            return;
        }
        if (s_page.load() == 2)
        {
            drawTexturesPage(a);
            return;
        }
        text(s_fonts.label, "Living Lethal Skies Options", kLabelX, 52.7f, kLabelSize, 0.4f, rgba(255, 255, 255, a));

        // Panel, like the "screen" page's, a little wider so it also covers the game's collapsed list
        // (whose rows all sit below y 61 while our page is open).
        constexpr int kLines = 8; // the longest tab
        constexpr float kRowH = 29.0f, kTop = 101.0f;
        const Rectangle panel{64.0f, 61.0f, 540.0f, 311.0f};
        drawPanel(panel, a);

        // The tabs: orange where one is, like the game's own; L1 and R1 at the ends.
        {
            const float middle = 80.5f, w = 114.0f, x0 = 334.0f - 2.0f * w;
            const float l1 = drawSigned(s_fonts.label, "{l1}", 0.0f, 0.0f, 12.5f, 0.0f, WHITE, false);
            drawSigned(s_fonts.label, "{l1}", 91.0f - l1 * 0.5f, middle + 4.1f, 12.5f, 0.0f, rgba(255, 255, 255, a));
            const float r1 = drawSigned(s_fonts.label, "{r1}", 0.0f, 0.0f, 12.5f, 0.0f, WHITE, false);
            drawSigned(s_fonts.label, "{r1}", 577.0f - r1 * 0.5f, middle + 4.1f, 12.5f, 0.0f, rgba(255, 255, 255, a));
            for (int i = 0; i < kTabCount; ++i)
            {
                const Rectangle r{x0 + w * i + 2.0f, middle - 12.0f, w - 4.0f, 24.0f};
                const bool here = i == s_tab;
                DrawRectangleRounded(r, 0.4f, 10, here ? rgba(226, 146, 32, a) : rgba(6, 74, 170, 0.75f * a));
                if (here && s_onTabs)
                    DrawRectangleRoundedLinesEx(Rectangle{r.x - 1.0f, r.y - 1.0f, r.width + 2.0f, r.height + 2.0f}, 0.45f, 10, 2.2f, rgba(255, 255, 255, a));
                const float tw = textWidth(s_fonts.label, kTabs[i].name, 15.5f, 0.3f);
                text(s_fonts.label, kTabs[i].name, r.x + (r.width - tw) * 0.5f, middle + 5.3f, 15.5f, 0.3f, rgba(255, 255, 255, (here ? 1.0f : 0.72f) * a));
            }
        }

        const Tab &tab = kTabs[s_tab];
        separator(78.0f, 590.0f, kTop - 2.0f, 0.8f * a);
        for (int r = tab.first; r <= tab.last; ++r)
        {
            const float y = kTop + static_cast<float>(r - tab.first) * kRowH;
            const bool sel = r == s_cursor && !s_onTabs;
            const bool en = rowEnabled(r);
            if (r > tab.first)
                separator(78.0f, 590.0f, y, 0.8f * a);
            const float la = en ? (sel ? 1.0f : 0.82f) : 0.38f;
            textMedium(s_fonts.text, rowLabel(r), 95.0f, y + kRowH * 0.5f + 5.6f, 17.0f, 1.1f, rgba(255, 255, 255, la * a));
            std::string v = valueText(r);
            if (kRows[r].action && sel && ls_dev::nowMs() - s_flashMs < 900)
                v = r == rDefaults ? "Done" : "Applied";
            drawPill(Rectangle{414.0f, y + 4.5f, 172.0f, kRowH - 9.0f}, v.c_str(), sel, en, r != rKeys && r != rDefaults && r != rHd, a); // those are buttons: nothing to choose with left and right
        }

        // Help for the selected row.
        const float bottom = kTop + kLines * kRowH;
        separator(78.0f, 590.0f, bottom + 5.0f, 0.8f * a);
        drawSigned(s_fonts.text, s_onTabs ? tab.help : rowHelp(s_cursor), 95.0f, bottom + 24.0f, 13.5f, 0.9f, rgba(205, 236, 255, 0.9f * a));
    }

    long long s_lastDrawMs = 0;
    float s_pageAlpha = 0.0f;

    // The options over the in-flight pause menu: the pause screen dims behind it.
    // In widescreen the frame is stretched to 16:9 later; the game's flat pictures are squeezed by 3/4, so ours are too.
    void keepShape()
    {
        if (!g_ps2xWidescreenActive.load(std::memory_order_relaxed) &&
            !(g_ps2xWidescreenWanted.load(std::memory_order_relaxed) && g_ps2xHwRenderer.load(std::memory_order_relaxed) == 1))
            return;
        rlTranslatef(320.0f, 0.0f, 0.0f);
        rlScalef(0.75f, 1.0f, 1.0f);
        rlTranslatef(-320.0f, 0.0f, 0.0f);
    }

    void drawPausePage(long long now, const Rectangle &target)
    {
        const bool open = s_pausePage.load() && pauseLive();
        const float dt = std::clamp((now - s_lastDrawMs) / 1000.0f, 0.0f, 0.1f);
        s_lastDrawMs = now;
        s_pageAlpha += ((open ? 1.0f : 0.0f) - s_pageAlpha) * std::min(1.0f, dt * 18.0f);
        if (!open && s_pageAlpha < 0.01f)
        {
            s_pageAlpha = 0.0f;
            return;
        }
        if (!pauseLive())
        {
            s_pageAlpha = 0.0f;
            return;
        }
        ensureFonts(static_cast<int>(target.height));
        const float a = s_pageAlpha;
        rlDrawRenderBatchActive();
        rlPushMatrix();
        rlTranslatef(target.x, target.y, 0.0f);
        rlScalef(target.width / 640.0f, target.height / 448.0f, 1.0f);
        DrawRectangleRec(Rectangle{0.0f, 0.0f, 640.0f, 448.0f}, rgba(0, 6, 20, 0.6f * a));
        keepShape();
        drawPage(Texture2D{}, 0, 0, a);
        drawLegend(a);
        rlDrawRenderBatchActive();
        rlPopMatrix();
    }

    // ---- Credits: hold a button to skip them ----
    // The game asks once per picture whether to leave the credits (DualStaffRollSkipChk_func 0x263870, answer in the byte at +0xA0), and lets a button do it
    // only when they have been seen before. Here: any of the four action buttons or START, held for 1.3 s, always. A short press only shows how.
    constexpr uint32_t kFnCreditsSkip = 0x263870u;
    std::atomic<long long> s_creditsMs{0}; // when the game last asked
    std::atomic<bool> s_creditsSkip{false};

    void hookCreditsSkip(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
    {
        const long long now = ls_dev::nowMs();
        if (now - s_creditsMs.exchange(now) > 1000)
            s_creditsSkip.store(false); // they have just begun
        rdram[(getRegU32(ctx, 4) + 0xA0u) & 0x1FFFFFFu] = s_creditsSkip.load() ? 1 : 0;
        ctx->pc = getRegU32(ctx, 31);
    }

    void drawCreditsSkip(long long now, const Rectangle &target)
    {
        static float held = 0.0f, shown = 0.0f, done = 0.0f; // 0..1: the ring, the whole sign, the flash at the end
        static long long last = 0, pressedMs = 0;
        static bool released = false;
        const bool on = now - s_creditsMs.load() < 300;
        const float dt = std::clamp((now - last) / 1000.0f, 0.0f, 0.05f);
        if (now - last > 1000) // the first picture: a button still down from the film before does not count
            held = shown = done = 0.0f, released = false, pressedMs = 0;
        if (!on && shown <= 0.0f)
            return;
        last = now;
        const bool down = on && (static_cast<uint16_t>(~ps2xPad0Buttons()) & 0xF008u) != 0u;
        released = released || !down;
        const bool holding = down && released && !s_creditsSkip.load();
        if (holding)
            pressedMs = now;
        held = s_creditsSkip.load() ? 1.0f : std::clamp(held + (holding ? dt / 1.3f : -dt * 2.5f), 0.0f, 1.0f);
        if (held >= 1.0f)
            s_creditsSkip.store(true), done = std::min(1.0f, done + dt * 2.2f);
        const bool wanted = on && done < 1.0f && (holding || held > 0.0f || (pressedMs != 0 && now - pressedMs < 1400));
        shown = std::clamp(shown + (wanted ? dt * 7.0f : -dt * 3.5f), 0.0f, 1.0f);
        if (shown <= 0.0f)
            return;

        ensureFonts(static_cast<int>(target.height));
        const float a = shown * shown * (3.0f - 2.0f * shown), k = target.height / 448.0f; // everything in 448ths of the height, so the ring stays round
        const auto smooth = [](float v) { return v * v * (3.0f - 2.0f * v); };
        const float x = target.width / k - 46.0f + (1.0f - a) * 10.0f, y = 448.0f - 44.0f, r = 15.0f + 1.2f * smooth(held);
        rlDrawRenderBatchActive();
        rlPushMatrix();
        rlTranslatef(target.x, target.y, 0.0f);
        rlScalef(k, k, 1.0f);
        const Vector2 c{x, y};
        const int round = 96;
        DrawCircleGradient(static_cast<int>(x), static_cast<int>(y), r * 2.3f, rgba(30, 120, 240, (0.10f + 0.28f * held) * a), rgba(30, 120, 240, 0.0f));
        DrawCircleSector(c, r - 1.2f, 0.0f, 360.0f, round, rgba(6, 20, 48, 0.82f * a));
        DrawRing(c, r - 1.2f, r + 1.2f, 0.0f, 360.0f, round, rgba(120, 160, 210, 0.35f * a));
        if (held > 0.0f)
        {
            const float to = -90.0f + 360.0f * held, w = to * 0.01745329f;
            DrawRing(c, r - 2.6f, r + 2.6f, -90.0f, to, round, rgba(60, 150, 255, 0.28f * a)); // its glow
            DrawRing(c, r - 1.4f, r + 1.4f, -90.0f, to, round, rgba(120, 205, 255, a));
            DrawCircleSector(Vector2{x + std::cos(w) * r, y + std::sin(w) * r}, 2.3f, 0.0f, 360.0f, 24, rgba(235, 248, 255, a));
        }
        if (done > 0.0f) // full: a ring runs outward
            DrawRing(c, r + 14.0f * smooth(done), r + 14.0f * smooth(done) + 1.6f, 0.0f, 360.0f, round, rgba(150, 215, 255, (1.0f - done) * a));
        // The sign in the middle: two arrows and a bar
        const Color ink = rgba(240, 248, 255, (0.75f + 0.25f * held) * a);
        for (const float ax : {-6.2f, -0.6f})
            DrawTriangle(Vector2{x + ax, y - 4.6f}, Vector2{x + ax, y + 4.6f}, Vector2{x + ax + 5.6f, y}, ink);
        DrawRectangleRec(Rectangle{x + 5.2f, y - 4.6f, 1.7f, 9.2f}, ink);
        const char *say = held >= 1.0f ? "Skipping" : "Hold {x} to skip";
        const float size = 15.0f, w = drawSigned(s_fonts.label, say, 0.0f, 0.0f, size, 0.4f, WHITE, false);
        drawSigned(s_fonts.label, say, x - r - 11.0f - w + 0.7f, y + 5.9f, size, 0.4f, rgba(0, 0, 0, 0.7f * a));
        drawSigned(s_fonts.label, say, x - r - 11.0f - w, y + 5.2f, size, 0.4f, rgba(235, 245, 255, a));
        rlDrawRenderBatchActive();
        rlPopMatrix();
    }

    // QUIT GAME on the title, under the game's rows (30.6 lines each, the first from 290.6 on) and in its lettering (textures/make_signs.py).
    void drawTitleRow(long long now, const Rectangle &target)
    {
        const long long seen = s_titleMs.load();
        // How long the game's rows still stand after a choice, and how long they fade: NEW, LOAD, CONTINUE (its glow turns gold first).
        static constexpr int kStay[3] = {40, 60, 320}, kFade[3] = {310, 260, 290};
        const int chosen = std::clamp(s_titleSel.load(), 0, 2);
        if (seen == 0 || now - seen > kStay[chosen] + kFade[chosen])
            return;
        static Texture2D words{};
        if (words.id == 0)
        {
            words = LoadTexture(ps2x_places::art("signs/quit.png").c_str());
            GenTextureMipmaps(&words);
            SetTextureFilter(words, TEXTURE_FILTER_TRILINEAR);
        }
        // As the game's rows: the word fades in within fourteen frames while a short piece of the line slides to its place from the left, then the line is whole.
        const float come = std::clamp((s_titleStep.load() - 3.6f) / 14.0f, 0.0f, 1.0f), a = come * std::clamp(1.0f - static_cast<float>(now - seen - kStay[chosen]) / kFade[chosen], 0.0f, 1.0f); // and out with the picture
        const int row = s_titleRows.load();
        const float y = 290.6f + 30.65f * row;
        rlDrawRenderBatchActive();
        rlPushMatrix();
        rlTranslatef(target.x, target.y, 0.0f);
        rlScalef(target.width / 640.0f, target.height / 448.0f, 1.0f);
        keepShape();
        constexpr float x = 242.0f, right = 748.0f; // to the edge of a wide picture
        if (s_titleSel.load() >= row)
        {
            // The glow grows from nothing to white in 26 frames, over and over; a new cursor begins in the middle.
            const float glow = std::min(1.0f, static_cast<float>((13 + s_titleGlow.load()) % 26) * 5.0f / 128.0f);
            const Color l = rgba(255, 255, 255, glow), r = rgba(255, 255, 255, 0.0f);
            DrawRectangleGradientEx(Rectangle{x, y + 0.7f, right - x, 29.6f}, l, l, r, r);
        }
        if (come >= 1.0f)
            DrawRectangleRec(Rectangle{x, y + 30.0f, right - x, 1.4f}, rgba(255, 255, 255, a));
        else
            DrawRectangleRec(Rectangle{x - 610.0f * (1.0f - come), y + 30.0f, 396.0f, 1.4f}, rgba(255, 255, 255, a));
        DrawTexturePro(words, Rectangle{0, 0, static_cast<float>(words.width), static_cast<float>(words.height)},
                       Rectangle{259.4f, y + 6.6f, words.width * 0.2395f, words.height * 0.2193f}, Vector2{0, 0}, 0.0f, rgba(255, 255, 255, a));
        rlDrawRenderBatchActive();
        rlPopMatrix();
    }

    void drawQuitFade(const Rectangle &target)
    {
        if (!quitting())
            return;
        const long long t = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() - g_ps2xQuitMs.load();
        DrawRectangleRec(target, rgba(0, 0, 0, std::clamp(t / 330.0f, 0.0f, 1.0f)));
        rlDrawRenderBatchActive();
    }

    void drawOverlay(const Texture2D &frame, int frameW, int frameH, const Rectangle &target)
    {
        processEvents();
        const long long now = ls_dev::nowMs();
        drawCreditsSkip(now, target);
        if (!listLive())
        {
            drawTitleRow(now, target);
            drawPausePage(now, target);
            drawQuitFade(target);
            return;
        }
        ensureFonts(static_cast<int>(target.height));
        const float dt = std::clamp((now - s_lastDrawMs) / 1000.0f, 0.0f, 0.1f);
        s_lastDrawMs = now;

        const int mode = s_mode.load();
        // Our row fades in with the list, and out when the game leaves it.
        const long long since = now - s_enterMs.load();
        float a = std::clamp((since - 380) / 220.0f, 0.0f, 1.0f);
        const long long leave = s_leaveMs.load();
        if (leave && leave >= s_enterMs.load())
            a *= std::clamp(1.0f - (now - leave) / 160.0f, 0.0f, 1.0f);
        if (a <= 0.0f)
            return;

        rlDrawRenderBatchActive();
        rlPushMatrix();
        rlTranslatef(target.x, target.y, 0.0f);
        rlScalef(target.width / 640.0f, target.height / 448.0f, 1.0f);
        keepShape();

        const float pageTarget = mode == kPage ? 1.0f : 0.0f;
        s_pageAlpha += (pageTarget - s_pageAlpha) * std::min(1.0f, dt * 18.0f);
        if (std::fabs(s_pageAlpha - pageTarget) < 0.01f)
            s_pageAlpha = pageTarget;

        if (s_pageAlpha < 1.0f)
        {
            drawListRow(kRowBaseline, "Living Lethal Skies Options", "Gameplay, Display, Graphics and Image", mode != kGame, a * (1.0f - s_pageAlpha));
        }
        if (s_pageAlpha > 0.0f)
            drawPage(frame, frameW, frameH, a * s_pageAlpha);

        rlDrawRenderBatchActive();
        rlPopMatrix();
    }
}

namespace ls_optgfx
{
    // presentGameFrame (ps2_present.inl) calls this while the game frame is in its first render target.
    void registerOverlay() { g_ps2xOptionsOverlay = &drawOverlay; }
}

PS2_REGISTER_GAME_OVERRIDE("Lethal Skies options graphics page", "SLUS_203.86", 0, 0, ls_optgfx::apply)
