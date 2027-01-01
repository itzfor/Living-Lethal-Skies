// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// For tests only: PS2X_REMOTE=<file> steers a running game, so that many scenes need only one start. Whenever the file appears its lines are read,
// the file is removed, and the lines are done one after the other (living_skies/tests/remote.py writes them):
//   warp <mission>          as with F10, counted from 1; waits until that flight has begun
//   warpnow <mission>       the same without waiting
//   fly                     waits until the test pilot has taken off (warp does so too)
//   wait <ms> | steps <n>   steps: of the flight
//   set <key>=<value>       as a line of graphics.ini, not saved
//   var <NAME>=<value>      the test pilot's PS2X_FLIGHT_TEST... (empty = none)
//   look <key>=<value>      a value of the mission's look (gs_hw_look.inl) | look reload: from its file again
//   shot <file> | burst <name> <n> [every]    pictures; a burst: one straight after the other, saved as <name>_<k>.bmp
//   ram <file> | say <text> | quit
// Included by ps2_runtime.cpp after ps2_present.inl; runs on the window's thread after a picture was shown.
void ps2xRemoteWarp(int id); // ps2_debug_panel.cpp
int ps2xMissionNow(const uint8_t *rdram);
void ps2xLookSet(const std::string &line); // gs_hw_renderer.inl
extern std::atomic<bool> g_ps2xInFlight;
extern std::atomic<long long> g_ps2xPauseLiveMs;
std::atomic<bool> g_ps2xTestAirborne{false};

namespace
{
    // False when the game should end.
    bool remoteTick(PS2Runtime &runtime)
    {
        static const char *const path = std::getenv("PS2X_REMOTE");
        if (path == nullptr)
            return true;
        static std::deque<std::string> lines;
        static std::vector<Image> burst;
        static std::string burstName;
        static int burstLeft = 0, burstEvery = 1, burstSkip = 0;
        static long long until = 0;
        static unsigned long long untilStep = 0;
        static int warpTo = 0; // the mission waited for
        static bool left = false;
        const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (lines.empty() && burstLeft == 0 && warpTo == 0 && now >= until && ps2xCamera().step >= untilStep)
        {
            std::ifstream in(path);
            if (in)
            {
                for (std::string line; std::getline(in, line);)
                {
                    while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                        line.pop_back();
                    if (!line.empty())
                        lines.push_back(line);
                }
                in.close();
                std::remove(path);
            }
        }
        if (burstLeft > 0)
        {
            if (burstSkip-- > 0)
                return true;
            burstSkip = burstEvery - 1;
            burst.push_back(LoadImageFromScreen());
            if (--burstLeft > 0)
                return true;
            for (size_t k = 0; k < burst.size(); ++k)
            {
                char name[300];
                std::snprintf(name, sizeof(name), "%s_%03zu.bmp", burstName.c_str(), k);
                ExportImage(burst[k], name);
                UnloadImage(burst[k]);
            }
            burst.clear();
        }
        const uint8_t *const rdram = runtime.memory().getRDRAM();
        // No new picture for 12 s after a warp: once, what each of the game's threads waits for, and the calls on its stack.
        {
            static unsigned long long stepWas = 0;
            static long long since = 0;
            static bool told = false;
            if (const unsigned long long step = ps2xCamera().step; step != stepWas || warpTo == 0)
                stepWas = step, since = now, told = false;
            else if (static long long next = 0; told && now >= next && now - since < 60000) // is the game's clock still going, and where is it?
            {
                next = now + (now - since < 14000 ? 300 : 3000);
                std::fprintf(stderr, "[frozen] %s\n", runtime.eeScheduler().describe().c_str());
                const EeKernelSnapshot snap = runtime.eeScheduler().snapshot();
                std::fprintf(stderr, "[frozen] sequence %llu cycle %llu next %llu running %d pictures %llu in flight %d:", static_cast<unsigned long long>(snap.sequence), static_cast<unsigned long long>(snap.eeCycle), static_cast<unsigned long long>(snap.nextEventCycle), snap.runningThreadId, static_cast<unsigned long long>(runtime.memory().gs().vsyncTick.load()), g_ps2xInFlight.load() ? 1 : 0);
                for (const EeThreadSnapshot &t : snap.threads)
                    std::fprintf(stderr, " %d at %x status %d inside %u", t.id, t.pc, static_cast<int>(t.status), t.invocationDepth);
                std::fprintf(stderr, "\n");
            }
            else if (!told && now - since > 12000)
            {
                told = true;
                {
                    const Image shown = LoadImageFromScreen();
                    ExportImage(shown, "frozen.png");
                    UnloadImage(shown);
                    if (FILE *f = std::fopen("frozen.bin", "wb"))
                    {
                        std::fwrite(rdram, 1, 0x2000000u, f);
                        std::fclose(f);
                    }
                }
                const EeKernelSnapshot snap = runtime.eeScheduler().snapshot();
                std::fprintf(stderr, "[frozen] on the way to mission %d; running thread %d\n", warpTo, snap.runningThreadId);
                for (const EeThreadSnapshot &t : snap.threads)
                {
                    std::fprintf(stderr, "[frozen] thread %d pc %x ra %x sp %x prio %d status %d waits %d for %d wakeups %u calls:", t.id, t.pc, t.ra, t.sp, t.currentPriority, static_cast<int>(t.status), static_cast<int>(t.waitReason), t.waitId, t.wakeupCount);
                    for (uint32_t at = t.sp & 0x1FFFFF0u, n = 0; at < 0x1FFFFF0u && n < 24u && at < (t.sp & 0x1FFFFF0u) + 0x1000u; at += 8u)
                        if (const uint32_t v = *reinterpret_cast<const uint32_t *>(rdram + at); v > 0x100000u && v < 0x2C0000u && (v & 3u) == 0u && (*reinterpret_cast<const uint32_t *>(rdram + v - 8u) >> 26) == 3u) // after a jal
                            std::fprintf(stderr, " %x", v), ++n;
                    std::fprintf(stderr, "\n");
                }
                for (const EeSemaphoreSnapshot &q : snap.semaphores)
                    if (q.waiters)
                        std::fprintf(stderr, "[frozen] semaphore %d count %d of %d, %u wait\n", q.id, q.count, q.maxCount, q.waiters);
            }
        }
        if (warpTo != 0)
        {
            left = left || !g_ps2xInFlight.load(std::memory_order_relaxed);
            static unsigned long long begun = 0;
            if (!left || !g_ps2xInFlight.load(std::memory_order_relaxed) || ps2xMissionNow(rdram) != warpTo)
            {
                begun = ps2xCamera().step;
                return true;
            }
            if (ps2xCamera().step < begun + 5u)
                return true;
            static bool asked = false;
            if (!asked)
            {
                asked = true;
                g_ps2xTestAirborne.store(false);
            }
            if (!g_ps2xTestAirborne.load())
                return true;
            asked = false;
            std::fprintf(stderr, "[remote] in mission %d\n", warpTo);
            warpTo = 0;
        }
        while (!lines.empty() && now >= until && ps2xCamera().step >= untilStep)
        {
            const std::string line = lines.front();
            lines.pop_front();
            const size_t gap = line.find(' ');
            const std::string what = line.substr(0, gap), rest = gap == std::string::npos ? "" : line.substr(gap + 1u);
            if (what == "warpnow") // does not wait: for pictures of the opening
            {
                ps2xRemoteWarp(std::atoi(rest.c_str()) - 1);
                continue;
            }
            if (what == "warp")
            {
                warpTo = std::atoi(rest.c_str());
                left = !g_ps2xInFlight.load(std::memory_order_relaxed);
                ps2xRemoteWarp(warpTo - 1);
                return true;
            }
            if (what == "fly" && !g_ps2xTestAirborne.load()) // until it has taken off
            {
                lines.push_front(line);
                return true;
            }
            if (what == "fly")
                continue;
            if (what == "wait")
                until = now + std::atoll(rest.c_str());
            else if (what == "steps")
                untilStep = ps2xCamera().step + std::strtoull(rest.c_str(), nullptr, 10);
            else if (what == "atstep") // until that step of the mission, its opening film included
                untilStep = std::strtoull(rest.c_str(), nullptr, 10);
            else if (what == "set")
                applyGraphicsLine(rest);
            else if (what == "var")
                ps2xSetTestVar(rest);
            else if (what == "look")
                ps2xLookSet(rest);
            else if (what == "shot")
            {
                const Image shot = LoadImageFromScreen();
                ExportImage(shot, rest.c_str());
                UnloadImage(shot);
            }
            else if (what == "burst")
            {
                std::istringstream in(rest);
                burstEvery = 1;
                in >> burstName >> burstLeft >> burstEvery;
                burstEvery = std::max(burstEvery, 1);
                burstSkip = 0;
                return true;
            }
            else if (what == "ram")
            {
                if (FILE *f = std::fopen(rest.c_str(), "wb"))
                {
                    std::fwrite(rdram, 1, 0x2000000u, f);
                    std::fclose(f);
                }
            }
            else if (what == "paused") // <1|0>: START until the pause menu is there, or gone
            {
                const long long since = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() - g_ps2xPauseLiveMs.load();
                if ((since < 200) != (rest == "1"))
                {
                    lines.push_front(line);
                    lines.push_front("wait 900");
                    lines.push_front("pad 0");
                    lines.push_front("wait 60");
                    lines.push_front("pad 8");
                }
            }
            else if (what == "pad") // <buttons hex>: 8 start, 10 up, 20 right, 40 down, 80 left, 1000 triangle, 4000 cross; paused or in flight
            {
                ps2xSetTestVar("PS2X_TEST_PAD=" + rest); // for the test pilot, who has the pad in flight
                ps2_stubs::setPadOverrideState(static_cast<uint16_t>(~std::strtoul(rest.c_str(), nullptr, 16)), 128, 128, 128, 128);
            }
            else if (what == "xpad") // <buttons hex>: as pad, but pressed on the controller, before the layout chosen in options ("AC Controls"); without a test pilot only
            {
                ps2xSetTestVar("PS2X_TEST_XPAD=" + rest);
                ps2_stubs::clearPadOverrideState();
            }
            else if (what == "key") // <raylib's code>: a key held down, 1001..1007 a mouse button; without a number: let go
            {
                ps2_stubs::clearPadOverrideState();
                ps2xSetTestVar("PS2X_TEST_XPAD=");
                ps2xTestKey(std::atoi(rest.c_str()));
            }
            else if (what == "say")
                std::fprintf(stderr, "[remote] %s\n", rest.c_str());
            else if (what == "threads") // where the game stands
                std::fprintf(stderr, "[threads] %s\n", runtime.eeScheduler().describe().c_str());
            else if (what == "quit")
                return false;
            else
                std::fprintf(stderr, "[remote] not understood: %s\n", line.c_str());
        }
        return true;
    }
}
