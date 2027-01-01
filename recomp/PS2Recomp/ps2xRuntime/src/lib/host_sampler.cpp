// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Opt-in host-side profiler (PS2X_SAMPLE_HOST=1): samples the calling thread's real RIP and
// prints the hottest host functions every few seconds. Kept in its own TU because windows.h
// conflicts with raylib's headers.
#include <cstdint>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#pragma comment(lib, "dbghelp.lib")
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "ps2_places.h"

void ps2HostSamplerStartForCurrentThread()
{
    HANDLE target = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &target,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    if (!target)
        return;
    std::thread([target]() {
        SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        std::unordered_map<std::string, uint32_t> hist;
        uint32_t total = 0;
        auto last = std::chrono::steady_clock::now();
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (SuspendThread(target) == static_cast<DWORD>(-1))
                continue;
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_CONTROL;
            std::string name = "?";
            if (GetThreadContext(target, &ctx))
            {
                auto *si = reinterpret_cast<SYMBOL_INFO *>(buf);
                si->SizeOfStruct = sizeof(SYMBOL_INFO);
                si->MaxNameLen = 255;
                DWORD64 disp = 0;
                if (SymFromAddr(GetCurrentProcess(), ctx.Rip, &disp, si))
                {
                    name = si->Name;
                    IMAGEHLP_LINE64 line{};
                    line.SizeOfStruct = sizeof(line);
                    DWORD lineDisp = 0;
                    if (SymGetLineFromAddr64(GetCurrentProcess(), ctx.Rip, &lineDisp, &line))
                    {
                        const char *f = line.FileName;
                        for (const char *c = f; *c; ++c)
                            if (*c == '\\' || *c == '/')
                                f = c + 1;
                        name += std::string(" @") + f + ":" + std::to_string(line.LineNumber);
                    }
                }
                else
                {
                    char tmp[32];
                    std::snprintf(tmp, sizeof(tmp), "0x%llx", static_cast<unsigned long long>(ctx.Rip));
                    name = tmp;
                }
            }
            ResumeThread(target);
            ++hist[name];
            ++total;
            auto now = std::chrono::steady_clock::now();
            if (now - last > std::chrono::seconds(5))
            {
                std::vector<std::pair<std::string, uint32_t>> v(hist.begin(), hist.end());
                std::sort(v.begin(), v.end(), [](auto &a, auto &b) { return a.second > b.second; });
                std::fprintf(stderr, "[HOSTPROF] samples=%u\n", total);
                for (size_t i = 0; i < v.size() && i < 70; ++i)
                    std::fprintf(stderr, "[HOSTPROF]  %5.1f%% %s\n", 100.0 * v[i].second / total, v[i].first.c_str());
                // Totals per source file (inlined helpers count toward the file they live in).
                std::unordered_map<std::string, uint32_t> files;
                for (auto &e : v)
                {
                    const size_t at = e.first.find(" @");
                    std::string f = at == std::string::npos ? std::string("<nofile> ") + e.first : e.first.substr(at + 2);
                    const size_t colon = f.rfind(':');
                    if (at != std::string::npos && colon != std::string::npos)
                        f = f.substr(0, colon);
                    files[f] += e.second;
                }
                std::vector<std::pair<std::string, uint32_t>> fv(files.begin(), files.end());
                std::sort(fv.begin(), fv.end(), [](auto &a, auto &b) { return a.second > b.second; });
                for (size_t i = 0; i < fv.size() && i < 20; ++i)
                    std::fprintf(stderr, "[HOSTFILE]  %5.1f%% %s\n", 100.0 * fv[i].second / total, fv[i].first.c_str());
                // Totals per function (what the compiler inlined counts toward the function it went into).
                std::unordered_map<std::string, uint32_t> functions;
                for (auto &e : v)
                    functions[e.first.substr(0, e.first.find(" @"))] += e.second;
                std::vector<std::pair<std::string, uint32_t>> nv(functions.begin(), functions.end());
                std::sort(nv.begin(), nv.end(), [](auto &a, auto &b) { return a.second > b.second; });
                for (size_t i = 0; i < nv.size() && i < 40; ++i)
                    std::fprintf(stderr, "[HOSTFUNC]  %5.1f%% %s\n", 100.0 * nv[i].second / total, nv[i].first.c_str());
                std::fflush(stderr);
                hist.clear();
                total = 0;
                last = now;
            }
        }
    }).detach();
}

// PS2X_SAMPLE_LATE=1: what the game thread did in the 24 ms before a late vblank. One line per sample: its time, the CPU
// cycles the thread really got since the sample before (near 0 = waiting, or another program had the core), and the
// functions on its stack (code addresses found there, so some are left over from older calls).
namespace
{
    struct LateSample
    {
        double ms;
        ULONG64 cycles;
        DWORD64 at[24];
        int n;
    };
    LateSample g_late[64];
    std::atomic<uint32_t> g_lateCount{0};
    std::atomic<bool> g_lateWanted{false};
    double lateNowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}

void ps2HostSamplerLate() { g_lateWanted.store(true); }

void ps2HostSamplerStartLate()
{
    HANDLE target = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &target,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    ULONG_PTR low = 0, high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    if (!target)
        return;
    std::thread([target, high]() {
        SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        const auto base = reinterpret_cast<DWORD64>(GetModuleHandleA(nullptr));
        const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
        const DWORD64 codeLow = base + nt->OptionalHeader.BaseOfCode, codeHigh = codeLow + nt->OptionalHeader.SizeOfCode;
        ULONG64 lastCycles = 0;
        uint32_t count = 0, printed = 0;
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            LateSample &s = g_late[count % 64u];
            s.n = 0;
            if (SuspendThread(target) == static_cast<DWORD>(-1))
                continue;
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(target, &ctx)) // nothing here may take a lock: the thread may hold it
            {
                s.at[s.n++] = ctx.Rip;
                const auto *end = reinterpret_cast<const DWORD64 *>(std::min<ULONG_PTR>(high, ctx.Rsp + 6144));
                for (auto *p = reinterpret_cast<const DWORD64 *>(ctx.Rsp); p < end && s.n < 24; ++p)
                    if (*p >= codeLow && *p < codeHigh)
                        s.at[s.n++] = *p;
            }
            ULONG64 cycles = 0;
            QueryThreadCycleTime(target, &cycles);
            ResumeThread(target);
            s.ms = lateNowMs();
            s.cycles = cycles - lastCycles;
            lastCycles = cycles;
            ++count;
            if (!g_lateWanted.exchange(false) || count < 64u || printed >= 40u)
                continue;
            ++printed;
            std::string out = "[late] ===== t=" + std::to_string(s.ms / 1000.0) + "\n";
            for (uint32_t i = count - 64u; i != count; ++i)
            {
                const LateSample &l = g_late[i % 64u];
                if (l.ms < s.ms - 24.0)
                    continue;
                char head[64];
                std::snprintf(head, sizeof(head), "[late] %6.1f ms %6.2fM", l.ms - s.ms, l.cycles / 1e6);
                out += head;
                std::string last;
                for (int k = 0, shown = 0; k < l.n && shown < 9; ++k)
                {
                    auto *si = reinterpret_cast<SYMBOL_INFO *>(buf);
                    si->SizeOfStruct = sizeof(SYMBOL_INFO);
                    si->MaxNameLen = 255;
                    DWORD64 disp = 0;
                    std::string name = SymFromAddr(GetCurrentProcess(), l.at[k], &disp, si) ? std::string(si->Name).substr(0, 48) : "?";
                    if (name == last)
                        continue;
                    out += " < " + name;
                    last = name;
                    ++shown;
                }
                out += "\n";
            }
            std::fputs(out.c_str(), stderr);
        }
    }).detach();
}
extern std::atomic<const uint8_t *> ps2xIopRam; // iop_memory.cpp
// The freeze log: when the game has not asked for the controller, or the window has not drawn, for some seconds, freeze_log.txt
// (next to the game) gets what every thread is doing, and freeze_ram.bin the game's memory. Long loading may trigger it too: harmless.
// PS2X_TEST_FREEZE=<n>: the game stops for good at its n-th look at the controller, to test this.
namespace
{
    std::atomic<uint32_t> g_beats[2];
    struct FreezeStack
    {
        DWORD id;
        DWORD64 at[48];
        int n;
    };

    // Nothing here may take a lock or memory while the other thread stands still: it may hold them.
    void freezeStack(DWORD id, FreezeStack &s)
    {
        s.id = id, s.n = 0;
        const HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
        if (!t)
            return;
        if (SuspendThread(t) != static_cast<DWORD>(-1))
        {
            CONTEXT c{};
            c.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(t, &c))
                while (c.Rip != 0u && s.n < 48)
                {
                    s.at[s.n++] = c.Rip;
                    DWORD64 base = 0;
                    PRUNTIME_FUNCTION const f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
                    if (!f)
                    {
                        if (s.n > 1) // only the innermost may be without an entry (it calls nobody)
                            break;
                        c.Rip = *reinterpret_cast<const DWORD64 *>(c.Rsp);
                        c.Rsp += 8u;
                        continue;
                    }
                    void *handler = nullptr;
                    DWORD64 frame = 0;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &handler, &frame, nullptr);
                }
            ResumeThread(t);
        }
        CloseHandle(t);
    }

    void freezeWrite(const uint8_t *ram, const char *why)
    {
        static std::vector<FreezeStack> all(128);
        std::vector<DWORD> ids;
        if (const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); snap != INVALID_HANDLE_VALUE)
        {
            THREADENTRY32 e{};
            e.dwSize = sizeof(e);
            for (BOOL more = Thread32First(snap, &e); more; more = Thread32Next(snap, &e))
                if (e.th32OwnerProcessID == GetCurrentProcessId() && e.th32ThreadID != GetCurrentThreadId() && ids.size() < all.size())
                    ids.push_back(e.th32ThreadID);
            CloseHandle(snap);
        }
        FILE *const out = std::fopen(ps2x_places::log("freeze_log.txt").c_str(), "a");
        if (!out)
            return;
        SYSTEMTIME now;
        GetLocalTime(&now);
        std::fprintf(out, "\n===== %04d-%02d-%02d %02d:%02d:%02d %s\n", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, why);
        std::fflush(out);
        static bool symbols = false;
        for (int round = 0; round < 4; ++round) // several looks: a loop shows itself
        {
            for (size_t k = 0; k < ids.size(); ++k)
                freezeStack(ids[k], all[k]);
            if (!symbols)
            {
                SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
                symbols = SymInitialize(GetCurrentProcess(), nullptr, TRUE) != FALSE;
            }
            for (size_t k = 0; k < ids.size(); ++k)
            {
                std::string name;
                if (const HANDLE t = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, ids[k]))
                {
                    if (PWSTR w = nullptr; SUCCEEDED(GetThreadDescription(t, &w)) && w)
                    {
                        for (const wchar_t *c = w; *c; ++c)
                            name += static_cast<char>(*c);
                        LocalFree(w);
                    }
                    CloseHandle(t);
                }
                if (round > 0 && name != "GameThread" && name != "GSThread")
                    continue;
                std::fprintf(out, "[look %d] thread %lu %s\n", round, ids[k], name.c_str());
                for (int i = 0; i < all[k].n; ++i)
                {
                    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
                    auto *const si = reinterpret_cast<SYMBOL_INFO *>(buf);
                    si->SizeOfStruct = sizeof(SYMBOL_INFO);
                    si->MaxNameLen = 255;
                    DWORD64 off = 0;
                    IMAGEHLP_LINE64 line{};
                    line.SizeOfStruct = sizeof(line);
                    DWORD lineOff = 0;
                    const DWORD64 at = all[k].at[i] - (i > 0 ? 1u : 0u);
                    const bool named = SymFromAddr(GetCurrentProcess(), at, &off, si) != FALSE, lined = SymGetLineFromAddr64(GetCurrentProcess(), at, &lineOff, &line) != FALSE;
                    std::fprintf(out, "    %s +0x%llx %s:%lu\n", named ? si->Name : "?", static_cast<unsigned long long>(off), lined ? line.FileName : "", lined ? line.LineNumber : 0ul);
                }
                std::fflush(out);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
        std::fprintf(out, "===== end\n");
        std::fclose(out);
        if (FILE *const f = ram ? std::fopen(ps2x_places::log("freeze_ram.bin").c_str(), "wb") : nullptr)
        {
            std::fwrite(ram, 1, 0x2000000u, f);
            std::fclose(f);
        }
        const uint8_t *const sound = ps2xIopRam.load();
        if (FILE *const f = sound ? std::fopen(ps2x_places::log("freeze_iop.bin").c_str(), "wb") : nullptr) // the sound processor's: living_skies/tests/iopdis.py reads it
        {
            std::fwrite(sound, 1, 0x200000u, f);
            std::fclose(f);
        }
    }
}

void ps2xBeat(int which)
{
    const uint32_t n = g_beats[which].fetch_add(1u, std::memory_order_relaxed) + 1u;
    static const uint32_t stopAt = []() { const char *e = std::getenv("PS2X_TEST_FREEZE"); return e ? static_cast<uint32_t>(std::strtoul(e, nullptr, 10)) : 0u; }();
    if (which == 0 && stopAt != 0u && n >= stopAt)
        for (;;)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
}

void ps2xStartFreezeLog(const uint8_t *ram)
{
    std::thread([ram]() {
        constexpr int kQuiet = 12; // half seconds
        uint32_t seen[2] = {};
        int quiet[2] = {}, written = 0;
        while (written < 4)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            for (int k = 0; k < 2; ++k)
            {
                const uint32_t n = g_beats[k].load(std::memory_order_relaxed);
                quiet[k] = n != seen[k] || n < 300u ? 0 : quiet[k] + 1;
                seen[k] = n;
                if (quiet[k] == kQuiet)
                    freezeWrite(ram, k == 0 ? "the game stands still" : "the window stands still"), ++written;
            }
        }
    }).detach();
}
#else
void ps2HostSamplerStartForCurrentThread() {}
void ps2HostSamplerStartLate() {}
void ps2HostSamplerLate() {}
void ps2xBeat(int) {}
void ps2xStartFreezeLog(const uint8_t *) {}
#endif
