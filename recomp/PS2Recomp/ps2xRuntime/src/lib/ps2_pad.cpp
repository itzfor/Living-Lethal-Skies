#include <cmath>
#include <algorithm>
#include <cstdio>
#include "runtime/ps2_pad.h"
#include "ps2_host_backend.h"
#include "Kernel/Stubs/PadXInput.h"
#include "ps2_graphics_settings.h"
#include "ps2_places.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
#include <cstring>

// Mouse state published by the window loop in ps2_runtime.cpp.
extern std::atomic<int> g_mouseStickX, g_mouseStickY, g_mouseButtons;
extern std::atomic<bool> g_mouseCaptured;
extern std::atomic<bool> g_ps2xKeysTaken;
extern std::atomic<long long> g_ps2xPauseLiveMs; // when the pause menu was last drawn

namespace
{
    constexpr uint8_t kPadAnalogMarker = 0x73;
    constexpr uint8_t kPadStickCenter = 0x80;

    constexpr uint16_t PAD_LEFT = 0x0080u;
    constexpr uint16_t PAD_DOWN = 0x0040u;
    constexpr uint16_t PAD_RIGHT = 0x0020u;
    constexpr uint16_t PAD_UP = 0x0010u;
    constexpr uint16_t PAD_START = 0x0008u;
    constexpr uint16_t PAD_R3 = 0x0004u;
    constexpr uint16_t PAD_L3 = 0x0002u;
    constexpr uint16_t PAD_SELECT = 0x0001u;
    constexpr uint16_t PAD_SQUARE = 0x8000u;
    constexpr uint16_t PAD_CROSS = 0x4000u;
    constexpr uint16_t PAD_CIRCLE = 0x2000u;
    constexpr uint16_t PAD_TRIANGLE = 0x1000u;
    constexpr uint16_t PAD_R1 = 0x0800u;
    constexpr uint16_t PAD_L1 = 0x0400u;
    constexpr uint16_t PAD_R2 = 0x0200u;
    constexpr uint16_t PAD_L2 = 0x0100u;
}

std::atomic<bool> g_ps2xTargetLook{false}; // the target button of "AC Controls" or K&M is held: the flight's target camera looks at once (hookInJoy)
std::atomic<bool> g_ps2xRadarLand{false}; // the radar shows the land below, set by the flight's own step
std::atomic<long long> g_ps2xSteeredMs{0}; // when the player's plane was last steered (steady clock), set by the flight's own step

std::atomic<long long> g_ps2xQuitMs{0};  // QUIT GAME was chosen (steady clock, ms): the window closes 0.4 s later
std::atomic<bool> g_ps2xPauseInner{false}; // a page or a question is open in the pause menu
std::atomic<bool> g_ps2xKeysTaken{false}; // the options page waits for a key: the game does not get it

namespace
{
    std::atomic<int> s_testKey{0};
    std::atomic<long long> s_wheelUp{0}, s_wheelDown{0}; // until when the wheel counts as pressed
    std::atomic<int> s_used{-1}, s_pad{0};               // what was used last: 0 controller, 1 keyboard and mouse; the controller's signs

    long long msNow() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    struct KeyName
    {
        int key;
        const char *name;
    };
    const KeyName kKeyNames[] = {
        {KEY_SPACE, "Space"}, {KEY_ENTER, "Enter"}, {KEY_TAB, "Tab"}, {KEY_BACKSPACE, "Bksp"}, {KEY_CAPS_LOCK, "Caps"}, {KEY_LEFT_SHIFT, "LShift"}, {KEY_RIGHT_SHIFT, "RShift"},
        {KEY_LEFT_CONTROL, "LCtrl"}, {KEY_RIGHT_CONTROL, "RCtrl"}, {KEY_UP, "Up"}, {KEY_DOWN, "Down"}, {KEY_LEFT, "Left"}, {KEY_RIGHT, "Right"}, {KEY_INSERT, "Ins"}, {KEY_DELETE, "Del"},
        {KEY_HOME, "Home"}, {KEY_END, "End"}, {KEY_PAGE_UP, "PgUp"}, {KEY_PAGE_DOWN, "PgDn"}, {KEY_MINUS, "-"}, {KEY_EQUAL, "="}, {KEY_LEFT_BRACKET, "["}, {KEY_RIGHT_BRACKET, "]"},
        {KEY_BACKSLASH, "\\"}, {KEY_SEMICOLON, ";"}, {KEY_APOSTROPHE, "'"}, {KEY_COMMA, ","}, {KEY_PERIOD, "."}, {KEY_SLASH, "/"}, {KEY_GRAVE, "`"},
        {KEY_KP_0, "Num0"}, {KEY_KP_1, "Num1"}, {KEY_KP_2, "Num2"}, {KEY_KP_3, "Num3"}, {KEY_KP_4, "Num4"}, {KEY_KP_5, "Num5"}, {KEY_KP_6, "Num6"}, {KEY_KP_7, "Num7"}, {KEY_KP_8, "Num8"},
        {KEY_KP_9, "Num9"}, {KEY_KP_DECIMAL, "Num."}, {KEY_KP_DIVIDE, "Num/"}, {KEY_KP_MULTIPLY, "Num*"}, {KEY_KP_SUBTRACT, "Num-"}, {KEY_KP_ADD, "Num+"}, {KEY_KP_ENTER, "NumEnt"}};

    void noteDevice(bool padUsed, bool havePad, bool direct)
    {
        if (havePad)
        {
            static int looked = 0; // the name now and then: another controller may have been plugged in
            if (looked-- <= 0)
            {
                looked = 120;
                const char *const n = direct ? nullptr : GetGamepadName(0);
                const std::string name = n ? n : "";
                bool sony = false;
                for (const char *w : {"PS3", "PS4", "PS5", "PlayStation", "Sony", "DualSense", "DualShock", "Wireless Controller"})
                    sony = sony || name.find(w) != std::string::npos;
                for (const char *w : {"Xbox", "XBOX", "X-Box", "Microsoft"})
                    sony = sony && name.find(w) == std::string::npos;
                s_pad.store(sony ? 1 : 0, std::memory_order_relaxed);
            }
        }
        bool keys = false;
        for (int k = KEY_SPACE; k <= KEY_GRAVE && !keys; ++k)
            keys = ps2xKeyDown(k);
        for (const KeyName &k : kKeyNames)
            keys = keys || ps2xKeyDown(k.key);
        if (g_mouseCaptured.load(std::memory_order_relaxed))
        {
            for (int b = 1; b <= 7; ++b)
                keys = keys || ps2xMouseDown(b);
            keys = keys || std::abs(g_mouseStickX.load(std::memory_order_relaxed)) > 80 || std::abs(g_mouseStickY.load(std::memory_order_relaxed)) > 80;
        }
        if (padUsed)
            s_used.store(0, std::memory_order_relaxed);
        else if (keys)
            s_used.store(1, std::memory_order_relaxed);
        else if (s_used.load(std::memory_order_relaxed) < 0 && havePad)
            s_used.store(0, std::memory_order_relaxed); // nothing pressed yet: a controller is there
    }
}

const char *ps2xKeyName(int key)
{
    static const char *const one[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                      "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"};
    if (key >= KEY_ZERO && key <= KEY_NINE)
        return one[key - KEY_ZERO];
    if (key >= KEY_A && key <= KEY_Z)
        return one[10 + key - KEY_A];
    for (const KeyName &k : kKeyNames)
        if (k.key == key)
            return k.name;
    return nullptr;
}

bool ps2xKeyDown(int key)
{
    return key > 0 && (IsKeyDown(key) || s_testKey.load(std::memory_order_relaxed) == key);
}

bool ps2xMouseDown(int button)
{
    if (button <= 0)
        return false;
    if (s_testKey.load(std::memory_order_relaxed) == 1000 + button)
        return true;
    switch (button)
    {
    case 1: return (g_mouseButtons.load(std::memory_order_relaxed) & 1) != 0 || (!g_mouseCaptured.load(std::memory_order_relaxed) && IsMouseButtonDown(MOUSE_BUTTON_LEFT)); // not the click that takes the mouse
    case 2: return IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
    case 3: return IsMouseButtonDown(MOUSE_BUTTON_MIDDLE);
    case 4: return IsMouseButtonDown(MOUSE_BUTTON_SIDE);
    case 5: return IsMouseButtonDown(MOUSE_BUTTON_EXTRA);
    case 6: return msNow() < s_wheelUp.load(std::memory_order_relaxed);
    case 7: return msNow() < s_wheelDown.load(std::memory_order_relaxed);
    }
    return false;
}

void ps2xMouseWheel(float moved)
{
    if (moved > 0.0f)
        s_wheelUp.store(msNow() + 80);
    else if (moved < 0.0f)
        s_wheelDown.store(msNow() + 80);
}

void ps2xTestKey(int key) { s_testKey.store(key); }

int ps2xPadSigns()
{
    const int chosen = ps2xGraphics().buttons;
    return chosen == 1 ? 0 : chosen == 2 ? 1 : s_pad.load(std::memory_order_relaxed);
}

int ps2xButtonSigns()
{
    const int chosen = ps2xGraphics().buttons;
    if (chosen != 0)
        return std::clamp(chosen, 1, 3) - 1;
    return s_used.load(std::memory_order_relaxed) == 0 ? ps2xPadSigns() : 2;
}

bool PSPadBackend::readState(int /*port*/, int /*slot*/, uint8_t *data, size_t size)
{
    if (!data || size < 32)
        return false;

    std::memset(data, 0, 32);
    data[0] = 0x01;
    data[1] = kPadAnalogMarker;
    data[2] = 0xFF;
    data[3] = 0xFF;
    data[4] = data[5] = data[6] = data[7] = kPadStickCenter;

    uint16_t btns = 0xFFFFu;
    float rawRx = 0.0f, rawRy = 0.0f;
    constexpr int kGamepad = 0;
    // An XInput pad is read directly, now (PadXInput.cpp); other pads come from raylib's per-refresh state.
    Ps2xXInputPad x;
    const bool direct = ps2xReadXInputPad(x);
    const bool useGamepad = direct || IsGamepadAvailable(kGamepad);
    auto down = [&](int button, bool directValue)
    { return direct ? directValue : IsGamepadButtonDown(kGamepad, button); };
    auto clearBit = [&btns](uint16_t mask)
    { btns &= ~mask; };

    // The layout chosen in options holds while the plane is steered; menus, pause and films keep the game's own buttons.
    const long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const bool steered = nowMs - g_ps2xSteeredMs.load(std::memory_order_relaxed) < 200;
    const int layout = steered ? ps2xGraphics().controls : 0;
    // The page of the K&M layout waits for a key: that one is for the page alone.
    auto keyDown = [](int key) { return !g_ps2xKeysTaken.load(std::memory_order_relaxed) && ps2xKeyDown(key); };
    auto acts = [&](int action)
    {
        const int *const k = ps2xGraphics().keys[action];
        return keyDown(k[0]) || (g_mouseCaptured.load(std::memory_order_relaxed) && ps2xMouseDown(k[1]));
    };
    // Change target: a short press takes the next target when released, a longer one looks at the target (arcade flight's camera).
    auto targetButton = [&](bool held)
    {
        static long long downAt = 0, tapUntil = 0;
        if (held && downAt == 0)
            downAt = nowMs;
        else if (!held)
        {
            if (downAt != 0 && nowMs - downAt < 250)
                tapUntil = nowMs + 70;
            downAt = 0;
        }
        const bool look = held && nowMs - downAt >= 250;
        g_ps2xTargetLook.store(look, std::memory_order_relaxed);
        if (look && ps2xGraphics().flightModel == 1)
            clearBit(PAD_TRIANGLE); // so that a recording of the buttons has it too
        if (nowMs < tapUntil)
            clearBit(PAD_SQUARE);
    };
    // Change weapon: once per press; held, the game's own button would look at the target.
    auto weaponButton = [&](bool held)
    {
        static bool was = false;
        static long long until = 0;
        if (held && !was)
            until = nowMs + 70;
        was = held;
        if (nowMs < until)
            clearBit(PAD_TRIANGLE);
    };
    if (layout == 0)
        g_ps2xTargetLook.store(false, std::memory_order_relaxed);

    if (useGamepad)
    {
        if (down(GAMEPAD_BUTTON_LEFT_FACE_UP, x.up))
            clearBit(PAD_UP);
        if (down(GAMEPAD_BUTTON_LEFT_FACE_DOWN, x.down))
            clearBit(PAD_DOWN);
        if (down(GAMEPAD_BUTTON_LEFT_FACE_LEFT, x.left))
            clearBit(PAD_LEFT);
        if (down(GAMEPAD_BUTTON_LEFT_FACE_RIGHT, x.right))
            clearBit(PAD_RIGHT);
        if (down(GAMEPAD_BUTTON_RIGHT_FACE_DOWN, x.cross))
            clearBit(PAD_CROSS);
        if (down(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, x.circle))
            clearBit(PAD_CIRCLE);
        if (down(GAMEPAD_BUTTON_RIGHT_FACE_LEFT, x.square))
            clearBit(PAD_SQUARE);
        if (down(GAMEPAD_BUTTON_RIGHT_FACE_UP, x.triangle))
            clearBit(PAD_TRIANGLE);
        if (down(GAMEPAD_BUTTON_LEFT_TRIGGER_1, x.l1))
            clearBit(PAD_L1);
        if (down(GAMEPAD_BUTTON_RIGHT_TRIGGER_1, x.r1))
            clearBit(PAD_R1);
        if (down(GAMEPAD_BUTTON_LEFT_TRIGGER_2, x.l2))
            clearBit(PAD_L2);
        if (down(GAMEPAD_BUTTON_RIGHT_TRIGGER_2, x.r2))
            clearBit(PAD_R2);
        if (down(GAMEPAD_BUTTON_MIDDLE_RIGHT, x.start))
            clearBit(PAD_START);
        if (down(GAMEPAD_BUTTON_MIDDLE_LEFT, x.select))
            clearBit(PAD_SELECT);
        if (down(GAMEPAD_BUTTON_LEFT_THUMB, x.l3))
            clearBit(PAD_L3);
        if (down(GAMEPAD_BUTTON_RIGHT_THUMB, x.r3))
            clearBit(PAD_R3);

        float lx = direct ? x.leftX : GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_LEFT_X);
        float ly = direct ? x.leftY : GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_LEFT_Y);
        float rx = direct ? x.rightX : GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_RIGHT_X);
        float ry = direct ? x.rightY : GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_RIGHT_Y);
        // Xbox sticks rest a few percent off centre, a DualShock 2 rests at 128: without a dead zone the game
        // sees a slightly pushed stick (the camera drifts). Radial dead zone, rescaled so full tilt stays full.
        static const float deadZone = []()
        {
            const char *e = std::getenv("PS2X_PAD_DEADZONE");
            return e ? std::clamp(static_cast<float>(std::atof(e)), 0.0f, 0.9f) : 0.18f;
        }();
        auto applyDeadZone = [](float &x, float &y)
        {
            const float mag = std::sqrt(x * x + y * y);
            if (mag <= deadZone)
            {
                x = y = 0.0f;
                return;
            }
            const float scale = std::min(1.0f, (mag - deadZone) / (1.0f - deadZone)) / mag;
            x *= scale;
            y *= scale;
        };
        rawRx = rx;
        rawRy = ry;
        applyDeadZone(lx, ly);
        applyDeadZone(rx, ry);
        data[6] = static_cast<uint8_t>(128 + lx * 127);
        data[7] = static_cast<uint8_t>(128 + ly * 127);
        data[4] = static_cast<uint8_t>(128 + rx * 127);
        data[5] = static_cast<uint8_t>(128 + ry * 127);
    }

    static const bool remote = std::getenv("PS2X_REMOTE") != nullptr;
    if (const char *const pressed = remote ? ps2xTestVar("PS2X_TEST_XPAD") : nullptr) // "xpad" of ps2_remote.inl
        clearBit(static_cast<uint16_t>(std::strtoul(pressed, nullptr, 16)));

    const uint16_t padButtons = btns; // of the controller alone, for the signs on the screen
    const uint8_t padSticks[4] = {data[4], data[5], data[6], data[7]};

    if (layout == 1) // "AC Controls", as in Ace Combat 7: only the controller's buttons are in btns so far
    {
        uint16_t held = static_cast<uint16_t>(~btns);
        // Both bumpers: the tight turn, which the flight knows as brake + throttle. After it the one still held yaws again, but only 0.12 s later: fingers never let go of both at once, and that kicked the nose aside.
        static long long tightAt = -1000;
        const uint16_t bumpers = held & (PAD_L1 | PAD_R1);
        if (bumpers == (PAD_L1 | PAD_R1))
            tightAt = nowMs;
        if (nowMs - tightAt < 120)
            held &= ~(PAD_L1 | PAD_R1);
        if ((held & (PAD_L2 | PAD_R2)) == (PAD_L2 | PAD_R2))
            held &= ~PAD_R2; // both triggers only slow down: the tight turn is on the bumpers
        if (bumpers == (PAD_L1 | PAD_R1))
            held |= PAD_L2 | PAD_R2; // moved to brake + throttle below
        btns = 0xFFFFu;
        clearBit(held & (PAD_CROSS | PAD_CIRCLE | PAD_START | PAD_LEFT | PAD_RIGHT)); // gun, missile, pause, the radar's pictures
        const std::pair<uint16_t, uint16_t> moved[] = {{PAD_R2, PAD_R1}, {PAD_L2, PAD_L1},  // right trigger faster, left trigger slower
                                                       {PAD_L1, PAD_L2}, {PAD_R1, PAD_R2},  // bumpers: yaw, both: tight turn
                                                       {PAD_DOWN, PAD_SELECT},              // D-pad down: change view
                                                       {PAD_R3, PAD_R3},                    // right stick pressed: look back
                                                       {PAD_SELECT, PAD_RIGHT}};            // view button: the radar's next picture
        for (const auto &m : moved)
            if (held & m.first)
                clearBit(m.second);
        // D-pad up: radar with or without the land below, to and fro (the game has down for the one and up for the other).
        static bool upWas = false;
        static long long upUntil = 0;
        static uint16_t other = PAD_DOWN;
        if ((held & PAD_UP) && !upWas)
            upUntil = nowMs + 70, other = g_ps2xRadarLand.load(std::memory_order_relaxed) ? PAD_UP : PAD_DOWN;
        upWas = (held & PAD_UP) != 0;
        if (nowMs < upUntil)
            clearBit(other);
        targetButton((held & PAD_TRIANGLE) != 0);
        weaponButton((held & PAD_SQUARE) != 0);
    }

    auto toByte = [](float v) -> uint8_t
    {
        v = v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
        return static_cast<uint8_t>(128.0f + v * 127.0f);
    };
    if (layout == 2) // K&M: the mouse is captured by itself (ps2_runtime.cpp); a controller goes on working with the game's own buttons
    {
        const std::pair<int, uint16_t> keys[] = {{kActGun, PAD_CROSS}, {kActMissile, PAD_CIRCLE}, {kActFaster, PAD_R1}, {kActSlower, PAD_L1}, {kActYawLeft, PAD_L2}, {kActYawRight, PAD_R2},
                                                 {kActView, PAD_SELECT}, {kActBehind, PAD_R3}, {kActPause, PAD_START}, {kActRadarBack, PAD_LEFT}, {kActRadarNext, PAD_RIGHT},
                                                 {kActRadarPlain, PAD_UP}, {kActRadarLand, PAD_DOWN}};
        for (const auto &k : keys)
            if (acts(k.first))
                clearBit(k.second);
        targetButton(acts(kActTarget));
        weaponButton(acts(kActWeapon));
        auto way = [&](int more, int less) { return (acts(more) ? 1.0f : 0.0f) - (acts(less) ? 1.0f : 0.0f); };
        float lx = way(kActRollRight, kActRollLeft), ly = way(kActNoseUp, kActNoseDown);
        if (g_mouseCaptured.load(std::memory_order_relaxed))
        {
            lx += static_cast<float>(g_mouseStickX.load(std::memory_order_relaxed)) / 1000.0f;
            ly += static_cast<float>(g_mouseStickY.load(std::memory_order_relaxed)) / 1000.0f;
        }
        const float rx = way(kActLookRight, kActLookLeft), ry = way(kActLookDown, kActLookUp);
        if (lx != 0.0f || ly != 0.0f)
            data[6] = toByte(lx), data[7] = toByte(ly);
        if (rx != 0.0f || ry != 0.0f)
            data[4] = toByte(rx), data[5] = toByte(ry);
    }
    else
    {
    // Keyboard and mouse work together with a controller.
    //   Arrows: D-pad          WASD: left stick          I/J/K/L: right stick
    //   Space or X: Cross      C: Circle   Z: Square     V: Triangle
    //   Q / E: L1 / R1         Left Shift / Right Shift (or 1 / 3): L2 / R2
    //   Enter: Start, in menus also Cross; Backspace in menus: Triangle; Esc: Start in flight, else Triangle
    //                          Tab: Select              Left Ctrl / Right Ctrl: L3 / R3
    //   Mouse (click the window to capture, Left Alt to release): moves the left stick;
    //   left button: Cross, right button: Square, middle button: Circle.
    if (keyDown(KEY_UP))
        clearBit(PAD_UP);
    if (keyDown(KEY_DOWN))
        clearBit(PAD_DOWN);
    if (keyDown(KEY_LEFT))
        clearBit(PAD_LEFT);
    if (keyDown(KEY_RIGHT))
        clearBit(PAD_RIGHT);
    if (keyDown(KEY_X) || keyDown(KEY_SPACE))
        clearBit(PAD_CROSS);
    if (keyDown(KEY_C))
        clearBit(PAD_CIRCLE);
    if (keyDown(KEY_Z))
        clearBit(PAD_SQUARE);
    if (keyDown(KEY_V))
        clearBit(PAD_TRIANGLE);
    if (keyDown(KEY_Q))
        clearBit(PAD_L1);
    if (keyDown(KEY_E))
        clearBit(PAD_R1);
    if (keyDown(KEY_LEFT_SHIFT) || keyDown(KEY_ONE))
        clearBit(PAD_L2);
    if (keyDown(KEY_RIGHT_SHIFT) || keyDown(KEY_THREE))
        clearBit(PAD_R2);
    if (keyDown(KEY_BACKSPACE) && !steered)
        clearBit(PAD_TRIANGLE); // back, in the menus
    if (keyDown(KEY_TAB))
        clearBit(PAD_SELECT);
    if (keyDown(KEY_LEFT_CONTROL))
        clearBit(PAD_L3);
    if (keyDown(KEY_RIGHT_CONTROL))
        clearBit(PAD_R3);
    {
        float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
        if (keyDown(KEY_D)) lx += 1.0f;
        if (keyDown(KEY_A)) lx -= 1.0f;
        if (keyDown(KEY_S)) ly += 1.0f;
        if (keyDown(KEY_W)) ly -= 1.0f;
        if (keyDown(KEY_L)) rx += 1.0f;
        if (keyDown(KEY_J)) rx -= 1.0f;
        if (keyDown(KEY_K)) ry += 1.0f;
        if (keyDown(KEY_I)) ry -= 1.0f;
        if (g_mouseCaptured.load(std::memory_order_relaxed))
        {
            lx += static_cast<float>(g_mouseStickX.load(std::memory_order_relaxed)) / 1000.0f;
            ly += static_cast<float>(g_mouseStickY.load(std::memory_order_relaxed)) / 1000.0f;
            const int mb = g_mouseButtons.load(std::memory_order_relaxed);
            if (mb & 1)
                clearBit(PAD_CROSS);
            if (mb & 2)
                clearBit(PAD_SQUARE);
            if (mb & 4)
                clearBit(PAD_CIRCLE);
        }
        // Keyboard/mouse override the controller stick only while they are deflected.
        if (lx != 0.0f || ly != 0.0f)
        {
            data[6] = toByte(lx);
            data[7] = toByte(ly);
        }
        if (rx != 0.0f || ry != 0.0f)
        {
            data[4] = toByte(rx);
            data[5] = toByte(ry);
        }
    }

    } // not K&M

    // Enter: pause in flight (unless it has another job in K&M), choose in the menus. What it is stays until it is let go: the press that pauses must not choose RESUME at once.
    {
        static int job = 0; // 1 START, 2 cross, 3 both
        bool taken = false;
        for (int a = 0; layout == 2 && a < kActCount; ++a)
            taken = taken || ps2xGraphics().keys[a][0] == KEY_ENTER;
        const bool paused = nowMs - g_ps2xPauseLiveMs.load(std::memory_order_relaxed) < 200;
        if (!keyDown(KEY_ENTER))
            job = 0;
        else if (job == 0)
            job = steered ? (taken ? 0 : 1) : paused ? 2 : g_ps2xInFlight.load(std::memory_order_relaxed) ? 1 : 3;
        if (job & 1)
            clearBit(PAD_START);
        if (job & 2)
            clearBit(PAD_CROSS);
        // Esc: pauses the flight and goes on with it; one step back everywhere else.
        static int back = 0; // 1 START, 2 triangle
        if (!keyDown(KEY_ESCAPE))
            back = 0;
        else if (back == 0)
            back = steered ? 1 : paused ? (g_ps2xPauseInner.load(std::memory_order_relaxed) ? 2 : 1) : g_ps2xInFlight.load(std::memory_order_relaxed) ? 1 : 2;
        if (back != 0)
            clearBit(back == 1 ? PAD_START : PAD_TRIANGLE);
        // The key for pause goes on with the flight, too.
        static bool own = false;
        const bool pause = ps2xGraphics().controls == 2 && ps2xGraphics().keys[kActPause][0] != KEY_ENTER && (keyDown(ps2xGraphics().keys[kActPause][0]) || (!g_ps2xKeysTaken.load() && ps2xMouseDown(ps2xGraphics().keys[kActPause][1])));
        if (paused && pause && !own)
            clearBit(PAD_START);
        own = pause && (own || !paused);
    }
    noteDevice(static_cast<uint16_t>(~padButtons) != 0u || std::abs(int(padSticks[0]) - 128) > 60 || std::abs(int(padSticks[1]) - 128) > 60 || std::abs(int(padSticks[2]) - 128) > 60 ||
                   std::abs(int(padSticks[3]) - 128) > 60,
               useGamepad, direct);

    // Another program is in front: what is pressed is meant for that one. And in flight the game pauses, once: START is pressed as long as the plane is still steered, which
    // is never so in the pause menu, a film, a replay or the other menus. A window that comes to the front for a moment (0.3 s) does not count.
    bool leave = false;
    {
        static const bool on = std::getenv("PS2X_TEST_LEAVE") != nullptr || (std::getenv("PS2X_REMOTE") == nullptr && std::getenv("PS2X_INPUT_REPLAY") == nullptr && std::getenv("PS2X_FLIGHT_TEST") == nullptr);
        static long long leftAt = 0;
        const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        char front[64] = "";
        const bool here = !on || IsWindowFocused(), picture = !here && ps2xScreenshotInFront(front, sizeof(front)); // taking a screenshot is not leaving
        static std::string frontWas;
        if (frontWas != front)
        {
            frontWas = front;
            if (FILE *f = !here ? std::fopen(ps2x_places::log("front_log.txt").c_str(), "a") : nullptr) // which program took the front: for a screenshot button that still pauses
            {
                std::fprintf(f, "%lld ms: %s%s\n", now, front, picture ? " (screenshot: no pause)" : "");
                std::fclose(f);
            }
        }
        if (here || picture)
            leftAt = 0;
        else
        {
            if (leftAt == 0)
                leftAt = now;
            btns = 0xFFFFu;
            g_ps2xTargetLook.store(false, std::memory_order_relaxed);
            data[4] = data[5] = data[6] = data[7] = kPadStickCenter;
            const long long away = now - leftAt - 300;
            static bool flying = false;
            static long long press = -1;
            if (away < 0)
                press = -1, flying = false;
            else if (std::exchange(press, away / 700) != away / 700)
                flying = now - g_ps2xSteeredMs.load(std::memory_order_relaxed) < 200; // asked before each press: the press itself must last
            leave = away >= 0 && flying && away % 700 < 120;
        }
    }

    // Automation: PS2X_INPUT_SCRIPT="ms:BUTTON[:holdMs],..." holds buttons at fixed times after start.
    {
        struct ScriptEvent { long long at; long long hold; uint16_t mask; };
        static const auto epoch = std::chrono::steady_clock::now();
        static const std::vector<ScriptEvent> script = []()
        {
            std::vector<ScriptEvent> events;
            const char *env = std::getenv("PS2X_INPUT_SCRIPT");
            if (!env)
                return events;
            const std::string all(env);
            size_t pos = 0;
            while (pos < all.size())
            {
                size_t end = all.find(',', pos);
                if (end == std::string::npos)
                    end = all.size();
                const std::string item = all.substr(pos, end - pos);
                pos = end + 1;
                const size_t c1 = item.find(':');
                if (c1 == std::string::npos)
                    continue;
                const size_t c2 = item.find(':', c1 + 1);
                const std::string name = item.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1);
                static const std::pair<const char *, uint16_t> names[] = {
                    {"UP", PAD_UP}, {"DOWN", PAD_DOWN}, {"LEFT", PAD_LEFT}, {"RIGHT", PAD_RIGHT},
                    {"CROSS", PAD_CROSS}, {"CIRCLE", PAD_CIRCLE}, {"SQUARE", PAD_SQUARE}, {"TRIANGLE", PAD_TRIANGLE},
                    {"START", PAD_START}, {"SELECT", PAD_SELECT}, {"L1", PAD_L1}, {"R1", PAD_R1},
                    {"L2", PAD_L2}, {"R2", PAD_R2}};
                uint16_t mask = 0;
                for (const auto &n : names)
                    if (name == n.first)
                        mask = n.second;
                if (mask)
                    events.push_back({std::atoll(item.substr(0, c1).c_str()),
                                      c2 == std::string::npos ? 120 : std::atoll(item.substr(c2 + 1).c_str()), mask});
            }
            return events;
        }();
        if (!script.empty())
        {
            const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - epoch).count();
            for (const ScriptEvent &e : script)
                if (now >= e.at && now < e.at + e.hold)
                    clearBit(e.mask);
        }
    }

    if (leave)
        clearBit(PAD_START);

    // Controller log (pad_log.txt next to the game): the controller's name and, on every change, the raw
    // buttons it reports and the PS2 buttons they became. Diagnoses controllers whose buttons are numbered
    // differently from an Xbox pad.
    {
        static FILE *padLog = nullptr;
        static int padLogLines = 0;
        static uint64_t lastRaw = ~0ull;
        static uint16_t lastBtns = 0xFFFFu;
        static bool namesLogged = false;
        if (!padLog && padLogLines == 0)
        {
            padLog = std::fopen(ps2x_places::log("pad_log.txt").c_str(), "w");
            padLogLines = 1;
        }
        if (padLog && padLogLines < 2000)
        {
            if (!namesLogged)
            {
                namesLogged = true;
                for (int g = 0; g < 4; ++g)
                    if (IsGamepadAvailable(g))
                        std::fprintf(padLog, "gamepad %d: '%s' axes=%d%s\n", g, GetGamepadName(g), GetGamepadAxisCount(g),
                                     g == 0 ? " (used)" : "");
                if (!useGamepad)
                    std::fprintf(padLog, "no gamepad at index 0\n");
            }
            uint64_t raw = 0;
            if (useGamepad)
                for (int b = 1; b <= GAMEPAD_BUTTON_RIGHT_THUMB; ++b)
                    if (IsGamepadButtonDown(kGamepad, b))
                        raw |= 1ull << b;
            static uint8_t lastRStick[2] = {128, 128}, lastLStick[2] = {128, 128};
            const bool rightStickMoved = std::abs(int(data[4]) - int(lastRStick[0])) > 24 ||
                                         std::abs(int(data[5]) - int(lastRStick[1])) > 24 ||
                                         (layout == 2 && (std::abs(int(data[6]) - int(lastLStick[0])) > 24 || std::abs(int(data[7]) - int(lastLStick[1])) > 24));
            if (raw != lastRaw || btns != lastBtns || rightStickMoved)
            {
                lastRStick[0] = data[4];
                lastRStick[1] = data[5];
                lastLStick[0] = data[6];
                lastLStick[1] = data[7];
                static const char *rawNames[] = {"?", "DpadUp", "DpadRight", "DpadDown", "DpadLeft", "Y", "B", "A", "X",
                                                 "LB", "LT", "RB", "RT", "Back", "Guide", "Start", "LStick", "RStick"};
                static const std::pair<uint16_t, const char *> ps2Names[] = {
                    {PAD_UP, "Up"}, {PAD_DOWN, "Down"}, {PAD_LEFT, "Left"}, {PAD_RIGHT, "Right"}, {PAD_CROSS, "Cross"},
                    {PAD_CIRCLE, "Circle"}, {PAD_SQUARE, "Square"}, {PAD_TRIANGLE, "Triangle"}, {PAD_L1, "L1"},
                    {PAD_R1, "R1"}, {PAD_L2, "L2"}, {PAD_R2, "R2"}, {PAD_START, "Start"}, {PAD_SELECT, "Select"},
                    {PAD_L3, "L3"}, {PAD_R3, "R3"}};
                std::fprintf(padLog, "raylib:");
                for (int b = 1; b <= GAMEPAD_BUTTON_RIGHT_THUMB; ++b)
                    if (raw & (1ull << b))
                        std::fprintf(padLog, " %s", rawNames[b]);
                std::fprintf(padLog, "  ->  PS2:");
                for (const auto &n : ps2Names)
                    if (!(btns & n.first))
                        std::fprintf(padLog, " %s", n.second);
                if (useGamepad)
                    std::fprintf(padLog, "   axes LT=%.2f RT=%.2f", GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_LEFT_TRIGGER),
                                 GetGamepadAxisMovement(kGamepad, GAMEPAD_AXIS_RIGHT_TRIGGER));
                std::fprintf(padLog, "   rstick raw=(%.2f,%.2f) sent=(%d,%d) lstick=(%d,%d)", rawRx, rawRy, data[4], data[5], data[6], data[7]);
                std::fprintf(padLog, "   layout=%d steered %lld ms ago t=%.2f\n", layout, nowMs - g_ps2xSteeredMs.load(std::memory_order_relaxed), std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());
                std::fflush(padLog);
                lastRaw = raw;
                lastBtns = btns;
                ++padLogLines;
            }
        }
    }

    data[2] = static_cast<uint8_t>(btns & 0xFF);
    data[3] = static_cast<uint8_t>(btns >> 8);
    return true;
}
