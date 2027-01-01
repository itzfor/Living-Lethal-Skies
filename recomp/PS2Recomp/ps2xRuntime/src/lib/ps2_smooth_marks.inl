// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Smooth target marks. The game places the squares, X marks, lock marks, names and distances of targets on whole PS2
// pixels, and drops the rest. Drawn several times larger that made them hop around their target. The functions below add
// the dropped part back to what those calls drew. Nothing but the picture changes. Included by ps2_debug_panel.cpp.
namespace ls_marks
{
    using ls_dev::rd32;
    constexpr uint32_t kGp = 0x49EC70u;
    constexpr uint32_t aListEnd = kGp - 0x65D4u; // where the next drawing packet goes
    constexpr uint32_t fnProject = 0x001037A0u;  // RotTransPers: a0 = screen position (1/16 pixel) of the point a3
    constexpr uint32_t fnBoxLine = 0x00109160u, fnLine = 0x0014BB58u, fnPrintMid = 0x0018C6C8u, fnString2 = 0x0014D030u;
    // Depth (24 bits) that tells the PC renderer to draw a sprite at its exact place, not on whole PS2 pixels
    // (kSmoothSpriteZ in gs_hw_renderer.inl).
    constexpr uint32_t kSmoothSpriteZ = 0xFFFFFBu;

    PS2Runtime::RecompiledFunction s_project = nullptr, s_boxLine = nullptr, s_line = nullptr, s_printMid = nullptr, s_string2 = nullptr;
    int s_x = 0, s_y = 0;        // last projected position, 1/16 pixel
    uint32_t s_from = 0;         // who asked for it
    int s_lockX = 0, s_lockY = 0; // what the lock mark lost

    void hookProject(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t out = GPR_U32(ctx, 4), ra = GPR_U32(ctx, 31);
        s_project(rdram, ctx, rt);
        s_x = static_cast<int>(rd32(rdram, out));
        s_y = static_cast<int>(rd32(rdram, out + 4u));
        s_from = ra;
    }

    // Moves every vertex in the packets from begin to end by (dx, dy) sixteenths of a pixel; sprites get the smooth depth.
    void movePackets(uint8_t *rdram, uint32_t begin, uint32_t end, int dx, int dy)
    {
        if (end <= begin || end - begin > 0x4000u)
            return;
        bool sprite = false;
        for (uint32_t at = begin; at + 16u <= end;)
        {
            const uint32_t lo = rd32(rdram, at), hi = rd32(rdram, at + 4u);
            const uint32_t loops = lo & 0x7FFFu, format = (hi >> 26u) & 3u;
            const uint32_t count = ((hi >> 28u) & 15u) ? (hi >> 28u) & 15u : 16u;
            if (hi & 0x4000u) // PRE: this tag sets the primitive
                sprite = ((hi >> 15u) & 7u) == 6u;
            const uint64_t regs = rd32(rdram, at + 8u) | (static_cast<uint64_t>(rd32(rdram, at + 12u)) << 32u);
            at += 16u;
            if (format != 0u || at + loops * count * 16u > end)
                return; // not a form these functions write
            for (uint32_t i = 0; i < loops * count; ++i, at += 16u)
            {
                const uint32_t reg = static_cast<uint32_t>(regs >> ((i % count) * 4u)) & 15u;
                if (reg == 0u)
                    sprite = (rd32(rdram, at) & 7u) == 6u;
                if (reg == 14u && (rd32(rdram, at + 8u) & 0xFFu) == 0u) // A+D, PRIM
                    sprite = (rd32(rdram, at) & 7u) == 6u;
                if (reg != 4u)
                    continue; // XYZF2 only
                ls_dev::wr32(rdram, at, rd32(rdram, at) + dx);
                ls_dev::wr32(rdram, at + 4u, rd32(rdram, at + 4u) + dy);
                if (sprite)
                    ls_dev::wr32(rdram, at + 8u, kSmoothSpriteZ << 4u);
            }
        }
    }

    const bool s_rough = std::getenv("PS2X_ROUGH_MARKS") != nullptr; // as the game draws them, to compare
    // Where the first corner is in what a call draws: after tag and colour, or in a text after its texture and first letter.
    uint32_t firstCorner(uint32_t ra) { return ra == 0x18AED0u || ra == 0x18AF10u || ra == 0x18AF58u || ra == 0x12E0F4u ? 0x50u : 0x20u; }

    // Calls the game's function, then moves what it drew.
    void drawMoved(PS2Runtime::RecompiledFunction original, uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, int dx, int dy)
    {
        const uint32_t ra = GPR_U32(ctx, 31), begin = rd32(rdram, aListEnd);
        original(rdram, ctx, rt);
        const uint32_t end = rd32(rdram, aListEnd);
        if (ctx->pc == ra && !s_rough) // else the runtime paused it halfway: leave this one as it is
            movePackets(rdram, begin, end, dx, dy);
        // PS2X_BOX_LOG=1: the first corner drawn, and the target's exact position; both in 1/16 pixel.
        static const bool log = std::getenv("PS2X_BOX_LOG") != nullptr;
        if (log)
            std::fprintf(stderr, "[mark] from=%x paused=%d bytes=%u at=%d,%d z=%x target=%d,%d\n", ra, ctx->pc != ra, end - begin,
                         static_cast<int>(rd32(rdram, begin + firstCorner(ra))), static_cast<int>(rd32(rdram, begin + firstCorner(ra) + 4u)),
                         rd32(rdram, begin + firstCorner(ra) + 8u) >> 4u, s_x, s_y);
    }

    // The game cuts x >> 4; this is what that loses.
    int lost(int v) { return v & 15; }

    void hookBoxLine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        if ((ra == 0x18ADA4u || ra == 0x18AE44u) && s_from == 0x18AC6Cu) // a target's square, small or large
            drawMoved(s_boxLine, rdram, ctx, rt, lost(s_x), lost(s_y));
        else
            s_boxLine(rdram, ctx, rt);
    }

    void hookPrintMid(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        if ((ra == 0x18AED0u || ra == 0x18AF10u || ra == 0x18AF58u) && s_from == 0x18AC6Cu) // its distance and name
            drawMoved(s_printMid, rdram, ctx, rt, lost(s_x), lost(s_y));
        else
            s_printMid(rdram, ctx, rt);
    }

    void hookString2(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (GPR_U32(ctx, 31) == 0x12E0F4u) // a friend's name: already exact, only the renderer rounded it
            drawMoved(s_string2, rdram, ctx, rt, 0, 0);
        else
            s_string2(rdram, ctx, rt);
    }

    // The lock mark (hudPanelPut 0x12D784-0x12DB5C): the target's position, plus a random wander until locked, then pulled
    // from the screen centre toward the target. Works out the same without rounding; the difference is what was lost.
    void lockMarkLost(uint8_t *rdram, R5900Context *ctx)
    {
        s_lockX = s_lockY = 0;
        if (s_from != 0x12D7A4u && s_from != 0x12D840u)
            return;
        const uint32_t player = rd32(rdram, kGp - 0x5DB4u) & 1u, index = GPR_U32(ctx, 21) & 15u, sp = GPR_U32(ctx, 29);
        const float half = static_cast<float>(static_cast<int>(rd32(rdram, kGp - 0x6648u)) / 2);
        float x = static_cast<float>(s_x), y = static_cast<float>(s_y);
        if (s_from == 0x12D840u)
        {
            const uint32_t wander = 0x3DFC40u + index * 16u;
            const float part = static_cast<float>(rd32(rdram, 0x3DFBC0u + player * 32u + index * 4u) % 30u) / 30.0f;
            const auto at = [&](uint32_t i) { return static_cast<float>(static_cast<int>(rd32(rdram, wander + i * 4u))); };
            x += at(2) + (at(0) - at(2)) * part;
            y += at(3) + (at(1) - at(3)) * part;
        }
        x = x / 16.0f - 1728.0f;
        y = y / 16.0f + half - 2048.0f;
        const int need = static_cast<int>(rd32(rdram, 0x4990C0u + player * 4u));
        if (rd32(rdram, 0x498F10u + player * 4u) != 31u && need != 0)
        {
            const float done = static_cast<float>(static_cast<int>(GPR_U32(ctx, 19))) / static_cast<float>(need);
            x = (x - 320.0f) * done + 320.0f;
            y = (y - half) * done + half;
        }
        const int dx = static_cast<int>(std::lround((x - static_cast<float>(static_cast<int>(rd32(rdram, sp + 0x40u)))) * 16.0f));
        const int dy = static_cast<int>(std::lround((y - static_cast<float>(static_cast<int>(rd32(rdram, sp + 0x44u)))) * 16.0f));
        static const bool log = std::getenv("PS2X_BOX_LOG") != nullptr;
        if (log)
            std::fprintf(stderr, "[lockmark] %u whole=%d,%d exact=%.3f,%.3f done=%d/%d\n", index, static_cast<int>(rd32(rdram, sp + 0x40u)),
                         static_cast<int>(rd32(rdram, sp + 0x44u)), x, y, static_cast<int>(GPR_U32(ctx, 19)), need);
        if (std::abs(dx) <= 48 && std::abs(dy) <= 48) // rounding can't lose more than that
        {
            s_lockX = dx;
            s_lockY = dy;
        }
    }

    void hookLine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        if (ra == 0x12DB08u)
            lockMarkLost(rdram, ctx);
        if (ra == 0x12DB08u || ra == 0x12DB24u || ra == 0x12DB40u || ra == 0x12DB5Cu)
            drawMoved(s_line, rdram, ctx, rt, s_lockX, s_lockY);
        else if ((ra == 0x18ADD8u || ra == 0x18ADF8u) && s_from == 0x18AC6Cu) // the X in a square
            drawMoved(s_line, rdram, ctx, rt, lost(s_x), lost(s_y));
        else
            s_line(rdram, ctx, rt);
    }

    void install(PS2Runtime &rt)
    {
        const struct
        {
            uint32_t at;
            PS2Runtime::RecompiledFunction *original, hook;
        } hooks[] = {{fnProject, &s_project, &hookProject}, {fnBoxLine, &s_boxLine, &hookBoxLine}, {fnLine, &s_line, &hookLine},
                     {fnPrintMid, &s_printMid, &hookPrintMid}, {fnString2, &s_string2, &hookString2}};
        for (const auto &h : hooks)
            if (!rt.hasFunction(h.at))
                return;
        for (const auto &h : hooks)
        {
            *h.original = rt.lookupFunction(h.at);
            rt.replaceFunction(h.at, h.hook);
        }
    }
}

PS2_REGISTER_GAME_OVERRIDE("Lethal Skies smooth target marks", "SLUS_203.86", 0, 0, ls_marks::install)
