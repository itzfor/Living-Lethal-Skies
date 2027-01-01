// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#ifndef PS2_KEYS_H
#define PS2_KEYS_H

// The keys and mouse buttons of the K&M controls (Living Lethal Skies Options > Gameplay), and which kind of buttons the signs on the screen show.
// Keys are raylib's codes (places on a US keyboard); mouse: 1 left, 2 right, 3 middle, 4 and 5 at the side, 6 wheel up, 7 wheel down; 0 = none.

enum Ps2xAction : int
{
    kActGun, kActMissile, kActTarget, kActWeapon, kActFaster, kActSlower, kActYawLeft, kActYawRight,
    kActNoseUp, kActNoseDown, kActRollLeft, kActRollRight, kActLookUp, kActLookDown, kActLookLeft, kActLookRight,
    kActView, kActBehind, kActRadarPlain, kActRadarLand, kActRadarBack, kActRadarNext, kActPause,
    kActCount
};

struct Ps2xActionInfo
{
    const char *key;   // in graphics.ini: key.<key>=<key>,<mouse>
    const char *label;
    const char *help;
    int group;         // 0 weapons, 1 engine and rudder, 2 steering, 3 views, 4 radar and pause
    int keys[2];       // at first: key, mouse button
};

inline constexpr Ps2xActionInfo kPs2xActionInfo[kActCount] = {
    {"gun", "Gun", "Fires the gun.", 0, {32, 1}},
    {"missile", "Missile", "Fires the chosen missile.", 0, {70, 2}},
    {"target", "Target", "Short press: next target. Held: look at the target.", 0, {69, 3}},
    {"weapon", "Weapon", "Next weapon.", 0, {81, 6}},
    {"faster", "Faster", "Throttle. Together with Slower: tight turn.", 1, {87, 0}},
    {"slower", "Slower", "Brake. Together with Faster: tight turn.", 1, {83, 0}},
    {"yawLeft", "Yaw Left", "Turns the nose left without rolling.", 1, {65, 0}},
    {"yawRight", "Yaw Right", "Turns the nose right without rolling.", 1, {68, 0}},
    {"noseUp", "Nose Up", "The mouse steers as well: pull it back.", 2, {264, 0}},
    {"noseDown", "Nose Down", "The mouse steers as well: push it forward.", 2, {265, 0}},
    {"rollLeft", "Roll Left", "The mouse steers as well: move it left.", 2, {263, 0}},
    {"rollRight", "Roll Right", "The mouse steers as well: move it right.", 2, {262, 0}},
    {"lookUp", "Look Up", "Turns the camera, as the right stick does.", 3, {73, 0}},
    {"lookDown", "Look Down", "Turns the camera, as the right stick does.", 3, {75, 0}},
    {"lookLeft", "Look Left", "Turns the camera, as the right stick does.", 3, {74, 0}},
    {"lookRight", "Look Right", "Turns the camera, as the right stick does.", 3, {76, 0}},
    {"view", "Change View", "Next view: behind the plane, cockpit and so on.", 3, {86, 0}},
    {"behind", "Look Back", "Looks back while it is held.", 3, {67, 0}},
    {"radarPlain", "Radar Plain", "Radar without the land below.", 4, {51, 0}},
    {"radarLand", "Radar Land", "Radar with the land below.", 4, {52, 0}},
    {"radarBack", "Radar Back", "The radar's picture before.", 4, {49, 0}},
    {"radarNext", "Radar Next", "The radar's next picture.", 4, {50, 0}},
    {"pause", "Pause", "Enter pauses as well, unless it has another job.", 4, {80, 0}},
};

const char *ps2xKeyName(int key);    // "Space"; nullptr: a key that cannot be chosen
bool ps2xKeyDown(int key);           // also the tests' own (remote order "key")
bool ps2xMouseDown(int button);      // 1..7, wherever the pointer is
void ps2xMouseWheel(float moved);    // once per picture, from the window's thread
void ps2xTestKey(int key);           // 0 = let go; 1001..1007: mouse button

// 0 Xbox, 1 PlayStation, 2 keyboard and mouse: the choice in options, or what was used last.
int ps2xButtonSigns();
int ps2xPadSigns(); // 0 or 1: the controller's, also while the keyboard is used

#endif
