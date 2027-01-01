// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
#ifndef PS2_GRAPHICS_SETTINGS_H
#define PS2_GRAPHICS_SETTINGS_H

// PC-style graphics settings (F11 menu). Defined in src/lib/ps2_present.inl (part of ps2_runtime.cpp),
// edited by src/lib/ps2_graphics_menu.inl (part of the debug UI), saved to graphics.ini in the working
// directory. Everything here is used on the window thread only, except the two atomics at the bottom.

#include "ps2_keys.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Arcade flight tuning (F10 > Arcade flight; used only while flightModel = 1). Defaults: the player's own, 2026-12-27. Saved as arc* in graphics.ini.
struct Ps2xArcadeTuning
{
    float highG = 0.7f;     // L1+R1 turn strength, 1 = 2.6 rad/s pitch target
    float highGLoss = 0.1f; // speed lost per second in the high-G turn, 0..0.5
    float highGEase = 0.15f; // seconds for the high-G turn to come in and fade out
    float pull = 0.08f;      // normal pull boost: 0 the game's own, 1 the first arcade version (1.5 rad/s target)
    float noseFollow = 0.51f; // stall protection: how hard the flight path is turned toward the nose
    float roll = 0.6f;      // roll speed, 1 = the game's own (its maximum)
    float rudder = 0.65f;   // rudder (L2/R2) strength, 1 = the game's own
    float yawLoss = -0.1f;   // extra speed lost per second at full rudder, -0.3..0.5; 0 = the game's own, below 0 keeps speed
    float yawSmooth = 0.7f;  // damps the nose swinging after rudder taps (0 = original, 1 = slow and heavy)
    float fineAim = 0.0f;    // softer response to small stick movements, 0 = the game's own
    float level = 0.0f;     // wings level themselves with the stick released, 0 = off
    float heat = 0.4f;     // engine heating speed, 1 = the game's own; below 1 heat never cuts the power
    float fuel = 0.3f;     // fuel use (burn and leaks), 1 = the game's own; below 1 the tank never runs dry
    float camSpeed = 240.0f; // target camera (hold the weapon-change button): fastest turn, degrees per second
    float frontCone = 30.0f; // enemies within this many degrees of the nose are chosen as target before all others
    float lockTime = 0.3f;   // missile lock time, share of the game's (1 = original)
    float hitSize = 1.0f;    // how wide the player's bullets and unguided rockets are against ground targets and ships: 1 = 4 m and 8 m to every side, 0 = the game's own thin line
    float hullDamage = 0.5f; // big ships: a shot that strikes the hull damages the nearest living target part by this share, 0 = nothing, as in the game
    float gunSkill = 0.3f;   // how well guns on ships and on the ground follow the player's plane: 1 = the game's own, hardly a miss
    float hitBend = 0.0f;    // hits push the player's plane and spoil wings and engines, share of the game's (1 = original)
    float jetSound = 1.0f;   // how loud other planes are heard, 0 = not at all, as in the game
    bool debris = true;      // parts of destroyed planes burn, smoke and tumble; false = as in the game
    bool crash = true;       // the end of the player's own plane: splash or dust, burning wreck, the camera draws back; false = as in the game
    float vapour = 1.0f;     // white vapour over the wings and beside the nose in the high-G turn, 0 = none
    float stormWind = 0.3f;  // mission 12's wind on the player's plane, share of the game's (1 = original)
};

// The defaults are the player's own settings of 2026-12-27.
struct Ps2xGraphicsSettings
{
    // Display
    int displayMode = 2;    // 0 windowed, 1 borderless fullscreen (desktop resolution), 2 fullscreen (monitor mode change)
    int windowWidth = 2560; // windowed size (shrunk to fit smaller monitors)
    int windowHeight = 1440;
    int fullscreenWidth = 0; // mode 2 screen resolution; 0 = the desktop's
    int fullscreenHeight = 0;
    bool vsync = true;
    int frameRate = 0;      // 0 the monitor's refresh rate (each new game frame shows at the next refresh), 1 capped
                            // at 60 (even frame pacing on G-SYNC / FreeSync). The game itself always runs at 60.
    int flightModel = 1;    // 0 the game's own handling, 1 arcade (src/lib/ps2_arcade_flight.inl). Not graphics, but saved here;
                            // presets and "restore defaults" leave it alone.
    int controls = 1;       // likewise. In flight: 0 the game's own buttons, 1 "AC Controls" (as in Ace Combat), 2 keyboard and mouse (ps2_pad.cpp)
    int buttons = 0;        // likewise. The signs of the buttons on the screen: 0 those of what was used last, 1 Xbox, 2 PlayStation, 3 keyboard and mouse
    int keys[kActCount][2]; // likewise. K&M: key and mouse button of each action (ps2_keys.h)
    Ps2xArcadeTuning arcade; // likewise
    Ps2xGraphicsSettings() { defaultKeys(); }
    void defaultKeys()
    {
        for (int i = 0; i < kActCount; ++i)
            for (int k = 0; k < 2; ++k)
                keys[i][k] = kPs2xActionInfo[i].keys[k];
    }
    bool fpsCounter = false; // the developer menu's FPS overlay (drawOverlay in ps2_dev_menu.inl)
    int aspect = 1;         // 0 4:3, 1 16:9 widescreen (wider view in flight), 2 stretch to window, 3 raw 640x448 pixels
    bool integerScale = false;

    // Image quality
    int upscaler = 2;       // 0 nearest, 1 bilinear, 2 bicubic (sharp), 3 sharp bilinear (pixel art)
    bool fxaa = true;
    float sharpen = 0.35f;  // 0..1
    float bloom = 0.15f;    // 0..1

    // Color
    float brightness = 0.0f; // -0.5..0.5
    float contrast = 1.05f;  // 0.5..1.5
    float saturation = 1.10f; // 0..2
    float gamma = 1.0f;      // 0.5..2

    // Retro
    float scanlines = 0.0f; // 0..1
    float vignette = 0.0f;  // 0..1

    // Renderer: 0 = PS2 original (emulated GS), 1 = PC (D3D11 hardware renderer, the default)
    int renderer = 1;
    int renderScale = 3; // PC renderer internal resolution: 1..6 x 640x448
    int msaa = 4;        // PC renderer anti-aliasing samples: 1 (off), 2, 4, 8
    int hudRemaster = 1;    // PC renderer: sharp HUD letters (textures/remaster) and smooth HUD lines
    int hdTextures = 1;     // PC renderer: enlarged world textures (textures/remaster/world.txt)
    float groundDetail = 1.4f; // PC renderer: fine detail on the ground, 0 = off (trial: mission 2 only)
    float haze = 1.4f;         // PC renderer: haze over distant land, 0 = off (trial: mission 2 only)
    float groundLight = 1.0f;  // PC renderer: sunlight and mountain shadows on the ground, 0 = off (trial: mission 2 only)
    float cloudShadows = 1.0f; // PC renderer: shadows of clouds, part of the sunlight (trial: mission 2 only)
    float skyLight = 1.0f;     // PC renderer: the sun's glow in the haze, 0 = off (trial: mission 2 only)
    float clouds = 0.2f;       // PC renderer: 3D clouds instead of the game's, how much of the sky, 0 = off (trial: mission 2 only)
    float airLife = 1.0f;      // PC renderer: light beams, wisps, blowing sand and dust devils, 0 = off (trial: mission 2 only)
    int rocks = 1;             // PC renderer: rocks made in Blender (trial: mission 2, around the first targets)
    int buildings = 1;               // detailed targets in place of the game's (mission 2: the radar dishes)
    float cloudWind = 1.0f;    // how fast they drift and change, 0..3
    float hudLine = 0.6f;   // HUD line thickness (1 = one PS2 pixel, the original)
    int texFilter = 2;   // PC renderer texture filtering: 0 game, 1 trilinear, 2 anisotropic 16x
};

Ps2xGraphicsSettings &ps2xGraphics();
const Ps2xGraphicsSettings &ps2xGraphicsDefaults();
bool ps2xGraphicsSave();
// Requests that the window (display mode, size, vsync) be brought in line with the settings next frame.
void ps2xGraphicsApplyWindow();
// The common 16:9 screen resolutions (720p, 900p, 1080p, 1440p, 4K) and the desktop's, where the current monitor
// supports them, ascending.
struct Ps2xScreenMode
{
    int w, h;
};
const std::vector<Ps2xScreenMode> &ps2xScreenModes();
// The resolution mode 2 uses: the chosen one, or the desktop's.
Ps2xScreenMode ps2xFullscreenSize();

// Widescreen: wanted = user setting (window thread writes), active = the game is in a 3D flight with the
// wider projection applied (game thread writes), so presentation shows that frame at 16:9.
extern std::atomic<bool> g_ps2xWidescreenWanted;
extern std::atomic<bool> g_ps2xWidescreenActive;

// PC renderer selection, read by the GS thread (gs_cpu_backend.cpp) at each vblank.
extern std::atomic<int> g_ps2xHwRenderer; // 0 PS2, 1 PC
extern std::atomic<int> g_ps2xHwScale;    // 1..6
extern std::atomic<int> g_ps2xHwMsaa;      // 1, 2, 4, 8
extern std::atomic<int> g_ps2xHwTexFilter; // 0..2
extern std::atomic<float> g_ps2xHwHudLine; // HUD line thickness, 0 = original HUD
extern std::atomic<bool> g_ps2xHwHdTextures;
extern std::atomic<float> g_ps2xHwGroundDetail; // 0 = off
extern std::atomic<float> g_ps2xHwHaze;         // 0 = off
extern std::atomic<float> g_ps2xHwGroundLight;  // 0 = off
extern std::atomic<float> g_ps2xHwCloudShadows; // 0 = off
extern std::atomic<float> g_ps2xHwSky;          // 0 = off
extern std::atomic<float> g_ps2xHwClouds;       // 0 = off
extern std::atomic<float> g_ps2xHwCloudWind;
extern std::atomic<float> g_ps2xHwAirLife; // 0 = off
extern std::atomic<bool> g_ps2xHwRocks;
extern std::atomic<bool> g_ps2xHwBuildings;
extern std::atomic<float> g_ps2xHwBloom, g_ps2xHwContrast; // the sliders, for finishPicture() in gs_hw_renderer.inl
// Pieces of the game's objects that the PC renderer draws in its own, detailed shape (gs_hw_models.inl), where the game put them.
constexpr unsigned kPs2xBigPiece = 18u; // pieces: 0-17 the small radar dish, from here the 20 of the big one
constexpr unsigned kPs2xTankPiece = 45u; // (38-44 what stands round the bases) the 9 of the guard tank
constexpr unsigned kPs2xFitPiece = 54u;  // from here what targets.bin fastens to the game's own targets
struct Ps2xFitting // the object of this mission with this first model and so many pieces: its piece carries part <part> of the file
{
    uint32_t mission, first, pieces, piece, part; // piece: high half = 1 + the piece that must be shot off first (a wreck), 0 = none
};
void ps2xSetFittings(std::vector<Ps2xFitting> all);
std::shared_ptr<const std::vector<Ps2xFitting>> ps2xFittings();
struct Ps2xModel
{
    int object = 0, piece = 0;
    float at[4][3] = {}; // the piece's three axes and its place, in the game's world
    float bright = 1.0f;
};
void ps2xSetModel(const Ps2xModel &model);         // for the current game step
std::vector<Ps2xModel> ps2xModels(int stepsAgo);   // in step with ps2xCamera
bool ps2xModelsNoted();
void ps2xModelsShown();                            // the renderer: they are ready and drawn in this picture
bool ps2xModelsWanted();                           // the game may leave its own out
// The land of the flight in progress, for light and shadows: 321 x 321 heights (up is positive), 64 units apart, first row first,
// and the direction toward the sun in the game's axes (y down). Set by the game thread, taken by the GS thread.
struct Ps2xLand
{
    std::vector<float> heights;
    float sun[3] = {0, 0, 0};
    int mission = 0; // from 1
};
// The camera of the flight, each game step: its axes in the world (right, down, ahead) and how many of the PS2's pixels a slope of 1 is.
// The vapour on a plane in a hard turn (ps2_vapour.inl), on the clouds' axes.
struct Ps2xVapour
{
    static constexpr int kWide = 32, kLong = 64;
    float side[3] = {}, up[3] = {}, nose[3] = {}, at[3] = {};
    float wings = 0, beside = 0, seconds = 0;         // how much, 0..1
    float half = 1, front = 1, back = 0;              // what the plan covers, metres from the plane's middle
    float noseTip = 0, noseEnd = 1, bodyHalf = 1, bodyUp = 0;
    float plan[kWide * kLong][4] = {};                // height, how much, how deep, metres behind the wing
};
struct Ps2xCamera
{
    unsigned long long step = 0; // counts the game's steps, by ps2xSetCamera
    float axes[3][3] = {};
    float place[3] = {};   // where the camera is
    float mapAt[2] = {};   // world x and -z of the map's first corner
    float viewX = 0, viewY = 0;
    bool parked = false; // the film before the take-off: planeAxes and planeAt are the world's
    float planeAxes[3][3] = {}, planeAt[3] = {}; // the player's plane in this step (world); axes all 0 = not known
    float boom[4][4] = {}; // explosions near the ground: place on the map in tiles (x, y), height above the ground in tiles, brightness
    static constexpr size_t kVapours = 5;
    std::vector<std::shared_ptr<const Ps2xVapour>> vapours; // the nearest first
    bool known = false;
};
void ps2xSetCamera(const Ps2xCamera &camera, bool window = false); // window: the small picture's at the bottom right
Ps2xCamera ps2xCamera(int stepsAgo = 0, bool window = false); // up to 5
void ps2xWidenCameras(float times); // the aspect was changed: the cameras already noted, too (while paused no new one comes)
const char *ps2xTestVar(const char *name); // like getenv, for PS2X_FLIGHT_TEST...
void ps2xSetTestVar(const std::string &line);
extern std::atomic<bool> g_ps2xOpening; // from a flight's start to its first camera: loading, and the film before a take-off from the carrier
extern std::atomic<bool> g_ps2xPuffs; // our fire and smoke can be drawn (puffs.bin is there): dogfight::hookString
extern std::atomic<int> g_ps2xWater; // 0 = no water of ours in this mission, else as Look::water: a crash throws up water or earth (ps2_crash.inl)
extern std::atomic<bool> g_ps2xInFlight; // from a flight's start to its end, also while paused
// The tops of the rocks of mission 2, for the game's collisions; x and z in metres over the map, heights point up.
struct Ps2xRockHeights
{
    static constexpr float kNone = -1e9f;
    static constexpr float cell = 2.0f;
    static constexpr uint32_t kSquare = 32u; // cells; most squares have no rock and take no room
    float x = 0, z = 0;
    uint32_t side = 0;                // squares along one side
    std::vector<uint32_t> squares;    // where each begins in tops, 0 = no rock
    std::vector<int16_t> tops;        // 1/64 m; kEmpty = no rock
    static constexpr int16_t kEmpty = -32768;

    // The lowest bit of a top: something built (made for one mission), solid for the player's plane alone; else stone, solid for all.
    float at(float mapX, float mapZ, bool built = true) const
    {
        const float cx = (mapX - x) / cell, cz = (mapZ - z) / cell, end = static_cast<float>(side * kSquare);
        if (!(cx >= 0.0f && cz >= 0.0f && cx < end && cz < end))
            return kNone;
        const uint32_t i = static_cast<uint32_t>(cx), j = static_cast<uint32_t>(cz), from = squares[j / kSquare * side + i / kSquare];
        const int16_t top = from ? tops[from + j % kSquare * kSquare + i % kSquare] : kEmpty;
        return top == kEmpty || (!built && (top & 1)) ? kNone : top / 64.0f;
    }
    void raise(int i, int j, float top, bool built = false)
    {
        if (i < 0 || j < 0 || i >= static_cast<int>(side * kSquare) || j >= static_cast<int>(side * kSquare))
            return;
        uint32_t &from = squares[j / kSquare * side + i / kSquare];
        if (from == 0u)
        {
            from = static_cast<uint32_t>(tops.size());
            tops.resize(tops.size() + kSquare * kSquare, kEmpty);
        }
        int16_t &t = tops[from + j % kSquare * kSquare + i % kSquare];
        t = std::max(t, static_cast<int16_t>((static_cast<int>(std::clamp(top * 64.0f, -32766.0f, 32766.0f)) & ~1) | (built ? 1 : 0)));
    }
};
void ps2xSetRockHeights(std::shared_ptr<const Ps2xRockHeights> heights);
void ps2xSetYardHeights(std::shared_ptr<const Ps2xRockHeights> heights); // what stands round the radar base; solid for planes, not for shots
std::shared_ptr<const Ps2xRockHeights> ps2xYardHeights();                 // none unless it was shown in the last second
void ps2xRocksShown();                                    // the picture just made has them
std::shared_ptr<const Ps2xRockHeights> ps2xRockHeights(); // none unless they were shown in the last second
void ps2xSetLand(Ps2xLand land);
bool ps2xTakeLand(Ps2xLand &land); // true once for each ps2xSetLand
extern std::atomic<bool> g_ps2xHwCompare; // F3: show the PS2 image while on

#endif // PS2_GRAPHICS_SETTINGS_H
