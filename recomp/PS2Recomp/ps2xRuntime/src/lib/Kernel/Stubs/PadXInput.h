// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#pragma once

// An XInput gamepad's state, converted the way raylib would report it (see PadXInput.cpp).
struct Ps2xXInputPad
{
    float leftX = 0.0f, leftY = 0.0f, rightX = 0.0f, rightY = 0.0f; // -1..1, Y up is negative
    bool up = false, down = false, left = false, right = false;
    bool cross = false, circle = false, square = false, triangle = false;
    bool l1 = false, r1 = false, l2 = false, r2 = false, l3 = false, r3 = false;
    bool select = false, start = false;
};

// Reads the connected XInput pad now. False when there is none, or PS2X_PAD_XINPUT=0.
bool ps2xReadXInputPad(Ps2xXInputPad &out);

// While the game's window is not in front: is the one in front a screenshot tool (Xbox Game Bar, Snipping Tool, NVIDIA's overlay)? name: its program.
bool ps2xScreenshotInFront(char *name, unsigned size);

// Whether the last read came straight from XInput.
bool ps2xPadReadsDirect();
