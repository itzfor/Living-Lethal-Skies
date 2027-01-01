// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Lethal Skies: optional arcade flight model for the player's plane (spec:
// docs/superpowers/specs/2026-12-21-arcade-flight-design.md in the project root).
//
// Player flight path (from the game's symbols): HandleControl(PLANE *, PAD_ctrl *) (0x1acfa8) turns the pad into a
// control vector {pitch, rudder, roll} (each about -1..1, clamped to the plane's limits) and calls
// PlnCtl(PLANE *, VECTOR *control) (0x1ad7a8), its only caller, which moves the control surfaces. AI planes fly
// through CPlanePilot::Maneuver -> FakeModeCtl instead and never reach PlnCtl.

#include <cmath>
#include <string>
#include <map>

uint16_t ps2xPad0Buttons(); // Kernel/Stubs/Pad.cpp
#include "Kernel/Stubs/Pad.h"   // setPadOverrideState, for the flight test
#include <atomic>
#include <thread>

extern std::atomic<bool> g_ps2xTargetLook; // ps2_pad.cpp: the target button of "AC Controls" or K&M is held: look at the target now
extern std::atomic<bool> g_ps2xRadarLand; // ps2_pad.cpp: the radar shows the land below
extern std::atomic<long long> g_ps2xSteeredMs; // ps2_pad.cpp: the game pauses when another program comes to the front
extern std::atomic<bool> g_ps2xTestAirborne; // the test pilot has taken off (ps2_remote.inl waits for it)

namespace ls_flight
{
    constexpr uint32_t fnPlnCtl = 0x001AD7A8u;
    constexpr uint32_t fnHandleControl = 0x001ACFA8u;

    PS2Runtime::RecompiledFunction s_origPlnCtl = nullptr;
    PS2Runtime::RecompiledFunction s_origHandleControl = nullptr;
    // HandleControl runs only for planes a person flies (pad = the game's pad block at 0x2EA7D8); AI pilots call
    // PlnCtl directly. PlnCtl inside HandleControl is therefore the human's.
    bool s_inHuman = false;
    struct TestStep { int frames; uint16_t press; uint8_t lx, ly; const char *name; };
    constexpr uint16_t bR1 = 1u << 11, bL1 = 1u << 10, bL2 = 1u << 8, bX = 1u << 14;
    // "level" is an autopilot: wings level, climb to 1500 then hold level flight.
    const TestStep kSteps[] = {
        {90, bR1, 128, 255, "climb"},        {480, bR1, 128, 128, "level"},
        {120, bR1, 128, 255, "pull"},        {420, bR1, 128, 128, "level"},
        {120, bR1 | bL1, 128, 255, "highg"}, {420, bR1, 128, 128, "level"},
        {180, bR1, 255, 128, "roll"},         {420, bR1, 128, 128, "level"},
        {180, bR1 | bL2, 128, 128, "yaw"},    {420, bR1, 128, 128, "level"},
        {216, bR1, 128, 255, "switch"},       {420, bR1, 128, 128, "level"}, // the model flips every 24 frames (8 times)
    };
    constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));
    std::atomic<long long> s_lastHumanMs{0};
    bool s_testFlying = false;
    int s_testFrame = 0, s_testStep = 0, s_testPass = 0;
    int s_forcedModel = -1; // the test's model while it runs
    float s_homeX = 0.0f, s_homeZ = 0.0f; // launch point: the autopilot turns back to it (mission area border)


    void testLanded(uint8_t *rdram);
    void hookHandleControl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        static const bool log = std::getenv("PS2X_FLIGHT_DUMP") != nullptr;
        if (log)
        {
            static std::map<uint64_t, long long> seen;
            const uint64_t key = (uint64_t(GPR_U32(ctx, 4)) << 32) | GPR_U32(ctx, 5);
            const long long now = ls_dev::nowMs();
            auto it = seen.find(key);
            if (it == seen.end() || now - it->second > 5000)
            {
                std::fprintf(stderr, "[flight] HandleControl plane=%08x pad=%08x ra=%08x\n", GPR_U32(ctx, 4), GPR_U32(ctx, 5), GPR_U32(ctx, 31));
                seen[key] = now;
            }
        }
        s_inHuman = true;
        s_origHandleControl(rdram, ctx, rt);
        testLanded(rdram);
        s_inHuman = false;
    }

    // PS2X_FLIGHT_DUMP=<file>: every 100 ms, the control vector and the first 0x400 bytes of the plane (floats), for
    // mapping the plane's state.
    void dumpPlane(const uint8_t *rdram, uint32_t plane, uint32_t control)
    {
        static const char *path = std::getenv("PS2X_FLIGHT_DUMP");
        if (!path)
            return;
        static FILE *f = std::fopen(path, "w");
        static long long next = 0;
        const long long now = ls_dev::nowMs();
        if (!f || now < next || plane == 0 || plane >= 0x2000000u - 0x400u)
            return;
        next = now + 100;
        float c[3] = {};
        std::memcpy(c, rdram + (control & 0x1FFFFFFu), sizeof(c));
        std::fprintf(f, "t=%lld plane=%08x ctl=%.3f %.3f %.3f |", now, plane, c[0], c[1], c[2]);
        for (uint32_t o = 0; o < 0x400u; o += 4u)
        {
            float v = 0.0f;
            std::memcpy(&v, rdram + plane + o, 4);
            std::fprintf(f, " %.5g", v);
        }
        std::fprintf(f, "\n");
        std::fflush(f);
    }

    // PLANE fields (mapped from a recorded flight, 2026-12-21). Y is down (altitude = -pos.y).
    constexpr uint32_t oSpeed = 0x1C;     // |velocity|
    constexpr uint32_t oCtl = 0xA0;       // last control vector {pitch, rudder, roll} after clamping
    constexpr uint32_t oPos = 0xD0;       // world position
    constexpr uint32_t oEuler = 0xE0;     // {pitch, yaw, roll} angles (radians)
    constexpr uint32_t oVel = 0xF0;       // world velocity
    constexpr uint32_t oRate = 0x100;     // body rates {pitch (+ = control pitch +), yaw (+ = rudder -), roll (+ = roll +)}
    constexpr uint32_t oAxisX = 0x120;    // body axes in world space (rows of the rotation matrix)
    constexpr uint32_t oAxisY = 0x130;
    constexpr uint32_t oAxisZ = 0x140;    // nose
    constexpr uint32_t oFuel = 0x22B0;    // fuel left; the full tank is next to it
    constexpr uint32_t oFuelMax = 0x22B4;
    constexpr uint32_t oTemp = 0x2474;    // engine temperature, 30..100; power is capped at 90% from 81 and 70% from 91
    constexpr uint32_t oFlags = 0x22CC;   // 0x40000: controls locked (catapult, ground handling)

    struct V3
    {
        float x, y, z;
    };
    inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    inline float len(V3 a) { return std::sqrt(dot(a, a)); }
    inline V3 scale(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
    inline V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

    inline float rdF(const uint8_t *rdram, uint32_t a) { float v; std::memcpy(&v, rdram + (a & 0x1FFFFFFu), 4); return v; }
    inline void wrF(uint8_t *rdram, uint32_t a, float v) { std::memcpy(rdram + (a & 0x1FFFFFFu), &v, 4); }
    inline V3 rdV(const uint8_t *rdram, uint32_t a) { return {rdF(rdram, a), rdF(rdram, a + 4), rdF(rdram, a + 8)}; }
    inline void wrV(uint8_t *rdram, uint32_t a, V3 v) { wrF(rdram, a, v.x); wrF(rdram, a + 4, v.y); wrF(rdram, a + 8, v.z); }

    // Angle of attack (radians): the velocity's angle to the nose in the plane's vertical plane.
    float angleOfAttack(const uint8_t *rdram, uint32_t plane)
    {
        const V3 v = rdV(rdram, plane + oVel);
        return std::atan2(dot(v, rdV(rdram, plane + oAxisY)), std::max(1e-3f, dot(v, rdV(rdram, plane + oAxisZ))));
    }

    // PS2X_FLIGHT_LOG=1: the human plane's state every 100 ms.
    void logFlight(const uint8_t *rdram, uint32_t plane, const float *ctl, bool arcade)
    {
        static const bool on = std::getenv("PS2X_FLIGHT_LOG") != nullptr;
        static long long next = 0;
        const long long now = ls_dev::nowMs();
        if (!on || now < next)
            return;
        next = now + 100;
        const V3 e = rdV(rdram, plane + oEuler), w = rdV(rdram, plane + oRate);
        std::fprintf(stderr, "[flt] t=%lld %s spd=%.1f alt=%.0f aoa=%.1f pitch=%.1f roll=%.1f rate=%.2f,%.2f,%.2f ctl=%.2f,%.2f,%.2f lock=%d hg=%d step=%s fuel=%.1f/%.0f temp=%.2f\n",
                     now, arcade ? "arc" : "org", rdF(rdram, plane + oSpeed), -rdF(rdram, plane + oPos + 4),
                     angleOfAttack(rdram, plane) * 57.2958f, e.x * 57.2958f, e.z * 57.2958f, w.x, w.y, w.z, ctl[0], ctl[1], ctl[2],
                     (ls_dev::rd32(rdram, plane + oFlags) & 0x40000u) ? 1 : 0,
                     (static_cast<uint16_t>(~ps2xPad0Buttons()) & 0x0C00u) == 0x0C00u ? 1 : 0,
                     s_testFlying ? kSteps[s_testStep].name : "-", rdF(rdram, plane + oFuel), rdF(rdram, plane + oFuelMax),
                     rdF(rdram, plane + oTemp));
    }

    // Options > graphics > Flight model (graphics.ini flightModel). PS2X_ARCADE_TEST=1 forces it on for tests.
    bool arcadeOn()
    {
        static const bool env = std::getenv("PS2X_ARCADE_TEST") != nullptr;
        if (s_forcedModel >= 0)
            return s_forcedModel == 1;
        return env || ps2xGraphics().flightModel == 1;
    }
    uint32_t s_humanPlane = 0;
    float s_humanCtl[3] = {};
    constexpr uint32_t fnPlaneTick = 0x001AC4D8u;
    PS2Runtime::RecompiledFunction s_origPlaneTick = nullptr;

    // The CPlane object (Plane_Tick's argument) holds the master flight state; the PLANE fields above are copies
    // Plane_Tick rewrites every frame. Writing these before Plane_Tick changes the flight.
    constexpr uint16_t kL1R1 = (1u << 10) | (1u << 11); // pad bits L1, R1
    constexpr uint32_t cPlanePtr = 0x190; // CPlane -> PLANE
    constexpr uint32_t cVel = 0x50;
    constexpr uint32_t cRate = 0x60;      // body rates, as PLANE+0x100
    constexpr uint32_t cAxisZ = 0xA0;     // nose (rows at 0x80, 0x90, 0xA0 as PLANE+0x120..0x140)

    inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

    // Fine aim: a softer centre with the same full deflection. x = the stick's share of full, 0..1.
    inline float softCentre(float x, float amount)
    {
        x = clampf(x, 0.0f, 1.0f);
        return 1.0f - amount + amount * x * x;
    }
    inline float shapedPitch(float c, float amount) { return c * softCentre(c > 0.0f ? c / 0.975f : c / -0.65f, amount); }

    float s_yawSpeed = 0.0f; // the best speed since the rudder was pressed; 0 = not pressed
    float s_slip = 0.0f;     // last frame's angle of the nose to the side of the flight path (radians)
    bool s_hasSlip = false;
    float s_hg = 0.0f; // how far the high-G turn is in, 0..1 (eased)

    // How hard the plane's own rudders turn it: area x how far behind x how far they turn. F-22 30, YF-23 1.4 (in the game's data its slanted tails
    // have no area, and one small fin that turns by 2 degrees stands in for them). The plane's parts: tests/wings.py
    float rudderStrength(const uint8_t *rdram, uint32_t plane)
    {
        float sum = 0.0f;
        const uint32_t n = std::min(ls_dev::rd32(rdram, plane + 8u), 16u);
        for (uint32_t k = 0; k < n; ++k)
        {
            const uint32_t part = plane + 0x1C0u + k * 0x230u;
            if ((ls_dev::rd32(rdram, part + 0xCCu) & 0x800u) != 0u)
                sum += std::fabs(rdF(rdram, part + 0x30u) * rdF(rdram, part + 8u) * rdF(rdram, part + 0x40u));
        }
        static float said = -1.0f;
        if (sum != said)
            std::fprintf(stderr, "[yaw] rudder strength %.2f\n", said = sum);
        return sum;
    }
    bool weakRudder(const uint8_t *rdram, uint32_t plane) { return rudderStrength(rdram, plane) < 4.0f; }

    // Arcade handling, once per frame before the game's step. The plane flies on the game's own physics; this adds
    // the high-G turn, stall protection and an optional stronger pull (F10 > Arcade flight).
    void arcadeCorrect(uint8_t *rdram, uint32_t obj, uint32_t plane, const float *ctl)
    {
        const float speed = rdF(rdram, plane + oSpeed);
        const float authority = clampf((speed - 80.0f) / 120.0f, 0.0f, 1.0f); // fades in from 80 to 200
        if ((ls_dev::rd32(rdram, plane + oFlags) & 0x40000u) || authority <= 0.0f)
        {
            s_hg = s_yawSpeed = 0.0f;
            s_hasSlip = false;
            return;
        }
        const Ps2xArcadeTuning t = ps2xGraphics().arcade;
        // High-G turn: brake (L1) and throttle (R1) held together pull harder and bleed speed.
        const uint16_t pressed = static_cast<uint16_t>(~ps2xPad0Buttons());
        const float want = (pressed & kL1R1) == kL1R1 && speed > 150.0f ? 1.0f : 0.0f;
        const float step = t.highGEase > 0.02f ? 1.0f / (60.0f * t.highGEase) : 1.0f;
        s_hg += clampf(want - s_hg, -step, step);

        // The nose hangs on the flight path like a spring with little damping: each rudder tap set it swinging for a
        // second or more (period 0.6 s), and the camera, fixed to the plane, with it. Damp the change of the angle between them
        // only, so a held rudder turns as fast as in the original at any speed. The YF-23's soft tail swings slowly (every 4.5 s) and has little
        // push: the full damping held it still, it needs a tenth.
        const V3 way = rdV(rdram, obj + cVel);
        const float slip = -std::atan2(dot(way, rdV(rdram, obj + cAxisZ - 0x20u)), std::max(1.0f, dot(way, rdV(rdram, obj + cAxisZ))));
        if (s_hasSlip)
            wrF(rdram, obj + cRate + 4u, rdF(rdram, obj + cRate + 4u) - clampf((slip - s_slip) * 60.0f, -1.0f, 1.0f) * 0.3f * t.yawSmooth * authority * (weakRudder(rdram, plane) ? 0.1f : 1.0f));
        s_slip = slip;
        s_hasSlip = true;

        // Pitch: roll stays the game's own.
        float w = rdF(rdram, obj + cRate);
        w += (shapedPitch(ctl[0], t.fineAim) * 1.5f - w) * 0.2f * clampf(t.pull, 0.0f, 1.5f) * (1.0f - s_hg) * authority;
        w += (ctl[0] * 2.6f * t.highG - w) * 0.3f * s_hg * authority;
        wrF(rdram, obj + cRate, w);

        // Turn the velocity toward the nose: always in the high-G turn; otherwise only near a stall (the angle between
        // them from 14 to 20 degrees), because doing it all the time doubles the normal pull (109 against 58 deg/s).
        const V3 v = rdV(rdram, obj + cVel);
        const float s = len(v);
        if (s < 1.0f)
            return;
        const V3 dir = scale(v, 1.0f / s), nose = rdV(rdram, obj + cAxisZ);
        if (dot(dir, nose) < 0.0f)
            return;
        const float angle = std::acos(clampf(dot(dir, nose), -1.0f, 1.0f)) * 57.2958f;
        const float follow = std::max(t.noseFollow * clampf((angle - 14.0f) / 6.0f, 0.0f, 1.0f), s_hg);
        V3 nd = add(dir, scale(add(nose, scale(dir, -1.0f)), 0.1f * follow * authority));
        nd = scale(nd, 1.0f / len(nd));
        float out = s * std::pow(1.0f - t.highGLoss, s_hg / 60.0f);
        // Rudder (L2/R2): costs extra speed, or (below 0) gives back what was lost since it was pressed, never more.
        const float yaw = clampf(std::fabs(ctl[1]), 0.0f, 1.0f);
        s_yawSpeed = yaw > 0.1f ? std::max(s_yawSpeed, s) : 0.0f;
        if (yaw > 0.1f && t.yawLoss > 0.0f)
            out *= std::pow(1.0f - t.yawLoss, yaw / 60.0f);
        else if (yaw > 0.1f && t.yawLoss < 0.0f && s_hg <= 0.0f)
            out = std::max(out, std::min(s_yawSpeed, out * (1.0f - t.yawLoss * yaw / 60.0f)));
        wrV(rdram, obj + cVel, scale(nd, out));
    }

    // The control vector, before the game's control step.
    void shapeControls(uint8_t *rdram, uint32_t plane, uint32_t control, const float *ctl)
    {
        if (ls_dev::rd32(rdram, plane + oFlags) & 0x40000u)
            return;
        const float speed = rdF(rdram, plane + oSpeed);
        if (speed < 80.0f)
            return;
        const Ps2xArcadeTuning t = ps2xGraphics().arcade;
        // Fine aim fades out in the high-G turn, which uses the full pull.
        wrF(rdram, control, shapedPitch(ctl[0], t.fineAim * (1.0f - s_hg)));
        wrF(rdram, control + 4, ctl[1] * (weakRudder(rdram, plane) ? std::min(1.0f, t.rudder * 1.6f) : t.rudder)); // the YF-23 needs all of its rudder
        float roll = ctl[2] * softCentre(std::fabs(ctl[2]) / 0.69f, t.fineAim) * t.roll;
        const float bank = rdF(rdram, plane + oEuler + 8);
        if (t.level > 0.0f && std::fabs(ctl[2]) < 0.03f && std::fabs(bank) < 1.6f)
            roll = t.level * clampf(-bank - 0.35f * rdF(rdram, plane + oRate + 8), -0.5f, 0.5f);
        wrF(rdram, control + 8, roll);
    }

    // F10 > Arcade flight. Changes apply at once and are saved to graphics.ini.
    void drawTuning()
    {
        Ps2xGraphicsSettings &g = ps2xGraphics();
        Ps2xArcadeTuning &t = g.arcade;
        bool on = g.flightModel == 1;
        if (ls_gfx::check("Arcade flight on", &on))
            g.flightModel = on ? 1 : 0;
        const auto percent = [](const char *label, float *v, float mn, float mx)
        {
            float p = *v * 100.0f;
            if (ls_gfx::sliderF(label, &p, mn, mx, "%.0f%%"))
                *v = clampf(p, mn, mx) / 100.0f;
        };
        ImGui::BeginDisabled(!on);
        ImGui::PushItemWidth(200.0f);
        ImGui::TextDisabled("High-G turn (hold L1 + R1 and pull)");
        percent("Turn strength", &t.highG, 40.0f, 160.0f);
        percent("Speed lost per second", &t.highGLoss, 0.0f, 50.0f);
        ls_gfx::sliderF("Ease in / out (seconds)", &t.highGEase, 0.0f, 1.0f, "%.2f");
        percent("White vapour on the wings", &t.vapour, 0.0f, 200.0f);
        ImGui::TextDisabled("Normal flying");
        percent("Extra pull (0 = original)", &t.pull, 0.0f, 150.0f);
        percent("Roll speed (100 = original)", &t.roll, 30.0f, 100.0f);
        percent("Rudder L2/R2 (100 = original)", &t.rudder, 0.0f, 100.0f);
        percent("Yaw speed loss (0 = original)", &t.yawLoss, -30.0f, 50.0f);
        percent("Yaw smoothness (0 = original)", &t.yawSmooth, 0.0f, 100.0f);
        percent("Fine aim (0 = original)", &t.fineAim, 0.0f, 80.0f);
        percent("Stall protection (0 = original)", &t.noseFollow, 0.0f, 100.0f);
        percent("Auto-level wings (0 = off)", &t.level, 0.0f, 100.0f);
        ImGui::TextDisabled("Engine (100 = original: overheating cuts power, the tank can run dry)");
        percent("Engine heat", &t.heat, 0.0f, 100.0f);
        percent("Fuel use (0 = unlimited)", &t.fuel, 0.0f, 100.0f);
        ImGui::TextDisabled("Target camera (hold Triangle; tap it to change weapon)");
        ls_gfx::sliderF("Camera turn speed", &t.camSpeed, 60.0f, 600.0f, "%.0f deg/s");
        ImGui::TextDisabled("Targets (Square: next): the closest in front of the nose comes first");
        ls_gfx::sliderF("Counts as in front", &t.frontCone, 5.0f, 90.0f, "%.0f deg");
        percent("Missile lock time (100 = original)", &t.lockTime, 5.0f, 100.0f);
        ImGui::TextDisabled("Gun and unguided rockets against ground targets and ships");
        percent("Hit size (0 = original)", &t.hitSize, 0.0f, 300.0f);
        percent("Hull damage, big ships (0 = original)", &t.hullDamage, 0.0f, 100.0f);
        ImGui::TextDisabled("Enemies");
        percent("Aim of ship and ground guns (100 = original)", &t.gunSkill, 0.0f, 100.0f);
        percent("Hits push and bend your flight (100 = original)", &t.hitBend, 0.0f, 100.0f);
        percent("Sound of other jets (0 = original)", &t.jetSound, 0.0f, 200.0f);
        ls_gfx::check("Burning wrecks, smoke over destroyed targets", &t.debris);
        ls_gfx::check("New crash of your own plane", &t.crash);
        ImGui::TextDisabled("Mission 12: wind above 300 m");
        percent("Storm wind (100 = original)", &t.stormWind, 0.0f, 100.0f);
        ImGui::PopItemWidth();
        if (ImGui::Button("Reset arcade sliders"))
        {
            t = Ps2xArcadeTuning{};
            ls_gfx::changed();
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("Changes apply at once and are saved. Ctrl+click a slider to type a value.");
    }

    // After the game's step: scale down what it burned, leaked and heated. Refuelling and cooling are untouched.
    void easeFuelAndHeat(uint8_t *rdram, uint32_t plane, float fuelBefore, float tempBefore)
    {
        const Ps2xArcadeTuning t = ps2xGraphics().arcade;
        const float fuel = rdF(rdram, plane + oFuel), temp = rdF(rdram, plane + oTemp);
        if (t.fuel < 1.0f && fuel < fuelBefore)
        {
            // The last 3% stays: under the low-fuel warning, but never empty (empty ends the flight).
            const float floor = std::min(fuelBefore, 0.03f * rdF(rdram, plane + oFuelMax));
            wrF(rdram, plane + oFuel, std::max(floor, fuelBefore - (fuelBefore - fuel) * t.fuel));
        }
        if (t.heat < 1.0f)
        {
            float now = temp > tempBefore ? tempBefore + (temp - tempBefore) * t.heat : temp;
            if (now > 80.0f) // already hotter when arcade was switched on: cool down to it
                now = std::max(80.0f, std::min(now, tempBefore - 0.1f));
            wrF(rdram, plane + oTemp, now);
        }
    }

    std::atomic<long long> s_arcadeFlyingMs{0}; // last arcade step of the player's plane
    int s_cut[3] = {};            // log only: calls the runtime paused halfway (inJoy, setCamAngle, Plane_Tick)

    V3 s_testPlace{0.0f, 0.0f, 0.0f}; // flight test only: put the player's plane here before its next step
    bool s_testMove = false;
    uint32_t s_testObj = 0;   // flight test only: the player's CPlane, whose weight and inertia the test logs
    constexpr float s_middleAt[2] = {-10496.0f, -10496.0f}; // the first corner of the map in the middle, as Ps2xCamera::mapAt (the map lies 3 x 3 times)

    void hookPlaneTick(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t obj = GPR_U32(ctx, 4);
        const uint32_t plane = ls_dev::rd32(rdram, obj + cPlanePtr);
        const bool arcade = arcadeOn() && plane != 0 && plane == s_humanPlane;
        if (plane != 0 && plane == s_humanPlane)
            s_testObj = obj;
        const float fuel = arcade ? rdF(rdram, plane + oFuel) : 0.0f, temp = arcade ? rdF(rdram, plane + oTemp) : 0.0f;
        if (arcade)
            arcadeCorrect(rdram, obj, plane, s_humanCtl);
        else if (plane == s_humanPlane)
        {
            s_hg = s_yawSpeed = 0.0f;
            s_hasSlip = false;
        }
        if (s_testMove && plane == s_humanPlane && plane != 0)
        {
            // Every copy of the position in the plane's object.
            const V3 was = rdV(rdram, plane + oPos);
            for (uint32_t at = 0; at < 0x190u; at += 4u)
                if (len(add(rdV(rdram, obj + at), scale(was, -1.0f))) < 30.0f)
                {
                    wrV(rdram, obj + at, s_testPlace);
                }
            s_testMove = false;
        }
        // PS2X_FLIGHT_TEST_PARK=1: no speed and level, as after a landing (with PS2X_FLIGHT_TEST_HOVER on a runway).
        if (plane == s_humanPlane && plane != 0 && ps2xTestVar("PS2X_FLIGHT_TEST_PARK") != nullptr)
        {
            const V3 fast = rdV(rdram, plane + oVel), none{0.0f, 0.0f, 0.0f};
            for (uint32_t at = 0; len(fast) > 5.0f && at < 0x190u; at += 4u)
                if (len(add(rdV(rdram, obj + at), scale(fast, -1.0f))) < 0.05f * len(fast))
                    wrV(rdram, obj + at, none);
            wrV(rdram, plane + oVel, none);
            wrV(rdram, plane + oRate, none);
            wrF(rdram, plane + oSpeed, 0.0f);
            // Level, in every copy of the axes.
            const V3 x = rdV(rdram, plane + oAxisX), y = rdV(rdram, plane + oAxisY), z = rdV(rdram, plane + oAxisZ);
            const float flat = std::max(std::sqrt(z.x * z.x + z.z * z.z), 0.01f), down = y.y < 0.0f ? -1.0f : 1.0f;
            const V3 nose{z.x / flat, 0.0f, z.z / flat}, side{nose.z * down, 0.0f, -nose.x * down};
            const V3 was[3] = {x, y, z}, now[3] = {side, {0.0f, down, 0.0f}, nose};
            for (const uint32_t base : {obj, plane})
                for (uint32_t at = 0; at < 0x190u; at += 4u)
                    for (int k = 0; k < 3; ++k)
                        if (len(add(rdV(rdram, base + at), scale(was[k], -1.0f))) < 0.002f)
                        {
                            wrV(rdram, base + at, now[k]);
                            break;
                        }
        }
        const uint32_t ra = GPR_U32(ctx, 31);
        s_origPlaneTick(rdram, ctx, rt);
        s_cut[2] += ctx->pc != ra;
        if (arcade)
        {
            easeFuelAndHeat(rdram, plane, fuel, temp);
            s_arcadeFlyingMs.store(ls_dev::nowMs());
        }
    }

    // ---- Storm wind (mission 12) ----
    // GetWind returns the wind speed for a position: in mission 12 it grows from 300 m to 100 m/s at 600 m. Called for each
    // wing by GetWindWithTurbulent, which multiplies its gusts by it, so scaling the speed scales both.
    constexpr uint32_t fnGetWind = 0x001B2330u;
    constexpr uint32_t aMissionNo = 0x00315270u;  // from the mission file, 1-based: the number of its MAP (17 flies over map 3, 19 over 5, 20 over 1)
    // The mission itself, 1..20 (found equal in memory copies of 19 missions); the map's number where it makes no sense.
    uint32_t missionNow(uint8_t *rdram)
    {
        const uint32_t n = ls_dev::rd32(rdram, 0x00498780u), map = ls_dev::rd32(rdram, aMissionNo);
        const bool fits = n == map || (n == 17u && map == 3u) || (n == 19u && map == 5u) || (n == 20u && map == 1u);
        return fits ? n : map;
    }
    constexpr uint32_t raWingWind = 0x001B2830u;  // the call in GetWindWithTurbulent; the other caller only shows the wind
    PS2Runtime::RecompiledFunction s_origGetWind = nullptr;

    void hookGetWind(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        // CalcWing's $s2, saved in GetWindWithTurbulent's frame, is the plane's object.
        const bool wing = GPR_U32(ctx, 31) == raWingWind && ls_dev::rd32(rdram, aMissionNo) == 12u && s_humanPlane != 0 && arcadeOn();
        const bool mine = wing && ls_dev::rd32(rdram, ls_dev::rd32(rdram, GPR_U32(ctx, 29) + 0x50u) + cPlanePtr) == s_humanPlane;
        s_origGetWind(rdram, ctx, rt);
        if (!mine || ctx->pc != raWingWind)
            return;
        const float was = ctx->f[0];
        ctx->f[0] *= ps2xGraphics().arcade.stormWind;
        static const bool log = std::getenv("PS2X_FLIGHT_LOG") != nullptr;
        static int calls = 0;
        if (log && was > 0.0f && calls++ % 600 == 0)
            std::fprintf(stderr, "[wind] %.1f -> %.1f\n", was, ctx->f[0]);
    }

    // ---- Target camera (docs/superpowers/specs/2026-12-22-target-camera-design.md in the project root) ----
    // Hold the weapon-change button (Triangle) to look at the current target; a tap still changes the weapon.
    constexpr uint32_t fnInJoy = 0x001156A0u;       // fills PAD[] once per frame
    constexpr uint32_t fnSetCamAngle = 0x00129860u; // the right stick's look angles
    constexpr uint32_t aPadWeapon = 0x2EA7D8u + 0x54u; // PAD[0], weapon-change action, 0..255
    constexpr uint32_t aCamAng = 0x2F8150u;         // look angles from the nose: pitch (+ up), yaw (+ right)
    constexpr uint32_t aCamPos = 0x3D0730u;
    constexpr uint32_t aViewNo = 0x498EF4u;         // 0, 1 outside; 2, 3 from the plane
    constexpr uint32_t aPlayer = 0x498EB8u;
    constexpr uint32_t aLockDefault = 0x3DFAC0u;    // the current weapon's locked objects, 8 per player, -1 = none
    constexpr uint32_t aLockDefaultZ = 0x3DFC00u;   // their distances
    constexpr uint32_t aLockSlots = 0x498F18u;      // how many the weapon can lock, per player
    constexpr uint32_t aObjects = 0x499048u;        // -> objects, 0x130 each, position at +0x20
    constexpr uint32_t aObjectInfo = 0x498990u;     // -> their records, 0x160 each
    constexpr uint32_t aLockIgnore = 0x498F64u;     // object flags the game's own lock-on skips
    constexpr long long kHoldMs = 250;
    constexpr uint32_t aPadNextTarget = 0x2EA7D8u + 0x53u; // PAD[0], change-target action (Square)
    constexpr uint32_t fnHudPanelPut = 0x0012CFD0u;  // draws the enemy boxes
    constexpr uint32_t fnLeftPanelPut = 0x0012E408u; // draws the arrow
    constexpr uint32_t aHumanId = 0x3D06D0u;        // object id of the plane on this screen
    constexpr uint32_t aArrowId = 0x4990B0u;        // the arrow's object, and where its position is
    constexpr uint32_t aArrowPos = 0x3D6D44u;
    constexpr uint32_t aMarkCount = 0x4990B4u;      // plain enemy boxes, at most 16
    constexpr uint32_t aMarkPos = 0x3D73A0u;
    constexpr uint32_t aCandCount = 0x4990A8u;      // enemies the weapon can lock now, per player, at most 16
    // Weapon lock (docs/superpowers/specs/2026-12-22-arcade-lock-parts-x-design.md in the project root)
    // Called by nonAILockOn (0x172CCC) between the game's choice of locks (lockOnFunction, which also works out a radar
    // missile's lock time) and the count of the lock time, which decides whether a missile may be fired.
    constexpr uint32_t fnMissileHatch = 0x0016C328u;
    constexpr uint32_t raLocksChosen = 0x00172CD4u;
    constexpr uint32_t fnBoxLine = 0x0014BD10u;      // one line of a box: x1, y1, x2, y2 (1/16 pixel), colour
    constexpr uint32_t aWeapon = 0x498F10u;          // selected weapon, per player
    constexpr uint32_t aWeaponTable = 0x3A27C0u;     // 0x38 each; +0xD..+0x11: can hit each kind of target
    constexpr uint32_t aLockNeed = 0x4990C0u;        // frames to lock, per player
    constexpr uint32_t aLockPart = 0x3DFB00u;        // the part locked in each slot
    constexpr uint32_t aParts = 0x499054u;           // -> 0x320 per object: part states +8, part positions +0x90
    PS2Runtime::RecompiledFunction s_origMissileHatch = nullptr;
    PS2Runtime::RecompiledFunction s_origBoxLine = nullptr;
    int s_needBase = 0, s_needWritten = 0; // the game's lock time, and the shorter one put in its place
    uint32_t s_needPlayer = 0;
    bool s_markX[16] = {};                 // draw this box as an X: the selected weapon cannot hit it
    PS2Runtime::RecompiledFunction s_origHudPanelPut = nullptr;
    PS2Runtime::RecompiledFunction s_origLeftPanelPut = nullptr;
    // A target is an object, or one part of it (a ship's gun): object id + (part + 1) * 1024, part -1 = the object.
    // angle: degrees off the nose (the aiming circle). tier: 0 the weapon can hit it and it is in front, 1 can hit it,
    // 2 only in front, 3 neither.
    struct Enemy { int id; float dist, angle, score; int tier; };
    int targetObject(int target) { return target & 1023; }
    int targetPart(int target) { return (target >> 10) - 1; }
    std::vector<Enemy> s_enemies; // best choice first: by tier, then by score
    V3 s_lastPos{0.0f, 0.0f, 0.0f}; // where the current target was in the last frame, also once it is destroyed
    bool s_hasLastPos = false;
    int s_target = -1;            // the current target: arrow, camera, weapon lock
    bool s_nextTarget = false;    // the button was pressed
    bool s_nextDown = false;
    long long s_nextMs = 0;
    std::vector<int> s_visited;   // targets already seen in this round of presses
    int s_markCount = 0;
    PS2Runtime::RecompiledFunction s_origInJoy = nullptr;
    PS2Runtime::RecompiledFunction s_origSetCamAngle = nullptr;
    long long s_downMs = 0;     // when the button went down, 0 = up
    int s_tapFrames = 0;        // frames left of a tap passed on to the game
    bool s_lookHeld = false;
    int s_lookTarget = -1;
    float s_lookPitch = 0.0f, s_lookYaw = 0.0f;
    bool s_lookBack = false;    // released: the camera is on its way back to the front
    float s_lookSide = 0.0f;    // the side of a big turn under way: +1, -1, or 0

    bool s_aim = false;         // flight test only: the pilot aims at the current target
    float s_aimPitch = 0.0f, s_aimBank = 60.0f, s_aimRoll = 0.0f, s_aimFloor = 100.0f;

    void hookInJoy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        s_origInJoy(rdram, ctx, rt);
        s_cut[0] += ctx->pc != ra;
        const long long now = ls_dev::nowMs();
        if (now - s_arcadeFlyingMs.load() > 200) // menus, pause, briefing, original mode
        {
            s_downMs = 0;
            s_tapFrames = 0;
            s_lookHeld = false;
            s_nextTarget = false;
            s_nextDown = true; // a press that began in a menu does not count
            return;
        }
        uint8_t &next = rdram[aPadNextTarget];
        if (next && !s_nextDown)
            s_nextTarget = true;
        s_nextDown = next != 0;
        next = 0; // replaces the game's own change among the enemies in lock range
        uint8_t &button = rdram[aPadWeapon];
        if (const bool look = g_ps2xTargetLook.load(std::memory_order_relaxed); button || look)
        {
            if (s_downMs == 0)
                s_downMs = look ? now - kHoldMs : now; // that button's own wait is over
            s_lookHeld = now - s_downMs >= kHoldMs;
        }
        else
        {
            if (s_downMs != 0 && !s_lookHeld)
                s_tapFrames = 3;
            s_downMs = 0;
            s_lookHeld = false;
        }
        button = s_tapFrames > 0 ? 255 : 0;
        if (s_tapFrames > 0)
            --s_tapFrames;
    }

    // Still there and lockable, by the tests of the game's lock-on (lockOnFunction).
    bool targetValid(const uint8_t *rdram, int id)
    {
        if (id < 0 || id >= 4096)
            return false;
        const uint32_t state = ls_dev::rd32(rdram, ls_dev::rd32(rdram, aObjectInfo) + id * 0x160u + 0x13Cu);
        return state != 0 && (ls_dev::rd32(rdram, state) & ls_dev::rd32(rdram, aLockIgnore)) == 0 &&
               static_cast<int8_t>(rdram[(state + 0xDEu) & 0x1FFFFFFu]) > 0;
    }

    // The nearest object the current weapon is locked on, or -1.
    int currentTarget(const uint8_t *rdram)
    {
        const uint32_t player = ls_dev::rd32(rdram, aPlayer) & 1u;
        const int slots = std::min(8, static_cast<int>(ls_dev::rd32(rdram, aLockSlots + player * 4u)));
        int best = -1;
        float bestZ = 0.0f;
        for (int i = 0; i < slots; ++i)
        {
            const uint32_t at = player * 32u + i * 4u;
            const int id = static_cast<int>(ls_dev::rd32(rdram, aLockDefault + at));
            const float z = rdF(rdram, aLockDefaultZ + at);
            if (targetValid(rdram, id) && (best < 0 || z < bestZ))
            {
                best = id;
                bestZ = z;
            }
        }
        return best;
    }

    // Where a target's position is.
    uint32_t enemyPosition(const uint8_t *rdram, int target)
    {
        const int id = targetObject(target), part = targetPart(target);
        return part < 0 ? ls_dev::rd32(rdram, aObjects) + id * 0x130u + 0x20u
                        : ls_dev::rd32(rdram, aParts) + id * 0x320u + 0x90u + part * 16u;
    }

    // Can the selected weapon hit this kind of target? The game's own test (lockOnFunction 0x174ae4, 0x175014).
    bool weaponHits(const uint8_t *rdram, uint32_t player, int id, int kind)
    {
        const uint32_t weapon = ls_dev::rd32(rdram, aWeapon + player * 4u);
        if (weapon >= 32u)
            return true;
        const uint8_t *hits = rdram + aWeaponTable + weapon * 0x38u + 0xDu;
        if (std::all_of(hits, hits + 5, [](uint8_t h) { return h == 0; }))
            return true; // gun, no missile left: nothing to tell
        const int column = kind == 4 ? (id < 0x30 ? 0 : 2) : kind;
        return column >= 0 && column < 5 && hits[column] != 0;
    }

    // Shorten the lock time. The game writes its own value on a weapon change, after a shot, and for radar missiles
    // every frame: any value other than ours is the game's.
    void scaleLockTime(uint8_t *rdram, uint32_t player, bool arcade)
    {
        const uint32_t at = aLockNeed + player * 4u;
        const int now = static_cast<int>(ls_dev::rd32(rdram, at));
        if (now != s_needWritten || player != s_needPlayer)
            s_needBase = now;
        s_needPlayer = player;
        const int want = arcade && s_needBase > 0
                             ? std::max(1, static_cast<int>(std::lround(s_needBase * ps2xGraphics().arcade.lockTime)))
                             : s_needBase;
        std::memcpy(rdram + at, &want, 4);
        s_needWritten = want;
    }

    // The weapon's lock belongs to the current target. One lock: that target or nothing. Several: that target first,
    // the game fills the others.
    void lockCurrentTarget(uint8_t *rdram, uint32_t player)
    {
        const auto wr32 = [&](uint32_t at, uint32_t v) { std::memcpy(rdram + (at & 0x1FFFFFFu), &v, 4); };
        const auto rd16 = [&](uint32_t at) { int16_t v; std::memcpy(&v, rdram + (at & 0x1FFFFFFu), 2); return static_cast<int>(v); };
        const auto wr16 = [&](uint32_t at, int v) { const int16_t h = static_cast<int16_t>(v); std::memcpy(rdram + (at & 0x1FFFFFFu), &h, 2); };
        const int slots = std::min(8, static_cast<int>(ls_dev::rd32(rdram, aLockSlots + player * 4u)));
        const int cands = std::min(16, static_cast<int>(ls_dev::rd32(rdram, aCandCount + player * 4u)));
        if (s_target < 0 || slots <= 0)
            return;
        const int object = targetObject(s_target), part = std::max(0, targetPart(s_target));
        const auto mark = [&](uint32_t s, int v) { // the slot's object and part: locked or not
            const uint32_t id = ls_dev::rd32(rdram, aLockDefault + s), p = ls_dev::rd32(rdram, aLockPart + s);
            wr16(0x3DB6C0u + (player << 13) + id * 32u + p * 2u, v);
            wr16(0x3DF6C0u + (player << 9) + id * 2u, v);
        };
        int slot = -1;
        bool free = false;
        for (int i = 0; i < slots; ++i)
        {
            const uint32_t s = player * 32u + i * 4u;
            const int id = static_cast<int>(ls_dev::rd32(rdram, aLockDefault + s));
            if (id == object && static_cast<int>(ls_dev::rd32(rdram, aLockPart + s)) == part)
                return; // has it
            if (id >= 0 && slots == 1)
            {
                mark(s, -1);
                wr32(aLockDefault + s, 0xFFFFFFFFu);
                wr32(0x3DFBC0u + s, 0u);
            }
            if (id < 0 || slots == 1)
            {
                if (!free)
                    slot = i;
                free = true;
            }
            else if (!free && (slot < 0 || rdF(rdram, aLockDefaultZ + s) < rdF(rdram, aLockDefaultZ + player * 32u + slot * 4u)))
                slot = i; // the nearest lock, as the game's own change-target button does (nonAILockOn 0x172ec4)
        }
        int cand = -1;
        for (int i = 0; i < cands && cand < 0; ++i)
            if (rd16(0x3D7120u + player * 32u + i * 2u) == object && rd16(0x3D7160u + player * 32u + i * 2u) == part)
                cand = i;
        if (slot < 0 || cand < 0)
            return; // out of the lock window, out of range, hidden, or not for this weapon
        const uint32_t s = player * 32u + slot * 4u, c = player * 64u + cand * 4u;
        if (!free)
            mark(s, -1);
        wr32(aLockDefault + s, static_cast<uint32_t>(object));
        wr32(aLockPart + s, static_cast<uint32_t>(part));
        wr32(0x3DFB40u + s, ls_dev::rd32(rdram, 0x3D71A0u + c));
        wr32(0x3DFB80u + s, ls_dev::rd32(rdram, 0x3D7220u + c));
        wr32(0x3DFBC0u + s, 0u); // lock time so far
        wr32(aLockDefaultZ + s, ls_dev::rd32(rdram, 0x3D7020u + c));
        mark(s, 0);
    }

    void hookMissileHatch(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnMissileHatch && GPR_U32(ctx, 31) == raLocksChosen && arcadeOn() && ls_dev::nowMs() - s_arcadeFlyingMs.load() < 200)
        {
            const uint32_t player = ls_dev::rd32(rdram, aPlayer) & 1u;
            scaleLockTime(rdram, player, true);
            lockCurrentTarget(rdram, player);
        }
        s_origMissileHatch(rdram, ctx, rt);
    }

    // Every living enemy at any distance, by the tests of the game's own list (lockOnFunction 0x173c54). That list
    // cannot be read after the call: the runtime may pause the function halfway and finish it later.
    // Order (docs/superpowers/specs/2026-12-22-arcade-target-priority-design.md in the project root): enemies in front
    // first, the closest to the plane first; at the edge of the front cone one counts as twice as far, and those near
    // the current target are preferred when it is close. The rest follow by distance alone.
    // Those the selected weapon can hit come before all others.
    void listEnemies(const uint8_t *rdram)
    {
        s_enemies.clear();
        const int self = static_cast<int>(ls_dev::rd32(rdram, aHumanId));
        const uint32_t objects = ls_dev::rd32(rdram, aObjects), ignore = ls_dev::rd32(rdram, aLockIgnore);
        const auto s8 = [&](uint32_t at) { return static_cast<int8_t>(rdram[at & 0x1FFFFFFu]); };
        const auto s16 = [&](uint32_t at) { int16_t v; std::memcpy(&v, rdram + (at & 0x1FFFFFFu), 2); return v; };
        const int side = s8(objects + self * 0x130u + 0xDFu);
        const float cone = std::max(1.0f, ps2xGraphics().arcade.frontCone);
        const V3 me = rdV(rdram, s_humanPlane + oPos), nose = rdV(rdram, s_humanPlane + oAxisZ);
        uint32_t rec = ls_dev::rd32(rdram, aObjectInfo);
        for (int guard = 0; rec != 0 && guard < 1024; ++guard, rec = ls_dev::rd32(rdram, rec + 0x138u))
        {
            const int id = s16(rec);
            const uint32_t state = ls_dev::rd32(rdram, rec + 0x13Cu);
            if (id < 0 || id > 1023 || id == self || state == 0 || s8(state + 0xDFu) == 2 || s8(state + 0xDFu) == side)
                continue;
            const int kind = s16(rec + 0x24u), rank = s8(state + 0xDEu);
            const uint32_t flags = ls_dev::rd32(rdram, state);
            if (kind == 0 || kind == 1 ? (flags & ignore) != 0 || rank <= 0 : flags != 0)
                continue;
            if (kind == 0 && s16(rec + 0xE6u) < s16(ls_dev::rd32(rdram, rec + 0x2Cu) + 0x18u))
                continue;
            const uint32_t player = ls_dev::rd32(rdram, aPlayer) & 1u;
            const bool hits = weaponHits(rdram, player, id, kind);
            const auto addTarget = [&](int target, bool can) {
                const V3 at = rdV(rdram, enemyPosition(rdram, target)), to = add(at, scale(me, -1.0f));
                const float dist = len(to), angle = std::acos(clampf(dot(to, nose) / std::max(1.0f, dist), -1.0f, 1.0f)) * 57.2958f;
                const bool front = angle <= cone;
                float score = dist;
                if (front)
                    score = dist * (1.0f + angle / cone) + (s_hasLastPos ? 0.25f * len(add(at, scale(s_lastPos, -1.0f))) : 0.0f);
                s_enemies.push_back({target, dist, angle, score, (can ? 0 : 2) + (front ? 0 : 1)});
            };
            int parts = 0;
            if (kind != 0 && kind != 1) // the parts that can be locked now (lockOnFunction 0x174f28)
                for (int part = 0; part < std::min<int>(16, s16(rec + 0x28u)); ++part)
                {
                    const uint32_t partState = ls_dev::rd32(rdram, ls_dev::rd32(rdram, aParts) + id * 0x320u + 8u + part * 4u);
                    const uint32_t def = ls_dev::rd32(rdram, rec + 0x2Cu) + part * 0x1Cu;
                    if (partState == 0 || (ls_dev::rd32(rdram, partState) & ignore) != 0 || s16(def + 2u) / 2 != 1 ||
                        s16(rec + 0xE6u) < s16(def + 0x18u))
                        continue;
                    addTarget(id + (part + 1) * 1024, hits);
                    ++parts;
                }
            if (parts == 0)
                addTarget(id, hits);
        }
        std::sort(s_enemies.begin(), s_enemies.end(), [](const Enemy &a, const Enemy &b) { return a.tier != b.tier ? a.tier < b.tier : a.score < b.score; });
    }

    // Once per frame: one current target for the arrow, the camera and the weapon lock. It stays until it is
    // destroyed or changed.
    void updateTarget(uint8_t *rdram)
    {
        if (!arcadeOn() || s_humanPlane == 0 || ls_dev::nowMs() - s_arcadeFlyingMs.load() > 200)
        {
            s_enemies.clear();
            s_nextTarget = false;
            s_hasLastPos = false;
            if (s_needWritten != s_needBase)
                scaleLockTime(rdram, s_needPlayer, false); // back to the game's own
            return;
        }
        if (ls_dev::rd32(rdram, s_humanPlane + oFlags) & 0x40000u)
        {
            s_target = -1; // on the catapult: a new mission, choose again
            s_hasLastPos = false;
        }
        listEnemies(rdram);
        const Enemy *list = s_enemies.data();
        const int n = static_cast<int>(s_enemies.size());
        static const bool log = std::getenv("PS2X_FLIGHT_LOG") != nullptr;
        static int loggedCount = -1;
        if (log && n != loggedCount)
        {
            loggedCount = n;
            std::fprintf(stderr, "[enemies] %d:", n);
            for (int i = 0; i < n; ++i)
                std::fprintf(stderr, " %d@%.0f", list[i].id, list[i].dist);
            std::fprintf(stderr, " | game's arrow %d, paused calls %d %d %d\n", static_cast<int>(ls_dev::rd32(rdram, aArrowId)), s_cut[0], s_cut[1], s_cut[2]);
            static bool placesTold = false;
            for (int i = 0; i < n && !placesTold; ++i)
            {
                const V3 at = rdV(rdram, enemyPosition(rdram, list[i].id));
                std::fprintf(stderr, "[target] %d at %.0f %.0f %.0f\n", list[i].id, at.x, at.y, at.z);
            }
            placesTold = true;
        }
        if (n == 0)
        {
            s_target = -1;
            s_nextTarget = false;
            s_hasLastPos = false;
            return;
        }
        const int before = s_target;
        if (std::none_of(list, list + n, [](const Enemy &e) { return e.id == s_target; }))
            s_target = list[0].id; // destroyed, or none yet
        if (s_nextTarget)
        {
            // Each press goes to the first in the list not seen yet; after 4 s without a press a new round starts.
            // The round stays among the best tiers that hold at least two.
            s_nextTarget = false;
            const long long now = ls_dev::nowMs();
            if (now - s_nextMs > 4000)
                s_visited.clear();
            s_nextMs = now;
            const int lastTier = list[n > 1 ? 1 : 0].tier;
            const auto unseen = [lastTier](const Enemy &e) { return e.tier <= lastTier && e.id != s_target && std::find(s_visited.begin(), s_visited.end(), e.id) == s_visited.end(); };
            s_visited.push_back(s_target);
            const Enemy *to = std::find_if(list, list + n, unseen);
            if (to == list + n)
            {
                s_visited.assign(1, s_target);
                to = std::find_if(list, list + n, unseen);
            }
            if (to != list + n)
                s_target = to->id;
        }
        s_lastPos = rdV(rdram, enemyPosition(rdram, s_target));
        s_hasLastPos = true;
        if (log && s_target != before)
        {
            std::fprintf(stderr, "[pick] %d -> %d from", before, s_target);
            for (int i = 0; i < n; ++i)
                std::fprintf(stderr, " %d:%.0fdeg@%.0f=%.0fT%d", list[i].id, list[i].angle, list[i].dist, list[i].score, list[i].tier);
            std::fprintf(stderr, "\n");
        }
        const uint32_t player = ls_dev::rd32(rdram, aPlayer) & 1u;
        scaleLockTime(rdram, player, true);
        lockCurrentTarget(rdram, player);
    }

    void hookLeftPanelPut(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnLeftPanelPut && s_target >= 0 && !s_enemies.empty())
        {
            const uint32_t id = static_cast<uint32_t>(targetObject(s_target)), at = enemyPosition(rdram, s_target);
            std::memcpy(rdram + aArrowId, &id, 4);
            std::memcpy(rdram + aArrowPos, &at, 4);
        }
        s_origLeftPanelPut(rdram, ctx, rt);
    }

    void addBoxes(uint8_t *rdram)
    {
        const uint32_t player = ls_dev::rd32(rdram, aPlayer) & 1u;
        // Boxes for the enemies the game left out (too far, or behind terrain), the current target first.
        int marks = std::max(0, static_cast<int>(ls_dev::rd32(rdram, aMarkCount)));
        const int cands = std::min(16, static_cast<int>(ls_dev::rd32(rdram, aCandCount + player * 4u)));
        const V3 cam = rdV(rdram, aCamPos), forward = rdV(rdram, 0x3D5B40u);
        std::vector<char> done(s_enemies.size(), 0);
        for (int i = 0; i < std::min(16, marks); ++i) // whose are the game's own?
        {
            int best = -1;
            float bestDist = 300.0f;
            for (size_t e = 0; e < s_enemies.size(); ++e)
            {
                const float d = len(add(rdV(rdram, aMarkPos + i * 16u), scale(rdV(rdram, enemyPosition(rdram, s_enemies[e].id)), -1.0f)));
                if (!done[e] && d < bestDist)
                {
                    best = static_cast<int>(e);
                    bestDist = d;
                }
            }
            if (best >= 0)
            {
                done[best] = 1;
                s_markX[i] = s_enemies[best].tier >= 2;
            }
        }
        const auto box = [&](size_t index) {
            const Enemy &e = s_enemies[index];
            if (marks >= 16 || done[index])
                return;
            const uint32_t pos = enemyPosition(rdram, e.id);
            const V3 to = add(rdV(rdram, pos), scale(cam, -1.0f));
            if (dot(to, forward) < 0.5f * len(to))
                return; // out of view: keep the 16 for those in view
            for (int i = 0; i < cands; ++i)
            {
                int16_t c, part;
                std::memcpy(&c, rdram + 0x3D7120u + player * 32u + i * 2u, 2);
                std::memcpy(&part, rdram + 0x3D7160u + player * 32u + i * 2u, 2);
                if (c == targetObject(e.id) && part == std::max(0, targetPart(e.id)))
                    return;
            }
            std::memcpy(rdram + aMarkPos + marks * 16, rdram + (pos & 0x1FFFFFFu), 16);
            s_markX[marks++] = e.tier >= 2;
            done[index] = 1;
        };
        for (size_t e = 0; e < s_enemies.size(); ++e)
            if (s_enemies[e].id == s_target)
                box(e);
        for (size_t e = 0; e < s_enemies.size(); ++e)
            box(e);
        std::memcpy(rdram + aMarkCount, &marks, 4);
        s_markCount = marks + cands;
    }

    int s_boxFrame = 0;
    void hookHudPanelPut(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == fnHudPanelPut)
        {
            std::fill(std::begin(s_markX), std::end(s_markX), false);
            if (s_target >= 0 && !s_enemies.empty())
                addBoxes(rdram);
        }
        // PS2X_BOX_LOG=1: every frame, where each box and lock mark is drawn (1/16 PS2 pixels) and where its target projects
        // to exactly, to find shaking.
        static const bool log = std::getenv("PS2X_BOX_LOG") != nullptr;
        if (log && ctx->pc == fnHudPanelPut)
        {
            ++s_boxFrame;
            const uint32_t m = ls_dev::rd32(rdram, 0x49EC70u - 0x663Cu) + 0x50u;
            const V3 cam = rdV(rdram, aCamPos);
            const auto project = [&](const V3 &p) {
                const float v[3] = {p.x - cam.x, p.y - cam.y, p.z - cam.z};
                float r[4];
                for (uint32_t c = 0; c < 4u; ++c)
                    r[c] = rdF(rdram, m + c * 4u) * v[0] + rdF(rdram, m + 16u + c * 4u) * v[1] + rdF(rdram, m + 32u + c * 4u) * v[2] +
                           rdF(rdram, m + 48u + c * 4u);
                std::fprintf(stderr, " %.3f,%.3f,%.0f", r[0] / r[3] * 16.0f, r[1] / r[3] * 16.0f, r[3]);
            };
            std::fprintf(stderr, "[box] f=%d game=%u cam=%.3f,%.3f,%.3f marks", s_boxFrame, ls_dev::rd32(rdram, 0x49EC70u - 0x5D04u), cam.x, cam.y, cam.z);
            const int marks = std::clamp(static_cast<int>(ls_dev::rd32(rdram, aMarkCount)), 0, 16);
            for (int i = 0; i < marks; ++i)
                project(rdV(rdram, aMarkPos + i * 16u));
            std::fprintf(stderr, " objects");
            for (const Enemy &e : s_enemies)
            {
                std::fprintf(stderr, " %d:", e.id);
                project(rdV(rdram, enemyPosition(rdram, e.id)));
            }
            std::fprintf(stderr, "\n");
        }
        s_origHudPanelPut(rdram, ctx, rt);
    }

    // hudPanelPut draws each box with 8 short lines, called from 0x12DDA4, 0x12DDC4 .. 0x12DE84, with the box's number in
    // s5. For an X the first two become its diagonals and the others are left out.
    void hookBoxLine(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31), line = (ra - 0x12DDACu) / 0x20u, box = GPR_U32(ctx, 21);
        if (ctx->pc == fnBoxLine && ra >= 0x12DDACu && line < 8u && box < 16u && s_markX[box])
        {
            if (line >= 2u)
            {
                ctx->pc = ra;
                return;
            }
            const uint32_t left = GPR_U32(ctx, 4), top = GPR_U32(ctx, 5); // both lines start at the top left corner
            SET_GPR_U32(ctx, 5, line == 0u ? top : top + 0x80u);
            SET_GPR_U32(ctx, 6, left + 0x100u);
            SET_GPR_U32(ctx, 7, line == 0u ? top + 0x80u : top);
        }
        static const bool log = std::getenv("PS2X_BOX_LOG") != nullptr;
        if (log && ctx->pc == fnBoxLine && ra == 0x12DDACu)
            std::fprintf(stderr, "[boxline] f=%d box=%u %d,%d\n", s_boxFrame, box, static_cast<int>(GPR_U32(ctx, 4)) + 0x80, static_cast<int>(GPR_U32(ctx, 5)) + 0x40);
        s_origBoxLine(rdram, ctx, rt);
    }

    // One frame of the target camera's turn toward these angles; step is the most the view may move.
    void turnLook(float pitch, float yaw, float step)
    {
        // Near straight up or down a large yaw moves the view only a little. Without this the camera could not follow a
        // target passing under the plane, and looked at nothing for half a second.
        const float yawStep = step / std::max(0.25f, std::cos(s_lookPitch));
        float turn = std::remainder(yaw - s_lookYaw, 6.2831853f);
        // A big turn keeps its side: with the target nearly opposite, the shorter way can change every frame.
        if (std::fabs(turn) > 2.0f && turn * s_lookSide < 0.0f)
            turn += s_lookSide * 6.2831853f;
        s_lookSide = std::fabs(turn) > 0.5f ? std::copysign(1.0f, turn) : 0.0f;
        s_lookYaw = std::remainder(s_lookYaw + clampf(turn * 0.2f, -yawStep, yawStep), 6.2831853f);
        s_lookPitch += clampf((pitch - s_lookPitch) * 0.2f, -step, step);
    }

    void hookSetCamAngle(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        updateTarget(rdram);
        const V3 before = rdV(rdram, aCamAng);
        const uint32_t ra = GPR_U32(ctx, 31);
        s_origSetCamAngle(rdram, ctx, rt);
        s_cut[1] += ctx->pc != ra;
        static const bool log = std::getenv("PS2X_FLIGHT_LOG") != nullptr;
        const float step = ps2xGraphics().arcade.camSpeed / 57.2958f / 60.0f;
        const bool look = s_lookHeld && s_humanPlane != 0 && s_target >= 0;
        if (look && s_lookTarget < 0)
        {
            s_lookPitch = before.x;
            s_lookYaw = before.y;
            s_lookSide = 0.0f;
        }
        // Released: back to the front, at twice the speed. The game's own spring takes two seconds from behind the
        // plane, too long to fly without seeing ahead.
        const bool wasLooking = s_lookTarget >= 0;
        s_lookTarget = look ? s_target : -1;
        s_lookBack = !look && (wasLooking || s_lookBack) && std::fabs(s_lookYaw) + std::fabs(s_lookPitch) > 0.02f &&
                     ls_dev::nowMs() - s_arcadeFlyingMs.load() < 200;
        if (s_lookBack)
        {
            turnLook(0.0f, 0.0f, 2.0f * step);
            wrF(rdram, aCamAng, s_lookPitch);
            wrF(rdram, aCamAng + 4u, s_lookYaw);
        }
        V3 to{0.0f, 0.0f, 0.0f};
        if (s_lookTarget >= 0)
        {
            const V3 at = rdV(rdram, enemyPosition(rdram, s_lookTarget));
            to = add(at, scale(rdV(rdram, aCamPos), -1.0f));
            const float x = dot(to, rdV(rdram, s_humanPlane + oAxisX)), y = dot(to, rdV(rdram, s_humanPlane + oAxisY)),
                        z = dot(to, rdV(rdram, s_humanPlane + oAxisZ));
            const bool cockpit = ls_dev::rd32(rdram, aViewNo) == 2u; // the game's pitch limits; yaw goes all the way round
            const float yaw = std::atan2(x, z);
            const float pitch = clampf(std::atan2(-y, std::sqrt(x * x + z * z)), cockpit ? -0.1f : -1.3f, cockpit ? 0.6f : 1.3f);
            turnLook(pitch, yaw, step);
            wrF(rdram, aCamAng, s_lookPitch);
            wrF(rdram, aCamAng + 4u, s_lookYaw);
        }
        // PS2X_FLIGHT_TEST_LOOK=<pitch>,<yaw> in degrees: hold the camera there (pitch 60 = from below the plane).
        if (const char *hold = ps2xTestVar("PS2X_FLIGHT_TEST_LOOK"); hold != nullptr)
        {
            static float p = 0.0f, y = 0.0f;
            const bool ok = std::sscanf(hold, "%f,%f", &p, &y) == 2;
            if (ok)
            {
                wrF(rdram, aCamAng, p / 57.2958f);
                wrF(rdram, aCamAng + 4u, y / 57.2958f);
            }
        }
        if (log)
        {
            static long long next = 0;
            const long long now = ls_dev::nowMs();
            if (now >= next)
            {
                next = now + 100;
                char can[128] = ""; // what the weapon can lock now
                for (int i = 0, k = 0; i < std::min(16, static_cast<int>(ls_dev::rd32(rdram, aCandCount))) && k < 110; ++i)
                {
                    int16_t c;
                    std::memcpy(&c, rdram + 0x3D7120u + i * 2u, 2);
                    k += std::snprintf(can + k, sizeof(can) - k, "%d,", c);
                }
                // The camera's forward axis (camera_mat 0x3D5B20) against the direction to the target.
                char off[160] = "";
                if (s_lookTarget >= 0)
                {
                    int n = 0;
                    for (int i = 0; i < 3; ++i)
                    {
                        const V3 row = rdV(rdram, 0x3D5B20u + i * 16u);
                        const V3 col{rdF(rdram, 0x3D5B20u + i * 4u), rdF(rdram, 0x3D5B30u + i * 4u), rdF(rdram, 0x3D5B40u + i * 4u)};
                        n += std::snprintf(off + n, sizeof(off) - n, " r%d=%.0f c%d=%.0f", i,
                                           std::acos(clampf(dot(row, to) / std::max(1e-3f, len(row) * len(to)), -1.0f, 1.0f)) * 57.3f, i,
                                           std::acos(clampf(dot(col, to) / std::max(1e-3f, len(col) * len(to)), -1.0f, 1.0f)) * 57.3f);
                    }
                }
                std::fprintf(stderr, "[tcam] t=%lld held=%d target=%d lock=%d dist=%.0f look=%.1f,%.1f weapon=%d view=%d slots=%d raw=%d home=%.0f enemies=%d boxes=%d cur=%d need=%d/%d locktime=%d lockpart=%d x=%d can=%s%s\n", now, s_lookHeld ? 1 : 0,
                             s_lookTarget, currentTarget(rdram), len(to), rdF(rdram, aCamAng) * 57.2958f, rdF(rdram, aCamAng + 4u) * 57.2958f,
                             static_cast<int>(ls_dev::rd32(rdram, 0x498F10u)), static_cast<int>(ls_dev::rd32(rdram, aViewNo)),
                             static_cast<int>(ls_dev::rd32(rdram, aLockSlots)), static_cast<int>(ls_dev::rd32(rdram, aLockDefault)),
                             std::hypot(s_homeX - rdF(rdram, s_humanPlane + oPos), s_homeZ - rdF(rdram, s_humanPlane + oPos + 8)),
                             static_cast<int>(s_enemies.size()), s_markCount, s_target,
                             s_needWritten, s_needBase, static_cast<int>(ls_dev::rd32(rdram, 0x3DFBC0u)), static_cast<int>(ls_dev::rd32(rdram, aLockPart)),
                             static_cast<int>(std::count(std::begin(s_markX), std::end(s_markX), true)), can, off);
            }
        }
    }

    // PS2X_FLIGHT_TEST=1: once the human plane is in the game, fly a fixed set of moves (timed from the launch),
    // first with the original flight model, then arcade, and log each move as "[ftest]". If the mission
    // fails, X is pressed (YES) and the set starts again. For tests only; it takes over the controller.
    bool flightTest()
    {
        const bool on = ps2xTestVar("PS2X_FLIGHT_TEST") != nullptr;
        return on;
    }

    void startTestWatchdog()
    {
        // When no flight for 3 s after the test started flying (mission failed / reloading), tap X every 2 s.
        std::thread([]() {
            for (;;)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                const long long last = s_lastHumanMs.load();
                const long long now = ls_dev::nowMs();
                if (last != 0 && now - last > 3000)
                {
                    const bool down = (now % 2000) < 200 && !(ls_dev::s_testReplay.load() && g_ps2xInFlight.load()); // X would end the replay
                    ps2_stubs::setPadOverrideState(static_cast<uint16_t>(down ? ~bX : 0xFFFF), 128, 128, 128, 128);
                }
            }
        }).detach();
    }

    // Once per game frame, for the human plane: drive the controller.
    float landAt(float x, float y);
    bool onMap(uint8_t *rdram, const V3 &p, float &x, float &y);
    void flightTestFrame(uint8_t *rdram, uint32_t plane)
    {
        if (!flightTest())
            return;
        if (ls_dev::s_testReplay.load())
        {
            return; // the replay flies by itself
        }
        static bool started = false;
        if (!started)
        {
            started = true;
            startTestWatchdog();
            std::fprintf(stderr, "[ftest] taking over the controller\n");
        }
        s_lastHumanMs.store(ls_dev::nowMs());
        // PS2X_FLIGHT_TEST_VIEW=<0..3>: stay in that view (0, 1 outside; 2, 3 from the plane).
        if (const char *view = ps2xTestVar("PS2X_FLIGHT_TEST_VIEW"); view != nullptr)
        {
            const uint32_t n = static_cast<uint32_t>(std::atoi(view));
            std::memcpy(rdram + 0x498EF8u, &n, 4); // the wanted view: the game loads the cockpit and switches to it
        }
        const bool locked = (ls_dev::rd32(rdram, plane + oFlags) & 0x40000u) != 0;
        if (!s_testFlying)
        {
            // On the deck: full throttle and pull until launched.
            ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~bR1), 128, 255, 128, 128);
            // A real take-off: off the deck, wheels in, well above the sea. A test that moves the plane before that leaves the game waiting for it.
            static int clear = 0;
            const V3 here = rdV(rdram, plane + oPos);
            float mx = 0, mz = 0;
            const float up = onMap(rdram, here, mx, mz) ? -here.y - landAt(mx, mz) : -here.y;
            clear = !locked && rdF(rdram, plane + oSpeed) > 120.0f && up > 80.0f ? clear + 1 : 0;
            if (clear > 0) // level off
                ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~bR1), 128, 128, 128, 128);
            if (clear > 90)
            {
                clear = 0;
                g_ps2xTestAirborne.store(true);
                s_testFlying = true;
                s_testFrame = 0;
                s_testStep = 0;
                s_testPass = 0;
                s_forcedModel = std::strcmp(ps2xTestVar("PS2X_FLIGHT_TEST"), "arcade") == 0 ? 1 : 0; // which goes first
                s_homeX = rdF(rdram, plane + oPos);
                s_homeZ = rdF(rdram, plane + oPos + 8);
                // PS2X_FLIGHT_TEST_FUEL=<share>: start with that share of the tank and a hot engine (79).
                if (const char *share = ps2xTestVar("PS2X_FLIGHT_TEST_FUEL"))
                {
                    wrF(rdram, plane + oFuel, static_cast<float>(std::atof(share)) * rdF(rdram, plane + oFuelMax));
                    wrF(rdram, plane + oTemp, 79.0f);
                }
                std::fprintf(stderr, "[ftest] launched\n");
            }
            return;
        }
        if (locked)
        {
            s_testFlying = false; // back on the deck after a restart
            g_ps2xTestAirborne.store(false);
            return;
        }
        g_ps2xTestAirborne.store(true);
        // PS2X_FLIGHT_TEST=camera (or camera-original): fly at the nearest target; once locked, tap the target camera button, hold it for
        // 5 s flying straight on, release it for 3 s, and again.
        const bool camera = std::strncmp(ps2xTestVar("PS2X_FLIGHT_TEST"), "camera", 6) == 0;
        static int camFrame = 0;
        bool camHold = false, camPress = false, camNext = false, camFire = false;
        // PS2X_FLIGHT_TEST_WEAPON=<n>[,<m>]: carry and select that weapon (weapon table number); with two, change every 5 s.
        static int weapons[2] = {-1, -1};
        weapons[0] = weapons[1] = -1;
        const bool pickWeapon = []() {
            const char *w = ps2xTestVar("PS2X_FLIGHT_TEST_WEAPON");
            return w && std::sscanf(w, "%d,%d", &weapons[0], &weapons[1]) >= 1;
        }();
        // PS2X_FLIGHT_TEST_RADAR=<locks>: the selected missile locks as a radar missile, with that many locks.
        if (const char *locks = ps2xTestVar("PS2X_FLIGHT_TEST_RADAR"))
        {
            const uint32_t player = ls_dev::rd32(rdram, aPlayer) & 1u, w = ls_dev::rd32(rdram, aWeapon + player * 4u);
            const uint32_t n = static_cast<uint32_t>(std::atoi(locks));
            if (w < 31u)
            {
                rdram[aWeaponTable + w * 0x38u + 0xCu] = 2;
                std::memcpy(rdram + aWeaponTable + w * 0x38u + 0x34u, &n, 4);
                std::memcpy(rdram + aLockSlots + player * 4u, &n, 4);
            }
        }
        if (pickWeapon)
        {
            const int w = weapons[1] >= 0 && ls_dev::nowMs() / 5000 % 2 ? weapons[1] : weapons[0];
            const uint32_t player = ls_dev::rd32(rdram, aPlayer) & 1u;
            const uint32_t load = ls_dev::rd32(rdram, 0x49911Cu) + ls_dev::rd32(rdram, aHumanId) * 0x4A0u + 0x100u + w;
            rdram[load & 0x1FFFFFFu] = 8;
            for (uint32_t k = 0; k < 18u; ++k) // hung under the wings too, or it is never launched (playerMissileShoot)
            {
                const uint32_t hung = (ls_dev::rd32(rdram, aObjectInfo) + ls_dev::rd32(rdram, aHumanId) * 0x160u + 0x54u + k * 2u) & 0x1FFFFFFu;
                if (static_cast<int8_t>(rdram[hung + 1u]) >= 0 && ps2xTestVar("PS2X_TEST_SHOTS"))
                    rdram[hung] = static_cast<uint8_t>(w);
            }
            if (static_cast<int>(ls_dev::rd32(rdram, aWeapon + player * 4u)) != w)
            {
                const uint32_t slots = ls_dev::rd32(rdram, aWeaponTable + w * 0x38u + 0x34u);
                const uint32_t type = rdram[aWeaponTable + w * 0x38u + 0xCu];
                const uint32_t need = ls_dev::rd32(rdram, 0x3A2790u + type * 4u);
                std::memcpy(rdram + aWeapon + player * 4u, &w, 4);
                std::memcpy(rdram + aLockSlots + player * 4u, &slots, 4);
                if (type != 2u)
                    std::memcpy(rdram + aLockNeed + player * 4u, &need, 4);
            }
        }
        if (camera)
        {
            s_testStep = 1; // "level"
            s_testFrame = 1;
            s_forcedModel = std::strcmp(ps2xTestVar("PS2X_FLIGHT_TEST"), "camera-original") == 0 ? 0 : 1;
            const bool away = std::strcmp(ps2xTestVar("PS2X_FLIGHT_TEST"), "camera-behind") == 0;
            static int turning = 0;
            if (away ? ++turning > 900 : camFrame > 0 || s_target >= 0 || s_forcedModel == 0)
                camFrame = camFrame >= 540 ? 0 : camFrame + 1;
            camHold = camFrame >= 60 && camFrame < 360;
            camPress = camHold || (camFrame >= 10 && camFrame < 16);
            camNext = camFrame == 160 || camFrame == 161 || camFrame == 230 || camFrame == 231; // change target twice
            if (camFrame == 300 && s_target >= 0) // as if destroyed: a flag the game's enemy list leaves out
            {
                const int id = targetObject(s_target), part = targetPart(s_target);
                const uint32_t state = ls_dev::rd32(rdram, part < 0 ? ls_dev::rd32(rdram, aObjectInfo) + id * 0x160u + 0x13Cu
                                                                    : ls_dev::rd32(rdram, aParts) + id * 0x320u + 8u + part * 4u) & 0x1FFFFFFu;
                const uint32_t flags = ls_dev::rd32(rdram, state) | ls_dev::rd32(rdram, aLockIgnore);
                std::memcpy(rdram + state, &flags, 4);
                std::fprintf(stderr, "[tcam-test] target %d removed\n", s_target);
            }
            const V3 me = rdV(rdram, plane + oPos);
            float best = 1e12f;
            for (int id = 0; id < 256; ++id)
            {
                if (id == static_cast<int>(ls_dev::rd32(rdram, aPlayer)) || !targetValid(rdram, id))
                    continue;
                const V3 at = rdV(rdram, ls_dev::rd32(rdram, aObjects) + id * 0x130u + 0x20u);
                const float d = (at.x - me.x) * (at.x - me.x) + (at.z - me.z) * (at.z - me.z);
                if (d > 1.0f && d < best)
                {
                    best = d;
                    s_homeX = at.x;
                    s_homeZ = at.z;
                }
            }
            // PS2X_FLIGHT_TEST=camera-attack: aim at the current target and fire a missile at each full lock.
            const bool attack = std::strcmp(ps2xTestVar("PS2X_FLIGHT_TEST"), "camera-attack") == 0;
            // PS2X_FLIGHT_TEST_FIRE=1: with camera-over, fires at the target too.
            const bool fires = ps2xTestVar("PS2X_FLIGHT_TEST_FIRE") != nullptr;
            if (attack || fires)
            {
                if (attack)
                {
                    camHold = camPress = camNext = false;
                    camFrame = 0;
                }
                if (attack && s_target >= 0)
                {
                    const V3 at = rdV(rdram, enemyPosition(rdram, s_target));
                    s_homeX = at.x;
                    s_homeZ = at.z;
                    s_aimPitch = std::atan2(me.y - at.y, std::hypot(at.x - me.x, at.z - me.z)) * 57.2958f; // y points down
                    s_aim = true;
                }
                static long long lastShot = 0;
                const int need = static_cast<int>(ls_dev::rd32(rdram, aLockNeed));
                int held = -1; // lock time of the slot that has the target
                for (uint32_t i = 0; s_target >= 0 && i < std::min(8u, ls_dev::rd32(rdram, aLockSlots)); ++i)
                    if (static_cast<int>(ls_dev::rd32(rdram, aLockDefault + i * 4u)) == targetObject(s_target) &&
                        static_cast<int>(ls_dev::rd32(rdram, aLockPart + i * 4u)) == std::max(0, targetPart(s_target)))
                        held = static_cast<int>(ls_dev::rd32(rdram, 0x3DFBC0u + i * 4u));
                const long long now = ls_dev::nowMs();
                if (need > 0 && held >= need && now - lastShot > 1500)
                {
                    lastShot = now;
                    std::fprintf(stderr, "[shot] target=%d lock=%d part=%d after %d of %d frames, slots", s_target,
                                 static_cast<int>(ls_dev::rd32(rdram, aLockDefault)), static_cast<int>(ls_dev::rd32(rdram, aLockPart)), held, need);
                    for (uint32_t i = 0; i < std::min(8u, ls_dev::rd32(rdram, aLockSlots)); ++i)
                        std::fprintf(stderr, " %d.%d", static_cast<int>(ls_dev::rd32(rdram, aLockDefault + i * 4u)),
                                     static_cast<int>(ls_dev::rd32(rdram, aLockPart + i * 4u)));
                    std::fprintf(stderr, "\n");
                }
                camFire = now - lastShot < (attack ? 100 : 250);
                static int left = -1;
                const uint32_t w = ls_dev::rd32(rdram, aWeapon);
                const int count = w < 31u ? static_cast<int8_t>(rdram[(ls_dev::rd32(rdram, 0x49911Cu) + ls_dev::rd32(rdram, aHumanId) * 0x4A0u + 0x100u + w) & 0x1FFFFFFu]) : 0;
                if (count != left)
                    std::fprintf(stderr, "[missiles] %d -> %d\n", left, count);
                left = count;
            }
            // PS2X_FLIGHT_TEST=camera-over: fly low over the current target holding the target camera, let go 2 s after passing.
            const bool over = std::strcmp(ps2xTestVar("PS2X_FLIGHT_TEST"), "camera-over") == 0;
            if (over)
            {
                static int sincePass = -1;
                static float lastDist = 0.0f;
                camHold = camPress = camNext = false;
                camFrame = 0;
                // PS2X_FLIGHT_TEST_TARGET=<object id>: make that one the current target.
                const int wanted = ps2xTestVar("PS2X_FLIGHT_TEST_TARGET") ? std::atoi(ps2xTestVar("PS2X_FLIGHT_TEST_TARGET")) : -1;
                for (const Enemy &e : s_enemies)
                    if (targetObject(e.id) == wanted && targetObject(s_target) != wanted)
                        s_target = e.id;
                // PS2X_FLIGHT_TEST_OVER=<x>,<height>,<z>: over that place of the map (as HOVER), for things that are no targets: buildings, bases.
                float overAt[3];
                const char *const overWhere = ps2xTestVar("PS2X_FLIGHT_TEST_OVER");
                const bool overPlace = overWhere && std::sscanf(overWhere, "%f,%f,%f", &overAt[0], &overAt[1], &overAt[2]) == 3;
                if (static int told = 0; !overPlace && wanted >= 0 && s_target >= 0 && targetObject(s_target) != wanted && ++told == 60) // the first moments have no list yet
                {
                    std::fprintf(stderr, "[over] WRONG TARGET: object %d is not among the enemies, flying over object %d\n", wanted, targetObject(s_target));
                }
                if (s_target >= 0 || overPlace)
                {
                    const V3 at = overPlace ? V3{overAt[0] + s_middleAt[0], -overAt[1], -overAt[2] - s_middleAt[1]} : rdV(rdram, enemyPosition(rdram, s_target));
                    const float flat = std::hypot(at.x - me.x, at.z - me.z);
                    // PS2X_FLIGHT_TEST_NEAR=<distance>: start that far from it, in line with the plane's heading.
                    const float nearBy = ps2xTestVar("PS2X_FLIGHT_TEST_NEAR") ? static_cast<float>(std::atof(ps2xTestVar("PS2X_FLIGHT_TEST_NEAR"))) : 0.0f;
                    const float startHeight = ps2xTestVar("PS2X_FLIGHT_TEST_HEIGHT") ? static_cast<float>(std::atof(ps2xTestVar("PS2X_FLIGHT_TEST_HEIGHT"))) : 150.0f;
                    static int broughtDown = -1; // the mission may begin high above it
                    const bool tooHigh = broughtDown != s_target && at.y - me.y > 4.0f * startHeight + 300.0f;
                    if (nearBy > 0.0f && (flat > 2.0f * nearBy || tooHigh))
                    {
                        const V3 nose = rdV(rdram, plane + oAxisZ);
                        s_testPlace = {at.x - nose.x * nearBy, at.y - startHeight, at.z - nose.z * nearBy};
                        broughtDown = s_target;
                        s_testMove = true;
                    }
                    if (sincePass < 0 && flat < 800.0f && flat > lastDist)
                        sincePass = 0;
                    if (sincePass >= 0 && ++sincePass > 480)
                        sincePass = -1;
                    camHold = camPress = sincePass < 0 ? flat < 3000.0f : sincePass < 200;
                    if (sincePass < 0)
                    {
                        s_homeX = at.x;
                        s_homeZ = at.z;
                    }
                    const float height = ps2xTestVar("PS2X_FLIGHT_TEST_HEIGHT") ? static_cast<float>(std::atof(ps2xTestVar("PS2X_FLIGHT_TEST_HEIGHT"))) : 150.0f;
                    s_aimPitch = clampf((height - (at.y - me.y)) * 0.12f, -12.0f, 12.0f); // hold this height above the target
                    s_aim = true;
                    s_aimBank = 35.0f;
                    s_aimFloor = 40.0f;
                    // PS2X_FLIGHT_TEST_CLIMB=<degrees>[,<distance>]: nose up that far from that close on, the camera held on the target all the time.
                    static float climbBy = 0.0f, climbFrom = 400.0f;
                    static bool climbing = false;
                    const bool climbs = ps2xTestVar("PS2X_FLIGHT_TEST_CLIMB") != nullptr && std::sscanf(ps2xTestVar("PS2X_FLIGHT_TEST_CLIMB"), "%f,%f", &climbBy, &climbFrom) > 0;
                    climbing = climbs && (climbing || flat < climbFrom);
                    if (climbing)
                    {
                        s_aimPitch = climbBy;
                        camHold = camPress = true;
                    }
                    // PS2X_FLIGHT_TEST_ROLL=<degrees>[,<frames>]: bank and pull while passing; with frames, change side that often.
                    static float rollBy = 0.0f;
                    static int rollEvery = 0, rollFrame = 0;
                    const bool rolls = ps2xTestVar("PS2X_FLIGHT_TEST_ROLL") != nullptr && std::sscanf(ps2xTestVar("PS2X_FLIGHT_TEST_ROLL"), "%f,%d", &rollBy, &rollEvery) > 0;
                    const bool passing = rolls && camHold && (sincePass >= 0 || flat < 500.0f);
                    rollFrame = passing ? rollFrame + 1 : 0;
                    s_aimRoll = !passing ? 0.0f : rollEvery > 0 && (rollFrame / rollEvery) % 2 != 0 ? -rollBy : rollBy;
                    if (overPlace && ps2xTestVar("PS2X_FLIGHT_TEST_LOOK") != nullptr) // look at the place, not at some plane
                        camHold = camPress = false;
                    lastDist = flat;
                    const V3 cam = rdV(rdram, aCamPos), fwd = rdV(rdram, 0x3D5B40u), e = rdV(rdram, plane + oEuler);
                    std::fprintf(stderr, "[over] n=%d hold=%d look=%d flat=%.0f up=%.0f ang=%.1f,%.1f want=%.1f,%.1f cam=%.1f,%.1f,%.1f fwd=%.2f,%.2f,%.2f att=%.1f,%.1f,%.1f tgt=%d off=%.0f\n", sincePass, camHold,
                                 s_lookTarget, flat, at.y - me.y, rdF(rdram, aCamAng) * 57.2958f, rdF(rdram, aCamAng + 4u) * 57.2958f, s_lookPitch * 57.2958f, s_lookYaw * 57.2958f,
                                 cam.x - me.x, cam.y - me.y, cam.z - me.z, fwd.x, fwd.y, fwd.z, e.x * 57.2958f, e.y * 57.2958f, e.z * 57.2958f, s_target,
                                 std::acos(clampf(dot(add(at, scale(cam, -1.0f)), fwd) / std::max(1e-3f, len(add(at, scale(cam, -1.0f))) * len(fwd)), -1.0f, 1.0f)) * 57.2958f);
                }
            }
            // PS2X_FLIGHT_TEST=camera-tour: fly level at PS2X_FLIGHT_TEST_HEIGHT to the nearest target, to look at the ground.
            const bool tour = std::strcmp(ps2xTestVar("PS2X_FLIGHT_TEST"), "camera-tour") == 0;
            // PS2X_FLIGHT_TEST_HOVER=<x>,<height>,<z>: stay at that place of the map's middle (metres over the map, as living_skies/tests/maps.py), flying on the spot.
            float hoverAt[3];
            if (const char *hover = ps2xTestVar("PS2X_FLIGHT_TEST_HOVER"); hover && std::sscanf(hover, "%f,%f,%f", &hoverAt[0], &hoverAt[1], &hoverAt[2]) == 3)
            {
                camHold = camPress = camNext = false;
                camFrame = 0;
                s_aim = true;
                s_aimPitch = s_aimBank = s_aimFloor = 0.0f;
                if (const char *nose = ps2xTestVar("PS2X_FLIGHT_TEST_PITCH"); nose != nullptr) // degrees up; -20 = as in an attack
                    s_aimPitch = static_cast<float>(std::atof(nose));
                s_testPlace = {hoverAt[0] + s_middleAt[0], -hoverAt[1], -hoverAt[2] - s_middleAt[1]};
                s_testMove = true;
            }
            // PS2X_FLIGHT_TEST_CHASE=<object>,<metres>[,<up>]: that far behind it, so that it stays right before the nose, also as a wreck.
            else if (int prey = -1; ps2xTestVar("PS2X_FLIGHT_TEST_CHASE") && std::sscanf(ps2xTestVar("PS2X_FLIGHT_TEST_CHASE"), "%d,%f,%f", &prey, &hoverAt[0], &hoverAt[1]) >= 2 && prey >= 0)
            {
                camHold = camPress = camNext = false;
                camFrame = 0;
                s_aim = true;
                s_aimPitch = s_aimBank = s_aimFloor = 0.0f;
                s_testPlace = add(rdV(rdram, ls_dev::rd32(rdram, aObjects) + static_cast<uint32_t>(prey) * 0x130u + 0x20u), scale(rdV(rdram, plane + oAxisZ), -hoverAt[0]));
                s_testPlace.y -= ps2xTestVar("PS2X_FLIGHT_TEST_CHASE") && std::strchr(std::strchr(ps2xTestVar("PS2X_FLIGHT_TEST_CHASE"), ',') + 1, ',') ? hoverAt[1] : 0.0f;
                s_testMove = true;
            }
            else if (tour)
            {
                const float height = ps2xTestVar("PS2X_FLIGHT_TEST_HEIGHT") ? static_cast<float>(std::atof(ps2xTestVar("PS2X_FLIGHT_TEST_HEIGHT"))) : 700.0f;
                camHold = camPress = camNext = false;
                camFrame = 0;
                s_aim = true;
                s_aimPitch = clampf((height + me.y) * 0.08f, -25.0f, 25.0f); // y points down
                // PS2X_FLIGHT_TEST_STRAIGHT=1: straight on, held at exactly that height, so that two runs show the same places.
                const bool straight = ps2xTestVar("PS2X_FLIGHT_TEST_STRAIGHT") != nullptr;
                if (straight)
                {
                    s_aimPitch = s_aimBank = s_aimFloor = 0.0f;
                    s_testPlace = {me.x, -height, me.z};
                    s_testMove = true;
                    static int count = 0;
                    // PS2X_FLIGHT_TEST_FROM=<x>,<z>: starts there (the game's axes; the nose points toward greater z in mission 2).
                    // PS2X_FLIGHT_TEST_SPEED=<m/s>: held 400 m above that place until it is level and as fast, then down to the height and along the line.
                    static bool ready = false;
                    static int waited = 0;
                    const char *const fast = ps2xTestVar("PS2X_FLIGHT_TEST_SPEED");
                    if (const char *from = ps2xTestVar("PS2X_FLIGHT_TEST_FROM"); from && fast)
                    {
                        V3 start{};
                        std::sscanf(from, "%f,%f", &start.x, &start.z);
                        const V3 e = rdV(rdram, plane + oEuler);
                        const float speed = rdF(rdram, plane + oSpeed);
                        if (!ready && ((std::fabs(e.x) < 0.08f && std::fabs(e.z) < 0.08f && speed >= std::atof(fast)) || ++waited > 1500))
                        {
                            ready = true;
                            const V3 nose = rdV(rdram, plane + oAxisZ);
                            std::fprintf(stderr, "[tour] goes down: %.0f m/s after %d frames, nose %.2f %.2f %.2f\n", speed, waited, nose.x, nose.y, nose.z);
                        }
                        // PS2X_FLIGHT_TEST_PASSES=<m aside>,<m long>: again and again from there, each time so much more to the side.
                        static float aside = 0.0f, longWay = 1e9f;
                        static int pass = 0;
                        if (const char *passes = ps2xTestVar("PS2X_FLIGHT_TEST_PASSES"); passes)
                            std::sscanf(passes, "%f,%f", &aside, &longWay);
                        s_testPlace = ready ? V3{start.x + aside * pass, -height, me.z} : V3{start.x, -height - 400.0f, start.z};
                        if (ready && me.z > start.z + longWay)
                        {
                            s_testPlace = {start.x + aside * ++pass, -height, start.z + 1.7f * (pass % 4)};
                            std::fprintf(stderr, "[tour] pass %d, %.1f m aside, %.0f m/s\n", pass, aside * pass, speed);
                        }
                    }
                    else if (from && count < 5)
                        std::sscanf(from, "%f,%f", &s_testPlace.x, &s_testPlace.z);
                    if (count++ % 60 == 0)
                        std::fprintf(stderr, "[tour] at %.0f,%.0f,%.0f\n", me.x, me.y, me.z);
                }
            }
            if (away) // fly away from it, so that the targets are behind
            {
                s_homeX = 2.0f * me.x - s_homeX;
                s_homeZ = 2.0f * me.z - s_homeZ;
            }
        }
        const TestStep &st = kSteps[s_testStep];
        if (std::strcmp(st.name, "switch") == 0 && s_testFrame > 0 && s_testFrame % 24 == 0)
            s_forcedModel = 1 - s_forcedModel; 
        uint8_t lx = st.lx, ly = st.ly; // left stick flies: x > 128 rolls right, y > 128 pulls the nose up
        if (std::strcmp(st.name, "level") == 0)
        {
            const V3 e = rdV(rdram, plane + oEuler);
            const float roll = e.z * 57.2958f, pitch = e.x * 57.2958f, alt = -rdF(rdram, plane + oPos + 4);
            // Far from the launch point: bank 35 degrees toward it (heading grows with atan2(nose.x, nose.z)).
            float wantRoll = 0.0f;
            const V3 p = rdV(rdram, plane + oPos), n = rdV(rdram, plane + oAxisZ);
            const float dx = s_homeX - p.x, dz = s_homeZ - p.z;
            if (camera ? !camHold : dx * dx + dz * dz > 3000.0f * 3000.0f)
            {
                float err = std::atan2(dx, dz) - std::atan2(n.x, n.z);
                while (err > 3.14159f) err -= 6.28318f;
                while (err < -3.14159f) err += 6.28318f;
                if (s_aim)
                    wantRoll = clampf(err * 57.2958f * 3.0f, -s_aimBank, s_aimBank);
                else if (std::fabs(err) > 0.2f)
                    wantRoll = err > 0.0f ? 35.0f : -35.0f;
            }
            if (s_aimRoll != 0.0f)
                wantRoll = s_aimRoll;
            lx = static_cast<uint8_t>(128.0f + clampf((wantRoll - roll) * 2.0f, -127.0f, 127.0f));
            const float wantPitch = s_aim ? (alt < s_aimFloor ? 15.0f : clampf(s_aimPitch, -35.0f, 35.0f)) : alt < 1500.0f ? 20.0f : 0.0f;
            ly = std::fabs(roll) > 60.0f && s_aimRoll == 0.0f ? 128 : static_cast<uint8_t>(128.0f + clampf((wantPitch - pitch) * 5.0f + std::fabs(wantRoll) * (s_aimBank < 60.0f ? 0.6f : 1.5f), -127.0f, 127.0f));
        }
        // PS2X_FLIGHT_TEST_ROLLS=1: full right, full left and back without a pause (60 steps each), at speeds held at 150, 200, 300 and 450, with 4 s of
        // level flight before each. Every step as "[roll]", with the weight under the wings, the fuel and the weight of all (rolls.py compares).
        if (ps2xTestVar("PS2X_FLIGHT_TEST_ROLLS") != nullptr)
        {
            constexpr int level = 240, turns = 5, one = 60;
            constexpr float speeds[] = {150.0f, 200.0f, 300.0f, 450.0f};
            static int n = 0;
            const int set = n / (level + turns * one), k = n % (level + turns * one) - level;
            s_forcedModel = 1;
            if (set < 4 && s_testObj != 0u)
            {
                const V3 v = rdV(rdram, s_testObj + cVel);
                wrV(rdram, s_testObj + cVel, scale(v, speeds[set] / std::max(1.0f, len(v))));
                if (k >= 0)
                {
                    lx = (k / one) % 2 ? 1 : 255, ly = 128;
                    std::fprintf(stderr, "[roll] set=%d part=%d at=%d ctl=%.3f rate=%.2f bank=%.1f spd=%.1f alt=%.0f load=%.0f fuel=%.0f mass=%.0f t=%lld\n", set, k / one, k % one, s_humanCtl[2],
                                 rdF(rdram, plane + oRate + 8u) * 57.2958f, rdF(rdram, plane + oEuler + 8u) * 57.2958f, rdF(rdram, plane + oSpeed), -rdF(rdram, plane + oPos + 4),
                                 rdF(rdram, plane + 0x24E0u), rdF(rdram, plane + oFuel), rdF(rdram, s_testObj + 0x100u), ls_dev::nowMs());
                }
            }
            if (n++ == 4 * (level + turns * one))
                std::fprintf(stderr, "[ftest] done\n");
            ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~bR1), lx, ly, 128, 128);
            return;
        }
        // PS2X_FLIGHT_TEST_TAP=<buttons hex>,<other buttons hex>,<frames down>,<frames up>: in the first level flight, stick free,
        // tap them in turn for 3 s (throttle held unless tapped), then wait. Logs every frame as "[tap]".
        static unsigned tapA = 0, tapB = 0;
        static int tapDown = 0, tapUp = 0;
        const bool taps = ps2xTestVar("PS2X_FLIGHT_TEST_TAP") != nullptr && std::sscanf(ps2xTestVar("PS2X_FLIGHT_TEST_TAP"), "%x,%x,%d,%d", &tapA, &tapB, &tapDown, &tapUp) == 4;
        if (taps && s_testStep == 1 && s_testFrame >= 240)
        {
            const int n = s_testFrame - 300, period = std::max(1, tapDown + tapUp);
            const bool down = n >= 0 && n < 180 && n % period < tapDown;
            const unsigned other = ((tapA | tapB) & bR1) ? 0u : bR1;
            const unsigned press = other | (down ? ((n / period) % 2 ? tapB : tapA) : 0u);
            ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~press), 128, 128, 128, 128);
            const V3 e = rdV(rdram, plane + oEuler), w = rdV(rdram, plane + oRate), me = rdV(rdram, plane + oPos), v = rdV(rdram, plane + oVel);
            const V3 cam = rdV(rdram, aCamPos), z = rdV(rdram, 0x3D5B40u), x = rdV(rdram, 0x3D5B20u), y = rdV(rdram, 0x3D5B30u), nose = rdV(rdram, plane + oAxisZ);
            const V3 to = add(me, scale(cam, -1.0f));
            std::fprintf(stderr, "[tap] n=%d down=%d press=%04x ctl=%.3f,%.3f,%.3f rate=%.4f,%.4f,%.4f att=%.3f,%.3f,%.3f vel=%.3f spd=%.1f cam=%.3f,%.3f,%.3f fwd=%.3f x=%.3f,%.3f,%.3f nose=%.3f,%.3f dist=%.3f\n", n, down, press,
                         s_humanCtl[0], s_humanCtl[1], s_humanCtl[2], w.x, w.y, w.z, e.x * 57.2958f, e.y * 57.2958f, e.z * 57.2958f, std::atan2(v.x, v.z) * 57.2958f, len(v),
                         dot(to, x), dot(to, y), dot(to, z), std::atan2(z.x, z.z) * 57.2958f, x.x, x.y, x.z, dot(nose, x), dot(nose, y), len(to));
            if (++s_testFrame >= 660)
                s_testFrame = 0, s_testStep = 2;
            return;
        }
        // PS2X_FLIGHT_TEST_HOLD=<buttons hex>,<first frame>,<frames held>,<frames free>: with a camera test, holds them in turns (4 = R3, 1000 = triangle).
        static unsigned heldBits = 0;
        static int heldFrom = 0, heldOn = 0, heldOff = 0, heldFrame = 0;
        const bool holds = ps2xTestVar("PS2X_FLIGHT_TEST_HOLD") != nullptr && std::sscanf(ps2xTestVar("PS2X_FLIGHT_TEST_HOLD"), "%x,%d,%d,%d", &heldBits, &heldFrom, &heldOn, &heldOff) == 4;
        const int sinceHeld = heldFrame++ - heldFrom;
        const char *const pressed = ps2xTestVar("PS2X_TEST_PAD"); // "pad" of ps2_remote.inl
        const unsigned held = (pressed ? static_cast<unsigned>(std::strtoul(pressed, nullptr, 16)) : 0u) | (holds && sinceHeld >= 0 && sinceHeld % std::max(1, heldOn + heldOff) < heldOn ? heldBits : 0u);
        // PS2X_FLIGHT_TEST_TURN=1: the high-G turn, L1 + R1 held and the stick pulled, banked.
        if (ps2xTestVar("PS2X_FLIGHT_TEST_TURN") != nullptr)
        {
            const float roll = rdF(rdram, plane + oEuler + 8u) * 57.2958f;
            ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~kL1R1), static_cast<uint8_t>(128.0f + clampf((75.0f - roll) * 1.5f, -127.0f, 127.0f)), 255, 128, 128);
            return;
        }
        // PS2X_FLIGHT_TEST_STICK=x,y: the right stick, 0..255, 128 = the middle.
        int lookX = 128, lookY = 128;
        if (const char *const look = ps2xTestVar("PS2X_FLIGHT_TEST_STICK"))
            std::sscanf(look, "%d,%d", &lookX, &lookY);
        ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~(st.press | held | (camPress && !camFire ? 1u << 12 : 0u) | (camNext ? 1u << 15 : 0u) | (camFire ? 1u << 13 : 0u))), lx, ly, static_cast<uint8_t>(lookX), static_cast<uint8_t>(lookY));
        if (camera)
            return;
        if (s_testFrame == 0)
            std::fprintf(stderr, "[ftest] pass=%s step=%s spd=%.1f alt=%.0f\n", s_forcedModel ? "arcade" : "original", st.name,
                         rdF(rdram, plane + oSpeed), -rdF(rdram, plane + oPos + 4));
        if (++s_testFrame >= st.frames)
        {
            std::fprintf(stderr, "[ftest] end %s spd=%.1f alt=%.0f\n", st.name, rdF(rdram, plane + oSpeed), -rdF(rdram, plane + oPos + 4));
            s_testFrame = 0;
            if (++s_testStep >= kStepCount)
            {
                s_testStep = 2; // repeat from "pull" with the other model
                s_forcedModel = 1 - s_forcedModel;
                if (++s_testPass >= 3)
                    std::fprintf(stderr, "[ftest] done\n");
            }
        }
    }

    // ---- The land's heights and the sun, for the PC renderer's light and shadows (gs_hw_renderer.inl) ----
    // zimenHeightASM (0x164560): a map is 40 x 40 tiles of 512 units; a tile has 9 x 9 heights, 336 bytes a tile. Its address is
    // patched into the function when a mission is loaded. y points down in the game; heights are turned to point up here.
    std::atomic<bool> s_landWanted{true}; // set when a flight begins
    // Explosions of the last second light up the ground around them.
    struct Boom
    {
        float x = 0, y = 0, up = 0, size = 0;
        int age = 1000;
    };
    Boom s_booms[4];
    std::vector<float> s_heights; // the land's, as in Ps2xLand
    PS2Runtime::RecompiledFunction s_origBoom = nullptr;
    constexpr uint32_t fnBoom = 0x00124150u; // bakuha_set(place, speed, kind, size)

    // A place in the world on the map, in tiles: cells of 512 units name the tile there (see zimenHeightASM).
    bool onMap(uint8_t *rdram, const V3 &p, float &x, float &y)
    {
        const uint32_t at = (ls_dev::rd32(rdram, 0x1645B0u) & 0xFFFFu) << 16 | (ls_dev::rd32(rdram, 0x1645B4u) & 0xFFFFu);
        const float wx = (p.x + 65792.0f) / 512.0f, wy = (65792.0f - p.z) / 512.0f;
        if (!(wx >= 0.0f && wx < 256.0f && wy >= 0.0f && wy < 256.0f) || at < 0x100000u || at + 0x20000u > 0x2000000u)
            return false;
        const uint32_t cx = static_cast<uint32_t>(wx), cy = static_cast<uint32_t>(wy);
        const uint32_t cell = (ls_dev::rd32(rdram, (at + cy * 512u + cx * 2u) & ~3u) >> ((cx & 1u) * 16u)) & 0xFFFFu, tile = cell & 0x7FFu;
        if (tile >= 1600u || (cell & 0x7000u) != 0u) // turned tiles are not needed: none in mission 2
            return false;
        x = static_cast<float>(tile % 40u) + (wx - static_cast<float>(cx));
        y = static_cast<float>(tile / 40u) + (wy - static_cast<float>(cy));
        return true;
    }

    float landAt(float x, float y) // height of the ground, up is positive
    {
        const size_t i = static_cast<size_t>(std::clamp(y * 8.0f, 0.0f, 320.0f)) * 321u + static_cast<size_t>(std::clamp(x * 8.0f, 0.0f, 320.0f));
        return i < s_heights.size() ? s_heights[i] : 0.0f;
    }

    void hookBoom(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const V3 p = rdV(rdram, GPR_U32(ctx, 4));
        Boom b;
        if (onMap(rdram, p, b.x, b.y))
        {
            b.up = std::max(-p.y - landAt(b.x, b.y), 0.0f) / 512.0f;
            b.size = std::clamp(ctx->f[12], 0.3f, 3.0f);
            b.age = 0;
            if (b.up < 1.0f)
                *std::max_element(std::begin(s_booms), std::end(s_booms), [](const Boom &l, const Boom &r) { return l.age < r.age; }) = b;
        }
        s_origBoom(rdram, ctx, rt);
    }

    // zimenHeightASM(x, z): the height of the ground, for everything in the game: crashes of planes and missiles, the pilots' own
    // look at the land ahead, the camera. The rocks count as ground here while they are drawn.
    void (*s_origGround)(uint8_t *, R5900Context *, PS2Runtime *) = nullptr;
    // The game looks only where each point of the plane is in every step. At 1000 km/h and more that is 5 to 20 m on, and small rocks lay between
    // two looks: here the whole way since the last one. Something in it = the ground is as high as the plane now, which the game takes for a crash.
    void sweepRocks(uint8_t *rdram, R5900Context *ctx, const V3 &to, uint32_t plane, uint32_t corner)
    {
        static V3 last[8][32];
        static const bool off = std::getenv("PS2X_NO_ROCK_SWEEP") != nullptr; // to compare
        if (off || plane >= 8u || corner >= 32u)
            return;
        const float y = rdF(rdram, 0x3D5DE4u); // the point: 0x3D5DE0; y points down
        const V3 from = std::exchange(last[plane][corner], V3{to.x, y, to.z});
        const float dx = to.x - from.x, dy = y - from.y, dz = to.z - from.z, way = std::hypot(dx, dz);
        if (!(way > 1.5f && way < 40.0f && std::fabs(dy) < 40.0f)) // farther: a new start
            return;
        const std::shared_ptr<const Ps2xRockHeights> rocks = g_ps2xHwRocks.load(std::memory_order_relaxed) ? ps2xRockHeights() : nullptr;
        const std::shared_ptr<const Ps2xRockHeights> yard = ls_dev::rd32(rdram, aMissionNo) == 2u ? ps2xYardHeights() : nullptr;
        if (!rocks && !yard)
            return;
        if (static const bool log = std::getenv("PS2X_ROCK_LOG") != nullptr; log && rocks)
            if (float ax = 0, az = 0; onMap(rdram, V3{to.x, 0.0f, to.z}, ax, az) && rocks->at(ax * 512.0f, az * 512.0f, true) >= -y)
                std::fprintf(stderr, "[rock looked] point %u at %.0f %.0f\n", corner, to.x, to.z); // what the game's own look finds
        const int steps = static_cast<int>(way) + 1;
        for (int k = 1; k < steps; ++k)
        {
            const float part = static_cast<float>(k) / steps;
            float mx = 0, mz = 0;
            if (!onMap(rdram, V3{from.x + dx * part, 0.0f, from.z + dz * part}, mx, mz))
                continue;
            const float up = -(from.y + dy * part);
            for (const auto &tops : {rocks, yard})
                if (const float top = tops ? tops->at(mx * 512.0f, mz * 512.0f, tops == rocks) : Ps2xRockHeights::kNone; top != Ps2xRockHeights::kNone && top >= up)
                {
                    if (static const bool log = std::getenv("PS2X_ROCK_LOG") != nullptr; log)
                    {
                        float ex = 0, ez = 0, sx = 0, sz = 0; // would the look at both ends have found it
                        const bool seen = (onMap(rdram, V3{from.x, 0.0f, from.z}, sx, sz) && tops->at(sx * 512.0f, sz * 512.0f, tops == rocks) >= -from.y) || (onMap(rdram, V3{to.x, 0.0f, to.z}, ex, ez) && tops->at(ex * 512.0f, ez * 512.0f, tops == rocks) >= -y);
                        std::fprintf(stderr, "[rock swept] %.0f %.0f: %.1f m high, plane at %.1f, %.1f m since the last look, point %u, %s\n", from.x + dx * part, from.z + dz * part, top, up, way, corner, seen ? "seen before too" : "MISSED before");
                    }
                    ctx->f[0] = std::min(ctx->f[0], y);
                    return;
                }
        }
    }
    void hookGround(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const V3 p{ctx->f[12], 0.0f, ctx->f[13]};
        const uint32_t ra = GPR_U32(ctx, 31);
        const uint32_t plane = GPR_U32(ctx, 20), corner = GPR_U32(ctx, 19); // for my_move only: which plane, which of its points
        s_origGround(rdram, ctx, rt);
        if (ra == 0x17A0C4u && g_ps2xInFlight.load(std::memory_order_relaxed))
            sweepRocks(rdram, ctx, p, plane, corner);
        // Fence, bunkers and sandbags round the radar base stop the player's plane (my_move) and nothing else: missiles (0x1421C4) and
        // bullets (0x142B24) ask here too, and must reach the guard tanks behind the sandbags, as the tanks' own must reach the player.
        if (ra == 0x17A0C4u && g_ps2xInFlight.load(std::memory_order_relaxed) && ls_dev::rd32(rdram, aMissionNo) == 2u)
            if (const std::shared_ptr<const Ps2xRockHeights> yard = ps2xYardHeights())
            {
                float mx = 0, mz = 0;
                if (onMap(rdram, p, mx, mz))
                    if (const float top = yard->at(mx * 512.0f, mz * 512.0f); top != Ps2xRockHeights::kNone && -top < ctx->f[0])
                        ctx->f[0] = -top;
            }
        // Not for the shadows on the ground (drop_zimen_shadow*) nor for tanks, which would climb the rocks (tank_move).
        if (!g_ps2xHwRocks.load(std::memory_order_relaxed) || !g_ps2xInFlight.load(std::memory_order_relaxed) || (ra >= 0x136D58u && ra < 0x137C00u) || ra == 0x16EBF0u)
            return;
        float x = 0, z = 0;
        if (!onMap(rdram, p, x, z)) // the rocks loaded are always this mission's
            return;
        const std::shared_ptr<const Ps2xRockHeights> rocks = ps2xRockHeights();
        if (!rocks)
            return;
        const float top = rocks->at(x * 512.0f, z * 512.0f, ra == 0x17A0C4u);
        if (top == Ps2xRockHeights::kNone || -top >= ctx->f[0]) // y points down
            return;
        if (static const bool log = std::getenv("PS2X_ROCK_LOG") != nullptr; log)
        {
            static std::map<uint32_t, int> told;
            if (int &n = told[ra]; n < 3)
            {
                ++n;
                std::fprintf(stderr, "[rock ground] asked from %x at %.0f %.0f: ground %.1f, rock %.1f\n", ra, p.x, p.z, -ctx->f[0], top);
            }
        }
        ctx->f[0] = -top;
    }

    // AddDisplayListObject2ASM(object, how): puts all pieces of an object on the list. Object: 0x130 bytes, +8 its first piece, +0xCC its
    // first model number, +0xCE pieces. Piece: the same, +8 the next one, +0xC model (0 = nothing drawn), +0x70 minus its pivot, +0x80
    // its matrix (written here), from the camera's place. Pieces the PC renderer has in detail are left out of the main view.
    PS2Runtime::RecompiledFunction s_origObjectPut = nullptr, s_origPiecePut = nullptr, s_origPivotPut = nullptr;
    float s_listEye[3] = {};           // the main view's camera while the game fills its drawing list
    bool s_windowList = false;         // now the small window's things are put on it
    uint32_t s_dishModels[kPs2xTankPiece + 9u] = {}; // the model of each piece of the small dish, (from kPs2xBigPiece) the big one and the guard tank
    // What has broken off flies on by itself: AddDisplayListOneObject(model, matrix, how), AddDisplayListOneObjectPivot(.., pivot).
    void putPiece(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, bool pivot)
    {
        const uint32_t model = GPR_U32(ctx, 4) & 0x1FFFFFFu, at = GPR_U32(ctx, 5) & 0x1FFFFFFu, turn = GPR_U32(ctx, 7) & 0x1FFFFFFu;
        int piece = -1;
        for (int k = 0; model != 0u && k < static_cast<int>(std::size(s_dishModels)); ++k)
            if ((s_dishModels[k] & 0x1FFFFFFu) == model)
                piece = k;
        const bool inRam = (GPR_U32(ctx, 5) >> 28) != 7u && (!pivot || (GPR_U32(ctx, 7) >> 28) != 7u); // not in the scratchpad
        if (piece < 0 || s_windowList || !inRam || !ps2xModelsWanted())
        {
            (pivot ? s_origPivotPut : s_origPiecePut)(rdram, ctx, rt);
            return;
        }
        Ps2xModel m;
        m.object = -1;
        m.piece = piece;
        for (uint32_t c = 0; c < 3u; ++c)
        {
            float place = rdF(rdram, at + 0x30u + c * 4u) + s_listEye[c];
            for (uint32_t a = 0; a < 3u; ++a)
            {
                m.at[a][c] = rdF(rdram, at + a * 16u + c * 4u);
                if (pivot)
                    place += m.at[a][c] * rdF(rdram, turn + a * 4u);
            }
            m.at[3][c] = place;
        }
        if (static const bool each = std::getenv("PS2X_PIECE_LOG") != nullptr; each)
        {
            const V3 cam = rdV(rdram, aCamPos);
            std::fprintf(stderr, "[debris] t %u piece %d at %.2f %.2f %.2f eye-cam %.2f %.2f %.2f\n", ls_dev::rd32(rdram, 0x49EC70u - 0x5C28u), piece, m.at[3][0], m.at[3][1], m.at[3][2], s_listEye[0] - cam.x, s_listEye[1] - cam.y, s_listEye[2] - cam.z);
        }
        ps2xSetModel(m);
        if (static const bool log = std::getenv("PS2X_ROCK_LOG") != nullptr; log)
            if (static int told = 0; told++ % 200 == 0)
                std::fprintf(stderr, "[models] flying piece %d from %x at %.1f %.1f %.1f\n", piece, GPR_U32(ctx, 31), m.at[3][0], m.at[3][1], m.at[3][2]);
        ls_dev::guestReturn(ctx, 0);
    }
    void hookPiecePut(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { putPiece(rdram, ctx, rt, false); }
    void hookPivotPut(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) { putPiece(rdram, ctx, rt, true); }
    // What targets.bin fastens to the game's own targets: put where the game has just put the piece that carries it, and only while that is there.
    // The numbers of a mission's models depend on what was loaded before it: after mission 4 all of missions 2 and 9 stand 50 higher. What an
    // object is in the table never changes, so the listed ones (part ~0, piece = the object's place in the table) tell how far off the numbers are.
    std::shared_ptr<const std::vector<Ps2xFitting>> s_fitFrom;
    std::vector<Ps2xFitting> s_fitHere; // this mission's
    uint32_t s_fitMission = ~0u, s_modelShift = 0;
    void noteModelShift(uint32_t mission, uint32_t id, uint32_t kind)
    {
        if (const auto all = ps2xFittings(); mission != s_fitMission || all != s_fitFrom)
        {
            s_fitHere.clear();
            for (size_t k = 0; all && k < all->size(); ++k)
                if ((*all)[k].mission == mission)
                    s_fitHere.push_back((*all)[k]);
            s_fitFrom = all, s_fitMission = mission, s_modelShift = 0u;
        }
        for (const Ps2xFitting &t : s_fitHere)
            if (t.part == ~0u && t.piece == id && t.pieces == kind >> 16)
            {
                s_modelShift = (kind & 0xFFFFu) - t.first;
                return;
            }
    }
    void putFittings(uint8_t *rdram, uint32_t object, uint32_t id, uint32_t kind)
    {
        using namespace ls_dev;
        if (s_fitHere.empty())
            return;
        float eye[3];
        for (uint32_t c = 0; c < 3u; ++c) // as in noteEye, but after the game has put the object
            eye[c] = rdF(rdram, object + 0x20u + c * 4u) - rdF(rdram, object + 0x60u + c * 4u);
        const uint32_t first = rd32(rdram, object + 8u);
        for (const Ps2xFitting &t : s_fitHere)
        {
            if (t.part == ~0u || t.first + s_modelShift != (kind & 0xFFFFu) || t.pieces != kind >> 16)
                continue;
            const uint32_t piece = t.piece & 0xFFFFu, gone = t.piece >> 16, at = first + piece * 0x130u;
            if (first == 0u || at >= 0x2000000u - 0x130u || rd32(rdram, at + 0xCu) == 0u || static_cast<int32_t>(rd32(rdram, at)) < 0)
                continue;
            if (gone != 0u && static_cast<int32_t>(rd32(rdram, first + (gone - 1u) * 0x130u)) >= 0) // a wreck: what stood here is still whole
                continue;
            Ps2xModel m;
            m.object = static_cast<int>(id | (piece + 1u) << 8); // a town, a harbour: many pieces of one shape
            m.piece = static_cast<int>(kPs2xFitPiece + t.part);
            for (uint32_t c = 0; c < 3u; ++c)
            {
                float place = rdF(rdram, at + 0xB0u + c * 4u) + eye[c];
                for (uint32_t a = 0; a < 3u; ++a)
                {
                    m.at[a][c] = rdF(rdram, at + 0x80u + a * 16u + c * 4u);
                    place += m.at[a][c] * rdF(rdram, at + 0x70u + a * 4u);
                }
                m.at[3][c] = place;
            }
            ps2xSetModel(m);
        }
    }
    void hookObjectPut(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        using namespace ls_dev;
        constexpr uint32_t gp = 0x49EC70u, kSize = 0x130u, kDishPieces = 20u;
        const uint32_t object = GPR_U32(ctx, 4), ra = GPR_U32(ctx, 31), first = rd32(rdram, gp - 0x5C28u), id = (object - first) / kSize;
        const uint32_t inMission = missionNow(rdram);
        const bool ours = object >= first && (object - first) % kSize == 0u && id < 256u;
        if (ours)
            noteModelShift(inMission, id, rd32(rdram, object + 0xCCu));
        // The guard tank, one and the same in seven missions (same_targets.py: corner by corner); its first model's number is another in each.
        constexpr uint32_t kTankIn[][2] = {{2u, 345u}, {9u, 354u}, {12u, 207u}, {13u, 306u}, {14u, 294u}, {16u, 505u}, {19u, 378u}};
        bool tank = false; // only turret and guns turn
        for (const auto &[m, model] : kTankIn)
            tank = tank || (ours && inMission == m && rd32(rdram, object + 0xCCu) == (9u << 16 | (model + s_modelShift)));
        const bool dish = tank || (ours && inMission == 2u && id >= 64u && id <= 70u && (rd32(rdram, object + 0xCCu) >> 16) == (id < 67u ? 20u : 18u));
        const uint32_t from = tank ? kPs2xTankPiece : id < 67u ? kPs2xBigPiece : 0u; // the big dish's pieces follow the small one's
        // From flight(): the main view. The city's blocks and other big things come by way of ChangeObjectParam (0x1779E0, finer or
        // coarser by distance), which the replay calls too: it keeps its caller at sp + 0xA0.
        const uint32_t sp = GPR_U32(ctx, 29), caller = ra >= 0x1779E0u && ra < 0x1781E8u && sp < 0x2000000u - 0xA4u ? rd32(rdram, sp + 0xA0u) : ra;
        const bool whole = caller >= 0x13EFA0u && caller < 0x14A000u;
        if (static const bool who = std::getenv("PS2X_PUT_LOG") != nullptr; who) // which object is put from where, once each
        {
            static std::set<std::array<uint32_t, 4>> told;
            if (told.insert({inMission, ours ? id : object, ra, rd32(rdram, object + 0xCCu)}).second)
                std::fprintf(stderr, "[put] mission %u object %u %s from %x kind %x flag %x shift %d\n", inMission, ours ? id : object, whole ? "main" : "other", ra, rd32(rdram, object + 0xCCu), rd32(rdram, object), static_cast<int>(s_modelShift));
        }
        const auto noteEye = [&] { // the matrices count from the camera (its place is in the scratchpad): the object's own place gives it back
            s_windowList = !whole;
            for (uint32_t c = 0; whole && c < 3u; ++c)
                s_listEye[c] = rdF(rdram, object + 0x20u + c * 4u) - rdF(rdram, object + 0x60u + c * 4u);
        };
        if (!dish || !whole || !ps2xModelsWanted())
        {
            const bool known = object >= first && (object - first) % kSize == 0u && id < 256u;
            if (known || !whole)
                noteEye();
            const uint32_t kind = known ? rd32(rdram, object + 0xCCu) : 0u;
            s_origObjectPut(rdram, ctx, rt);
            if (known && whole && static_cast<int32_t>(rd32(rdram, object)) >= 0 && ps2xModelsWanted())
                putFittings(rdram, object, id, kind);
            return;
        }
        uint32_t at[kDishPieces] = {}, model[kDishPieces] = {}, n = 0;
        for (uint32_t p = rd32(rdram, object + 8u); p != 0u && p < 0x2000000u - kSize && n < kDishPieces; p = rd32(rdram, p + 8u), ++n)
        {
            at[n] = p;
            model[n] = rd32(rdram, p + 0xCu);
            if (model[n] != 0u)
                s_dishModels[from + n] = model[n];
            wr32(rdram, p + 0xCu, 0u);
        }
        const bool shown = static_cast<int32_t>(rd32(rdram, object)) >= 0;
        s_origObjectPut(rdram, ctx, rt);
        noteEye();
        const float *const eye = s_listEye;
        for (uint32_t k = 0; k < n; ++k)
        {
            wr32(rdram, at[k] + 0xCu, model[k]);
            if (!shown || model[k] == 0u || static_cast<int32_t>(rd32(rdram, at[k])) < 0)
                continue;
            Ps2xModel m;
            m.object = static_cast<int>(id);
            m.piece = static_cast<int>(from + k);
            for (uint32_t c = 0; c < 3u; ++c)
            {
                float place = rdF(rdram, at[k] + 0xB0u + c * 4u) + eye[c];
                for (uint32_t a = 0; a < 3u; ++a)
                {
                    m.at[a][c] = rdF(rdram, at[k] + 0x80u + a * 16u + c * 4u);
                    place += m.at[a][c] * rdF(rdram, at[k] + 0x70u + a * 4u);
                }
                m.at[3][c] = place;
            }
            ps2xSetModel(m);
        }
        if (static const bool log = std::getenv("PS2X_ROCK_LOG") != nullptr; log)
            if (static int told = 0; told < 12)
            {
                ++told;
                std::fprintf(stderr, "[models] object %u from %x, %u pieces, colour %.2f %.2f %.2f %.2f, first piece at %.1f %.1f %.1f\n", id, ra, n, rdF(rdram, at[1] + 0xC0u), rdF(rdram, at[1] + 0xC4u), rdF(rdram, at[1] + 0xC8u),
                             rdF(rdram, at[1] + 0xCCu), rdF(rdram, at[0] + 0xB0u) + eye[0], rdF(rdram, at[0] + 0xB4u) + eye[1], rdF(rdram, at[0] + 0xB8u) + eye[2]);
            }
    }

    void landChanged() { s_landWanted.store(true, std::memory_order_relaxed); }
    void noteLand(uint8_t *rdram)
    {
        if (!s_landWanted.load(std::memory_order_relaxed))
            return;
        const uint32_t at = (ls_dev::rd32(rdram, 0x164704u) & 0xFFFFu) << 16 | (ls_dev::rd32(rdram, 0x164708u) & 0xFFFFu);
        if (at == 0x12345678u || at < 0x100000u || at + 1600u * 336u > 0x2000000u)
            return;
        s_landWanted.store(false, std::memory_order_relaxed);
        Ps2xLand land;
        land.heights.resize(321u * 321u);
        for (uint32_t t = 0; t < 1600u; ++t)
            for (uint32_t j = 0; j < 9u; ++j)
                for (uint32_t i = 0; i < 9u; ++i)
                {
                    const float h = -rdF(rdram, at + t * 336u + (j * 9u + i) * 4u);
                    land.heights[(t / 40u * 8u + j) * 321u + t % 40u * 8u + i] = std::isfinite(h) ? h : 0.0f;
                }
        // setNormalLightMatrix (0x1030C8) keeps the direction toward each light in the columns of 0x499BA0.
        for (uint32_t k = 0; k < 3u; ++k)
            land.sun[k] = rdF(rdram, 0x499BA0u + k * 16u);
        land.mission = static_cast<int>(missionNow(rdram));
        std::fprintf(stderr, "[land] mission %d, heights at %x, lights:", land.mission, at);
        for (uint32_t k = 0; k < 3u; ++k)
            std::fprintf(stderr, " (%.2f %.2f %.2f)", rdF(rdram, 0x499BA0u + k * 4u), rdF(rdram, 0x499BB0u + k * 4u), rdF(rdram, 0x499BC0u + k * 4u));
        std::fprintf(stderr, "\n");
        if (const char *dump = std::getenv("PS2X_LAND_DUMP"))
            if (FILE *f = std::fopen(dump, "wb"))
            {
                std::fwrite(land.heights.data(), 4, land.heights.size(), f);
                std::fclose(f);
            }
        s_heights = land.heights;
        ps2xSetLand(std::move(land));
    }

    // map_initASM (0x161A90), while the mission loads: it writes the address of the land's heights into zimenHeightASM. Taken here,
    // the light on the land and all else is ready before the first picture; noteLand in the flight is for when this was missed.
    int s_unsteered = 0; // pictures since the player's plane was last steered (hookPlnCtl)
    int s_film = 0; // the film before a take-off from the carrier (flightCamera): 0 none, -1 "mission failed", else 1 + how often the camera was set
    PS2Runtime::RecompiledFunction s_origMapInit = nullptr;
    void hookMapInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        s_origMapInit(rdram, ctx, rt);
        // Loaded anew after a crash, for "Mission failed, continue?": a scene of its own without the flight's camera, like the film at the start.
        // Until the flight's first camera nothing of ours is drawn; else it stood round the plane as seen from the place of the crash.
        g_ps2xOpening.store(true, std::memory_order_relaxed);
        if (s_film == 0)
            s_film = -1; // that scene: no camera of ours until the next flight
        landChanged();
        noteLand(rdram);
    }

    // What the picture shows goes on the game's own list, as a TEXFLUSH whose value the machine ignores: so the renderer knows it exactly for
    // that picture (GSDrawState::viewMark). 2 = the flight, 1 = the replay's map and the loading screens, which get none of the scenery.
    void markView(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt, uint32_t mark)
    {
        if (const auto put = rt->lookupFunction(0x1082C8u)) // AddDisplayListGSREG(register, value)
        {
            const R5900Context was = *ctx;
            SET_GPR_U32(ctx, 4, 0x3Fu);
            SET_GPR_U32(ctx, 5, 0x4C530000u | (static_cast<uint32_t>(ps2xCamera().step) & 0xFFu) << 8u | mark);
            put(rdram, ctx, rt);
            *ctx = was;
        }
    }
#include "ps2_vapour.inl"
    Ps2xCamera s_eyeNow;
    // The flight's camera as it is in memory now. under: a place on the map near it.
    Ps2xCamera flightCamera(uint8_t *rdram, const V3 &under)
    {
        Ps2xCamera eye;
        for (uint32_t k = 0; k < 3u; ++k)
            for (uint32_t c = 0; c < 3u; ++c)
                eye.axes[k][c] = rdF(rdram, 0x3D5B20u + k * 16u + c * 4u);
        const V3 at = rdV(rdram, aCamPos);
        eye.place[0] = at.x;
        eye.place[1] = at.y;
        eye.place[2] = at.z;
        static float s_mapAt[2] = {0, 0};
        float mx = 0, my = 0;
        if (onMap(rdram, under, mx, my))
        {
            s_mapAt[0] = std::round((under.x + 65792.0f) / 512.0f - mx) * 512.0f - 65792.0f;
            s_mapAt[1] = std::round((65792.0f - under.z) / 512.0f - my) * 512.0f - 65792.0f;
        }
        eye.mapAt[0] = s_mapAt[0];
        eye.mapAt[1] = s_mapAt[1];
        eye.viewX = ls_dev::viewXNow();
        eye.viewY = ls_dev::s_viewY.load();
        eye.known = eye.viewX > 1.0f && eye.viewY > 1.0f;
        if (const uint32_t own = s_humanPlane; own != 0u)
        {
            const V3 p = rdV(rdram, own + oPos);
            eye.planeAt[0] = p.x, eye.planeAt[1] = p.y, eye.planeAt[2] = p.z;
            for (uint32_t k = 0; k < 3u; ++k)
                for (uint32_t c = 0; c < 3u; ++c)
                    eye.planeAxes[k][c] = rdF(rdram, own + oAxisX + k * 16u + c * 4u);
        }
        return eye;
    }
    // PS2X_FLIGHT_TEST_LANDED=1: the mark that my_move sets when the plane has come to rest at the end of a mission that ends with a landing ("You're
    // down!", 0x17B05C): from then on nobody steers it. Those missions have the flag at gp - 0x5C48.
    void testLanded(uint8_t *rdram)
    {
        if (ps2xTestVar("PS2X_FLIGHT_TEST_LANDED") == nullptr)
            return;
        const uint32_t gp = 0x49EC70u, mark = (0x416638u + ls_dev::rd32(rdram, gp - 0x5DB8u) * 2u) & 0x1FFFFFFu;
        rdram[mark] |= 1u;
        static int n = 0;
        if (n++ % 120 == 0)
            std::fprintf(stderr, "[landed] ends with a landing %u, pictures since steered %d\n", ls_dev::rd32(rdram, gp - 0x5C48u), s_unsteered);
    }
    void boomsAge(Ps2xCamera &eye) // the light of the explosions near the ground, one step older
    {
        for (size_t k = 0; k < 4u; ++k)
        {
            Boom &b = s_booms[k];
            if (b.age >= 70)
                continue;
            ++b.age;
            const float t = static_cast<float>(b.age) / 70.0f;
            eye.boom[k][0] = b.x;
            eye.boom[k][1] = b.y;
            eye.boom[k][2] = b.up;
            eye.boom[k][3] = b.size * std::min(t * 12.0f, 1.0f) * (1.0f - t) * (1.0f - t);
        }
    }
    // The film before a take-off from the carrier: the same world and the same camera in memory, but no plane is steered yet, so hookPlnCtl does not
    // take it. Taken at each picture then, once the game itself has set it twice (before that the last flight's is still there).
    void (*s_origCameraCtl)(uint8_t *, R5900Context *, PS2Runtime *) = nullptr;
    void hookCameraCtl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        s_origCameraCtl(rdram, ctx, rt);
        if (s_film > 0 && s_film < 3)
            ++s_film;
    }
    namespace dogfight { void firesOut(); }
    void filmStart() { s_film = 1, dogfight::firesOut(); } // a flight begins (hookFlight)
    void (*s_origSetDisplayList)(uint8_t *, R5900Context *, PS2Runtime *) = nullptr;
    // The land is drawn in squares of 512 m. Each has a fine and a rough shape, and changed from one to the other within one picture 3 to 6 km ahead
    // (measured along the view, so in a turn to and fro): hollows that the rough shape does not have sank in as if punched. Now the fine shape is drawn as
    // far as one sees. The limits of the 24 missions lie in a table; 0 = a mission whose land has only one shape.
    // PS2X_LAND_FINE=<metres>: another limit, 0 = the game's own.
    void fineLand(uint8_t *rdram)
    {
        constexpr uint32_t aLimits = 0x003B5720u;
        static float own[24] = {};
        if (static bool taken = false; !std::exchange(taken, true))
            for (uint32_t m = 0; m < 24u; ++m)
                own[m] = rdF(rdram, aLimits + m * 4u);
        const char *test = ps2xTestVar("PS2X_LAND_FINE");
        const float limit = test ? static_cast<float>(std::atof(test)) : 100000.0f;
        for (uint32_t m = 0; m < 24u; ++m)
            if (own[m] > 0.0f)
                wrF(rdram, aLimits + m * 4u, limit > 0.0f ? limit : own[m]);
    }

    namespace crash
    {
        void camera(uint8_t *rdram);
        bool running();
    }
    void dogfightIdle(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt);
    void hookSetDisplayList(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        fineLand(rdram);
        const uint32_t ra = GPR_U32(ctx, 31);
        s_origSetDisplayList(rdram, ctx, rt);
        const R5900Context after = *ctx;
        testLanded(rdram);
        dogfightIdle(rdram, ctx, rt);
        *ctx = after;
        if (s_film == 3 && !(ra >= 0x13B118u && ra < 0x13C000u))
            if (Ps2xCamera eye = flightCamera(rdram, rdV(rdram, aCamPos)); eye.known && std::fabs(eye.axes[0][0]) + std::fabs(eye.axes[0][1]) + std::fabs(eye.axes[0][2]) > 0.5f)
            {
                // The plane stands on the deck, and its record is still empty: the world's own axes do for the light on its skin (steadySkin).
                eye.parked = true;
                for (int k = 0; k < 3; ++k)
                {
                    eye.planeAt[k] = 0.0f;
                    for (int c = 0; c < 3; ++c)
                        eye.planeAxes[k][c] = k == c ? 1.0f : 0.0f;
                }
                ps2xSetCamera(eye), s_eyeNow = eye;
            }
        // Landed on an enemy base ("You're down!"), nobody steers the plane, but the game's camera goes on round it. Without this all of ours, sky,
        // clouds and what stands on the bases, stayed as seen from the last place in the air.
        // In the crash of the player's own plane the camera moves at once: waiting would leave rocks and buildings in the air for a picture.
        if (s_film == 0 && !(ra >= 0x13B118u && ra < 0x13C000u) && (++s_unsteered > 3 || crash::running()))
        {
            const bool landed = rdram[(0x416638u + ls_dev::rd32(rdram, 0x49EC70u - 0x5DB8u) * 2u) & 0x1FFFFFFu] & 1u; // the camera may rest while others move
            if (Ps2xCamera eye = flightCamera(rdram, rdV(rdram, aCamPos)); eye.known && ((landed && ps2xModelsNoted()) || std::memcmp(eye.axes, s_eyeNow.axes, sizeof(eye.axes)) != 0 || std::memcmp(eye.place, s_eyeNow.place, sizeof(eye.place)) != 0))
            {
                boomsAge(eye);
                ps2xSetCamera(eye);
                s_eyeNow = eye;
            }
        }
        // PS2X_FILM_LOG=1: the camera in memory at every picture.
        if (static const bool log = std::getenv("PS2X_FILM_LOG") != nullptr; log && !(ra >= 0x13B118u && ra < 0x13C000u))
        {
            const V3 at = rdV(rdram, aCamPos);
            std::fprintf(stderr, "[film] opening %d ra %x list %x at %.1f %.1f %.1f axes", g_ps2xOpening.load() ? 1 : 0, ra, GPR_U32(ctx, 4), at.x, at.y, at.z);
            for (uint32_t k = 0; k < 9u; ++k)
                std::fprintf(stderr, " %.3f", rdF(rdram, 0x3D5B20u + k / 3u * 16u + k % 3u * 4u));
            std::fprintf(stderr, " view %.1f %.1f plane %.1f\n", ls_dev::viewXNow(), ls_dev::s_viewY.load(), rdF(rdram, ls_dev::rd32(rdram, 0x49EC70u - 0x5C1Cu) + 4u));
        }
        markView(rdram, ctx, rt, ra >= 0x13B118u && ra < 0x13C000u ? 1u : 2u); // swmax_loading_disp
        crash::camera(rdram); // for the next picture: only now, ours above took the one of this picture from the same place
        *ctx = after;
    }
    void (*s_origReplayMap)(uint8_t *, R5900Context *, PS2Runtime *) = nullptr;
    void hookReplayMap(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt) // dispACMI
    {
        if (ps2xModelsWanted())
            ps2xModelsShown(); // none are drawn here, but the flight's next picture needs them again
        markView(rdram, ctx, rt, 1u);
        s_origReplayMap(rdram, ctx, rt);
    }

    // CameraEye_worldMatrixSet(place, angles, relative, last): the camera of the small picture at the bottom right (cameraEyePut).
    // It builds the matrix in steps, and the runtime may pause it at any call in between and go on later, at one of its resume addresses. Half
    // built, the matrix looks the wrong way: the small picture's sky flashed for one picture. So the camera is taken when the function is through.
    Ps2xCamera s_eyeBuilt;
    uint32_t s_eyeReturn = 0u; // where the call for the small picture returns to, until it has
    void (*s_origEyeMatrix)(uint8_t *, R5900Context *, PS2Runtime *) = nullptr;
    void hookEyeMatrixResumed(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        s_origEyeMatrix(rdram, ctx, rt);
        if (s_eyeReturn == 0u)
            return;
        if (ctx->pc != s_eyeReturn)
        {
            static const bool log = std::getenv("PS2X_WINDOW_LOG") != nullptr;
            if (log)
                std::fprintf(stderr, "[eye] paused at %x, ahead so far %.3f %.3f %.3f\n", ctx->pc, rdF(rdram, 0x2E2CC8u), rdF(rdram, 0x2E2CD8u), rdF(rdram, 0x2E2CE8u));
            return;
        }
        s_eyeReturn = 0u;
        for (uint32_t k = 0; k < 3u; ++k)
            for (uint32_t c = 0; c < 3u; ++c)
                s_eyeBuilt.axes[k][c] = rdF(rdram, 0x2E2CC0u + c * 16u + k * 4u); // the world seen from it: its axes stand in the columns
        ps2xSetCamera(s_eyeBuilt, true);
    }
    void hookEyeMatrix(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const V3 at = rdV(rdram, GPR_U32(ctx, 4));
        s_eyeReturn = GPR_U32(ctx, 6) != 0u ? GPR_U32(ctx, 31) : 0u;
        s_eyeBuilt = s_eyeNow;
        s_eyeBuilt.place[0] = at.x;
        s_eyeBuilt.place[1] = at.y;
        s_eyeBuilt.place[2] = at.z;
        hookEyeMatrixResumed(rdram, ctx, rt);
    }

    void dogfightStep(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt); // ps2_dogfight.inl
    void dogfightIdle(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt);
    void hookPlnCtl(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t plane = GPR_U32(ctx, 4), control = GPR_U32(ctx, 5);
        if (!s_inHuman)
        {
            s_origPlnCtl(rdram, ctx, rt);
            return;
        }
        noteLand(rdram);
        // PS2X_RAM_DUMP=<file>: the game's memory after two seconds of flight, for finding out how things are stored.
        if (static const char *dump = std::getenv("PS2X_RAM_DUMP"); dump != nullptr)
            if (static int steps = 0; ++steps == 120)
                if (FILE *f = std::fopen(dump, "wb"))
                {
                    std::fwrite(rdram, 1, 0x2000000u, f);
                    std::fclose(f);
                    std::fprintf(stderr, "[ram] written\n");
                }
        // PS2X_TEST_BOOM=<distance>: every 4 s an explosion that far ahead of the camera.
        if (static const char *boom = std::getenv("PS2X_TEST_BOOM"); boom != nullptr)
        {
            static int n = 0;
            if (++n % 240 == 200)
                if (const auto set = rt->lookupFunction(0x00124150u)) // bakuha_set(place, speed, kind, size)
                {
                    V3 to = add(rdV(rdram, aCamPos), scale(rdV(rdram, 0x3D5B40u), static_cast<float>(std::atof(boom))));
                    float mx = 0, my = 0;
                    const bool low = std::getenv("PS2X_TEST_BOOM_LOW") != nullptr && onMap(rdram, to, mx, my); // on the ground
                    if (low)
                        to.y = -landAt(mx, my) - 15.0f;
                    std::fprintf(stderr, "[boom] at tile %.2f %.2f\n", mx, my);
                    const R5900Context was = *ctx;
                    const uint32_t sp = GPR_U32(ctx, 29) - 0x200u;
                    wrV(rdram, sp + 0x100u, to);
                    wrV(rdram, sp + 0x110u, scale(rdV(rdram, 0x3D5B40u), low ? 0.0f : 7.5f)); // in the air it flies along
                    SET_GPR_U32(ctx, 29, sp);
                    SET_GPR_U32(ctx, 4, sp + 0x100u);
                    SET_GPR_U32(ctx, 5, sp + 0x110u);
                    SET_GPR_U32(ctx, 6, 0u);
                    ctx->f[12] = 1.0f;
                    set(rdram, ctx, rt);
                    *ctx = was;
                }
        }
        // PS2X_TEST_SMOKE=<object>,<steps>: that long after the start both engines of that plane burn and smoke, as damageCheck does it after hits.
        if (static const char *smoke = std::getenv("PS2X_TEST_SMOKE"); smoke != nullptr)
        {
            static int n = 0, who = 0, when = 0;
            if (n++ == 0)
                std::sscanf(smoke, "%d,%d", &who, &when);
            const auto burst = rt->lookupFunction(0x1278E0u), trail = rt->lookupFunction(0x127BB8u);
            for (uint32_t engine = 0; n == when && burst && trail && engine < 2u; ++engine)
            {
                const R5900Context was = *ctx;
                const uint32_t sp = GPR_U32(ctx, 29) - 0x400u, own = ls_dev::rd32(rdram, 0x49EC70u - 0x5B54u) + static_cast<uint32_t>(who) * 0x4A0u, at = own + 0x370u + engine * 16u, from = sp + 0x100u;
                wrV(rdram, from, {engine ? 1.6f : -1.6f, 0.0f, -6.0f});
                const uint32_t a[7] = {at, 10000u, 300u, 0x2E2C90u, 0u, static_cast<uint32_t>(who), engine};
                SET_GPR_U32(ctx, 29, sp);
                for (int k = 0; k < 7; ++k)
                    SET_GPR_U32(ctx, 4 + k, a[k]);
                burst(rdram, ctx, rt);
                SET_GPR_U32(ctx, 29, sp);
                SET_GPR_U32(ctx, 4, static_cast<uint32_t>(who));
                SET_GPR_U32(ctx, 5, engine);
                SET_GPR_U32(ctx, 6, from);
                trail(rdram, ctx, rt);
                *ctx = was;
                std::fprintf(stderr, "[smoke] plane %d engine %u\n", who, engine);
            }
        }
        // PS2X_TEST_KILL=<object>,<steps>[,<part>]: destroys the first (or that) part of an object that long after the start, as damageCheck does. Several: 48,200,1;48,260,2
        if (static const char *kill = std::getenv("PS2X_TEST_KILL"); kill != nullptr)
        {
            static int n = 0, who = -1, when = 0, part = 0;
            ++n;
            who = when = -1;
            for (const char *one = kill; one != nullptr && when != n; one = std::strchr(one, ';') ? std::strchr(one, ';') + 1 : nullptr)
                part = 0, std::sscanf(one, "%d,%d,%d", &who, &when, &part);
            if (n == when)
                if (const auto dead = rt->lookupFunction(0x1657F8u)) // structGroupDead(object's record, part, its power, by whom)
                {
                    constexpr uint32_t gp = 0x49EC70u;
                    uint32_t record = 0;
                    const uint32_t object = ls_dev::rd32(rdram, gp - 0x5C28u) + static_cast<uint32_t>(who) * 0x130u;
                    for (uint32_t at = 0x2FF270u; at < 0x320000u && record == 0u; at += 4u)
                        if (ls_dev::rd32(rdram, at + 0x13Cu) == object && (ls_dev::rd32(rdram, at) & 0xFFFFu) == static_cast<uint32_t>(who))
                            record = at;
                    std::fprintf(stderr, "[kill] object %d, record %x\n", who, record);
                    if (record != 0u)
                    {
                        const R5900Context was = *ctx;
                        const uint32_t sp = GPR_U32(ctx, 29) - 0x400u;
                        SET_GPR_U32(ctx, 29, sp);
                        SET_GPR_U32(ctx, 4, record);
                        SET_GPR_U32(ctx, 5, static_cast<uint32_t>(part));
                        SET_GPR_U32(ctx, 6, ls_dev::rd32(rdram, ls_dev::rd32(rdram, gp - 0x5C1Cu) + static_cast<uint32_t>(who) * 0x320u + 4u));
                        SET_GPR_U32(ctx, 7, 0u);
                        dead(rdram, ctx, rt);
                        *ctx = was;
                    }
                }
        }
        s_film = 0;
        g_ps2xRadarLand.store(ls_dev::rd32(rdram, 0x49EC70u - 0x5CC8u) >= 4u, std::memory_order_relaxed); // the panel's picture: 0-3 radar, 4-7 with land (centerPanelPut)
        if (ls_dev::rd32(rdram, 0x49EC70u - 0x6490u) != 1u) // not in a replay
            g_ps2xSteeredMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed);
        Ps2xCamera eye = flightCamera(rdram, rdV(rdram, plane + oPos));
        boomsAge(eye);
        s_unsteered = 0;
        vapour::step(rdram, plane, arcadeOn() ? s_hg : 0.0f, eye);
        ps2xSetCamera(eye);
        s_eyeNow = eye;
        dumpPlane(rdram, plane, control);
        float ctl[3];
        std::memcpy(ctl, rdram + (control & 0x1FFFFFFu), sizeof(ctl));
        const bool arcade = arcadeOn();
        s_humanPlane = plane;
        flightTestFrame(rdram, plane);
        std::memcpy(s_humanCtl, ctl, sizeof(ctl));
        if (arcade)
            shapeControls(rdram, plane, control, ctl);
        dogfightStep(rdram, ctx, rt);
        s_origPlnCtl(rdram, ctx, rt);
        logFlight(rdram, plane, ctl, arcade);
    }

    // ---- Gun and unguided rockets against ground targets and ships (arcade mode only) ----
    // The game takes each shot as a line without any width, and asks whether it goes through a surface of the target (hitJudgeObjCalc): a
    // small tank is hardly ever hit. Here the player's own shots that pass within a few metres of a surface hit it too.
    constexpr uint32_t fnHitJudge = 0x001066B0u, fnShotBox = 0x00168208u;
    constexpr uint32_t raMissileBox = 0x00141D20u, raBulletBox = 0x00142788u, raMissileHit = 0x00141E00u, raBulletHit = 0x00142920u;
    constexpr uint32_t raFortHit = 0x00178A28u, raPlantHit = 0x00178DDCu; // missions 20 and 15 have their own loops for bullets (MegaFortVulcan, PlantsVulcan)
    constexpr uint32_t aMissiles = 0x003EFDE0u;  // 0x44 each: +0xC who fired it, +0x28 weapon
    constexpr uint32_t aBullets = 0x00499198u;   // -> 0x130 each: +8 the record of who fired it
    constexpr uint32_t aHitPart = 0x00498668u;   // which part of the target was hit
    PS2Runtime::RecompiledFunction s_origHitJudge = nullptr, s_origShotBox = nullptr;

    bool arcadeFlying() { return arcadeOn() && g_ps2xInFlight.load(std::memory_order_relaxed) && ls_dev::nowMs() - s_arcadeFlyingMs.load() <= 1000; }
    float hitSizeNow() { return arcadeFlying() ? ps2xGraphics().arcade.hitSize : 0.0f; }
    float hullDamageNow() { return arcadeFlying() ? ps2xGraphics().arcade.hullDamage : 0.0f; }

    // ---- Big ships (kind 3): only some pieces have health, the ones with a yellow box. damageCheck (0x165BE0) throws away a hit on any other piece. ----
    constexpr uint32_t fnDamage = 0x00165BE0u, raMissileDamage = 0x00141FD0u, raBulletDamage = 0x00142A58u;
    constexpr uint32_t aDamageShare = 0x00498D34u; // float: damageCheck multiplies the damage by it; 1 but for blasts
    constexpr uint32_t aShot = 0x003D0BC0u;        // the shot as hitJudgeObjCalc got it
    constexpr uint32_t faceArmour = 0x1Fu;         // damageCheck ignores hits on faces of this kind
    PS2Runtime::RecompiledFunction s_origDamage = nullptr;
    float s_shareBefore = 0.0f, s_shareOurs = 0.0f;
    bool s_shareChanged = false; // aDamageShare is still ours

    int16_t rdS16(const uint8_t *rdram, uint32_t at)
    {
        int16_t v;
        std::memcpy(&v, rdram + (at & 0x1FFFFFFu), 2);
        return v;
    }

    // The number of the enemy part this piece of a ship is, when a hit on it does damage now; else -1. The tests of damageCheck, 0x167338..0x167374.
    int livePart(const uint8_t *rdram, uint32_t rec, uint32_t piece)
    {
        const int part = rdS16(rdram, piece + 0xDCu);
        if (part < 0 || part >= std::min<int>(32, rdS16(rdram, rec + 0x28u)) || (ls_dev::rd32(rdram, piece) & 0xBFFFFFFFu) != 0u)
            return -1;
        const uint32_t def = ls_dev::rd32(rdram, rec + 0x2Cu) + static_cast<uint32_t>(part) * 0x1Cu;
        return rdS16(rdram, def + 2u) / 2 == 1 && rdS16(rdram, rec + 0xE6u) >= rdS16(rdram, def + 0x18u) ? part : -1;
    }

    // Metres to every side at that size, 0 = not one of ours. missile: a record in aMissiles, else bullet: one in aBullets.
    float shotWidth(const uint8_t *rdram, uint32_t missile, uint32_t bullet, float size)
    {
        const uint32_t me = ls_dev::rd32(rdram, aHumanId);
        if (missile != 0u)
        {
            const uint32_t weapon = ls_dev::rd32(rdram, missile + 0x28u);
            return ls_dev::rd32(rdram, missile + 0xCu) == me && (weapon == 16u || weapon == 22u) ? 8.0f * size : 0.0f; // LAU68, RLAU
        }
        const uint32_t owner = ls_dev::rd32(rdram, bullet + 8u);
        return owner != 0u && (ls_dev::rd32(rdram, owner) & 0xFFFFu) == me ? 4.0f * size : 0.0f;
    }

    // An enemy on the ground or a ship, still standing: the tests of listEnemies().
    bool groundEnemy(const uint8_t *rdram, uint32_t rec)
    {
        const auto s8 = [&](uint32_t at) { return static_cast<int8_t>(rdram[at & 0x1FFFFFFu]); };
        const uint32_t state = ls_dev::rd32(rdram, rec + 0x13Cu), kind = ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu;
        if (state == 0u || kind == 0u)
            return false;
        const int side = s8(state + 0xDFu);
        if (side == 2 || side == s8(ls_dev::rd32(rdram, aObjects) + ls_dev::rd32(rdram, aHumanId) * 0x130u + 0xDFu))
            return false;
        const uint32_t flags = ls_dev::rd32(rdram, state);
        return kind == 1u ? (flags & ls_dev::rd32(rdram, aLockIgnore)) == 0u && s8(state + 0xDEu) > 0 : flags == 0u;
    }

    // Does the shot pass the target closer than width? The surface nearest to its line counts. As hitJudgeObjCalc, which has just been asked and has placed the target's parts.
    // shot: 16 numbers that turn the world so that the shot flies along z from 0; +0x40 how far it gets; results: +0x44 where, +0x4D which face.
    // ship: its record = only the pieces that take damage now; near: only surfaces about that far along the line, below 0 = all.
    bool hitBeside(uint8_t *rdram, uint32_t object, uint32_t shot, float width, uint32_t ship = 0u, float near = -1.0f)
    {
        const float reach = rdF(rdram, shot + 0x40u);
        float view[4][3];
        for (uint32_t r = 0; r < 4u; ++r)
            for (uint32_t c = 0; c < 3u; ++c)
                view[r][c] = rdF(rdram, shot + r * 16u + c * 4u);
        const auto turned = [](const float (&m)[4][3], const V3 &v, float w) {
            return V3{m[0][0] * v.x + m[1][0] * v.y + m[2][0] * v.z + m[3][0] * w, m[0][1] * v.x + m[1][1] * v.y + m[2][1] * v.z + m[3][1] * w,
                      m[0][2] * v.x + m[1][2] * v.y + m[2][2] * v.z + m[3][2] * w};
        };
        float best = width * width, bestAt = -1.0f;
        uint32_t bestPart = 0, bestFace = 0;
        const bool pieces = ls_dev::rd32(rdram, object + 0xE0u) != 0u;
        uint32_t part = pieces ? ls_dev::rd32(rdram, object + 0xE0u) : object;
        std::vector<V3> at;
        for (uint32_t index = 0; part != 0u && index < 256u; ++index, part = pieces ? ls_dev::rd32(rdram, part + 0xE0u) : 0u)
        {
            const uint32_t mesh = ls_dev::rd32(rdram, part + 0xD4u);
            if (mesh < 0x100000u || mesh >= 0x2000000u || (ls_dev::rd32(rdram, part) & 0x80000000u) != 0u) // none, or shot off
                continue;
            if (ship != 0u && livePart(rdram, ship, part) < 0)
                continue;
            float place[4][3], whole[4][3];
            const uint32_t from = part + (pieces ? 0x80u : 0x30u);
            for (uint32_t r = 0; r < 4u; ++r)
                for (uint32_t c = 0; c < 3u; ++c)
                    place[r][c] = rdF(rdram, from + r * 16u + c * 4u);
            if (pieces)
            {
                const V3 t = turned(place, rdV(rdram, part + 0x70u), 1.0f);
                place[3][0] = t.x, place[3][1] = t.y, place[3][2] = t.z;
            }
            for (int r = 0; r < 4; ++r)
            {
                const V3 t = turned(view, V3{place[r][0], place[r][1], place[r][2]}, r == 3 ? 1.0f : 0.0f);
                whole[r][0] = t.x, whole[r][1] = t.y, whole[r][2] = t.z;
            }
            const V3 middle = turned(whole, rdV(rdram, mesh + 0x10u), 1.0f);
            const float round = rdF(rdram, mesh + 0x1Cu) + width;
            if (!(std::hypot(middle.x, middle.y) <= round) || middle.z < -round || middle.z > reach + round)
                continue;
            const uint32_t points = ls_dev::rd32(rdram, mesh);
            if (points == 0u || points > 512u)
                continue;
            at.resize(points);
            for (uint32_t k = 0; k < points; ++k)
                at[k] = turned(whole, rdV(rdram, mesh + 0x20u + k * 16u), 1.0f);
            const uint32_t faces = mesh + 0x20u + points * 16u, count = std::min(ls_dev::rd32(rdram, faces), 1024u);
            for (uint32_t f = 0; f < count; ++f)
            {
                const uint32_t word = ls_dev::rd32(rdram, faces + 4u + f * 4u), i = word >> 5 & 0x1FFu, j = word >> 14 & 0x1FFu, k = word >> 23 & 0x1FFu;
                if (i >= points || j >= points || k >= points)
                    continue;
                const V3 &a = at[i], &b = at[j], &c = at[k];
                if (std::min({a.x, b.x, c.x}) > width || std::max({a.x, b.x, c.x}) < -width || std::min({a.y, b.y, c.y}) > width || std::max({a.y, b.y, c.y}) < -width)
                    continue;
                const auto nearest = [&](float x, float y, float z) {
                    if (const float d = x * x + y * y; z >= 0.0f && z <= reach && (near < 0.0f || std::fabs(z - near) <= 2.0f * width) && (d < best || (d == best && z < bestAt)))
                        best = d, bestAt = z, bestPart = index, bestFace = word & 0x1Fu;
                };
                const float ab = a.x * b.y - b.x * a.y, bc = b.x * c.y - c.x * b.y, ca = c.x * a.y - a.x * c.y, area = ab + bc + ca;
                if (std::fabs(area) > 1e-4f && ((ab >= 0.0f && bc >= 0.0f && ca >= 0.0f) || (ab <= 0.0f && bc <= 0.0f && ca <= 0.0f)))
                {
                    nearest(0.0f, 0.0f, (bc * a.z + ca * b.z + ab * c.z) / area); // right through it
                    continue;
                }
                const V3 *const edge[4] = {&a, &b, &c, &a};
                for (int k2 = 0; k2 < 3; ++k2)
                {
                    const V3 &from2 = *edge[k2], &to2 = *edge[k2 + 1];
                    const float dx = to2.x - from2.x, dy = to2.y - from2.y, t = clampf(-(from2.x * dx + from2.y * dy) / std::max(1e-6f, dx * dx + dy * dy), 0.0f, 1.0f);
                    nearest(from2.x + dx * t, from2.y + dy * t, from2.z + (to2.z - from2.z) * t);
                }
            }
        }
        if (bestAt < 0.0f)
            return false;
        wrF(rdram, shot + 0x44u, bestAt);
        rdram[(shot + 0x4Du) & 0x1FFFFFFu] = static_cast<uint8_t>(bestFace);
        std::memcpy(rdram + aHitPart, &bestPart, 4);
        return true;
    }

    // The walking tank's last weak spot (missions 10 and 19), "CORE" in the game's data: an eye of 6 m under its body, between legs that stop every shot. The piece
    // that is it and where its middle stands, while hits on it count (the game wants the launchers and the gun gone first); else false.
    bool livingCore(const uint8_t *rdram, uint32_t rec, uint32_t object, uint32_t &index, V3 &middle)
    {
        const uint32_t defs = ls_dev::rd32(rdram, rec + 0x2Cu);
        if ((ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu) != 4u || defs < 0x100000u || defs >= 0x2000000u)
            return false;
        uint32_t n = 0;
        for (uint32_t p = ls_dev::rd32(rdram, object + 0xE0u); p != 0u && n < 256u; p = ls_dev::rd32(rdram, p + 0xE0u), ++n)
        {
            const uint32_t mesh = ls_dev::rd32(rdram, p + 0xD4u);
            const int part = livePart(rdram, rec, p);
            if (part < 0 || mesh < 0x100000u || mesh >= 0x2000000u || ls_dev::rd32(rdram, defs + static_cast<uint32_t>(part) * 0x1Cu + 0xCu) != 0x45524F43u) // "CORE"
                continue;
            const V3 m = rdV(rdram, mesh + 0x10u), o = rdV(rdram, p + 0x70u), v{m.x + o.x, m.y + o.y, m.z + o.z};
            float at[3];
            for (uint32_t c = 0; c < 3u; ++c)
                at[c] = v.x * rdF(rdram, p + 0x80u + c * 4u) + v.y * rdF(rdram, p + 0x90u + c * 4u) + v.z * rdF(rdram, p + 0xA0u + c * 4u) + rdF(rdram, p + 0xB0u + c * 4u);
            index = n, middle = V3{at[0], at[1], at[2]};
            return true;
        }
        return false;
    }

    // The player's shot, gun or any weapon: does it pass that eye closely, or strike the armour round it? Then it hits the eye: 1. 2: it is on its way to the eye, and flies on
    // even through a leg, or hardly any would get there. 0: as the game has judged.
    int hitCore(uint8_t *rdram, uint32_t rec, uint32_t object, uint32_t shot, bool struck, bool missile, float size)
    {
        uint32_t index = 0;
        V3 w;
        if (size <= 0.0f || !livingCore(rdram, rec, object, index, w))
            return 0;
        float m[3]; // seen along the shot, which flies from 0 along z
        for (uint32_t c = 0; c < 3u; ++c)
            m[c] = w.x * rdF(rdram, shot + c * 4u) + w.y * rdF(rdram, shot + 16u + c * 4u) + w.z * rdF(rdram, shot + 32u + c * 4u) + rdF(rdram, shot + 48u + c * 4u);
        const float by = std::min(size, 2.0f), at = struck ? rdF(rdram, shot + 0x44u) : clampf(m[2], 0.0f, rdF(rdram, shot + 0x40u));
        const float far = std::sqrt(m[0] * m[0] + m[1] * m[1] + (m[2] - at) * (m[2] - at)), width = (missile ? 20.0f : 12.0f) + (struck ? 6.0f : 0.0f);
        if (!(far <= width * by))
        {
            uint32_t left = struck ? ls_dev::rd32(rdram, aHitPart) : 0u, piece = struck ? ls_dev::rd32(rdram, object + 0xE0u) : 0u;
            for (; left != 0u && piece != 0u; --left)
                piece = ls_dev::rd32(rdram, piece + 0xE0u);
            const uint32_t model = piece != 0u ? ls_dev::rd32(rdram, piece + 0xCCu) & 0xFFFFu : 0u; // 8 to 12: the joints of the legs
            return (!struck || (model >= 8u && model <= 12u)) && m[2] > at && m[2] - at < 120.0f && std::hypot(m[0], m[1]) <= width * by ? 2 : 0;
        }
        wrF(rdram, shot + 0x44u, at);
        rdram[(shot + 0x4Du) & 0x1FFFFFFu] = 1u; // not armour
        std::memcpy(rdram + aHitPart, &index, 4);
        return 1;
    }

    // The shot has struck a piece of a big ship. If that piece takes no damage: a target part the shot passes closely gets the hit in full, else
    // the nearest one that lives gets it at the share set in F10. Nothing changes when no part can be damaged now. Returns the share of the damage.
    float hullToPart(uint8_t *rdram, uint32_t rec, uint32_t object, uint32_t shot, float width, float share)
    {
        uint32_t struck = ls_dev::rd32(rdram, aHitPart), piece = ls_dev::rd32(rdram, object + 0xE0u);
        for (uint32_t k = 0; k < struck && piece != 0u; ++k)
            piece = ls_dev::rd32(rdram, piece + 0xE0u);
        uint8_t &face = rdram[(shot + 0x4Du) & 0x1FFFFFFu];
        if (piece != 0u && livePart(rdram, rec, piece) >= 0 && face != faceArmour)
            return 1.0f;
        const float at = rdF(rdram, shot + 0x44u);
        const uint8_t faceBefore = face;
        if (width > 0.0f && hitBeside(rdram, object, shot, width, rec, at))
        {
            wrF(rdram, shot + 0x44u, at); // sparks stay where the shot struck
            face = faceBefore == faceArmour ? uint8_t{1} : faceBefore;
            return 1.0f;
        }
        float best = 1e30f;
        uint32_t bestIndex = 0, index = 0;
        for (uint32_t p = ls_dev::rd32(rdram, object + 0xE0u); p != 0u && index < 256u; p = ls_dev::rd32(rdram, p + 0xE0u), ++index)
        {
            const int part = livePart(rdram, rec, p);
            if (part < 0)
                continue;
            const V3 o = rdV(rdram, p + 0xB0u); // where the piece is; seen along the shot, which has struck at (0, 0, at)
            float d[3];
            for (uint32_t c = 0; c < 3u; ++c)
                d[c] = o.x * rdF(rdram, shot + c * 4u) + o.y * rdF(rdram, shot + 16u + c * 4u) + o.z * rdF(rdram, shot + 32u + c * 4u) + rdF(rdram, shot + 48u + c * 4u);
            if (const float far = d[0] * d[0] + d[1] * d[1] + (d[2] - at) * (d[2] - at); far < best)
                best = far, bestIndex = index;
        }
        if (best >= 1e30f)
            return 1.0f;
        std::memcpy(rdram + aHitPart, &bestIndex, 4);
        if (face == faceArmour)
            face = 1u;
        return share;
    }

    void shareBack(uint8_t *rdram)
    {
        if (s_shareChanged && rdF(rdram, aDamageShare) == s_shareOurs) // else the game has set its own since
            wrF(rdram, aDamageShare, s_shareBefore);
        s_shareChanged = false;
    }

    // damageCheck(target, who fired, weapon, by). Every hit comes through here, with the shot's numbers (aShot) still in place.
    void hookDamage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31), rec = GPR_U32(ctx, 4), who = GPR_U32(ctx, 5);
        const bool shot = ctx->pc == fnDamage && (ra == raMissileDamage || ra == raBulletDamage);
        if (shot)
            shareBack(rdram); // if the last one was paused halfway
        const uint32_t weapon = GPR_U32(ctx, 6), object = shot ? ls_dev::rd32(rdram, rec + 0x13Cu) : 0u;
        const bool ours = shot && who == ls_dev::rd32(rdram, aHumanId) && (ra == raBulletDamage || weapon == 16u || weapon == 22u);
        float share = 1.0f;
        if (const float set = hullDamageNow(); ours && set > 0.0f && (ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu) == 3u && groundEnemy(rdram, rec) && ls_dev::rd32(rdram, object + 0xE0u) != 0u)
            share = hullToPart(rdram, rec, object, aShot, (ra == raBulletDamage ? 4.0f : 8.0f) * hitSizeNow(), set);
        const bool hull = share != 1.0f;
        static const bool log = std::getenv("PS2X_HIT_LOG") != nullptr;
        if (log && shot && (ls_dev::rd32(rdram, rec) & 0xFFFFu) == ls_dev::rd32(rdram, aHumanId))
            std::fprintf(stderr, "[me] hit by %s of object %u class %d\n", ra == raBulletDamage ? "gun" : "missile", who, who < 1024u ? rdS16(rdram, ls_dev::rd32(rdram, aObjectInfo) + who * 0x160u + 0x24u) : -1);
        const bool ship = shot && (ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu) >= 3u; // for the log
        const uint32_t health = ship ? ls_dev::rd32(rdram, ls_dev::rd32(rdram, aParts) + (ls_dev::rd32(rdram, rec) & 0xFFFFu) * 0x320u + 4u) : 0u;
        const uint32_t parts = ship ? std::min(32u, ls_dev::rd32(rdram, rec + 0x28u) & 0xFFFFu) : 0u, piece = ls_dev::rd32(rdram, aHitPart);
        float before[32] = {};
        for (uint32_t k = 0; log && health != 0u && k < parts; ++k)
            before[k] = rdF(rdram, health + k * 4u);
        if (hull)
        {
            s_shareBefore = rdF(rdram, aDamageShare);
            wrF(rdram, aDamageShare, s_shareOurs = s_shareBefore * share);
            s_shareChanged = true;
        }
        s_origDamage(rdram, ctx, rt);
        if (log && ours && ctx->pc != ra)
            std::fprintf(stderr, "[dmg-paused] target %u kind %u at %x, share %.2f\n", ls_dev::rd32(rdram, rec) & 0xFFFFu, ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu, ctx->pc, rdF(rdram, aDamageShare));
        else if (log && ours)
            std::fprintf(stderr, "[dmg-share] before %.2f\n", hull ? s_shareBefore : rdF(rdram, aDamageShare));
        if (!shot || ctx->pc != ra)
            return;
        shareBack(rdram);
        if (log && health != 0u && who == ls_dev::rd32(rdram, aHumanId))
        {
            int hit = -1;
            for (uint32_t k = 0; k < parts && hit < 0; ++k)
                if (rdF(rdram, health + k * 4u) != before[k])
                    hit = static_cast<int>(k);
            std::fprintf(stderr, "[dmg] %s target %u piece %u %s part %d health %.1f -> %.1f, ship %s\n", ra == raMissileDamage ? "rocket" : "gun", ls_dev::rd32(rdram, rec) & 0xFFFFu, piece, hit < 0 ? "none" : hull ? "hull" : "box", hit,
                         hit < 0 ? 0.0f : before[hit], hit < 0 ? 0.0f : rdF(rdram, health + hit * 4u), ls_dev::rd32(rdram, ls_dev::rd32(rdram, rec + 0x13Cu)) & 1u ? "SUNK" : "afloat");
        }
    }

#include "ps2_dogfight.inl"
#include "ps2_crash.inl"

    // The question to hitJudgeObjCalc that is still open. The game's thread often pauses inside it; then it goes on in the caller at the return address, by the
    // function table, and hookJudgeResumed finishes our part there.
    struct Judge
    {
        uint32_t ra = 0, object = 0, shot = 0, index = 0, rec = 0;
    } s_judge;
    constexpr uint32_t judgeReturns[4] = {raMissileHit, raBulletHit, raFortHit, raPlantHit};
    PS2Runtime::RecompiledFunction s_origJudgeReturn[4] = {};

    void judged(uint8_t *rdram, R5900Context *ctx, const Judge &j);

    template <size_t K>
    void hookJudgeResumed(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        if (ctx->pc == judgeReturns[K] && s_judge.ra == judgeReturns[K])
        {
            const Judge j = s_judge;
            s_judge.ra = 0;
            judged(rdram, ctx, j);
        }
        s_origJudgeReturn[K](rdram, ctx, rt);
    }

    // hitJudgeObjCalc(target, shot): 1 = hit.
    void hookHitJudge(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31), object = GPR_U32(ctx, 4), shot = GPR_U32(ctx, 5);
        const bool own = ra == raFortHit || ra == raPlantHit;
        const int indexIn = own ? 22 : 13, recIn = ra == raMissileHit ? 19 : own ? 17 : 16; // s6 or t5; s3, s1 or s0 (GPR_U32 takes no ?: itself)
        const uint32_t index = GPR_U32(ctx, indexIn), rec = GPR_U32(ctx, recIn);
        const bool ours = ctx->pc == fnHitJudge && (ra == raMissileHit || ra == raBulletHit || own) && index < 0x200u;
        shareBack(rdram);
        s_judge = ours ? Judge{ra, object, shot, index, rec} : Judge{};
        s_origHitJudge(rdram, ctx, rt);
        if (static const bool log = std::getenv("PS2X_HIT_LOG") != nullptr; log && ours)
        {
            static int asked = 0, paused = 0;
            paused += ctx->pc != ra;
            if (++asked % 100 == 0)
                std::fprintf(stderr, "[judge] asked %d, paused %d\n", asked, paused);
        }
        if (static const bool log = std::getenv("PS2X_HIT_LOG") != nullptr; log && !ours && GPR_U32(ctx, 2) != 0u && (ra == 0x00142938u || ra == 0x00141E34u))
            std::fprintf(stderr, "[wall] a shot ends in the city, at %.0f %.0f %.0f\n", rdF(rdram, shot + 0x50u), rdF(rdram, shot + 0x54u), rdF(rdram, shot + 0x58u));
        if (!ours || ctx->pc != ra)
            return;
        const Judge j = s_judge;
        s_judge.ra = 0;
        judged(rdram, ctx, j);
    }

    // The game has judged (v0): on a miss, does the shot pass closely enough?
    void judged(uint8_t *rdram, R5900Context *ctx, const Judge &j)
    {
        const uint32_t object = j.object, shot = j.shot, index = j.index, rec = j.rec;
        const bool missile = j.ra == raMissileHit;
        static const bool log = std::getenv("PS2X_HIT_LOG") != nullptr;
        const float size = hitSizeNow();
        if (size <= 0.0f && !log)
            return;
        const uint32_t me = ls_dev::rd32(rdram, aHumanId), gunner = missile ? 0u : ls_dev::rd32(rdram, ls_dev::rd32(rdram, aBullets) + index * 0x130u + 8u);
        if ((missile ? ls_dev::rd32(rdram, aMissiles + index * 0x44u + 0xCu) == me : gunner != 0u && (ls_dev::rd32(rdram, gunner) & 0xFFFFu) == me))
        if (const int core = hitCore(rdram, rec, object, shot, GPR_U32(ctx, 2) != 0u, missile, size); core != 0)
        {
            if (core == 2)
            {
                SET_GPR_U64(ctx, 2, 0u);
                return;
            }
            if (log)
                std::fprintf(stderr, "[hit] %s core target %u kind 4, %s\n", missile ? "rocket" : "gun", ls_dev::rd32(rdram, rec) & 0xFFFFu, GPR_U32(ctx, 2) != 0u ? "armour struck" : "passed by");
            SET_GPR_U64(ctx, 2, 1u);
            return;
        }
        const float width = shotWidth(rdram, missile ? aMissiles + index * 0x44u : 0u, missile ? 0u : ls_dev::rd32(rdram, aBullets) + index * 0x130u, std::max(size, 1e-6f));
        if (log && width > 0.0f)
        {
            static int asked[2] = {};
            if (++asked[missile] <= 400)
                std::fprintf(stderr, "[ask] %s %u target %u kind %u at %.0f %.0f %.0f reach %.0f: %u\n", missile ? "rocket" : "gun", index, ls_dev::rd32(rdram, rec) & 0xFFFFu, ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu, rdF(rdram, shot + 0x50u), rdF(rdram, shot + 0x54u),
                             rdF(rdram, shot + 0x58u), rdF(rdram, shot + 0x40u), GPR_U32(ctx, 2));
        }
        if (width <= 0.0f || !groundEnemy(rdram, rec))
            return;
        const bool exact = GPR_U32(ctx, 2) != 0u, wide = !exact && size > 0.0f && hitBeside(rdram, object, shot, width);
        if (wide)
            SET_GPR_U64(ctx, 2, 1u);
        // PS2X_HIT_LOG=1: each hit of the player's gun and rockets on the ground: by the game's own line, or only by the wider one.
        if (log && (exact || wide))
        {
            static int n[2][2] = {};
            ++n[missile][wide];
            std::fprintf(stderr, "[hit] %s %s target %u kind %u part %u at %.1f | gun exact %d wide %d, rockets exact %d wide %d\n", missile ? "rocket" : "gun", exact ? "exact" : "wide", ls_dev::rd32(rdram, rec) & 0xFFFFu, ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu,
                         ls_dev::rd32(rdram, aHitPart), rdF(rdram, shot + 0x44u), n[0][0], n[0][1], n[1][0], n[1][1]);
        }
    }

    // PS2X_TEST_SHOTS=<metres>[,<before>]: each new shot of the player is put 60 m (or so many) before an enemy on the ground (a different one each time), on a line that
    // passes so many metres beside it or above; then the game flies it on. For living_skies/tests/hits.sh.
    void placeTestShot(uint8_t *rdram, uint32_t slot, uint32_t age, uint32_t pos, uint32_t axis)
    {
        static const char *const miss = std::getenv("PS2X_TEST_SHOTS");
        static uint32_t seen[0x400] = {};
        static int count = 0;
        if (miss == nullptr || slot >= 0x400u)
            return;
        const bool fresh = seen[slot] == 0u || age < seen[slot];
        seen[slot] = std::max(1u, age);
        if (!fresh)
            return;
        std::vector<uint32_t> enemies;
        for (uint32_t rec = ls_dev::rd32(rdram, aObjectInfo), guard = 0; rec != 0u && guard < 1024u; ++guard, rec = ls_dev::rd32(rdram, rec + 0x138u))
            if (const int id = static_cast<int16_t>(ls_dev::rd32(rdram, rec) & 0xFFFFu); id >= 0 && groundEnemy(rdram, rec))
                enemies.push_back(rec);
        if (enemies.empty())
            return;
        const uint32_t rec = enemies[count % enemies.size()];
        int target = static_cast<int>(ls_dev::rd32(rdram, rec) & 0xFFFFu);
        const int parts = (ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu) > 1u ? std::min(16, static_cast<int>(ls_dev::rd32(rdram, rec + 0x28u) & 0xFFFFu)) : 0;
        if (parts > 0) // big ones: one part after the other
            if (const int part = static_cast<int>(count / enemies.size()) % parts; ls_dev::rd32(rdram, ls_dev::rd32(rdram, aParts) + target * 0x320u + 8u + part * 4u) != 0u)
                target += (part + 1) * 1024;
        // PS2X_TEST_CORE=1: all at the walking tank's eye, whose turn it then is.
        V3 at = rdV(rdram, enemyPosition(rdram, target));
        if (static const bool core = std::getenv("PS2X_TEST_CORE") != nullptr; core)
            for (const uint32_t r : enemies)
                if ((ls_dev::rd32(rdram, r + 0x24u) & 0xFFFFu) == 4u)
                {
                    const int16_t stage = 2;
                    std::memcpy(rdram + ((r + 0xE6u) & 0x1FFFFFFu), &stage, 2);
                    at = rdV(rdram, enemyPosition(rdram, static_cast<int>(ls_dev::rd32(rdram, r) & 0xFFFFu) + 4 * 1024)); // its fourth part
                    at.y += 1.5f;
                }
        const V3 z = rdV(rdram, axis + 0x20u), x = rdV(rdram, axis), y = rdV(rdram, axis + 0x10u);
        float by = 0.0f, before = 60.0f;
        std::sscanf(miss, "%f,%f", &by, &before);
        const float turn = count * 2.4f;
        const V3 to = add(add(at, scale(z, -before)), add(scale(x, std::cos(turn) * by), scale(y, -std::copysign(std::sin(turn), y.y * std::sin(turn)) * by)));
        wrF(rdram, pos, to.x);
        wrF(rdram, pos + 4u, to.y - 1.5f);
        wrF(rdram, pos + 8u, to.z);
        ++count;
        std::fprintf(stderr, "[aim] %s %d at %u kind %u of %zu slot %u place %.0f %.0f %.0f way %.2f %.2f %.2f\n", slot < 0x200u ? "gun" : "rocket", count, ls_dev::rd32(rdram, rec) & 0xFFFFu, ls_dev::rd32(rdram, rec + 0x24u) & 0xFFFFu, enemies.size(), slot, at.x, at.y, at.z, z.x, z.y, z.z);
    }

    // SetRSD_Check(shot): the box round the shot's way, for a first rough test against the box round each target. As wide as the shot.
    void hookShotBox(uint8_t *rdram, R5900Context *ctx, PS2Runtime *rt)
    {
        const uint32_t ra = GPR_U32(ctx, 31);
        const uint32_t missile = ra == raMissileBox ? aMissiles + GPR_U32(ctx, 13) * 0x44u : 0u, bullet = ra == raBulletBox ? ls_dev::rd32(rdram, aBullets) + GPR_U32(ctx, 18) : 0u;
        const bool known = ctx->pc == fnShotBox && (missile != 0u || bullet != 0u);
        const uint32_t index = GPR_U32(ctx, 13);
        s_origShotBox(rdram, ctx, rt);
        if (!known || ctx->pc != ra)
            return;
        if (static const bool log = std::getenv("PS2X_HIT_LOG") != nullptr; log && bullet != 0u)
            dogfight::bulletSeen(rdram, bullet);
        if (static const bool test = std::getenv("PS2X_TEST_SHOTS") != nullptr; test)
        {
            const uint32_t me = ls_dev::rd32(rdram, aHumanId), matrix = ls_dev::rd32(rdram, 0x49EC70u - 0x5AE8u) + GPR_U32(ctx, 16);
            if (bullet != 0u && ls_dev::rd32(rdram, bullet + 8u) != 0u && (ls_dev::rd32(rdram, ls_dev::rd32(rdram, bullet + 8u)) & 0xFFFFu) == me)
                placeTestShot(rdram, (bullet - ls_dev::rd32(rdram, aBullets)) / 0x130u, ls_dev::rd32(rdram, bullet), bullet + 0x60u, bullet + 0x80u);
            if (missile != 0u && ls_dev::rd32(rdram, missile + 0xCu) == me)
                placeTestShot(rdram, 0x200u + index, ls_dev::rd32(rdram, missile + 4u), matrix + 0x20u, matrix + 0x80u);
        }
        if (const float width = shotWidth(rdram, missile, bullet, hitSizeNow()); width > 0.0f)
        {
            const __m128 by = _mm_setr_ps(width, width, width, 0.0f);
            ctx->vu0_vf[28] = _mm_sub_ps(ctx->vu0_vf[28], by);
            ctx->vu0_vf[29] = _mm_add_ps(ctx->vu0_vf[29], by);
        }
    }

    void apply(PS2Runtime &rt)
    {
        s_origPlnCtl = rt.lookupFunction(fnPlnCtl);
        if (!s_origPlnCtl)
            return;
        s_origHitJudge = rt.lookupFunction(fnHitJudge);
        s_origShotBox = rt.lookupFunction(fnShotBox);
        if (s_origHitJudge && s_origShotBox)
        {
            rt.replaceFunction(fnHitJudge, &hookHitJudge);
            rt.replaceFunction(fnShotBox, &hookShotBox);
            constexpr PS2Runtime::RecompiledFunction resumed[4] = {&hookJudgeResumed<0>, &hookJudgeResumed<1>, &hookJudgeResumed<2>, &hookJudgeResumed<3>};
            for (size_t k = 0; k < 4u; ++k)
                if (rt.hasFunction(judgeReturns[k]) && (s_origJudgeReturn[k] = rt.lookupFunction(judgeReturns[k])) != nullptr)
                    rt.replaceFunction(judgeReturns[k], resumed[k]);
            if ((s_origDamage = rt.lookupFunction(fnDamage)) != nullptr)
                rt.replaceFunction(fnDamage, &hookDamage);
        }
        rt.replaceFunction(fnPlnCtl, &hookPlnCtl);
        dogfight::apply(rt);
        crash::apply(rt);
        if ((s_origSetDisplayList = rt.lookupFunction(0x1076D8u)) != nullptr)
            rt.replaceFunction(0x1076D8u, &hookSetDisplayList);
            if ((s_origCameraCtl = rt.lookupFunction(0x1B54A0u)) != nullptr)
                rt.replaceFunction(0x1B54A0u, &hookCameraCtl);
        if ((s_origReplayMap = rt.lookupFunction(0x13C9B8u)) != nullptr)
            rt.replaceFunction(0x13C9B8u, &hookReplayMap);
        if ((s_origEyeMatrix = rt.lookupFunction(0x128BC0u)) != nullptr)
        {
            for (uint32_t at = 0x128BC4u; at <= 0x128F80u; at += 4u) // where it goes on after a pause
                if (rt.hasFunction(at) && rt.lookupFunction(at) == s_origEyeMatrix)
                    rt.replaceFunction(at, &hookEyeMatrixResumed);
            rt.replaceFunction(0x128BC0u, &hookEyeMatrix);
        }
        if ((s_origGround = rt.lookupFunction(0x164560u)) != nullptr)
            rt.replaceFunction(0x164560u, &hookGround);
        if ((s_origObjectPut = rt.lookupFunction(0x107BF8u)) != nullptr)
            rt.replaceFunction(0x107BF8u, &hookObjectPut);
        if ((s_origPiecePut = rt.lookupFunction(0x107F78u)) != nullptr)
            rt.replaceFunction(0x107F78u, &hookPiecePut);
        if ((s_origPivotPut = rt.lookupFunction(0x127CF0u)) != nullptr)
            rt.replaceFunction(0x127CF0u, &hookPivotPut);
        if ((s_origMapInit = rt.lookupFunction(0x161A90u)) != nullptr)
            rt.replaceFunction(0x161A90u, &hookMapInit);
        if ((s_origBoom = rt.lookupFunction(fnBoom)) != nullptr)
            rt.replaceFunction(fnBoom, &hookBoom);
        s_origHandleControl = rt.lookupFunction(fnHandleControl);
        if (s_origHandleControl)
            rt.replaceFunction(fnHandleControl, &hookHandleControl);
        s_origPlaneTick = rt.lookupFunction(fnPlaneTick);
        if (s_origPlaneTick)
            rt.replaceFunction(fnPlaneTick, &hookPlaneTick);
        s_origGetWind = rt.lookupFunction(fnGetWind);
        if (s_origGetWind)
            rt.replaceFunction(fnGetWind, &hookGetWind);
        s_origInJoy = rt.lookupFunction(fnInJoy);
        s_origSetCamAngle = rt.lookupFunction(fnSetCamAngle);
        if (s_origInJoy && s_origSetCamAngle)
        {
            rt.replaceFunction(fnInJoy, &hookInJoy);
            rt.replaceFunction(fnSetCamAngle, &hookSetCamAngle);
        }
        s_origHudPanelPut = rt.lookupFunction(fnHudPanelPut);
        s_origLeftPanelPut = rt.lookupFunction(fnLeftPanelPut);
        if (s_origHudPanelPut && s_origLeftPanelPut)
        {
            rt.replaceFunction(fnHudPanelPut, &hookHudPanelPut);
            rt.replaceFunction(fnLeftPanelPut, &hookLeftPanelPut);
        }
        s_origMissileHatch = rt.lookupFunction(fnMissileHatch);
        if (s_origMissileHatch)
            rt.replaceFunction(fnMissileHatch, &hookMissileHatch);
        s_origBoxLine = rt.lookupFunction(fnBoxLine);
        if (s_origBoxLine)
            rt.replaceFunction(fnBoxLine, &hookBoxLine);
        std::fprintf(stderr, "[flight] player flight hook installed\n");
    }
}

PS2_REGISTER_GAME_OVERRIDE("Lethal Skies arcade flight", "SLUS_203.86", 0, 0, ls_flight::apply)
