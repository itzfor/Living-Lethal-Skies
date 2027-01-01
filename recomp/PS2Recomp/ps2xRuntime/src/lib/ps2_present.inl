// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Frame presentation with PC-style graphics settings: aspect ratio, scaling filter, FXAA, sharpening,
// bloom, colour grading, scanlines, vignette, plus window mode / size / vsync.
// Included by ps2_runtime.cpp (window thread). Settings live in ps2_graphics_settings.h.
//
// The game itself still renders at the PS2's 640x448; these passes work on that finished image:
//   frame texture -> [copy] src -> [FXAA] -> [sharpen + bloom + colour] -> [upscale + scanlines + vignette] -> window

#include "ps2_graphics_settings.h"
#include <chrono>
#include <fstream>
#include "runtime/gs/gs_hw_renderer.h"
#include <sstream>
#include <map>
#include <mutex>
#include <string>

std::atomic<bool> g_ps2xWidescreenWanted{false};
extern std::atomic<int64_t> g_ps2xHostSwapNs; // EeScheduler.cpp
std::atomic<bool> g_ps2xWidescreenActive{false};
std::atomic<int> g_ps2xHwRenderer{0};
std::atomic<int> g_ps2xHwScale{4};
std::atomic<bool> g_ps2xHwCompare{false};
std::atomic<int> g_ps2xHwMsaa{4};
std::atomic<int> g_ps2xHwTexFilter{2};
std::atomic<float> g_ps2xHwHudLine{0.6f};
std::atomic<bool> g_ps2xHwHdTextures{true};
std::atomic<float> g_ps2xHwGroundDetail{0.0f};
std::atomic<float> g_ps2xHwHaze{0.0f};
std::atomic<float> g_ps2xHwGroundLight{0.0f};
std::atomic<float> g_ps2xHwSky{0.0f};
std::atomic<float> g_ps2xHwClouds{0.0f};
std::atomic<float> g_ps2xHwCloudWind{1.0f};
std::atomic<float> g_ps2xHwAirLife{0.0f};
std::atomic<bool> g_ps2xHwRocks{false};
std::atomic<bool> g_ps2xHwBuildings{false};
std::atomic<float> g_ps2xHwBloom{0.15f}, g_ps2xHwContrast{1.0f};
std::atomic<float> g_ps2xHwCloudShadows{0.0f};
namespace
{
    std::mutex s_landMutex;
    Ps2xLand s_land;
    bool s_landNew = false;
    std::vector<Ps2xModel> s_models[6], s_modelsNext; // each step's; the game puts its objects on the list before the step's camera is noted
    Ps2xCamera s_camera[2][6]; // of the whole view and of the window; the last steps, newest first
}
void ps2xSetCamera(const Ps2xCamera &camera, bool window)
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    Ps2xCamera *const all = s_camera[window ? 1 : 0];
    std::copy_backward(all, all + 5, all + 6);
    all[0] = camera;
    all[0].step = all[1].step + 1u;
    if (!window)
    {
        g_ps2xOpening.store(false, std::memory_order_relaxed);
        std::rotate(s_models, s_models + 5, s_models + 6);
        s_models[0] = std::exchange(s_modelsNext, {});
    }
}
namespace
{
    std::shared_ptr<const std::vector<Ps2xFitting>> s_fittings;
}
void ps2xSetFittings(std::vector<Ps2xFitting> all)
{
    std::atomic_store(&s_fittings, std::shared_ptr<const std::vector<Ps2xFitting>>(std::make_shared<std::vector<Ps2xFitting>>(std::move(all))));
}
std::shared_ptr<const std::vector<Ps2xFitting>> ps2xFittings() { return std::atomic_load(&s_fittings); }
void ps2xSetModel(const Ps2xModel &model)
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    static std::unordered_map<uint64_t, size_t> s_where; // several hundred in a town
    if (s_modelsNext.empty())
        s_where.clear();
    if (model.object >= 0)
    {
        if (const auto [at, added] = s_where.try_emplace(uint64_t(uint32_t(model.object)) << 32 | uint32_t(model.piece), s_modelsNext.size()); !added)
        {
            s_modelsNext[at->second] = model;
            return;
        }
    }
    else
        for (const Ps2xModel &m : s_modelsNext)
            if (m.object < 0 && m.piece == model.piece && std::memcmp(m.at, model.at, sizeof(m.at)) == 0)
                return;
    s_modelsNext.push_back(model);
}
bool ps2xModelsNoted() // pieces that wait for the next step's camera
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    return !s_modelsNext.empty();
}
std::vector<Ps2xModel> ps2xModels(int stepsAgo)
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    return s_models[std::clamp(stepsAgo, 0, 5)];
}
std::atomic<bool> g_ps2xInFlight{false};
std::atomic<bool> g_ps2xPuffs{false};
std::atomic<int> g_ps2xWater{0};
std::atomic<bool> g_ps2xOpening{false};
void ps2xWidenCameras(float times)
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    for (auto &view : s_camera)
        for (Ps2xCamera &c : view)
            c.viewX *= times;
}
Ps2xCamera ps2xCamera(int stepsAgo, bool window)
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    return s_camera[window ? 1 : 0][std::clamp(stepsAgo, 0, 5)];
}
static std::mutex s_rockHeightsLock;
static std::shared_ptr<const Ps2xRockHeights> s_rockHeights;
static std::atomic<long long> s_rocksShownAt{-100000};
static long long rocksNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void ps2xSetRockHeights(std::shared_ptr<const Ps2xRockHeights> heights)
{
    const std::lock_guard<std::mutex> lock(s_rockHeightsLock);
    s_rockHeights = std::move(heights);
}
static std::atomic<long long> s_modelsShownAt{-100000};
void ps2xModelsShown() { s_modelsShownAt.store(rocksNowMs(), std::memory_order_relaxed); }
bool ps2xModelsWanted()
{
    return g_ps2xHwBuildings.load(std::memory_order_relaxed) && rocksNowMs() - s_modelsShownAt.load(std::memory_order_relaxed) < 1000;
}
static std::shared_ptr<const Ps2xRockHeights> s_yardHeights;
void ps2xSetYardHeights(std::shared_ptr<const Ps2xRockHeights> heights)
{
    const std::lock_guard<std::mutex> lock(s_rockHeightsLock);
    s_yardHeights = std::move(heights);
}
std::shared_ptr<const Ps2xRockHeights> ps2xYardHeights()
{
    if (!ps2xModelsWanted())
        return nullptr;
    const std::lock_guard<std::mutex> lock(s_rockHeightsLock);
    return s_yardHeights;
}
// The test pilot's settings: from the environment, or set while the game runs (ps2_remote.inl).
static std::mutex s_testVarsLock;
static std::map<std::string, const char *> s_testVars;
const char *ps2xTestVar(const char *name)
{
    {
        const std::lock_guard<std::mutex> lock(s_testVarsLock);
        if (const auto it = s_testVars.find(name); it != s_testVars.end())
            return it->second;
    }
    return std::getenv(name);
}
void ps2xSetTestVar(const std::string &line) // NAME=value; nothing after the = as if it were not set
{
    const size_t eq = line.find('=');
    if (eq == std::string::npos)
        return;
    const std::string value = line.substr(eq + 1u);
    const std::lock_guard<std::mutex> lock(s_testVarsLock);
    s_testVars[line.substr(0, eq)] = value.empty() ? nullptr : (new std::string(value))->c_str(); // never freed: someone may still read it
}

void ps2xRocksShown() { s_rocksShownAt.store(rocksNowMs(), std::memory_order_relaxed); }
std::shared_ptr<const Ps2xRockHeights> ps2xRockHeights()
{
    if (rocksNowMs() - s_rocksShownAt.load(std::memory_order_relaxed) > 1000)
        return nullptr;
    const std::lock_guard<std::mutex> lock(s_rockHeightsLock);
    return s_rockHeights;
}
void ps2xSetLand(Ps2xLand land)
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    s_land = std::move(land);
    s_landNew = true;
}
bool ps2xTakeLand(Ps2xLand &land)
{
    std::lock_guard<std::mutex> lock(s_landMutex);
    if (!s_landNew)
        return false;
    land = std::move(s_land);
    s_landNew = false;
    return true;
}

// Options > setup > Living Lethal Skies Options (ps2_options_graphics.inl, part of the debug-UI build of the runner) registers
// itself here; it draws into the game frame, mapped onto target.
void (*g_ps2xOptionsOverlay)(const Texture2D &frame, int frameW, int frameH, const Rectangle &target) = nullptr;
#define PS2X_OPTIONS_OVERLAY(frame, w, h, target) \
    do { if (g_ps2xOptionsOverlay) g_ps2xOptionsOverlay(frame, w, h, target); } while (0)

// raylib is built with GLFW inside; only these two calls are needed, so they are declared here.
extern "C"
{
    struct GLFWmonitor;
    struct GLFWvidmode
    {
        int width, height, redBits, greenBits, blueBits, refreshRate;
    };
    struct GLFWwindow;
    GLFWmonitor **glfwGetMonitors(int *count);
    const GLFWvidmode *glfwGetVideoModes(GLFWmonitor *monitor, int *count);
    const GLFWvidmode *glfwGetVideoMode(GLFWmonitor *monitor);
    void glfwSetWindowMonitor(GLFWwindow *window, GLFWmonitor *monitor, int x, int y, int w, int h, int refreshRate);
    void glfwGetFramebufferSize(GLFWwindow *window, int *w, int *h);
    GLFWwindow *glfwGetCurrentContext(void);
    void glfwSetWindowAttrib(GLFWwindow *window, int attrib, int value);
    void glfwSetWindowSize(GLFWwindow *window, int w, int h);
}
static constexpr int kGlfwAutoIconify = 0x00020006; // GLFW_AUTO_ICONIFY
static int s_rowBelow = 0; // rows of the window that lie below the screen's edge (applyWindowSettings)

// raylib's GetWindowHandle() is the native HWND on Windows; the GLFW window is the current GL context's
// (all window calls run on the window thread, which owns the context).
static GLFWwindow *ps2xGlfwWindow() { return glfwGetCurrentContext(); }

// The window's drawable size in pixels. raylib's GetScreenWidth/Height is not updated while in exclusive
// fullscreen, so presentation asks GLFW directly.
static void ps2xFramebufferSize(int &w, int &h)
{
    w = 0;
    h = 0;
    if (GLFWwindow *win = ps2xGlfwWindow())
        glfwGetFramebufferSize(win, &w, &h), h -= s_rowBelow;
    if (w <= 0 || h <= 0)
    {
        w = GetScreenWidth();
        h = GetScreenHeight();
    }
}

static GLFWmonitor *ps2xCurrentGlfwMonitor()
{
    int n = 0;
    GLFWmonitor **mons = glfwGetMonitors(&n);
    const int i = GetCurrentMonitor();
    return (mons && i >= 0 && i < n) ? mons[i] : nullptr;
}

const std::vector<Ps2xScreenMode> &ps2xScreenModes()
{
    static std::vector<Ps2xScreenMode> modes;
    static int forMonitor = -2;
    const int mon = GetCurrentMonitor();
    if (mon == forMonitor)
        return modes;
    forMonitor = mon;
    modes.clear();
    int monCount = 0;
    GLFWmonitor **mons = glfwGetMonitors(&monCount);
    if (mons && mon >= 0 && mon < monCount)
    {
        int n = 0;
        const GLFWvidmode *vm = glfwGetVideoModes(mons[mon], &n);
        // Only the common 16:9 sizes (and the desktop's own), when the monitor offers them.
        static const Ps2xScreenMode kMajor[] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
        const int deskW = GetMonitorWidth(mon), deskH = GetMonitorHeight(mon);
        for (int i = 0; vm && i < n; ++i)
        {
            bool major = vm[i].width == deskW && vm[i].height == deskH;
            for (const Ps2xScreenMode &k : kMajor)
                major |= vm[i].width == k.w && vm[i].height == k.h;
            if (!major)
                continue;
            bool dup = false;
            for (const Ps2xScreenMode &m : modes)
                dup |= m.w == vm[i].width && m.h == vm[i].height;
            if (!dup)
                modes.push_back({vm[i].width, vm[i].height});
        }
        std::sort(modes.begin(), modes.end(), [](const Ps2xScreenMode &a, const Ps2xScreenMode &b)
                  { return a.w != b.w ? a.w < b.w : a.h < b.h; });
    }
    if (modes.empty())
        modes.push_back({GetMonitorWidth(mon), GetMonitorHeight(mon)});
    std::fprintf(stderr, "[graphics] fullscreen resolutions:");
    for (const Ps2xScreenMode &m : modes)
        std::fprintf(stderr, " %dx%d", m.w, m.h);
    std::fprintf(stderr, "\n");
    return modes;
}

namespace
{
    constexpr const char *kGraphicsIni = "graphics.ini";

    Ps2xGraphicsSettings s_gfx;
    bool s_gfxApplyWindow = true;

    // ---------------- settings file ----------------

    template <typename T>
    void iniField(std::ostringstream &out, const char *key, T value)
    {
        out << key << '=' << value << '\n';
    }

    void applyGraphicsLine(const std::string &line)
    {
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#' || line[0] == ';')
            return;
        const std::string key = line.substr(0, eq);
        const std::string val = line.substr(eq + 1);
        const float f = static_cast<float>(std::atof(val.c_str()));
        const int i = std::atoi(val.c_str());
        Ps2xGraphicsSettings &g = s_gfx;
        if (key == "displayMode") g.displayMode = std::clamp(i, 0, 2);
        else if (key == "fullscreenWidth") g.fullscreenWidth = std::clamp(i, 0, 7680);
        else if (key == "fullscreenHeight") g.fullscreenHeight = std::clamp(i, 0, 4320);
        else if (key == "windowWidth") g.windowWidth = std::clamp(i, 320, 7680);
        else if (key == "windowHeight") g.windowHeight = std::clamp(i, 240, 4320);
        else if (key == "vsync") g.vsync = i != 0;
        else if (key == "fpsCounter") g.fpsCounter = i != 0;
        else if (key == "frameRate") g.frameRate = std::clamp(i, 0, 1);
        else if (key == "flightModel") g.flightModel = std::clamp(i, 0, 1);
        else if (key == "controls") g.controls = std::clamp(i, 0, 2);
        else if (key == "buttons") g.buttons = std::clamp(i, 0, 3);
        else if (key.rfind("key.", 0) == 0)
        {
            int k = 0, m = 0;
            if (std::sscanf(val.c_str(), "%d,%d", &k, &m) == 2)
                for (int a = 0; a < kActCount; ++a)
                    if (key.compare(4, std::string::npos, kPs2xActionInfo[a].key) == 0)
                    {
                        g.keys[a][0] = ps2xKeyName(k) ? k : 0;
                        g.keys[a][1] = std::clamp(m, 0, 7);
                    }
        }
        else if (key == "arcHighG") g.arcade.highG = std::clamp(f, 0.4f, 1.6f);
        else if (key == "arcHighGLoss") g.arcade.highGLoss = std::clamp(f, 0.0f, 0.5f);
        else if (key == "arcHighGEase") g.arcade.highGEase = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcPull") g.arcade.pull = std::clamp(f, 0.0f, 1.5f);
        else if (key == "arcNoseFollow") g.arcade.noseFollow = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcRoll") g.arcade.roll = std::clamp(f, 0.3f, 1.0f);
        else if (key == "arcRudder") g.arcade.rudder = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcYawLoss") g.arcade.yawLoss = std::clamp(f, -0.3f, 0.5f);
        else if (key == "arcYawSmooth") g.arcade.yawSmooth = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcFineAim") g.arcade.fineAim = std::clamp(f, 0.0f, 0.8f);
        else if (key == "arcLevel") g.arcade.level = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcHeat") g.arcade.heat = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcFuel") g.arcade.fuel = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcCamSpeed") g.arcade.camSpeed = std::clamp(f, 60.0f, 600.0f);
        else if (key == "arcFrontCone") g.arcade.frontCone = std::clamp(f, 5.0f, 90.0f);
        else if (key == "arcLockTime") g.arcade.lockTime = std::clamp(f, 0.05f, 1.0f);
        else if (key == "arcHitSize") g.arcade.hitSize = std::clamp(f, 0.0f, 3.0f);
        else if (key == "arcHullDamage") g.arcade.hullDamage = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcGunSkill") g.arcade.gunSkill = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcHitBend") g.arcade.hitBend = std::clamp(f, 0.0f, 1.0f);
        else if (key == "arcDebris") g.arcade.debris = f != 0.0f;
        else if (key == "arcCrash") g.arcade.crash = f != 0.0f;
        else if (key == "arcJetSound") g.arcade.jetSound = std::clamp(f, 0.0f, 2.0f);
        else if (key == "arcVapour") g.arcade.vapour = std::clamp(f, 0.0f, 2.0f);
        else if (key == "arcStormWind") g.arcade.stormWind = std::clamp(f, 0.0f, 1.0f);
        else if (key == "aspect") g.aspect = std::clamp(i, 0, 3);
        else if (key == "integerScale") g.integerScale = i != 0;
        else if (key == "upscaler") g.upscaler = std::clamp(i, 0, 3);
        else if (key == "fxaa") g.fxaa = i != 0;
        else if (key == "sharpen") g.sharpen = std::clamp(f, 0.0f, 1.0f);
        else if (key == "bloom") g.bloom = std::clamp(f, 0.0f, 1.0f);
        else if (key == "brightness") g.brightness = std::clamp(f, -0.5f, 0.5f);
        else if (key == "contrast") g.contrast = std::clamp(f, 0.5f, 1.5f);
        else if (key == "saturation") g.saturation = std::clamp(f, 0.0f, 2.0f);
        else if (key == "gamma") g.gamma = std::clamp(f, 0.5f, 2.0f);
        else if (key == "scanlines") g.scanlines = std::clamp(f, 0.0f, 1.0f);
        else if (key == "vignette") g.vignette = std::clamp(f, 0.0f, 1.0f);
        else if (key == "renderer") g.renderer = std::clamp(i, 0, 1);
        else if (key == "renderScale") g.renderScale = std::clamp(i, 1, 6);
        else if (key == "msaa") g.msaa = i >= 8 ? 8 : i >= 4 ? 4 : i >= 2 ? 2 : 1;
        else if (key == "texFilter") g.texFilter = std::clamp(i, 0, 2);
        else if (key == "hudRemaster") g.hudRemaster = i != 0 ? 1 : 0;
        else if (key == "hdTextures") g.hdTextures = i != 0 ? 1 : 0;
        else if (key == "groundDetail") g.groundDetail = std::clamp(f, 0.0f, 2.0f);
        else if (key == "groundLight") g.groundLight = std::clamp(f, 0.0f, 1.0f);
        else if (key == "cloudShadows") g.cloudShadows = std::clamp(f, 0.0f, 1.0f);
        else if (key == "skyLight") g.skyLight = std::clamp(f, 0.0f, 1.0f);
        else if (key == "clouds") g.clouds = std::clamp(f, 0.0f, 1.0f);
        else if (key == "cloudWind") g.cloudWind = std::clamp(f, 0.0f, 3.0f);
        else if (key == "rocks") g.rocks = f != 0.0f ? 1 : 0;
        else if (key == "buildings") g.buildings = f != 0.0f ? 1 : 0;
        else if (key == "airLife") g.airLife = std::clamp(f, 0.0f, 2.0f);
        else if (key == "haze") g.haze = std::clamp(f, 0.0f, 2.0f);
        else if (key == "hudLine") g.hudLine = std::clamp(f, 0.3f, 1.5f);
    }

    void loadGraphicsSettings()
    {
        std::ifstream in(kGraphicsIni);
        if (!in)
            return;
        std::string line;
        while (std::getline(in, line))
        {
            applyGraphicsLine(line);
        }
        std::fprintf(stderr, "[graphics] loaded %s\n", kGraphicsIni);
    }

    // ---------------- shaders (GLSL 330, raylib default vertex shader) ----------------

    const char *kFxaaFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec2 texel;
out vec4 finalColor;
void main()
{
    vec2 uv = fragTexCoord;
    vec3 rgbNW = texture(texture0, uv + vec2(-1.0, -1.0) * texel).rgb;
    vec3 rgbNE = texture(texture0, uv + vec2( 1.0, -1.0) * texel).rgb;
    vec3 rgbSW = texture(texture0, uv + vec2(-1.0,  1.0) * texel).rgb;
    vec3 rgbSE = texture(texture0, uv + vec2( 1.0,  1.0) * texel).rgb;
    vec3 rgbM  = texture(texture0, uv).rgb;
    const vec3 luma = vec3(0.299, 0.587, 0.114);
    float lNW = dot(rgbNW, luma), lNE = dot(rgbNE, luma), lSW = dot(rgbSW, luma), lSE = dot(rgbSE, luma);
    float lM = dot(rgbM, luma);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), ((lNW + lSW) - (lNE + lSE)));
    float reduce = max((lNW + lNE + lSW + lSE) * (0.25 / 8.0), 1.0 / 128.0);
    float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcpMin, vec2(-8.0), vec2(8.0)) * texel;
    vec3 a = 0.5 * (texture(texture0, uv + dir * (1.0 / 3.0 - 0.5)).rgb + texture(texture0, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(texture0, uv - dir * 0.5).rgb + texture(texture0, uv + dir * 0.5).rgb);
    float lB = dot(b, luma);
    finalColor = vec4((lB < lMin || lB > lMax) ? a : b, 1.0);
}
)";

    const char *kEnhanceFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec2 texel;
uniform float sharpen;
uniform float bloom;
uniform float brightness;
uniform float contrast;
uniform float saturation;
uniform float gammaV;
out vec4 finalColor;
void main()
{
    vec2 uv = fragTexCoord;
    vec3 c = texture(texture0, uv).rgb;
    if (sharpen > 0.0)
    {
        // Contrast-adaptive sharpening (after AMD CAS): strong on soft detail, gentle on hard edges.
        vec3 n = texture(texture0, uv + vec2(0.0, -texel.y)).rgb;
        vec3 s = texture(texture0, uv + vec2(0.0,  texel.y)).rgb;
        vec3 e = texture(texture0, uv + vec2( texel.x, 0.0)).rgb;
        vec3 w = texture(texture0, uv + vec2(-texel.x, 0.0)).rgb;
        vec3 mn = min(c, min(min(n, s), min(e, w)));
        vec3 mx = max(c, max(max(n, s), max(e, w)));
        vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
        vec3 wgt = amp * (-1.0 / mix(8.0, 4.0, sharpen));
        c = clamp((c + (n + s + e + w) * wgt) / (1.0 + 4.0 * wgt), 0.0, 1.0);
    }
    if (bloom > 0.0)
    {
        // Glow from bright areas: thresholded 5x5 taps spread over ~24 texels.
        vec3 acc = vec3(0.0);
        float wsum = 0.0;
        for (int y = -2; y <= 2; ++y)
        {
            for (int x = -2; x <= 2; ++x)
            {
                float wgt = 1.0 / (1.0 + float(x * x + y * y));
                vec3 t = texture(texture0, uv + vec2(float(x), float(y)) * 6.0 * texel).rgb;
                acc += max(t - vec3(0.62), vec3(0.0)) * wgt;
                wsum += wgt;
            }
        }
        c += (acc / wsum) * bloom * 4.0;
    }
    c += brightness;
    c = (c - 0.5) * contrast + 0.5;
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    c = mix(vec3(l), c, saturation);
    c = pow(clamp(c, 0.0, 1.0), vec3(1.0 / gammaV));
    finalColor = vec4(c, 1.0);
}
)";

    const char *kUpscaleFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec2 srcSize;
uniform int mode;
uniform float pixelScale;
uniform float scanlines;
uniform float vignette;
out vec4 finalColor;

vec3 fetchClamped(ivec2 p)
{
    return texelFetch(texture0, clamp(p, ivec2(0), ivec2(srcSize) - 1), 0).rgb;
}

vec3 bicubic(vec2 uv)
{
    vec2 p = uv * srcSize - 0.5;
    vec2 i = floor(p);
    vec2 f = p - i;
    // Catmull-Rom weights
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    float wx[4] = float[4](w0.x, w1.x, w2.x, w3.x);
    float wy[4] = float[4](w0.y, w1.y, w2.y, w3.y);
    vec3 r = vec3(0.0);
    ivec2 base = ivec2(i);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            r += fetchClamped(base + ivec2(x - 1, y - 1)) * wx[x] * wy[y];
    return clamp(r, 0.0, 1.0);
}

void main()
{
    vec2 uv = fragTexCoord;
    vec3 c;
    if (mode == 0)
        c = fetchClamped(ivec2(uv * srcSize));
    else if (mode == 2)
        c = bicubic(uv);
    else if (mode == 3)
    {
        // Sharp bilinear: nearest inside each source pixel, a 1-output-pixel blend at its edges.
        vec2 p = uv * srcSize;
        vec2 i = floor(p);
        vec2 f = clamp((p - i - 0.5) * pixelScale + 0.5, 0.0, 1.0);
        c = texture(texture0, (i + f) / srcSize).rgb;
    }
    else
        c = texture(texture0, uv).rgb;

    if (scanlines > 0.0)
    {
        float s = 0.5 + 0.5 * cos(6.2831853 * uv.y * srcSize.y);
        c *= mix(1.0, 0.55 + 0.45 * s, scanlines);
    }
    if (vignette > 0.0)
    {
        vec2 d = uv - 0.5;
        c *= clamp(1.0 - vignette * dot(d, d) * 2.2, 0.0, 1.0);
    }
    finalColor = vec4(c, 1.0);
}
)";

    struct PresentState
    {
        bool shadersTried = false;
        bool shadersOk = false;
        Shader fxaa{}, enhance{}, upscale{};
        int fxaaTexel = -1;
        int enTexel = -1, enSharpen = -1, enBloom = -1, enBright = -1, enContrast = -1, enSat = -1, enGamma = -1;
        int upSrcSize = -1, upMode = -1, upPixelScale = -1, upScan = -1, upVig = -1;
        RenderTexture2D rtSrc{}, rtA{}, rtB{};
        int rtW = 0, rtH = 0;
    };
    PresentState s_present;

    void loadPresentShaders()
    {
        PresentState &p = s_present;
        p.shadersTried = true;
        p.fxaa = LoadShaderFromMemory(nullptr, kFxaaFs);
        p.enhance = LoadShaderFromMemory(nullptr, kEnhanceFs);
        p.upscale = LoadShaderFromMemory(nullptr, kUpscaleFs);
        p.shadersOk = IsShaderValid(p.fxaa) && IsShaderValid(p.enhance) && IsShaderValid(p.upscale) &&
                      p.fxaa.id != rlGetShaderIdDefault() && p.enhance.id != rlGetShaderIdDefault() &&
                      p.upscale.id != rlGetShaderIdDefault();
        if (!p.shadersOk)
        {
            std::fprintf(stderr, "[graphics] post-processing shaders failed to compile; using plain scaling\n");
            return;
        }
        p.fxaaTexel = GetShaderLocation(p.fxaa, "texel");
        p.enTexel = GetShaderLocation(p.enhance, "texel");
        p.enSharpen = GetShaderLocation(p.enhance, "sharpen");
        p.enBloom = GetShaderLocation(p.enhance, "bloom");
        p.enBright = GetShaderLocation(p.enhance, "brightness");
        p.enContrast = GetShaderLocation(p.enhance, "contrast");
        p.enSat = GetShaderLocation(p.enhance, "saturation");
        p.enGamma = GetShaderLocation(p.enhance, "gammaV");
        p.upSrcSize = GetShaderLocation(p.upscale, "srcSize");
        p.upMode = GetShaderLocation(p.upscale, "mode");
        p.upPixelScale = GetShaderLocation(p.upscale, "pixelScale");
        p.upScan = GetShaderLocation(p.upscale, "scanlines");
        p.upVig = GetShaderLocation(p.upscale, "vignette");
    }

    void ensureRenderTargets(int w, int h)
    {
        PresentState &p = s_present;
        if (p.rtW == w && p.rtH == h)
            return;
        if (p.rtW != 0)
        {
            UnloadRenderTexture(p.rtSrc);
            UnloadRenderTexture(p.rtA);
            UnloadRenderTexture(p.rtB);
        }
        p.rtSrc = LoadRenderTexture(w, h);
        p.rtA = LoadRenderTexture(w, h);
        p.rtB = LoadRenderTexture(w, h);
        for (RenderTexture2D *rt : {&p.rtSrc, &p.rtA, &p.rtB})
        {
            SetTextureFilter(rt->texture, TEXTURE_FILTER_BILINEAR);
            SetTextureWrap(rt->texture, TEXTURE_WRAP_CLAMP);
        }
        p.rtW = w;
        p.rtH = h;
    }

    bool s_fsApplied = false; // exclusive fullscreen set to the chosen mode at least once

    void applyWindowSettings()
    {
        const Ps2xGraphicsSettings &g = s_gfx;
        if (g.vsync)
            SetWindowState(FLAG_VSYNC_HINT);
        else
            ClearWindowState(FLAG_VSYNC_HINT);
        {
            // The window loop's rate. The guest vblank stays at 60 Hz (EeScheduler; its phase lock to the
            // display only engages near 60 Hz). Monitor rate: a new game frame is shown at the next refresh,
            // and input is read every refresh. With VSync off the loop is held to the refresh rate by a timer.
            const int refresh = GetMonitorRefreshRate(GetCurrentMonitor());
            if (g.frameRate == 1 || refresh <= 60)
                SetTargetFPS(60);
            else
                SetTargetFPS(g.vsync ? 0 : refresh);
        }

        const bool borderless = IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE);
        s_rowBelow = 0;
        // At the desktop's own resolution fullscreen needs no change of the monitor, and is the same as borderless: a plain window over the whole screen. The exclusive kind
        // lay above all other windows, was black in screenshots, and went black when another program (Win key, a controller's screenshot button) came to the front.
        bool own = false;
        if (g.displayMode == 2)
        {
            GLFWmonitor *mon = ps2xCurrentGlfwMonitor();
            const GLFWvidmode *now = mon && !IsWindowFullscreen() ? glfwGetVideoMode(mon) : nullptr;
            static Ps2xScreenMode desk{0, 0}; // the monitor's own resolution, as it was before we changed it
            if (now)
                desk = {now->width, now->height};
            const Ps2xScreenMode m = ps2xFullscreenSize();
            own = g.fullscreenWidth > 0 && g.fullscreenHeight > 0 && desk.w > 0 && (m.w != desk.w || m.h != desk.h);
        }
        if (own)
        {
            // Fullscreen with a monitor mode change, at exactly the chosen size and the desktop's refresh rate.
            // raylib's ToggleFullscreen is used only for its bookkeeping (IsWindowFullscreen): it would enter at
            // the window's size, which Windows may already have shrunk to fit the desktop.
            if (borderless)
                ToggleBorderlessWindowed();
            const Ps2xScreenMode m = ps2xFullscreenSize();
            GLFWmonitor *mon = ps2xCurrentGlfwMonitor();
            const GLFWvidmode *desk = mon ? glfwGetVideoMode(mon) : nullptr;
            const int refresh = desk ? desk->refreshRate : -1;
            if (!IsWindowFullscreen())
                ToggleFullscreen();
            int fw = 0, fh = 0;
            ps2xFramebufferSize(fw, fh);
            GLFWwindow *win = ps2xGlfwWindow();
            if (win) // the monitor is in another mode: out of the way, and the desktop as it was, when another program comes to the front
                glfwSetWindowAttrib(win, kGlfwAutoIconify, 1);
            if (win && mon && (fw != m.w || fh != m.h || !s_fsApplied))
                glfwSetWindowMonitor(win, mon, 0, 0, m.w, m.h, refresh);
            s_fsApplied = true;
            return;
        }
        s_fsApplied = false;
        if (IsWindowFullscreen())
            ToggleFullscreen();
        if (g.displayMode != 0)
        {
            if (!borderless)
                ToggleBorderlessWindowed();
            ClearWindowState(FLAG_WINDOW_TOPMOST); // raylib pins it above all others: windows opened over the game stayed behind it
            // One row more than the screen, below its edge: a window that fits exactly is taken over by the graphics driver as if it were exclusive.
            GLFWmonitor *mon = ps2xCurrentGlfwMonitor();
            const GLFWvidmode *desk = mon ? glfwGetVideoMode(mon) : nullptr;
            static const bool exact = std::getenv("PS2X_TEST_EXACT_SCREEN") != nullptr;
            if (GLFWwindow *win = ps2xGlfwWindow(); win && desk && !exact)
                glfwSetWindowSize(win, desk->width, desk->height + 1), s_rowBelow = 1;
            return;
        }
        if (borderless)
            ToggleBorderlessWindowed();
        const int mon = GetCurrentMonitor();
        const int mw = GetMonitorWidth(mon);
        const int mh = GetMonitorHeight(mon);
        int w = g.windowWidth, h = g.windowHeight;
        if (mw > 0 && mh > 0)
        {
            // Keep the window (with its title bar) on screen.
            const float fit = std::min({1.0f, static_cast<float>(mw) / static_cast<float>(w),
                                        static_cast<float>(mh - 80) / static_cast<float>(h)});
            w = static_cast<int>(static_cast<float>(w) * fit);
            h = static_cast<int>(static_cast<float>(h) * fit);
        }
        SetWindowSize(w, h);
        if (mw > 0 && mh > 0)
        {
            const Vector2 mp = GetMonitorPosition(mon);
            SetWindowPosition(static_cast<int>(mp.x) + (mw - w) / 2, static_cast<int>(mp.y) + std::max(30, (mh - h) / 2));
        }
    }

    // Picks the image to present: the PC renderer's latest capture when it is selected and has one that is
    // recent, otherwise the emulated frame. Returns the texture and its size through the references.
    // PS2X_HOST_TIMING: PC frames taken by the last selectPresentSource call (0 = repeat, >1 = frames skipped).
    uint64_t g_ps2xHostTimingNewFrames = 0;
    char g_ps2xPaceNote[96] = ""; // PS2X_PACE_LOG

    // The size the picture filled on screen last frame: PC renderer captures are scaled down to it on the GPU.
    uint32_t s_hwOutW = 0, s_hwOutH = 0;
    bool s_hwFinished = false; // the picture shown has its glow and contrast already, laid on before the HUD (finishPicture in gs_hw_renderer.inl)

    std::chrono::steady_clock::time_point s_lastNew = std::chrono::steady_clock::now() - std::chrono::hours(1); // the PC renderer's last picture
    // The PC renderer's picture is the one on screen: the PS2's own need not be fetched. That waits for the drawing thread, 2 to 7 ms each time.
    bool pcPictureShown()
    {
        static const bool off = std::getenv("PS2X_PACE") != nullptr && std::getenv("PS2X_PACE")[0] == '0';
        return !off && s_gfx.renderer == 1 && !g_ps2xHwCompare.load(std::memory_order_relaxed) && std::chrono::steady_clock::now() - s_lastNew < std::chrono::milliseconds(300);
    }

    Texture2D &selectPresentSource(Texture2D &frameTex, uint32_t &width, uint32_t &height)
    {
        g_ps2xHostTimingNewFrames = 0;
        s_hwFinished = false;
        const Ps2xGraphicsSettings &g = s_gfx;
        g_ps2xHwRenderer.store(g.renderer, std::memory_order_relaxed);
        g_ps2xHwScale.store(g.renderScale, std::memory_order_relaxed);
        g_ps2xHwMsaa.store(g.msaa, std::memory_order_relaxed);
        g_ps2xHwTexFilter.store(g.texFilter, std::memory_order_relaxed);
        g_ps2xHwHdTextures.store(g.hdTextures != 0, std::memory_order_relaxed);
        g_ps2xHwGroundDetail.store(g.groundDetail, std::memory_order_relaxed);
        g_ps2xHwHaze.store(g.haze, std::memory_order_relaxed);
        g_ps2xHwSky.store(g.skyLight, std::memory_order_relaxed);
        g_ps2xHwClouds.store(g.clouds, std::memory_order_relaxed);
        g_ps2xHwCloudWind.store(g.cloudWind, std::memory_order_relaxed);
        g_ps2xHwAirLife.store(g.airLife, std::memory_order_relaxed);
        g_ps2xHwRocks.store(g.rocks != 0, std::memory_order_relaxed);
        g_ps2xHwBuildings.store(g.buildings != 0, std::memory_order_relaxed);
        g_ps2xHwBloom.store(g.bloom, std::memory_order_relaxed);
        g_ps2xHwContrast.store(g.contrast, std::memory_order_relaxed);
        g_ps2xHwGroundLight.store(g.groundLight, std::memory_order_relaxed);
        g_ps2xHwCloudShadows.store(g.cloudShadows, std::memory_order_relaxed);
        g_ps2xHwHudLine.store(g.hudRemaster ? g.hudLine : 0.0f, std::memory_order_relaxed);
        if (IsKeyPressed(KEY_F3))
            g_ps2xHwCompare.store(!g_ps2xHwCompare.load());

        // Copying a picture to the window takes longer than one refresh of a fast monitor, and drawing takes a different time for each. Shown as soon as
        // they were there, pictures stood on screen for 7 to 25 ms instead of 14 to 18: a stutter when buildings pass close by. So a picture is copied while
        // the one before it is still shown (s_next), and shown when its vblank was due plus a delay, always the same, that nearly every picture can keep.
        struct Shown
        {
            Texture2D tex{};
            uint32_t w = 0, h = 0;
            bool finished = false;
        };
        static Shown s_now, s_next;
        static bool s_waiting = false, s_measured = false;
        static uint64_t s_newFrames = 0;
        static int64_t s_due = 0, s_delay = 10000000;
        Texture2D &s_hwTex = s_now.tex;
        uint32_t &s_hwW = s_now.w, &s_hwH = s_now.h;
        bool &s_texFinished = s_now.finished;
        static uint64_t s_hwSerial = 0;
        static std::vector<uint8_t> s_hwPixels;
        if (g.renderer != 1 || g_ps2xHwCompare.load(std::memory_order_relaxed))
            return frameTex;
        GSHwRenderer *hw = gsHwRendererInstance();
        if (!hw)
            return frameTex;
        hw->SetOutputSize(s_hwOutW, s_hwOutH);
        uint32_t w = 0, h = 0;
        const uint64_t serialBefore = s_hwSerial;
        static const bool paceOff = std::getenv("PS2X_PACE") != nullptr && std::getenv("PS2X_PACE")[0] == '0';
        static int64_t refresh = 0;
        static int s_askAgain = 0;
        if (--s_askAgain < 0) // now and then: the window can be moved to another monitor
        {
            const int hz = s_gfx.frameRate == 1 ? 60 : GetMonitorRefreshRate(GetCurrentMonitor());
            refresh = hz > 0 ? 1000000000ll / hz : 0;
            s_askAgain = 500;
        }
        const int64_t lastSwap = g_ps2xHostSwapNs.load(std::memory_order_relaxed);
        const bool paced = !paceOff && refresh > 0 && refresh < 13000000; // at 60 Hz the vblank itself follows the monitor (EeScheduler.cpp)
        const int64_t nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (s_waiting && !s_measured)
        {
            s_measured = true; // it is there, with the refreshes that the copying cost
            const int64_t took = nowNs - s_due;
            std::snprintf(g_ps2xPaceNote, sizeof(g_ps2xPaceNote), " took %.2f delay %.2f", took / 1e6, s_delay / 1e6);
            if (took > s_delay && took < 40000000)
                s_delay = std::min<int64_t>(s_delay + (took - s_delay) / 3, 22000000);
            else if (took >= 0 && took < s_delay)
                s_delay -= std::min<int64_t>(s_delay - took, 10000);
        }
        if (s_waiting && (!paced || std::max(lastSwap, nowNs - refresh) + refresh >= s_due + s_delay || s_due - nowNs > 100000000))
        {
            std::swap(s_now, s_next);
            s_waiting = false;
            g_ps2xHostTimingNewFrames = s_newFrames;
        }
        else if (!s_waiting && hw->FetchLatest(s_hwPixels, w, h, s_hwSerial))
        {
            Texture2D &s_hwTex = s_next.tex;
            uint32_t &s_hwW = s_next.w, &s_hwH = s_next.h;
            s_newFrames = s_hwSerial - serialBefore;
            s_next.finished = hw->FetchedFinished();
            s_due = hw->FetchedDue();
            s_waiting = true;
            s_measured = false;
            if (s_hwTex.id == 0 || w != s_hwW || h != s_hwH)
            {
                if (s_hwTex.id != 0)
                    UnloadTexture(s_hwTex);
                Image img{s_hwPixels.data(), static_cast<int>(w), static_cast<int>(h), 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                s_hwTex = LoadTextureFromImage(img);
                SetTextureWrap(s_hwTex, TEXTURE_WRAP_CLAMP);
                s_hwW = w;
                s_hwH = h;
            }
            else
                UpdateTexture(s_hwTex, s_hwPixels.data());
            if (!paced)
            {
                std::swap(s_now, s_next);
                s_waiting = false;
                g_ps2xHostTimingNewFrames = s_newFrames;
            }
            s_lastNew = std::chrono::steady_clock::now();
        }
        // Pictures are being made but the GPU is behind: the last one stays. (The PS2 image is empty while the GPU draws.)
        static uint64_t s_made = 0;
        if (const uint64_t made = hw->LastCapture(); made != s_made)
        {
            s_made = made;
            s_lastNew = std::chrono::steady_clock::now();
        }
        // No PC frame for half a second (no target for the shown buffer, e.g. a movie): show the PS2 image.
        if (s_hwTex.id == 0 || std::chrono::steady_clock::now() - s_lastNew > std::chrono::milliseconds(500))
            return frameTex;
        width = s_hwW;
        height = s_hwH;
        s_hwFinished = s_texFinished;
        return s_hwTex;
    }

    // Draws the latest game frame into the current (window) target with every graphics setting applied.
    void presentGameFrame(Texture2D &frameTex, uint32_t presentWidth, uint32_t presentHeight)
    {
        Ps2xGraphicsSettings &g = s_gfx;
        {
            // Automated test: PS2X_ASPECT_AT_MS=<ms>:<aspect> switches the aspect setting once, as the menu would
            // (not saved).
            static const char *at = std::getenv("PS2X_ASPECT_AT_MS");
            static const auto t0 = std::chrono::steady_clock::now();
            static bool done = false;
            if (at && !done && std::chrono::steady_clock::now() - t0 >= std::chrono::milliseconds(std::atoll(at)))
            {
                const char *c = std::strchr(at, ':');
                g.aspect = c ? std::atoi(c + 1) : 1;
                done = true;
                std::fprintf(stderr, "[test] aspect -> %d\n", g.aspect);
            }
        }
        g_ps2xWidescreenWanted.store(g.aspect == 1, std::memory_order_relaxed);

        if (s_gfxApplyWindow)
        {
            s_gfxApplyWindow = false;
            applyWindowSettings();
        }
        if (IsKeyPressed(KEY_F11))
        {
            // Windowed <-> the fullscreen kind used last (borderless unless fullscreen was chosen).
            static int lastFullscreen = 1;
            if (g.displayMode != 0)
            {
                lastFullscreen = g.displayMode;
                g.displayMode = 0;
            }
            else
                g.displayMode = lastFullscreen;
            applyWindowSettings();
            ps2xGraphicsSave();
        }
        if (!s_present.shadersTried)
            loadPresentShaders();

        const int srcW = static_cast<int>(std::max<uint32_t>(1u, presentWidth));
        const int srcH = static_cast<int>(std::max<uint32_t>(1u, presentHeight));
        int fbW = 0, fbH = 0;
        ps2xFramebufferSize(fbW, fbH);
        const float sw = static_cast<float>(fbW);
        const float sh = static_cast<float>(fbH);

        float aspect = 4.0f / 3.0f;
        if (g.aspect == 1 && (g_ps2xHwRenderer.load(std::memory_order_relaxed) == 1 || g_ps2xWidescreenActive.load(std::memory_order_relaxed)))
            aspect = 16.0f / 9.0f;
        else if (g.aspect == 2)
            aspect = sw / std::max(1.0f, sh);
        else if (g.aspect == 3)
            aspect = static_cast<float>(srcW) / static_cast<float>(srcH);

        float dstH = std::min(sh, sw / aspect);
        if (g.integerScale && dstH >= static_cast<float>(srcH))
            dstH = std::floor(dstH / static_cast<float>(srcH)) * static_cast<float>(srcH);
        const float dstW = std::min(sw, dstH * aspect);
        const Rectangle dst{(sw - dstW) * 0.5f, (sh - dstH) * 0.5f, dstW, dstH};
        s_hwOutW = static_cast<uint32_t>(std::lround(dstW));
        s_hwOutH = static_cast<uint32_t>(std::lround(dstH));

        PresentState &p = s_present;
        if (!p.shadersOk)
        {
            SetTextureFilter(frameTex, g.upscaler == 0 ? TEXTURE_FILTER_POINT : TEXTURE_FILTER_BILINEAR);
            DrawTexturePro(frameTex, Rectangle{0, 0, static_cast<float>(srcW), static_cast<float>(srcH)}, dst,
                           Vector2{0, 0}, 0.0f, WHITE);
            PS2X_OPTIONS_OVERLAY(frameTex, srcW, srcH, dst);
            return;
        }

        ensureRenderTargets(srcW, srcH);
        const Rectangle full{0, 0, static_cast<float>(srcW), static_cast<float>(srcH)};
        const Rectangle flipped{0, 0, static_cast<float>(srcW), -static_cast<float>(srcH)};
        const float texel[2] = {1.0f / static_cast<float>(srcW), 1.0f / static_cast<float>(srcH)};

        // 1. Copy the visible part of the frame into a texture of exactly that size.
        SetTextureFilter(frameTex, TEXTURE_FILTER_POINT);
        BeginTextureMode(p.rtSrc);
        DrawTexturePro(frameTex, full, full, Vector2{0, 0}, 0.0f, WHITE);
        PS2X_OPTIONS_OVERLAY(frameTex, srcW, srcH, full); // in-game graphics page: graded and scaled like the game's menus
        EndTextureMode();
        RenderTexture2D *cur = &p.rtSrc;

        // 2. FXAA.
        if (g.fxaa)
        {
            BeginTextureMode(p.rtA);
            BeginShaderMode(p.fxaa);
            SetShaderValue(p.fxaa, p.fxaaTexel, texel, SHADER_UNIFORM_VEC2);
            DrawTextureRec(cur->texture, flipped, Vector2{0, 0}, WHITE);
            EndShaderMode();
            EndTextureMode();
            cur = &p.rtA;
        }

        // 3. Sharpen, bloom, colour.
        const float bloom = s_hwFinished ? 0.0f : g.bloom, contrast = s_hwFinished ? 1.0f : g.contrast; // never twice
        const bool colourIdentity = g.brightness == 0.0f && contrast == 1.0f && g.saturation == 1.0f && g.gamma == 1.0f;
        if (g.sharpen > 0.0f || bloom > 0.0f || !colourIdentity)
        {
            RenderTexture2D *out = (cur == &p.rtA) ? &p.rtB : &p.rtA;
            BeginTextureMode(*out);
            BeginShaderMode(p.enhance);
            SetShaderValue(p.enhance, p.enTexel, texel, SHADER_UNIFORM_VEC2);
            SetShaderValue(p.enhance, p.enSharpen, &g.sharpen, SHADER_UNIFORM_FLOAT);
            SetShaderValue(p.enhance, p.enBloom, &bloom, SHADER_UNIFORM_FLOAT);
            SetShaderValue(p.enhance, p.enBright, &g.brightness, SHADER_UNIFORM_FLOAT);
            SetShaderValue(p.enhance, p.enContrast, &contrast, SHADER_UNIFORM_FLOAT);
            SetShaderValue(p.enhance, p.enSat, &g.saturation, SHADER_UNIFORM_FLOAT);
            SetShaderValue(p.enhance, p.enGamma, &g.gamma, SHADER_UNIFORM_FLOAT);
            DrawTextureRec(cur->texture, flipped, Vector2{0, 0}, WHITE);
            EndShaderMode();
            EndTextureMode();
            cur = out;
        }

        // 4. Scale to the window.
        const float srcSize[2] = {static_cast<float>(srcW), static_cast<float>(srcH)};
        const float pixelScale = dstH / static_cast<float>(srcH);
        BeginShaderMode(p.upscale);
        SetShaderValue(p.upscale, p.upSrcSize, srcSize, SHADER_UNIFORM_VEC2);
        SetShaderValue(p.upscale, p.upMode, &g.upscaler, SHADER_UNIFORM_INT);
        SetShaderValue(p.upscale, p.upPixelScale, &pixelScale, SHADER_UNIFORM_FLOAT);
        SetShaderValue(p.upscale, p.upScan, &g.scanlines, SHADER_UNIFORM_FLOAT);
        SetShaderValue(p.upscale, p.upVig, &g.vignette, SHADER_UNIFORM_FLOAT);
        DrawTexturePro(cur->texture, flipped, dst, Vector2{0, 0}, 0.0f, WHITE);
        EndShaderMode();
    }
}

Ps2xGraphicsSettings &ps2xGraphics()
{
    return s_gfx;
}

Ps2xScreenMode ps2xFullscreenSize()
{
    const Ps2xGraphicsSettings &g = s_gfx;
    for (const Ps2xScreenMode &m : ps2xScreenModes()) // one this monitor does not have (settings from another computer): its own instead
        if (m.w == g.fullscreenWidth && m.h == g.fullscreenHeight)
            return m;
    const int mon = GetCurrentMonitor();
    return {GetMonitorWidth(mon), GetMonitorHeight(mon)};
}

const Ps2xGraphicsSettings &ps2xGraphicsDefaults()
{
    static const Ps2xGraphicsSettings defaults{};
    return defaults;
}

void ps2xGraphicsApplyWindow()
{
    s_gfxApplyWindow = true;
}

bool ps2xGraphicsSave()
{
    const Ps2xGraphicsSettings &g = s_gfx;
    std::ostringstream out;
    out << "# Lethal Skies PC graphics settings (in game: options > setup > Living Lethal Skies Options). Delete this file to restore the defaults.\n";
    iniField(out, "displayMode", g.displayMode);
    iniField(out, "windowWidth", g.windowWidth);
    iniField(out, "windowHeight", g.windowHeight);
    iniField(out, "fullscreenWidth", g.fullscreenWidth);
    iniField(out, "fullscreenHeight", g.fullscreenHeight);
    iniField(out, "vsync", g.vsync ? 1 : 0);
    iniField(out, "frameRate", g.frameRate);
    iniField(out, "fpsCounter", g.fpsCounter ? 1 : 0);
    iniField(out, "flightModel", g.flightModel);
    iniField(out, "controls", g.controls);
    iniField(out, "buttons", g.buttons);
    for (int a = 0; a < kActCount; ++a)
        out << "key." << kPs2xActionInfo[a].key << '=' << g.keys[a][0] << ',' << g.keys[a][1] << '\n';
    iniField(out, "arcHighG", g.arcade.highG);
    iniField(out, "arcHighGLoss", g.arcade.highGLoss);
    iniField(out, "arcHighGEase", g.arcade.highGEase);
    iniField(out, "arcPull", g.arcade.pull);
    iniField(out, "arcNoseFollow", g.arcade.noseFollow);
    iniField(out, "arcRoll", g.arcade.roll);
    iniField(out, "arcRudder", g.arcade.rudder);
    iniField(out, "arcYawLoss", g.arcade.yawLoss);
    iniField(out, "arcYawSmooth", g.arcade.yawSmooth);
    iniField(out, "arcFineAim", g.arcade.fineAim);
    iniField(out, "arcLevel", g.arcade.level);
    iniField(out, "arcHeat", g.arcade.heat);
    iniField(out, "arcFuel", g.arcade.fuel);
    iniField(out, "arcCamSpeed", g.arcade.camSpeed);
    iniField(out, "arcFrontCone", g.arcade.frontCone);
    iniField(out, "arcLockTime", g.arcade.lockTime);
    iniField(out, "arcHitSize", g.arcade.hitSize);
    iniField(out, "arcHullDamage", g.arcade.hullDamage);
    iniField(out, "arcGunSkill", g.arcade.gunSkill);
    iniField(out, "arcHitBend", g.arcade.hitBend);
    iniField(out, "arcDebris", g.arcade.debris ? 1.0f : 0.0f);
    iniField(out, "arcCrash", g.arcade.crash ? 1.0f : 0.0f);
    iniField(out, "arcJetSound", g.arcade.jetSound);
    iniField(out, "arcVapour", g.arcade.vapour);
    iniField(out, "arcStormWind", g.arcade.stormWind);
    iniField(out, "aspect", g.aspect);
    iniField(out, "integerScale", g.integerScale ? 1 : 0);
    iniField(out, "upscaler", g.upscaler);
    iniField(out, "fxaa", g.fxaa ? 1 : 0);
    iniField(out, "sharpen", g.sharpen);
    iniField(out, "bloom", g.bloom);
    iniField(out, "brightness", g.brightness);
    iniField(out, "contrast", g.contrast);
    iniField(out, "saturation", g.saturation);
    iniField(out, "gamma", g.gamma);
    iniField(out, "scanlines", g.scanlines);
    iniField(out, "vignette", g.vignette);
    iniField(out, "renderer", g.renderer);
    iniField(out, "renderScale", g.renderScale);
    iniField(out, "msaa", g.msaa);
    iniField(out, "texFilter", g.texFilter);
    iniField(out, "hudRemaster", g.hudRemaster);
    iniField(out, "hudLine", g.hudLine);
    iniField(out, "hdTextures", g.hdTextures);
    iniField(out, "groundDetail", g.groundDetail);
    iniField(out, "haze", g.haze);
    iniField(out, "groundLight", g.groundLight);
    iniField(out, "skyLight", g.skyLight);
    iniField(out, "clouds", g.clouds);
    iniField(out, "cloudWind", g.cloudWind);
    iniField(out, "airLife", g.airLife);
    iniField(out, "rocks", g.rocks);
    iniField(out, "buildings", g.buildings);
    iniField(out, "cloudShadows", g.cloudShadows);
    std::ofstream file(kGraphicsIni, std::ios::trunc);
    if (!file)
        return false;
    file << out.str();
    return static_cast<bool>(file);
}
