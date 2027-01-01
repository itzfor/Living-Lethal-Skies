// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Lethal Skies (SLUS_203.86) developer menu, toggled with F10.
//
// Included by ps2_debug_panel.cpp, so it builds in the same translation unit as the F1 debugger and
// needs no CMake change. Game hooks replace entries of the recompiled function table (calls between
// guest functions all go through it); the two crash guards live in src/runner/my_move_0x179980.cpp.
//
// Guest facts used here (from the recompiled SLUS_203.86, gp = 0x49EC70):
//   0x4585F8          game state block: +0x00 debug/unlock flag word, +0x38 game mode (0 = campaign),
//                     +0x3C current mission id (0-based; campaign uses ids 0..19)
//   0x458350          ids (+1) of the missions whose data exists, zero-terminated (DualMissionDataChk)
//   0x3D06D0          player unit index;  0x410720  PLANE* per unit
//   0x498EC4          flight result returned by flight() (gp-0x5DAC): 0 = cleared, else failed
//   EndJudgement      called once per flight frame; returns 3 = end flight, 1 = restart, 0/2 = continue
//   CampaignFlightClear / CampaignFlightSetup / MenuLoop: GameLoop's campaign path
//   PlaneDamage, PlaneDamage2, FuelLeak: all damage to a PLANE (a0 = PLANE*)

#include "Kernel/Stubs/Pad.h" // setPadOverrideState, for the replay test
#include "game_overrides.h"
#include "ps2_graphics_settings.h"
#include <atomic>
#include <mutex>
#include <vector>
#include <chrono>
#include <array>
#include <thread>
#include <string>
#include <utility>

extern std::atomic<unsigned> g_lsDevCheatFlags;
namespace ls_gfx { void toggle(); void changed(); } // ps2_graphics_menu.inl
namespace ls_flight { void drawTuning(); void landChanged(); void filmStart(); } // ps2_arcade_flight.inl
extern std::atomic<bool> g_ps2xUiOpen;
extern std::atomic<bool> g_ps2xUiWantsKeyboard;

namespace ls_dev
{
    constexpr uint32_t kStateBase = 0x004585F8u;
    constexpr uint32_t kFlagWord = kStateBase;
    constexpr uint32_t kGameMode = kStateBase + 0x38u;
    constexpr uint32_t kMissionId = kStateBase + 0x3Cu;
    constexpr uint32_t kMissionData = 0x00458350u;
    constexpr uint32_t kPlayerUnit = 0x003D06D0u;
    constexpr uint32_t kPlaneTable = 0x00410720u;
    constexpr uint32_t kFlightResult = 0x00498EC4u;
    constexpr uint32_t kFlightMissionNo = 0x00498780u; // gp-0x64F0: id + 1 of the mission flight() loads (FlightSetupSub)
    constexpr uint32_t kNextMissionTable = 0x00467E00u; // per id: next campaign mission, 1-based (DualCampaignMissionAdd)

    constexpr uint32_t kHangarSlots = 0x00466EA0u;      // the four planes of the next campaign flight, 0x3C each, first word -1 = none
    constexpr uint32_t kDefaultHangarSlots = 0x004732E0u; // the same per mission id (0xF0 each), as the game starts it (PlanUnitSet)

    constexpr uint32_t fnEndJudgement = 0x0017FF50u;
    constexpr uint32_t fnCampaignFlightClear = 0x001BD2B8u;
    constexpr uint32_t fnCampaignFlightSetup = 0x001BCE58u;
    constexpr uint32_t fnMenuLoop = 0x001BC858u;
    constexpr uint32_t fnFlightSetupSub = 0x001BDF48u;        // a0 id, a1/a2/a3 params, t0 = read + patch mission data
    constexpr uint32_t fnPlaneDamage = 0x001ADF48u;
    constexpr uint32_t fnPlaneDamage2 = 0x001A6928u;
    constexpr uint32_t fnFuelLeak = 0x001AE7D8u;
    constexpr uint32_t fnDamageCheck = 0x00165BE0u;           // damageCheck(who is hit, ...): units of 0x160 bytes, table at gp-0x62E0
    constexpr uint32_t fnFlight = 0x0013EFA0u;                // flight(): every 3D flight (campaign, training, replays)
    constexpr uint32_t fnSetViewScreenClip = 0x00103248u;     // sceVu0ViewScreenMatrix-style: f13 = horizontal scale

    constexpr int kCampaignMissions = 20;

    enum : unsigned
    {
        kNoCrashTerrain = 1u, // ground, sea, carrier hull, mission obstacles (my_move 0x17A394)
        kNoCrashObjects = 2u, // buildings and other collision objects (my_move 0x179D88)
    };

    enum EndAction : int
    {
        kEndNone = 0,
        kEndWin,
        kEndFail,
        kEndRestart,
    };

    enum HookSlot
    {
        kHookEndJudgement,
        kHookFlightClear,
        kHookFlightSetup,
        kHookMenuLoop,
        kHookPlaneDamage,
        kHookPlaneDamage2,
        kHookFuelLeak,
        kHookDamageCheck,
        kHookFlight,
        kHookViewScreen,
        kHookFlightSetupSub,
        kHookCount
    };

    PS2Runtime::RecompiledFunction s_orig[kHookCount] = {};

    // Clip matrices built during the current flight (see noteClipMatrix).
    struct ClipMatrixRec
    {
        uint32_t addr;
        bool wide;
    };
    std::mutex s_clipMutex;
    std::vector<ClipMatrixRec> s_clipMats;
    bool s_hooksOk = false;

    std::atomic<bool> s_god{false};
    std::atomic<bool> s_peace{false}; // enemies never shoot at the player
    std::atomic<int> s_endAction{kEndNone};
    std::atomic<int> s_armedMission{-1}; // written into the mission id at the next campaign takeoff
    std::atomic<bool> s_warpOnEnd{false}; // flight ends for a warp: skip CampaignFlightClear, go to the briefing
    std::atomic<bool> s_skipBriefing{false};
    std::atomic<bool> s_reloadMissionData{false}; // next FlightSetupSub must load the warped mission's data
    std::atomic<long long> s_lastFlightFrameMs{0};
    std::atomic<unsigned> s_damageBlocked{0};
    std::atomic<int> s_lastAppliedMission{-1};
    std::atomic<bool> s_flight3d{false}; // inside flight(), cleared when GameLoop returns to MenuLoop
    long long s_actionSetMs = 0; // window thread only

    long long nowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    uint32_t rd32(const uint8_t *rdram, uint32_t addr)
    {
        uint32_t v = 0;
        std::memcpy(&v, rdram + (addr & PS2_RAM_MASK), sizeof(v));
        return v;
    }

    void wr32(uint8_t *rdram, uint32_t addr, uint32_t v)
    {
        std::memcpy(rdram + (addr & PS2_RAM_MASK), &v, sizeof(v));
    }

    // Return from the hooked guest function without running it.
    void guestReturn(R5900Context *ctx, uint64_t v0)
    {
        SET_GPR_U64(ctx, 2, v0);
        ctx->pc = GPR_U32(ctx, 31);
    }

    uint32_t playerPlane(const uint8_t *rdram)
    {
        const int32_t unit = static_cast<int32_t>(rd32(rdram, kPlayerUnit));
        if (unit < 0 || unit >= 256)
            return 0;
        return rd32(rdram, kPlaneTable + 4u * static_cast<uint32_t>(unit));
    }

    bool inFlight()
    {
        return nowMs() - s_lastFlightFrameMs.load(std::memory_order_relaxed) < 750;
    }

    bool missionDataExists(const uint8_t *rdram, int id)
    {
        for (uint32_t i = 0; i < 128; ++i)
        {
            const uint32_t v = rd32(rdram, kMissionData + 4u * i);
            if (v == 0)
                return false;
            if (v == static_cast<uint32_t>(id + 1))
                return true;
        }
        return false;
    }

    // ---- hooks (run on the game thread) ----

    // PS2X_JUDGE_LOG=1: the mission's win and fail rules and every change of the flags EndJudgement works with.
    void logJudgement(const uint8_t *rdram)
    {
        static const bool on = std::getenv("PS2X_JUDGE_LOG") != nullptr;
        if (!on)
            return;
        constexpr uint32_t gp = 0x49EC70u, rules = 0x315270u;
        static const uint32_t offs[] = {0x5D40u, 0x5D38u, 0x5DA8u, 0x5D2Cu, 0x5BF4u, 0x5D14u, 0x5F0Cu, 0x5F08u, 0x64F0u, 0x64E4u, 0x5C14u, 0x5C10u, 0x5C0Cu, 0x5C08u};
        static uint32_t last[14] = {};
        static bool first = true;
        const uint32_t frame = rd32(rdram, gp - 0x5D04u);
        bool changed = first;
        for (int i = 0; i < 14; ++i)
            changed |= offs[i] != 0x5D14u && last[i] != rd32(rdram, gp - offs[i]); // 5D14: the time limit, counts down every frame
        if (!changed)
            return;
        first = false;
        std::fprintf(stderr, "[judge] frame %u:", frame);
        for (int i = 0; i < 14; ++i)
            std::fprintf(stderr, " %X=%d", offs[i], static_cast<int>(last[i] = rd32(rdram, gp - offs[i])));
        std::fprintf(stderr, "\n[judge]   rules:");
        for (uint32_t o = 0x18u; o < 0x64u; o += 4u)
            std::fprintf(stderr, " +%X=%d", o, static_cast<int>(rd32(rdram, rules + o)));
        for (int list = 0; list < 2; ++list) // objects of the win rule and of the fail rule
        {
            const uint32_t table = list == 0 ? 0x3D5140u : 0x3D5340u, count = rd32(rdram, gp - (list == 0 ? 0x5C14u : 0x5C10u));
            std::fprintf(stderr, "\n[judge]   %s objects:", list == 0 ? "win" : "fail");
            for (uint32_t i = 0; i < count && i < 24u; ++i)
            {
                const uint32_t o = rd32(rdram, table + 4u * i);
                std::fprintf(stderr, " %08X(state %02X)", o, rdram[(o + 0x15u) & 0x1FFFFFFu]);
            }
        }
        std::fprintf(stderr, "\n[judge]   first units (id type plane hp):");
        for (uint32_t i = 0; i < 24u; ++i)
        {
            const uint32_t r = rd32(rdram, gp - 0x62E0u) + i * 0x160u;
            const int16_t type = static_cast<int16_t>(rd32(rdram, r) & 0xFFFFu);
            const uint32_t info = rd32(rdram, r + 0x2Cu);
            if (type >= 0)
                std::fprintf(stderr, " %u:%d,%08X,%08X,%08X", i, type, rd32(rdram, r + 0x24u), rd32(rdram, info), rd32(rdram, info + 0x14u));
        }
        std::fprintf(stderr, "\n");
    }

    std::atomic<bool> s_testReplay{false}; // PS2X_TEST_REPLAY: the replay has been asked for

    void hookEndJudgement(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        logJudgement(rdram);
        s_lastFlightFrameMs.store(nowMs(), std::memory_order_relaxed);
        // Test: PS2X_TEST_WIN=<frames>: the mission is won after so many frames, and the result screens follow.
        static const int s_testWin = std::getenv("PS2X_TEST_WIN") ? std::atoi(std::getenv("PS2X_TEST_WIN")) : 0;
        static int s_testFrames = 0;
        if (s_testWin > 0 && ++s_testFrames == s_testWin)
        {
            s_armedMission.store(-1);
            s_endAction.store(kEndWin);
        }
        // Test: PS2X_TEST_REPLAY=<won>,<every>[,<up>]: after so many frames the mission is won, as EndJudgement does it (0x180590), and in place
        // of the result menu its REPLAY begins (hookMenuLoop); every so many frames of it the right button is pressed, which goes to the next view (the fifth is the map); with <up> it stays on the map and
        // presses up that often, which goes to the next target.
        if (static const char *const replay = std::getenv("PS2X_TEST_REPLAY"); replay)
        {
            constexpr uint32_t gp = 0x49EC70u;
            static int when = 0, every = 0, up = 0, frames = 0;
            if (frames++ == 0)
                std::sscanf(replay, "%d,%d,%d", &when, &every, &up);
            if (frames == when)
            {
                if (const auto write = rt->lookupFunction(0x158CC8u))
                {
                    const R5900Context was = *ctx;
                    SET_GPR_U32(ctx, 29, GPR_U32(ctx, 29) - 0x400u);
                    write(rdram, ctx, rt);
                    *ctx = was;
                }
                wr32(rdram, gp - 0x5A98u, 1u); // won
                wr32(rdram, gp - 0x5D74u, rd32(rdram, gp - 0x5D78u));
                wr32(rdram, 0x327238u, 1u);
                wr32(rdram, 0x32723Cu, rd32(rdram, gp - 0x5D04u)); // the replay's length: it fades out 120 frames before
                wr32(rdram, gp - 0x5CB0u, 0x41400000u);
                wr32(rdram, gp - 0x5DACu, 1u);
                wr32(rdram, gp - 0x5AA4u, 0u);
                wr32(rdram, gp - 0x5F10u, 0u);
                wr32(rdram, gp - 0x5F0Cu, 1u);
                guestReturn(ctx, 1);
                return;
            }
            if (s_testReplay && rd32(rdram, gp - 0x6490u) == 1u)
            {
                static int shown = 0;
                const int in = every > 0 ? ++shown % every : 0;
                ps2_stubs::setPadOverrideState(static_cast<uint16_t>(up > 0 && rd32(rdram, gp - 0x5D90u) == 1u ? (shown % up < 6 ? ~0x10u : 0xFFFFu) : shown > every && in < 6 ? ~0x20u : 0xFFFFu), 128, 128, 128, 128);
                if (in == 10)
                    std::fprintf(stderr, "[replay] frame %d (%d of %d), view %d, map %u, replaying %u, paused %u\n", shown, static_cast<int>(rd32(rdram, gp - 0x5D04u)), static_cast<int>(rd32(rdram, gp - 0x5EE0u)),
                                 static_cast<int>(rd32(rdram, gp - 0x5D94u)), rd32(rdram, gp - 0x5D90u), rd32(rdram, gp - 0x5F0Cu), rd32(rdram, gp - 0x5AA4u));
            }
        }
        const int action = s_endAction.exchange(kEndNone);
        if (action != kEndNone)
        {
            std::fprintf(stderr, "[devmenu] ending flight: %s\n",
                         action == kEndWin ? "win" : action == kEndFail ? "fail" : "restart");
            // The game stops the flight's sounds in what is left out here (0x18048C): without it engines and the lock-on tone went on in the next mission.
            if (const auto stopSounds = rt->lookupFunction(0x184CC8u)) // swSeEnd(-, 1 = silent at once)
            {
                const R5900Context was = *ctx;
                SET_GPR_U32(ctx, 29, GPR_U32(ctx, 29) - 0x400u);
                SET_GPR_U32(ctx, 5, 1u);
                stopSounds(rdram, ctx, rt);
                *ctx = was;
            }
        }
        switch (action)
        {
        case kEndWin:
            wr32(rdram, kFlightResult, 0u);
            guestReturn(ctx, 3);
            return;
        case kEndFail:
            wr32(rdram, kFlightResult, 2u);
            guestReturn(ctx, 3);
            return;
        case kEndRestart:
            guestReturn(ctx, 1);
            return;
        default:
            break;
        }
        // Steered tests (PS2X_REMOTE): the mission goes on whatever happens, unless PS2X_TEST_END is set.
        if (static const bool steered = std::getenv("PS2X_REMOTE") != nullptr; steered && !ps2xTestVar("PS2X_TEST_END"))
        {
            guestReturn(ctx, 0);
            return;
        }
        s_orig[kHookEndJudgement](rdram, ctx, rt);
    }

    void hookCampaignFlightClear(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (s_warpOnEnd.exchange(false))
        {
            // Skip the failure bookkeeping; GameLoop then opens the briefing (MenuLoop 2) of the new mission.
            const int m = s_armedMission.load();
            if (m >= 0)
                wr32(rdram, kMissionId, static_cast<uint32_t>(m));
            guestReturn(ctx, 0);
            return;
        }
        s_orig[kHookFlightClear](rdram, ctx, rt);
    }

    // The hangar screen filled the four plane slots for the mission selected in the menu. Give a warp the planes its own
    // mission has: in a solo mission (4, 12) leftover wingmen have no data, use the player's record, and "wingman lost"
    // fails the mission on the first frame.
    void setWarpPlanes(uint8_t *rdram, int id)
    {
        if (id < 0 || id >= kCampaignMissions)
            return;
        for (uint32_t slot = 0; slot < 4u; ++slot)
        {
            const uint32_t to = kHangarSlots + slot * 0x3Cu, from = kDefaultHangarSlots + static_cast<uint32_t>(id) * 0xF0u + slot * 0x3Cu;
            const bool has = rd32(rdram, to) != 0xFFFFFFFFu, wants = rd32(rdram, from) != 0xFFFFFFFFu;
            if (has == wants)
                continue; // keeps the plane and weapons chosen in the hangar
            for (uint32_t o = 0; o < 0x3Cu; o += 4u)
                wr32(rdram, to + o, rd32(rdram, from + o));
            std::fprintf(stderr, "[devmenu] plane slot %u: %s\n", slot, wants ? "added" : "removed");
        }
    }

    void hookCampaignFlightSetup(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const int m = s_armedMission.exchange(-1);
        if (m >= 0)
        {
            const int was = static_cast<int>(rd32(rdram, kMissionId));
            wr32(rdram, kMissionId, static_cast<uint32_t>(m));
            s_lastAppliedMission.store(m);
            // The campaign path passes t0 = 0 to FlightSetupSub: it relies on the mission menu having read and
            // patched the selected mission's data. A warp changes the id after that, so have it load them.
            s_reloadMissionData.store(true);
            setWarpPlanes(rdram, m);
            std::fprintf(stderr, "[devmenu] campaign takeoff: mission id %d (menu had id %d)\n", m, was);
        }
        if (const char *list = std::getenv("PS2X_TEST_PLANES"))
        {
            // Test: other plane files in place of the F-14's near (H) and far (L) ones: PS2X_TEST_PLANES=<near>,<far>, places in the
            // game's list of file names. It has H, L and enemy (W) for each plane: F-14, F-16C, F-16S, F/A-18, F-15, F-22, F-25,
            // YF-23, EF2000, JAS39, MiG-29, Su-27, Su-35, S-37; then B-2 (42), KC-135, C-130, Tiger.
            constexpr uint32_t kPlaneFiles = 0x003AC8B0u;
            unsigned nearFile = 0, farFile = 1;
            if (std::sscanf(list, "%u,%u", &nearFile, &farFile) == 2 && nearFile < 46u && farFile < 46u)
            {
                const uint32_t a = rd32(rdram, kPlaneFiles + 4u * nearFile), b = rd32(rdram, kPlaneFiles + 4u * farFile);
                wr32(rdram, kPlaneFiles, a);
                wr32(rdram, kPlaneFiles + 4u, b);
            }
        }
        // PS2X_TEST_SLOT=<word>:<value hex>[,...]: changes the player's hangar slot (plane, weapons) for a test; prints it.
        if (const char *slot = std::getenv("PS2X_TEST_SLOT"))
        {
            const auto print = [&](const char *what, uint32_t at) {
                std::fprintf(stderr, "[slot] %s", what);
                for (uint32_t o = 0; o < 0x3Cu; o += 4u)
                    std::fprintf(stderr, " %x", rd32(rdram, at + o));
                std::fprintf(stderr, "\n");
            };
            print("was", kHangarSlots);
            for (int id = 0; id < 8; ++id)
                print("mission", kDefaultHangarSlots + static_cast<uint32_t>(id) * 0xF0u);
            for (const char *at = slot; *at != 0;)
            {
                unsigned word = 0, value = 0;
                if (std::sscanf(at, "%u:%x", &word, &value) == 2 && word < 15u)
                    wr32(rdram, kHangarSlots + word * 4u, value);
                const char *next = std::strchr(at, ',');
                at = next ? next + 1 : at + std::strlen(at);
            }
            print("now", kHangarSlots);
        }
        s_orig[kHookFlightSetup](rdram, ctx, rt);
        s_reloadMissionData.store(false);
    }

    void hookFlightSetupSub(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (s_reloadMissionData.exchange(false))
        {
            SET_GPR_U32(ctx, 8, 1u); // t0: DualMissionDataRead(id, 1) + DualMissionDataPatch(id, a1), as debug flights do
            std::fprintf(stderr, "[devmenu] loading mission data for id %u\n", GPR_U32(ctx, 4));
        }
        s_orig[kHookFlightSetupSub](rdram, ctx, rt);
    }

    // The game's next campaign mission after id (branch points take the first branch), or -1.
    int nextCampaignMission(const uint8_t *rdram, int id)
    {
        if (id < 0 || id >= kCampaignMissions)
            return -1;
        const int32_t n = static_cast<int32_t>(rd32(rdram, kNextMissionTable + 4u * static_cast<uint32_t>(id)));
        return (n >= 1 && n <= kCampaignMissions) ? n - 1 : -1;
    }

    // Mission id of the flight in progress (what flight() loaded), or -1.
    int flightMissionId(const uint8_t *rdram)
    {
        const int32_t n = static_cast<int32_t>(rd32(rdram, kFlightMissionNo));
        return (n >= 1 && n <= 64) ? n - 1 : -1;
    }

    void hookMenuLoop(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        // a0 = 2 (failed) or 3 (cleared) right after a campaign flight. With a warp armed and
        // "skip briefing" on, go straight back to GameLoop's campaign takeoff (return 0).
        s_flight3d.store(false);
        g_ps2xInFlight.store(false);
        g_ps2xWidescreenActive.store(false);
        {
            std::lock_guard<std::mutex> lock(s_clipMutex);
            s_clipMats.clear();
        }
        const uint32_t from = GPR_U32(ctx, 4);
        if (s_skipBriefing.load() && s_armedMission.load() >= 0 && (from == 2u || from == 3u))
        {
            guestReturn(ctx, 0);
            return;
        }
        // Test: PS2X_TEST_ENDING=1: the menus begin as after the last mission is won: ending film, credits, then what the game does next.
        if (static bool ending = std::getenv("PS2X_TEST_ENDING") != nullptr; std::exchange(ending, false))
            SET_GPR_U32(ctx, 4, 6u);
        if (static const bool replay = std::getenv("PS2X_TEST_REPLAY") != nullptr; replay && from == 3u && !s_testReplay)
        {
            s_testReplay = true;
            guestReturn(ctx, 6); // the result menu's REPLAY
            return;
        }
        // Automated tests: PS2X_TEST_STRAIGHT=1 with PS2X_DEVMENU_WARP skips the menus and takes off (no save is loaded).
        static const bool straight = std::getenv("PS2X_TEST_STRAIGHT") != nullptr;
        if (straight && s_armedMission.load() >= 0)
        {
            std::fprintf(stderr, "[devmenu] PS2X_TEST_STRAIGHT: menu %u skipped\n", from);
            wr32(rdram, kGameMode, 0u);
            guestReturn(ctx, 0);
            return;
        }
        s_orig[kHookMenuLoop](rdram, ctx, rt);
    }

    void hookFlight(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        s_flight3d.store(true);
        // Missions that start on the carrier open with a film. Our scenery waits for this flight's first camera (ps2xSetCamera), which is the film's
        // own there (flightCamera in ps2_arcade_flight.inl). Without a camera the haze divides by zero.
        g_ps2xOpening.store(true);
        g_ps2xInFlight.store(true);
        ls_flight::landChanged();
        ls_flight::filmStart();
        s_orig[kHookFlight](rdram, ctx, rt);
    }

    // Clip and view-to-screen matrices built during this flight, and whether each is currently widened. Widescreen changes
    // only their horizontal scale (element 0, x3/4), so a mid-flight switch is applied to them in place by tick().

    void noteClipMatrix(uint32_t addr, bool wide)
    {
        std::lock_guard<std::mutex> lock(s_clipMutex);
        for (ClipMatrixRec &r : s_clipMats)
            if (r.addr == addr)
            {
                r.wide = wide;
                return;
            }
        if (s_clipMats.size() < 16u)
            s_clipMats.push_back({addr, wide});
    }

    // Applies the wanted widescreen state to every clip matrix of the current flight (window thread).
    void syncClipMatrices(uint8_t *rdram, bool wantWide)
    {
        std::lock_guard<std::mutex> lock(s_clipMutex);
        for (ClipMatrixRec &r : s_clipMats)
        {
            if (r.wide == wantWide)
                continue;
            const uint32_t bits = rd32(rdram, r.addr);
            float v;
            std::memcpy(&v, &bits, sizeof(v));
            v *= wantWide ? 0.75f : 4.0f / 3.0f;
            uint32_t nb;
            std::memcpy(&nb, &v, sizeof(nb));
            if (std::getenv("PS2X_HW_LOG")) // which matrices a mid-flight switch corrects
                std::fprintf(stderr, "[widescreen] switch: matrix 0x%X scale %.4f -> %.4f\n", r.addr, v * (wantWide ? 4.0f / 3.0f : 0.75f), v);
            wr32(rdram, r.addr, nb);
            r.wide = wantWide;
        }
    }

    // Widescreen: narrow the horizontal projection scale by 3/4 so a 640-wide frame shown at 16:9 has
    // correct proportions and a wider view. Only during flight; menus stay 4:3.
    std::atomic<float> s_viewX{0.0f}, s_viewY{0.0f}; // the flight camera's zoom, see Ps2xCamera; x without the widescreen part:
    std::atomic<bool> s_viewWide{false};              // that is changed in the middle of a flight as well (tick)
    float viewXNow() { return s_viewX.load() * (s_viewWide.load() ? 0.75f : 1.0f); }
    void hookViewScreen(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const bool wide = s_flight3d.load() && g_ps2xWidescreenWanted.load(std::memory_order_relaxed);
        // The same call also builds the clip matrix, whose horizontal extent comes from the global at
        // kClipHalfWidth rather than from f13. Widen it by 4/3 for this call so the game's clipping and
        // culling cover the new side areas too; without it objects there are cut or left as slivers.
        constexpr uint32_t kClipHalfWidth = 0x002DB7F0u;
        const uint32_t savedClip = rd32(rdram, kClipHalfWidth);
        if (wide)
        {
            ctx->f[13] *= 0.75f;
            float w;
            std::memcpy(&w, &savedClip, sizeof(w));
            w *= 4.0f / 3.0f;
            uint32_t bits;
            std::memcpy(&bits, &w, sizeof(bits));
            wr32(rdram, kClipHalfWidth, bits);
        }
        g_ps2xWidescreenActive.store(wide, std::memory_order_relaxed);
        if (s_flight3d.load() && GPR_U32(ctx, 31) == 0x00128BB0u) // CameraEye_screenSet
        {
            s_viewX.store(ctx->f[12] * ctx->f[13] / (wide ? 0.75f : 1.0f));
            s_viewWide.store(wide);
            s_viewY.store(ctx->f[12] * ctx->f[14]);
        }
        if (static const bool log = std::getenv("PS2X_LAND_DUMP") != nullptr; log && s_flight3d.load())
            std::fprintf(stderr, "[view] ra=%x f12..=%.3f %.3f %.3f %.3f %.3f\n", GPR_U32(ctx, 31), ctx->f[12], ctx->f[13], ctx->f[14], ctx->f[15], ctx->f[16]);
        const uint32_t screenMatrix = GPR_U32(ctx, 4); // a0: view-to-screen matrix
        const uint32_t clipMatrix = GPR_U32(ctx, 5);   // a1: clip matrix
        // a2: view-to-clip matrix, where the narrower projection and the wider clip cancel out. swmax_data_init passes one
        // address for both, so it ends up holding that one: the same in 4:3 and 16:9, never to be corrected on a switch.
        const bool sameInBoth = clipMatrix == GPR_U32(ctx, 6);
        const bool screenIsLocal = GPR_U32(ctx, 31) == 0x00128BB0u;
        s_orig[kHookViewScreen](rdram, ctx, rt);
        if (s_flight3d.load())
        {
            // Built once per flight, so a switch in the menu has to correct both (CameraEye_screenSet's a0 is on its stack).
            if (!sameInBoth)
                noteClipMatrix(clipMatrix, wide);
            if (!screenIsLocal)
                noteClipMatrix(screenMatrix, wide);
        }
        if (wide)
            wr32(rdram, kClipHalfWidth, savedClip);
        {
            static int logged = 0;
            if (wide && logged < 1 && std::getenv("PS2X_HW_LOG"))
            {
                ++logged;
                float w;
                std::memcpy(&w, &savedClip, sizeof(w));
                std::fprintf(stderr, "[widescreen] clip half-width %.3f -> %.3f\n", w, w * 4.0f / 3.0f);
            }
        }
    }

    // Cockpit view: with this switch on, the game's line, circle, bar and text functions go through the camera onto the
    // glass and the screens of the cockpit, so in widescreen they are already squeezed like the 3D view. They draw at the
    // nearest depth like the flat HUD; two steps lower tells the PC renderer to widen them with the 3D view instead.
    constexpr uint32_t aGlassOn = 0x0049867Cu;     // gp-0x65F4: cockpit view
    constexpr uint32_t aGlassNow = 0x00498680u;    // gp-0x65F0: this element goes on the glass
    constexpr uint32_t aHudDepth = 0x0049862Cu;    // gp-0x6644: depth of 2D drawing, in 1/16
    // PS2X_SE_LOG=1: every sound the flight code starts (swSeOn 0x184E60) or stops (swSeOff 0x185118), with the game's
    // frame counter. PS2X_ALARM_TEST=1: from 6 s into the flight, 6 s of "an enemy is locking on" (the beep, sound 0xF),
    // then 6 s of "a missile is coming" (the steady tone, sound 0x10), and so on.
    PS2Runtime::RecompiledFunction s_origSeOn = nullptr, s_origSeOff = nullptr, s_origHud = nullptr;
    void hookSeOn(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t id = GPR_U32(ctx, 4), vol = GPR_U32(ctx, 5), pitch = GPR_U32(ctx, 6), pan = GPR_U32(ctx, 7), ra = GPR_U32(ctx, 31);
        s_origSeOn(rdram, ctx, rt);
        std::fprintf(stderr, "[se] t=%lld frame=%u on id=%x vol=%u pitch=%x pan=%x from=%x -> slot %d\n", nowMs(), rd32(rdram, 0x49EC70u - 0x5D04u), id,
                     vol, pitch, pan, ra, static_cast<int32_t>(GPR_U32(ctx, 2)));
    }
    void hookSeOff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        std::fprintf(stderr, "[se] t=%lld frame=%u off slot %d from=%x\n", nowMs(), rd32(rdram, 0x49EC70u - 0x5D04u),
                     static_cast<int32_t>(GPR_U32(ctx, 4)), GPR_U32(ctx, 31));
        s_origSeOff(rdram, ctx, rt);
    }
    void hookHudAlarmTest(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        static const long long start = nowMs();
        const long long t = nowMs() - start;
        if (t > 6000)
        {
            const bool missile = (t / 6000) % 2 == 0;
            const float distance = 500.0f;
            const uint32_t one = 1u;
            const uint32_t player = rd32(rdram, 0x49EC70u - 0x5DB8u);
            if (missile)
                std::memcpy(rdram + 0x3DFD50u + player * 4u, &distance, 4);
            else
                std::memcpy(rdram + 0x49EC70u - 0x5B68u, &one, 4);
        }
        s_origHud(rdram, ctx, rt);
    }

    // PS2X_LIGHT_LOG=1: the light sprites (GsSortFlareSprite 0x1874E8: plane, runway, carrier lights) of each caller, twice a second.
    // a0: {count, view matrix, lights}; a light is {matrix, texture, (size, -, -, brightness)}, position + size, colour.
    PS2Runtime::RecompiledFunction s_origFlare = nullptr;
    void hookFlareSprite(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t list = GPR_U32(ctx, 4), out = GPR_U32(ctx, 5), ra = GPR_U32(ctx, 31);
        s_origFlare(rdram, ctx, rt);
        static std::mutex m;
        static std::unordered_map<uint64_t, long long> next;
        const long long now = nowMs();
        std::lock_guard<std::mutex> lock(m);
        long long &t = next[(static_cast<uint64_t>(ra) << 32) | list];
        if (now < t)
            return;
        t = now + 500;
        auto f = [&](uint32_t a) { const uint32_t v = rd32(rdram, a); float r; std::memcpy(&r, &v, 4); return r; };
        const uint32_t n = rd32(rdram, list), lights = rd32(rdram, list + 8u);
        std::fprintf(stderr, "[light] t=%lld ra=%x list=%x count=%u drawn=%u done=%d\n", now, ra, list, n, GPR_U32(ctx, 2), ctx->pc == ra);
        for (uint32_t i = 0; i < std::min(n, 8u); ++i)
        {
            const uint32_t e = lights + i * 0x30u, k = rd32(rdram, e + 8u) & 0x1FFFFFFu, v = out + 0x50u + i * 0x50u;
            std::fprintf(stderr, "[light]   %u mat=%x pos=%.2f,%.2f,%.2f size=%.3f*%.3f bright=%.2f col=%.0f,%.0f,%.0f scr=%d,%d..%d,%d\n", i,
                         rd32(rdram, e), f(e + 16u), f(e + 20u), f(e + 24u), f(e + 28u), f(k), f(k + 12u), f(e + 32u), f(e + 36u), f(e + 40u),
                         static_cast<int>(rd32(rdram, v + 0x20u)) / 16, static_cast<int>(rd32(rdram, v + 0x24u)) / 16,
                         static_cast<int>(rd32(rdram, v + 0x40u)) / 16, static_cast<int>(rd32(rdram, v + 0x44u)) / 16);
        }
    }

    constexpr uint32_t kGlassFns[] = {
        0x00108EB8u, // AddDisplayListLine
        0x00109648u, // AddDisplayListCircle
        0x0014BB58u, // AddDisplayListLine2
        0x0014BDB8u, // AddDisplayListLineA
        0x0014BF20u, // AddDisplayListCircle2
        0x0014C248u, // AddDisplayListHudLineTex2
        0x0014C628u, // AddDisplayListSprite4
        0x0014CC68u, // AddDisplayListHudString
        0x0014D030u, // AddDisplayListHudString2
    };
    constexpr size_t kGlassCount = sizeof(kGlassFns) / sizeof(kGlassFns[0]);
    PS2Runtime::RecompiledFunction s_origGlass[kGlassCount] = {};

    template <size_t I>
    void hookGlass(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t depth = rd32(rdram, aHudDepth);
        const bool mark = g_ps2xWidescreenActive.load(std::memory_order_relaxed) && rd32(rdram, aGlassOn) != 0u &&
                          rd32(rdram, aGlassNow) != 0u && ((depth >> 4) & 0xFFFFFFu) == 0xFFFFFFu;
        if (mark)
            wr32(rdram, aHudDepth, depth - 0x20u);
        s_origGlass[I](rdram, ctx, rt);
        if (mark)
            wr32(rdram, aHudDepth, depth);
    }

    template <size_t... I>
    void hookGlassAll(PS2Runtime &rt, std::index_sequence<I...>)
    {
        const PS2Runtime::RecompiledFunction hooks[] = {&hookGlass<I>...};
        for (uint32_t fn : kGlassFns)
            if (!rt.hasFunction(fn))
                return;
        for (size_t i = 0; i < kGlassCount; ++i)
        {
            s_origGlass[i] = rt.lookupFunction(kGlassFns[i]);
            rt.replaceFunction(kGlassFns[i], hooks[i]);
        }
    }

    template <int Slot>
    void hookPlaneDamageT(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (s_god.load(std::memory_order_relaxed))
        {
            const uint32_t plane = GPR_U32(ctx, 4);
            if (plane != 0 && plane == playerPlane(rdram))
            {
                s_damageBlocked.fetch_add(1, std::memory_order_relaxed);
                guestReturn(ctx, 0);
                return;
            }
        }
        s_orig[Slot](rdram, ctx, rt);
    }

    // Who pulls the trigger: the pilots of planes and helicopters (WeaponCheck(pilot, target): only when the target is the player), and
    // whatever stands on the ground and ships (ShootVulcan, ShootMissile). The last two (MegaFortVulcan, PlantsVulcan: missions 20 and 15) are
    // no triggers: they ask what a flying bullet hits, the player's own too, so only the others' bullets are left out.
    constexpr uint32_t kTriggerFns[] = {0x001998A0u, 0x0016D098u, 0x0016D1F0u, 0x001788A0u, 0x00178C70u};
    PS2Runtime::RecompiledFunction s_origTrigger[std::size(kTriggerFns)] = {};
    template <size_t K>
    void hookTrigger(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if constexpr (K >= 3u) // (bullet's number)
        {
            const uint32_t owner = rd32(rdram, rd32(rdram, 0x00499198u) + GPR_U32(ctx, 4) * 0x130u + 8u);
            if (owner != 0u && (rd32(rdram, owner) & 0xFFFFu) == rd32(rdram, kPlayerUnit))
            {
                s_origTrigger[K](rdram, ctx, rt);
                return;
            }
        }
        if (s_peace.load(std::memory_order_relaxed) && (K != 0u || (GPR_U32(ctx, 5) != 0u && GPR_U32(ctx, 5) == playerPlane(rdram))))
        {
            guestReturn(ctx, 0);
            return;
        }
        s_origTrigger[K](rdram, ctx, rt);
    }
    template <size_t... K>
    void hookTriggers(PS2Runtime &rt, std::index_sequence<K...>)
    {
        const PS2Runtime::RecompiledFunction hooks[] = {&hookTrigger<K>...};
        for (size_t i = 0; i < std::size(kTriggerFns); ++i)
            if (rt.hasFunction(kTriggerFns[i]))
            {
                s_origTrigger[i] = rt.lookupFunction(kTriggerFns[i]);
                rt.replaceFunction(kTriggerFns[i], hooks[i]);
            }
    }

    // Shots, missiles, explosions: with these the player's plane was lost while invincible too.
    void hookDamageCheck(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        constexpr uint32_t kUnits = 0x0049EC70u - 0x62E0u;
        if (s_god.load(std::memory_order_relaxed) && GPR_U32(ctx, 4) == rd32(rdram, kUnits) + rd32(rdram, kPlayerUnit) * 0x160u)
        {
            s_damageBlocked.fetch_add(1, std::memory_order_relaxed);
            guestReturn(ctx, 0);
            return;
        }
        s_orig[kHookDamageCheck](rdram, ctx, rt);
    }

    // Debug: PS2X_CALLCOUNT=addr,addr,... (hex, up to 16) counts calls of those guest functions and logs the
    // first arguments; totals every 5 s on stderr as [calls].
    constexpr int kCallCountMax = 16;
    uint32_t s_ccAddr[kCallCountMax] = {};
    PS2Runtime::RecompiledFunction s_ccOrig[kCallCountMax] = {};
    std::atomic<uint64_t> s_ccCount[kCallCountMax] = {};
    int s_ccN = 0;
    std::atomic<uint8_t *> s_ccRdram{nullptr};

    template <int I>
    void hookCallCount(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        s_ccRdram.store(rdram, std::memory_order_relaxed);
        const uint64_t n = s_ccCount[I].fetch_add(1, std::memory_order_relaxed);
        if (n < 4)
            std::fprintf(stderr, "[calls] %06x #%llu a0=%08x a1=%08x a2=%08x a3=%08x ra=%08x\n", s_ccAddr[I],
                         (unsigned long long)n, GPR_U32(ctx, 4), GPR_U32(ctx, 5), GPR_U32(ctx, 6), GPR_U32(ctx, 7), GPR_U32(ctx, 31));
        s_ccOrig[I](rdram, ctx, rt);
    }

    template <int... Is>
    constexpr std::array<PS2Runtime::RecompiledFunction, sizeof...(Is)> callCountHooks(std::integer_sequence<int, Is...>)
    {
        return {&hookCallCount<Is>...};
    }

    void applyCallCount(PS2Runtime &rt)
    {
        const char *env = std::getenv("PS2X_CALLCOUNT");
        if (!env)
            return;
        static const auto hooks = callCountHooks(std::make_integer_sequence<int, kCallCountMax>{});
        for (const char *p = env; *p && s_ccN < kCallCountMax;)
        {
            char *end = nullptr;
            const uint32_t a = static_cast<uint32_t>(std::strtoul(p, &end, 16));
            if (end == p)
                break;
            if (rt.hasFunction(a))
            {
                s_ccAddr[s_ccN] = a;
                s_ccOrig[s_ccN] = rt.lookupFunction(a);
                rt.replaceFunction(a, hooks[s_ccN]);
                ++s_ccN;
            }
            else
                std::fprintf(stderr, "[calls] no function at %x\n", a);
            p = *end ? end + 1 : end;
        }
        std::thread([]() {
            for (;;)
            {
                std::this_thread::sleep_for(std::chrono::seconds(5));
                std::string line = "[calls]";
                for (int i = 0; i < s_ccN; ++i)
                    line += " " + std::to_string(s_ccCount[i].load()) + "@" + [](uint32_t a) { char b[16]; std::snprintf(b, sizeof(b), "%x", a); return std::string(b); }(s_ccAddr[i]);
                // PS2X_WATCH=addr,addr,... (hex): guest words printed with the totals.
                static const char *watch = std::getenv("PS2X_WATCH");
                if (const uint8_t *rd = s_ccRdram.load(); watch && rd)
                {
                    line += " |";
                    for (const char *q = watch; *q;)
                    {
                        char *e = nullptr;
                        const uint32_t a = static_cast<uint32_t>(std::strtoul(q, &e, 16));
                        if (e == q)
                            break;
                        char b[40];
                        std::snprintf(b, sizeof(b), " %x=%08x", a, rd32(rd, a));
                        line += b;
                        q = *e ? e + 1 : e;
                    }
                }
                std::fprintf(stderr, "%s\n", line.c_str());
            }
        }).detach();
    }

    void apply(PS2Runtime &rt)
    {
        applyCallCount(rt);
        struct Entry
        {
            HookSlot slot;
            uint32_t addr;
            PS2Runtime::RecompiledFunction fn;
        };
        const Entry entries[] = {
            {kHookEndJudgement, fnEndJudgement, &hookEndJudgement},
            {kHookFlightClear, fnCampaignFlightClear, &hookCampaignFlightClear},
            {kHookFlightSetup, fnCampaignFlightSetup, &hookCampaignFlightSetup},
            {kHookMenuLoop, fnMenuLoop, &hookMenuLoop},
            {kHookPlaneDamage, fnPlaneDamage, &hookPlaneDamageT<kHookPlaneDamage>},
            {kHookPlaneDamage2, fnPlaneDamage2, &hookPlaneDamageT<kHookPlaneDamage2>},
            {kHookFuelLeak, fnFuelLeak, &hookPlaneDamageT<kHookFuelLeak>},
            {kHookDamageCheck, fnDamageCheck, &hookDamageCheck},
            {kHookFlight, fnFlight, &hookFlight},
            {kHookViewScreen, fnSetViewScreenClip, &hookViewScreen},
            {kHookFlightSetupSub, fnFlightSetupSub, &hookFlightSetupSub},
        };
        // Resolve every original first, so a missing one leaves the game untouched.
        for (const Entry &e : entries)
        {
            if (!rt.hasFunction(e.addr))
            {
                std::fprintf(stderr, "[devmenu] guest function 0x%x missing, developer hooks disabled\n", e.addr);
                return;
            }
            s_orig[e.slot] = rt.lookupFunction(e.addr);
        }
        // Test: PS2X_TEST_CREDITS=1 shows the credits (DualStaffRoll) once in place of the title.
        if (std::getenv("PS2X_TEST_CREDITS"))
        {
            static PS2Runtime::RecompiledFunction s_title = nullptr, s_credits = nullptr;
            s_title = rt.lookupFunction(0x1BCC48u);
            s_credits = rt.lookupFunction(0x263728u);
            rt.registerFunction(0x1BCC48u, [](uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) {
                static bool s_shown = false;
                (std::exchange(s_shown, true) ? s_title : s_credits)(rdram, ctx, runtime);
            });
        }
        for (const Entry &e : entries)
            rt.replaceFunction(e.addr, e.fn);
        hookGlassAll(rt, std::make_index_sequence<kGlassCount>{});
        hookTriggers(rt, std::make_index_sequence<std::size(kTriggerFns)>{});
        if (std::getenv("PS2X_SE_LOG"))
        {
            s_origSeOn = rt.lookupFunction(0x184E60u);
            s_origSeOff = rt.lookupFunction(0x185118u);
            rt.replaceFunction(0x184E60u, &hookSeOn);
            rt.replaceFunction(0x185118u, &hookSeOff);
        }
        if (std::getenv("PS2X_ALARM_TEST"))
        {
            s_origHud = rt.lookupFunction(0x12CFD0u); // hudPanelPut
            rt.replaceFunction(0x12CFD0u, &hookHudAlarmTest);
        }
        if (std::getenv("PS2X_LIGHT_LOG") && rt.hasFunction(0x1874E8u))
        {
            s_origFlare = rt.lookupFunction(0x1874E8u);
            rt.replaceFunction(0x1874E8u, &hookFlareSprite);
        }
        s_hooksOk = true;
        std::fprintf(stderr, "[devmenu] Lethal Skies developer hooks installed (F10)\n");
        // Automated tests: PS2X_DEVMENU_WARP=<id> makes the first campaign takeoff load that mission id.
        if (const char *warp = std::getenv("PS2X_DEVMENU_WARP"))
        {
            s_armedMission.store(std::atoi(warp));
            std::fprintf(stderr, "[devmenu] PS2X_DEVMENU_WARP: first campaign takeoff loads mission id %d\n", std::atoi(warp));
        }
    }

    // ---- UI (runs on the window thread) ----

    const char *const s_openAt = std::getenv("PS2X_DEVMENU_OPEN"); // for tests: the menu is open from the start, scrolled down this far
    bool s_menuVisible = s_openAt != nullptr;
    bool s_noCrashTerrain = std::getenv("PS2X_NO_CRASH") != nullptr; // for automated tests
    bool s_noCrashObjects = s_noCrashTerrain;
    bool s_godUi = std::getenv("PS2X_REMOTE") != nullptr && std::getenv("PS2X_TEST_WAR") == nullptr; // PS2X_TEST_WAR=1: they shoot, and hits count (ps2_dogfight.inl)
    bool s_peaceUi = s_godUi;
    bool s_skipBriefingUi = false;
    int s_selMission = 0;
    int s_customId = 20;
    unsigned s_keepFlags = 0; // unlock bits ORed into the flag word every frame

    // Speed history: guest vblanks/s and host frames/s, sampled every 250 ms.
    constexpr int kHist = 240;
    float s_guestHist[kHist] = {};
    float s_hostHist[kHist] = {};
    int s_histPos = 0;
    float s_guestNow = 0.0f, s_hostNow = 0.0f;
    uint64_t s_lastTick = 0;
    long long s_lastSampleMs = 0;
    int s_hostFrames = 0;
    float s_worstHostMs = 0.0f, s_worstHostMsShown = 0.0f;

    bool menuVisible() { return s_menuVisible; }
    bool overlayVisible() { return ps2xGraphics().fpsCounter; } // also in the options: Display > FPS Counter

    // PS2X_LIGHT_LOG=1, every 2 s: the lights found in the models (playTod: switch, lists, lights) and which objects have some.
    void logModelLights(uint8_t *rdram)
    {
        static long long next = 0;
        const long long now = nowMs();
        if (now < next)
            return;
        next = now + 2000;
        constexpr uint32_t gp = 0x49EC70u;
        const uint32_t objects = rd32(rdram, gp - 0x5C28u);
        std::string who;
        for (uint32_t i = 0; objects != 0 && objects < 0x2000000u - 0x130u * 256u && i < 256u; ++i)
            if (const uint32_t list = rd32(rdram, objects + i * 0x130u + 0xE8u); list != 0u && list < 0x1FFFFF0u && who.size() < 300)
                who += " " + std::to_string(i) + ":" + std::to_string(rd32(rdram, list));
        std::fprintf(stderr, "[light] models: switch=%u lists=%u lights=%u objects=%x with lights:%s\n", rd32(rdram, gp - 0x655Cu),
                     rd32(rdram, gp - 0x6538u), rd32(rdram, gp - 0x6534u), objects, who.c_str());
    }

    // PS2X_REMOTE: as the F10 menu's "Warp now".
    void remoteWarp(int id)
    {
        s_armedMission.store(id);
        if (!inFlight())
            return;
        s_actionSetMs = nowMs();
        s_warpOnEnd.store(true);
        s_endAction.store(kEndFail);
    }

    void tick(PS2Runtime &runtime)
    {
        if (static const bool lightLog = std::getenv("PS2X_LIGHT_LOG") != nullptr; lightLog)
            logModelLights(runtime.memory().getRDRAM());
        if (IsKeyPressed(KEY_F10))
            s_menuVisible = !s_menuVisible;

        g_lsDevCheatFlags.store((s_noCrashTerrain ? kNoCrashTerrain : 0u) | (s_noCrashObjects ? kNoCrashObjects : 0u),
                                std::memory_order_relaxed);
        s_god.store(s_godUi, std::memory_order_relaxed);
        s_peace.store(s_peaceUi, std::memory_order_relaxed);
        s_skipBriefing.store(s_skipBriefingUi, std::memory_order_relaxed);

        // Widescreen switched in the menu during a flight: apply it now instead of at the next camera change.
        if (s_hooksOk && s_flight3d.load())
        {
            const bool want = g_ps2xWidescreenWanted.load(std::memory_order_relaxed);
            syncClipMatrices(runtime.memory().getRDRAM(), want);
            bool any;
            {
                std::lock_guard<std::mutex> lock(s_clipMutex);
                any = !s_clipMats.empty();
            }
            if (any)
            {
                g_ps2xWidescreenActive.store(want, std::memory_order_relaxed);
                if (s_viewWide.exchange(want) != want) // or everything of ours is drawn with the old zoom and floats beside its place
                    ps2xWidenCameras(want ? 0.75f : 4.0f / 3.0f);
            }
        }

        // Automated test: PS2X_DEVMENU_TEST=<ms>:<win|fail|restart> fires that action once, in flight, after <ms>.
        {
            static const char *test = std::getenv("PS2X_DEVMENU_TEST");
            static const long long start = nowMs();
            static bool fired = false;
            if (test && !fired && inFlight() && nowMs() - start >= std::atoll(test))
            {
                const char *what = std::strchr(test, ':');
                const int action = !what ? kEndRestart
                                   : std::strcmp(what + 1, "win") == 0 ? kEndWin
                                   : std::strcmp(what + 1, "fail") == 0 ? kEndFail
                                                                       : kEndRestart;
                s_actionSetMs = nowMs();
                s_endAction.store(action);
                fired = true;
            }
        }

        // A win/fail/restart or warp request that no flight picked up (pressed as a flight ended) must not
        // fire in the next flight.
        if ((s_endAction.load() != kEndNone || s_warpOnEnd.load()) && !inFlight() && nowMs() - s_actionSetMs > 5000)
        {
            s_endAction.store(kEndNone);
            s_warpOnEnd.store(false);
        }

        if (s_keepFlags != 0 && s_hooksOk)
        {
            uint8_t *rdram = runtime.memory().getRDRAM();
            const uint32_t f = rd32(rdram, kFlagWord);
            if ((f & s_keepFlags) != s_keepFlags)
                wr32(rdram, kFlagWord, f | s_keepFlags);
        }

        // Speed sampling.
        ++s_hostFrames;
        s_worstHostMs = std::max(s_worstHostMs, GetFrameTime() * 1000.0f);
        const long long now = nowMs();
        const uint64_t tickNow = runtime.eeScheduler().currentVSyncTick();
        if (s_lastSampleMs == 0)
        {
            s_lastSampleMs = now;
            s_lastTick = tickNow;
        }
        else if (now - s_lastSampleMs >= 250)
        {
            const float secs = static_cast<float>(now - s_lastSampleMs) / 1000.0f;
            s_guestNow = static_cast<float>(tickNow - s_lastTick) / secs;
            s_hostNow = static_cast<float>(s_hostFrames) / secs;
            s_guestHist[s_histPos] = s_guestNow;
            s_hostHist[s_histPos] = s_hostNow;
            s_histPos = (s_histPos + 1) % kHist;
            s_worstHostMsShown = s_worstHostMs;
            s_worstHostMs = 0.0f;
            s_hostFrames = 0;
            s_lastSampleMs = now;
            s_lastTick = tickNow;
        }
    }

    void histStats(const float *h, float &mn, float &avg)
    {
        mn = 1e9f;
        float sum = 0.0f;
        int n = 0;
        for (int i = 0; i < kHist; ++i)
        {
            if (h[i] <= 0.0f)
                continue;
            mn = std::min(mn, h[i]);
            sum += h[i];
            ++n;
        }
        if (n == 0)
            mn = 0.0f;
        avg = n ? sum / static_cast<float>(n) : 0.0f;
    }

    void drawOverlay(const uint8_t *rdram)
    {
        ImGui::SetNextWindowPos(ImVec2(8.0f, 8.0f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.55f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                       ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
        if (ImGui::Begin("##lsdev_overlay", nullptr, flags))
        {
            const ImVec4 col = s_guestNow >= 57.0f ? ImVec4(0.4f, 1.0f, 0.4f, 1.0f)
                               : s_guestNow >= 40.0f ? ImVec4(1.0f, 0.85f, 0.3f, 1.0f)
                                                     : ImVec4(1.0f, 0.4f, 0.4f, 1.0f);
            ImGui::TextColored(col, "Game %.1f fps", s_guestNow);
            ImGui::SameLine();
            ImGui::Text("| Host %.0f fps | worst %.1f ms", s_hostNow, s_worstHostMsShown);
            const int fid = flightMissionId(rdram);
            const int id = inFlight() && fid >= 0 ? fid : static_cast<int>(rd32(rdram, kMissionId));
            ImGui::Text("Mission %d (id %d)%s%s%s", id + 1, id, inFlight() ? " | in flight" : "",
                        s_god.load() ? " | INVINCIBLE" : "",
                        g_lsDevCheatFlags.load() ? " | NO-CRASH" : "");
        }
        ImGui::End();
    }

    void drawMenu(PS2Runtime &runtime)
    {
        uint8_t *rdram = runtime.memory().getRDRAM();
        ImGui::SetNextWindowSize(ImVec2(470.0f, 640.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(40.0f, 40.0f), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Developer Menu (F10)", &s_menuVisible))
        {
            ImGui::End();
            return;
        }

        if (s_openAt)
            ImGui::SetScrollY(static_cast<float>(std::atof(s_openAt)));
        if (!s_hooksOk)
            ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Game hooks NOT installed (wrong ELF?). Cheats and warps are off.");

        if (ImGui::Button("GRAPHICS PANEL"))
            ls_gfx::toggle();

        const bool flying = inFlight();
        const int menuId = static_cast<int>(rd32(rdram, kMissionId));
        const int fid = flightMissionId(rdram);
        const int curId = flying && fid >= 0 ? fid : menuId;
        const int mode = static_cast<int>(rd32(rdram, kGameMode));
        ImGui::Text("State: %s   Game mode: %d%s", flying ? "IN FLIGHT" : "menus / loading", mode,
                    mode == 0 ? " (campaign)" : "");
        ImGui::Text("Current mission: Mission %d (id %d)%s", curId + 1, curId, flying ? "  [loaded by this flight]" : "");
        if (flying && menuId != curId)
            ImGui::TextDisabled("Menu selection id: %d", menuId);
        const int armed = s_armedMission.load();
        if (armed >= 0)
            ImGui::TextColored(ImVec4(1, 0.85f, 0.3f, 1), "Armed: mission id %d, used at the next campaign takeoff", armed);

        // ---------------- Missions ----------------
        if (ImGui::CollapsingHeader("Arcade flight", ImGuiTreeNodeFlags_DefaultOpen))
            ls_flight::drawTuning();

        if (ImGui::CollapsingHeader("HUD and textures", ImGuiTreeNodeFlags_DefaultOpen))
        {
            Ps2xGraphicsSettings &g = ps2xGraphics();
            ImGui::BeginDisabled(g.renderer != 1);
            bool hd = g.hdTextures != 0;
            if (ImGui::Checkbox("HD textures (off = original)", &hd))
            {
                g.hdTextures = hd ? 1 : 0;
                ls_gfx::changed();
            }
            auto effect = [](const char *name, float &value, float usual, int most = 200) {
                int percent = static_cast<int>(std::lround(value * 100.0f));
                bool on = percent > 0;
                ImGui::PushID(name);
                if (ImGui::Checkbox("##on", &on))
                {
                    value = on ? usual : 0.0f;
                    ls_gfx::changed();
                }
                ImGui::SameLine();
                if (ImGui::SliderInt(name, &percent, 0, most, percent > 0 ? "%d%%" : "off"))
                {
                    value = static_cast<float>(percent) / 100.0f;
                    ls_gfx::changed();
                }
                ImGui::PopID();
            };
            static const std::remove_reference_t<decltype(g)> usual;
            effect("Ground detail (mission 2)", g.groundDetail, usual.groundDetail);
            effect("Distance haze (mission 2)", g.haze, usual.haze);
            effect("Sunlight and shadows (mission 2)", g.groundLight, usual.groundLight, 100);
            effect("Cloud shadows (mission 2)", g.cloudShadows, usual.cloudShadows, 100);
            effect("Desert sky (mission 2)", g.skyLight, usual.skyLight, 100);
            effect("Light beams, wisps, sand (mission 2)", g.airLife, usual.airLife);
            effect("Clouds: how many (mission 2)", g.clouds, usual.clouds, 100);
            effect("Clouds: wind (mission 2)", g.cloudWind, usual.cloudWind, 300);
            bool rocks = g.rocks != 0;
            if (ImGui::Checkbox("3D rocks (mission 2)", &rocks))
            {
                g.rocks = rocks ? 1 : 0;
                ls_gfx::changed();
            }
            bool buildings = g.buildings != 0;
            if (ImGui::Checkbox("Detailed targets (mission 2)", &buildings))
            {
                g.buildings = buildings ? 1 : 0;
                ls_gfx::changed();
            }
            bool sharp = g.hudRemaster != 0;
            if (ImGui::Checkbox("Sharp HUD (off = original)", &sharp))
            {
                g.hudRemaster = sharp ? 1 : 0;
                ls_gfx::changed();
            }
            ImGui::BeginDisabled(!sharp);
            int thick = static_cast<int>(std::lround(g.hudLine * 100.0f));
            if (ImGui::SliderInt("Line thickness (100 = original)", &thick, 30, 150, "%d%%"))
            {
                g.hudLine = static_cast<float>(thick) / 100.0f;
                ls_gfx::changed();
            }
            ImGui::EndDisabled();
            ImGui::EndDisabled();
        }

        if (ImGui::CollapsingHeader("Missions", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::TextWrapped("Campaign missions. Warp in flight ends the current flight and opens the briefing of the "
                               "chosen mission; in the menus it arms the mission for your next campaign takeoff "
                               "(start any campaign mission, you get the armed one).");
            char label[64];
            std::snprintf(label, sizeof(label), "Mission %d%s", s_selMission + 1,
                          missionDataExists(rdram, s_selMission) ? "" : "  (no data)");
            if (ImGui::BeginCombo("Target", label))
            {
                for (int i = 0; i < kCampaignMissions; ++i)
                {
                    char item[64];
                    std::snprintf(item, sizeof(item), "Mission %d  (id %d)%s%s", i + 1, i,
                                  missionDataExists(rdram, i) ? "" : "  (no data)", i == curId ? "  <- current" : "");
                    if (ImGui::Selectable(item, s_selMission == i))
                        s_selMission = i;
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Prev") && s_selMission > 0)
                --s_selMission;
            ImGui::SameLine();
            if (ImGui::SmallButton("Next") && s_selMission < kCampaignMissions - 1)
                ++s_selMission;

            auto warpTo = [&](int id)
            {
                s_armedMission.store(id);
                if (inFlight())
                {
                    s_actionSetMs = nowMs();
                    s_warpOnEnd.store(true);
                    s_endAction.store(kEndFail);
                }
                else
                {
                    wr32(rdram, kMissionId, static_cast<uint32_t>(id));
                }
                std::fprintf(stderr, "[devmenu] warp to mission id %d (%s)\n", id, inFlight() ? "ending flight" : "armed");
            };

            ImGui::BeginDisabled(!s_hooksOk);
            if (ImGui::Button(flying ? "Warp now" : "Arm for next takeoff"))
                warpTo(s_selMission);
            ImGui::SameLine();
            const int nextId = nextCampaignMission(rdram, curId);
            ImGui::BeginDisabled(nextId < 0);
            if (ImGui::Button("Next mission") && nextId >= 0)
            {
                s_selMission = nextId;
                warpTo(s_selMission);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Disarm"))
            {
                s_armedMission.store(-1);
                s_warpOnEnd.store(false);
            }
            ImGui::Checkbox("Skip briefing after a warp (experimental)", &s_skipBriefingUi);

            ImGui::InputInt("Other mission id", &s_customId);
            s_customId = std::clamp(s_customId, 0, 63);
            ImGui::SameLine();
            if (ImGui::Button("Go##custom"))
                warpTo(s_customId);
            ImGui::TextDisabled("Extra ids seen in the game's own debug list: 20 25 26 28 29 30 32 34");

            ImGui::Separator();
            ImGui::BeginDisabled(!flying);
            auto endFlight = [&](int action)
            {
                s_actionSetMs = nowMs();
                s_warpOnEnd.store(false);
                s_endAction.store(action);
            };
            if (ImGui::Button("Complete mission (win)"))
                endFlight(kEndWin);
            ImGui::SameLine();
            if (ImGui::Button("Fail mission"))
                endFlight(kEndFail);
            ImGui::SameLine();
            if (ImGui::Button("Restart mission"))
                endFlight(kEndRestart);
            ImGui::EndDisabled();
            if (!flying)
                ImGui::TextDisabled("Win / fail / restart work only while flying (and not paused).");
            ImGui::EndDisabled();
        }

        // ---------------- Cheats ----------------
        if (ImGui::CollapsingHeader("Cheats", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::BeginDisabled(!s_hooksOk);
            ImGui::Checkbox("Invincible (player takes no damage)", &s_godUi);
            ImGui::SameLine();
            ImGui::TextDisabled("blocked: %u", s_damageBlocked.load());
            ImGui::EndDisabled();
            ImGui::Checkbox("Enemies never shoot you", &s_peaceUi);
            ImGui::Checkbox("No crash: ground, sea, ship hulls", &s_noCrashTerrain);
            ImGui::Checkbox("No crash: buildings and objects", &s_noCrashObjects);
            ImGui::TextWrapped("With no-crash on you fly through what you hit instead of exploding. Turn it on "
                               "after takeoff and off before landing; on the carrier deck it can drop you through.");
        }

        // ---------------- Performance ----------------
        if (ImGui::CollapsingHeader("Performance", ImGuiTreeNodeFlags_DefaultOpen))
        {
            if (ImGui::Checkbox("FPS overlay (stays on when this menu is closed)", &ps2xGraphics().fpsCounter))
                ps2xGraphicsSave();
            float gMin = 0, gAvg = 0, hMin = 0, hAvg = 0;
            histStats(s_guestHist, gMin, gAvg);
            histStats(s_hostHist, hMin, hAvg);
            ImGui::Text("Game speed: %.1f fps  (last 60 s: avg %.1f, min %.1f)", s_guestNow, gAvg, gMin);
            ImGui::Text("Host window: %.1f fps  (avg %.1f, min %.1f), worst frame %.1f ms", s_hostNow, hAvg, hMin,
                        s_worstHostMsShown);
            char ov[32];
            std::snprintf(ov, sizeof(ov), "%.1f fps", s_guestNow);
            ImGui::PlotLines("##guest", s_guestHist, kHist, s_histPos, ov, 0.0f, 70.0f, ImVec2(-1.0f, 70.0f));
            if (ImGui::Button("Reset history"))
            {
                std::fill(std::begin(s_guestHist), std::end(s_guestHist), 0.0f);
                std::fill(std::begin(s_hostHist), std::end(s_hostHist), 0.0f);
            }
            ImGui::SameLine();
            ImGui::TextDisabled("F9 = texture dump + screenshot, F1 = runtime debugger");
        }

        // ---------------- Unlocks / raw flags ----------------
        if (ImGui::CollapsingHeader("Unlocks and game debug flags", ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::TextWrapped("Bits of the game's own flag word (0x4585F8). The title-screen secret codes set 0x100, "
                               "0x200 and 0x400. Checked bits are re-applied every frame. They may end up in your "
                               "save file.");
            struct Bit
            {
                unsigned mask;
                const char *name;
            };
            static const Bit bits[] = {
                {0x100u, "0x100  hidden pilot (\"ura pilot\" code)"},
                {0x200u, "0x200  hidden plane (\"ura plane\" code)"},
                {0x400u, "0x400  F-25 (\"ura F25\" code)"},
                {0x001u, "0x001  dev: force clear with a button combo at flight end"},
                {0x002u, "0x002  dev: skip flight with a held button at takeoff"},
                {0x008u, "0x008  dev: debug screen from the title"},
            };
            for (const Bit &b : bits)
            {
                bool on = (s_keepFlags & b.mask) != 0;
                if (ImGui::Checkbox(b.name, &on))
                    s_keepFlags = on ? (s_keepFlags | b.mask) : (s_keepFlags & ~b.mask);
            }
            ImGui::Text("Flag word now: 0x%08X", rd32(rdram, kFlagWord));
        }

        ImGui::End();
    }

    void draw(PS2Runtime &runtime)
    {
        if (overlayVisible())
            drawOverlay(runtime.memory().getRDRAM());
        if (s_menuVisible)
            drawMenu(runtime);
    }
}

PS2_REGISTER_GAME_OVERRIDE("Lethal Skies developer menu", "SLUS_203.86", 0, 0, ls_dev::apply)
