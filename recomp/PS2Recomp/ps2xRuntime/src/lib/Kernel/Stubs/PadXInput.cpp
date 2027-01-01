// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Reads an XInput (Xbox-style) gamepad directly, at the moment the game polls its pad.
//
// raylib refreshes gamepad state once per display refresh on the window thread, while the game reads its pad on
// the EE thread on its own clock. The two drift in phase, so about one game frame in eight saw the same stick
// sample as the frame before, or jumped over one, and fast camera moves stepped unevenly. Reading XInput here
// gives every game frame the stick position of that moment. Kept apart from Pad.cpp: <windows.h> clashes with
// raylib's names. PS2X_PAD_XINPUT=0 turns it off (raylib is then used for every pad).

#include "PadXInput.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <xinput.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace
{
    std::atomic<bool> g_readsDirect{false};
    bool s_reportedOnce = false; // log the pad path at the first read and whenever it changes

    using XInputGetStateFn = DWORD(WINAPI *)(DWORD, XINPUT_STATE *);

    XInputGetStateFn loadXInput()
    {
        const char *env = std::getenv("PS2X_PAD_XINPUT");
        if (env && std::strcmp(env, "0") == 0)
            return nullptr;
        for (const char *dll : {"xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll"})
            if (HMODULE module = LoadLibraryA(dll))
                if (auto fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(module, "XInputGetState")))
                    return fn;
        return nullptr;
    }
}

bool ps2xPadReadsDirect() { return g_readsDirect.load(std::memory_order_relaxed); }

static bool readXInput(Ps2xXInputPad &out);

bool ps2xScreenshotInFront(char *name, unsigned size)
{
    static DWORD lastPid = 0;
    static char last[64] = "";
    DWORD pid = 0;
    if (const HWND front = GetForegroundWindow())
        GetWindowThreadProcessId(front, &pid);
    if (pid != lastPid)
    {
        lastPid = pid;
        std::strcpy(last, "?");
        if (HANDLE process = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr)
        {
            char path[1024];
            DWORD length = sizeof(path);
            if (QueryFullProcessImageNameA(process, 0, path, &length))
            {
                const char *const slash = std::strrchr(path, '\\');
                std::snprintf(last, sizeof(last), "%s", slash ? slash + 1 : path);
            }
            CloseHandle(process);
        }
    }
    std::snprintf(name, size, "%s", last);
    for (const char *const tool : {"GameBar.exe", "GameBarFTServer.exe", "XboxGameBarWidgets.exe", "XboxPcAppFT.exe", "SnippingTool.exe", "ScreenClippingHost.exe", "NVIDIA Overlay.exe"})
        if (_stricmp(last, tool) == 0)
            return true;
    return false;
}

bool ps2xReadXInputPad(Ps2xXInputPad &out)
{
    const bool direct = readXInput(out);
    if (g_readsDirect.exchange(direct, std::memory_order_relaxed) != direct || !s_reportedOnce)
    {
        s_reportedOnce = true;
        std::fprintf(stderr, "[pad] gamepad %s\n", direct ? "read directly through XInput each time the game polls it"
                                                          : "from raylib (refreshed once per display refresh)");
    }
    return direct;
}

static bool readXInput(Ps2xXInputPad &out)
{
    static const XInputGetStateFn getState = loadXInput();
    if (!getState)
        return false;

    // Querying an empty slot is slow (it can take milliseconds), so remember the connected one and look for a
    // new pad at most once a second.
    static std::mutex mutex;
    static int slot = -1;
    static std::chrono::steady_clock::time_point nextScan{};
    std::lock_guard<std::mutex> lock(mutex);

    XINPUT_STATE state{};
    if (slot >= 0 && getState(static_cast<DWORD>(slot), &state) != ERROR_SUCCESS)
        slot = -1;
    if (slot < 0)
    {
        const auto now = std::chrono::steady_clock::now();
        if (now < nextScan)
            return false;
        nextScan = now + std::chrono::seconds(1);
        for (DWORD i = 0; i < XUSER_MAX_COUNT && slot < 0; ++i)
            if (getState(i, &state) == ERROR_SUCCESS)
                slot = static_cast<int>(i);
        if (slot < 0)
            return false;
    }

    // Same conversion as GLFW's XInput backend, which raylib uses: no deadzone, Y up is negative.
    const XINPUT_GAMEPAD &g = state.Gamepad;
    out.leftX = (g.sThumbLX + 0.5f) / 32767.5f;
    out.leftY = -(g.sThumbLY + 0.5f) / 32767.5f;
    out.rightX = (g.sThumbRX + 0.5f) / 32767.5f;
    out.rightY = -(g.sThumbRY + 0.5f) / 32767.5f;
    // raylib counts a trigger as pressed above 0.1 on GLFW's -1..1 trigger scale.
    out.l2 = g.bLeftTrigger / 127.5f - 1.0f > 0.1f;
    out.r2 = g.bRightTrigger / 127.5f - 1.0f > 0.1f;
    const WORD b = g.wButtons;
    out.up = (b & XINPUT_GAMEPAD_DPAD_UP) != 0;
    out.down = (b & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
    out.left = (b & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
    out.right = (b & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
    out.cross = (b & XINPUT_GAMEPAD_A) != 0;
    out.circle = (b & XINPUT_GAMEPAD_B) != 0;
    out.square = (b & XINPUT_GAMEPAD_X) != 0;
    out.triangle = (b & XINPUT_GAMEPAD_Y) != 0;
    out.l1 = (b & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
    out.r1 = (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
    out.l3 = (b & XINPUT_GAMEPAD_LEFT_THUMB) != 0;
    out.r3 = (b & XINPUT_GAMEPAD_RIGHT_THUMB) != 0;
    out.select = (b & XINPUT_GAMEPAD_BACK) != 0;
    out.start = (b & XINPUT_GAMEPAD_START) != 0;
    return true;
}
#else
bool ps2xScreenshotInFront(char *, unsigned) { return false; }
bool ps2xReadXInputPad(Ps2xXInputPad &) { return false; }
bool ps2xPadReadsDirect() { return false; }
#endif
