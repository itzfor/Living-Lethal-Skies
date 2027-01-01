// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Living Skies: the look of each mission: its sun, the colours of sky, haze, light and clouds, the wind, what blows over the ground,
// water. One file a mission, textures/remaster/looks/mission<NN>.txt, lines "name = numbers" ('#': notes); what it does not name is as in
// mission 2, whose numbers stand here. A mission without a file (but 2) keeps the game's own look. Colours are 0..1.
// Included by gs_hw_renderer.inl before gs_hw_clouds.inl.

struct Look
{
    // Sent to all shaders as it is: cbuffer Look in kLookShape. Four numbers each.
    float skyTop[4] = {0.27f, 0.44f, 0.67f, 1100.0f};      // blue overhead, seen from the ground; metres up to where a third of the dust is left
    float skyTopHigh[4] = {0.15f, 0.30f, 0.56f, 2.6f};     // the same from 9000 m; how soon it is reached above the horizon
    float skyLow[4] = {0.62f, 0.715f, 0.80f, 70000.0f};    // above the horizon; metres of clean air to where a third is seen
    float skyLowHigh[4] = {0.55f, 0.68f, 0.80f, 0.75f};    // the same from 9000 m; how much of the haze's colour lies below the horizon
    float haze[4] = {0.735f, 0.695f, 0.635f, 0.97f};       // the haze's colour; its brightness below the horizon
    float hazeSun[4] = {0.86f, 0.79f, 0.69f, 1.0f};        // the same toward the sun; strength of the haze (times the user's)
    float glow[4] = {1.0f, 0.88f, 0.68f, 0.05f};           // light round the sun: colour, how strong the wide part
    float glowNear[4] = {0.07f, 90.0f, 14.0f, 0.04f};      // how strong the narrow one, how narrow, the wide one's; on the haze before land and planes
    float sunLight[4] = {0.565f, 0.545f, 0.51f, 1.0f};     // on the ground; from this brightness on (0..1) the whites of planes and buildings are bent (1: cut off, as on the console)
    float shade[4] = {0.435f, 0.455f, 0.49f, 0.70f};       // light from the sky there; how much of the sun a cloud's shadow takes
    float objSun[4] = {0.62f, 0.59f, 0.54f, 1.0f};         // the same on rocks and models
    float objShade[4] = {0.40f, 0.43f, 0.48f, 1.0f};
    float objBelow[4] = {0.16f, 0.11f, 0.075f, 1.0f};      // from the ground below
    float gradeShade[4] = {0.97f, 1.01f, 1.08f, 0.34f};    // on the game's planes and buildings: times this in the shade, from this light on
    float gradeSun[4] = {1.20f, 1.17f, 1.10f, 0.80f};      // in the sun, from this light on
    float wind[4] = {0.919f, 0.394f, 1.0f, 1.0f};          // which way it blows on the map; strength of what blows over the ground; of the sheets of dust seen from above
    float drift[4] = {0.8314f, 0.6745f, 0.5020f, 0.0f};    // the colour of that; -
    float cloudSun[4] = {1.42f, 1.34f, 1.22f, 0.93f};      // light in the clouds; the brightest they get
    float cloudHigh[4] = {0.66f, 0.75f, 0.90f, 1.0f};      // from the sky, high up; low down
    float cloudLow[4] = {0.66f, 0.70f, 0.78f, 1.0f};
    float cloudBelow[4] = {0.27f, 0.205f, 0.135f, 1.0f};   // from the ground
    float ice[4] = {0.93f, 0.96f, 1.0f, 1.0f};             // the thin clouds at 10 km; how many
    float beam[4] = {0.47f, 0.475f, 0.50f, 0.42f};         // shadows of clouds in the air: colour, strength
    float beamSun[4] = {0.60f, 0.56f, 0.50f, 0.24f};       // toward the sun; strength of the shafts between them
    float shaft[4] = {1.0f, 0.88f, 0.66f, 1.0f};
    float wispLow[4] = {0.84f, 0.76f, 0.65f, 0.17f};       // shreds that rush past, low down; strength
    float wispCloud[4] = {0.93f, 0.945f, 0.96f, 0.55f};    // near clouds; strength of the low ones
    float ground[4] = {1.0f, 0.0f, 0.0f, 0.0f};            // detail: 1 desert, 2 green and earth, 3 snow and rock, 4 burnt earth; how much of a sheen wet ground has; frost -; how much the darkest of the land is lifted (0..1)
    float sea[4] = {0.020f, 0.060f, 0.085f, 0.0f};         // the water's own colour; strength of our water, 0 = none
    float seaShallow[4] = {0.10f, 0.30f, 0.32f, 1.0f};     // where the picture of the ground is pale; how much of that picture is kept
    float waves[4] = {1.0f, 1.0f, 1.0f, 1.0f};             // how high; white caps; sun's glitter; how much sky it mirrors
    float stone[4] = {0.545f, 0.395f, 0.300f, 1.0f};       // what lies on our rocks; how much
    float toSun[4] = {0.4866f, 0.6444f, 0.5900f, 0.0f};    // made from sun[] below; the fourth is "gloss": how much of the sky the planes' skin and canopies mirror, 0 = none
    float night[4] = {0.0f, 0.0f, 0.0f, 0.0f};             // stars; northern lights; flashes of lightning in the clouds; in the sky between them
    // PLANE LIGHT: how a plane whose surface is known (textures/remaster/surface) is lit, instead of the game's one flat light: planeLight() in
    // gs_hw_renderer.inl. All its numbers, with what they do, are in textures/remaster/looks/plane.txt, which is read again when it is saved.
    float planeSky[4] = {0.50f, 0.49f, 0.55f, 0.8f};       // light from above: colour, strength
    float planeGround[4] = {0.40f, 0.36f, 0.34f, 0.35f};   // from below
    float planeSun[4] = {1.0f, 0.72f, 0.42f, 0.5f};        // from the sun
    float planeRim[4] = {1.0f, 0.68f, 0.36f, 0.5f};        // along the edges that stand before the bright horizon
    float planeHorizon[4] = {1.0f, 0.66f, 0.34f, 0.8f};    // the bright horizon under the sun, as the skin mirrors it
    float planeMaps[4] = {1.0f, 1.0f, 1.0f, 1.0f};         // times what its maps say: normalStrength, roughnessScale, metallicScale; envReflectionStrength
    float planeShape[4] = {3.5f, 1.0f, 0.0f, 0.0f};        // how narrow the rim is; gleam of the sun; how dull planes without maps are (0: they keep the earlier light); the giant enemies
    float planeGlass[4] = {0.10f, 0.12f, 0.13f, 0.55f};    // canopy: tint; how much of it hides what is inside
    float planeFinish[4] = {0.0f, 1.0f, 0.70f, 0.15f};     // on (0..1); exposure; from this brightness on bent instead of cut off; the game's own light that stays (lightning)
    float planePaint[4] = {1.0f, 1.0f, 1.0f, 1.0f};       // its own picture: contrast between grey paint and markings (1 = as painted); strength of its colours; rimStrength; mirrorColour
    float earth[4] = {0.0f, 0.0f, 0.0f, 0.0f};            // the ground's own colour round our buildings: the dust on their walls, the worn strip before them, the drifts; how much, 0 = none
    float mirrorLand[4] = {0.0f, 0.0f, 0.0f, 0.0f};       // land or sea as planes and windows mirror it; 1 = this, 0 = the colour of stone
    float giantLight[4] = {0.0f, 1.0f, 1.0f, 0.0f};       // giant enemies keep the game's light; their maps shape it (giantLight()): how much; relief; what bare metal mirrors; light in the darkest shade
    // The game's own fog on its land, measured (PS2X_FOG_LOG, living_skies/looks/fog.py): how much is still seen every 300 m ahead, 0..9300 m. What is ours fades by it too.
    float fog[32] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 0.99f, 0.943f, 0.881f, 0.811f, 0.739f, 0.669f, 0.601f, 0.537f, 0.476f, 0.419f, 0.365f, 0.315f, 0.268f, 0.223f, 0.182f, 0.142f, 0.106f, 0.0716f, 0.0394f, 0, 0, 0, 0};
    // Not for the shaders.
    float sun[3] = {0.4866f, -0.6444f, -0.5900f};          // where the game's picture of the sun stands (measured), in the game's axes
    float clouds[4] = {0.0f, 1.0f, 36.0f, 0.0f};           // kind (0 fair, 1 storm, 2 overcast, 3 torn low ones); amount (times the user's); wind, m/s; devils + 1 = how many
    float devils[1] = {1.0f};                              // dust devils: 0 none
    float lifted[1] = {1.0f};                              // shreds, beams (airLife) times this
    float things[1] = {0.0f};                              // whose rocks and buildings stand here (missions that share a map), 0 = its own
    float water[1] = {0.0f};                               // where there is water: file looks/water<NN>.bin (living_skies/looks/water.py), 0 nowhere, -1 everywhere
    // The whole 3D view before the HUD (looks/picture.txt, gs_hw_finish.inl): on, glow, from this brightness on, -.
    float picture[4] = {0.0f, 0.08f, 0.75f, 0.0f};
    float pictureTone[4] = {0.5f, 1.0f, 1.15f, 0.03f};     // how much of the film curve; exposure; what becomes white; what becomes black
    int mission = 0;
};
constexpr size_t kLookVectors = 55u;
static_assert(offsetof(Look, fog) == (kLookVectors - 8u) * 16u && offsetof(Look, sun) == kLookVectors * 16u); // fog is the last the shaders get

const char kLookShape[] = R"HLSL(
cbuffer Look : register(b3)
{
    float4 lSkyTop, lSkyTopHigh, lSkyLow, lSkyLowHigh, lHaze, lHazeSun, lGlow, lGlowNear, lSunLight, lShade, lObjSun, lObjShade, lObjBelow, lGradeShade, lGradeSun,
        lWind, lDrift, lCloudSun, lCloudHigh, lCloudLow, lCloudBelow, lIce, lBeam, lBeamSun, lShaft, lWispLow, lWispCloud, lGround, lSea, lSeaShallow, lWaves, lStone, lToSun, lNight,
        lPlaneSky, lPlaneGround, lPlaneSun, lPlaneRim, lPlaneHorizon, lPlaneMaps, lPlaneShape, lPlaneGlass, lPlaneFinish, lPlanePaint, lEarth, lMirrorLand, lGiantLight;
    float4 lFogAt[8];
};
// How much the game's own fog leaves of something so many metres ahead; ours: how much of the sky is ours. As over the land (psMain in gs_hw_renderer.inl).
float gameFog(float ahead, float ours)
{
    float at = clamp(ahead / 300.0, 0.0, 30.99);
    uint k = (uint)at;
    float clear = lerp(lFogAt[k / 4][k % 4], lFogAt[(k + 1) / 4][(k + 1) % 4], frac(at));
    return lerp(clear, 1.0 - pow(1.0 - clear, 2.2), ours);
}
)HLSL";

struct LookName
{
    const char *name;
    size_t at, count;
};
#define LOOK_NAME(x) {#x, offsetof(Look, x), sizeof(Look::x) / sizeof(float)}
const LookName kLookNames[] = {
    LOOK_NAME(skyTop), LOOK_NAME(skyTopHigh), LOOK_NAME(skyLow), LOOK_NAME(skyLowHigh), LOOK_NAME(haze), LOOK_NAME(hazeSun), LOOK_NAME(glow), LOOK_NAME(glowNear), LOOK_NAME(sunLight),
    LOOK_NAME(shade), LOOK_NAME(objSun), LOOK_NAME(objShade), LOOK_NAME(objBelow), LOOK_NAME(gradeShade), LOOK_NAME(gradeSun), LOOK_NAME(wind), LOOK_NAME(drift), LOOK_NAME(cloudSun),
    LOOK_NAME(cloudHigh), LOOK_NAME(cloudLow), LOOK_NAME(cloudBelow), LOOK_NAME(ice), LOOK_NAME(beam), LOOK_NAME(beamSun), LOOK_NAME(shaft), LOOK_NAME(wispLow), LOOK_NAME(wispCloud),
    LOOK_NAME(ground), LOOK_NAME(sea), LOOK_NAME(seaShallow), LOOK_NAME(waves), LOOK_NAME(stone), LOOK_NAME(night), LOOK_NAME(planeSky), LOOK_NAME(planeGround), LOOK_NAME(planeSun), LOOK_NAME(planeRim), LOOK_NAME(planeHorizon), {"normalStrength", offsetof(Look, planeMaps), 1u}, {"roughnessScale", offsetof(Look, planeMaps) + 4u, 1u}, {"metallicScale", offsetof(Look, planeMaps) + 8u, 1u},
    {"envReflectionStrength", offsetof(Look, planeMaps) + 12u, 1u}, {"rimStrength", offsetof(Look, planePaint) + 8u, 1u}, {"mirrorColour", offsetof(Look, planePaint) + 12u, 1u},
    LOOK_NAME(planeShape), LOOK_NAME(planeGlass), LOOK_NAME(planeFinish), LOOK_NAME(planePaint), LOOK_NAME(earth), LOOK_NAME(mirrorLand), LOOK_NAME(giantLight), {"gloss", offsetof(Look, toSun) + 12u, 1u}, LOOK_NAME(fog), LOOK_NAME(sun), LOOK_NAME(clouds), LOOK_NAME(devils), LOOK_NAME(lifted), LOOK_NAME(things), LOOK_NAME(water),
    {"pictureOn", offsetof(Look, picture), 1u}, {"pictureBloom", offsetof(Look, picture) + 4u, 1u}, {"pictureThreshold", offsetof(Look, picture) + 8u, 1u}, {"pictureCurve", offsetof(Look, pictureTone), 1u},
    {"pictureExposure", offsetof(Look, pictureTone) + 4u, 1u}, {"pictureWhite", offsetof(Look, pictureTone) + 8u, 1u}, {"pictureBlack", offsetof(Look, pictureTone) + 12u, 1u}};
#undef LOOK_NAME

// One line; what it leaves out at the end stays.
inline void lookLine(Look &look, std::string line)
{
    if (const size_t note = line.find('#'); note != std::string::npos)
        line.resize(note);
    const size_t eq = line.find('=');
    if (eq == std::string::npos)
        return;
    std::string name = line.substr(0, eq);
    name.erase(std::remove_if(name.begin(), name.end(), [](char c) { return c == ' ' || c == '\t'; }), name.end());
    for (const LookName &n : kLookNames)
        if (name == n.name)
        {
            std::istringstream in(line.substr(eq + 1u));
            float *const to = reinterpret_cast<float *>(reinterpret_cast<char *>(&look) + n.at);
            for (size_t k = 0; k < n.count && in >> to[k]; ++k)
                ;
            look.toSun[0] = look.sun[0], look.toSun[1] = -look.sun[1], look.toSun[2] = -look.sun[2];
            return;
        }
    std::fprintf(stderr, "[look] unknown: %s\n", name.c_str());
}

// looks/plane.txt and looks/picture.txt: lines for all missions, and after "[mission 19]" for that one only.
inline const std::string kPlaneLight = ps2x_places::art("looks/plane.txt"), kPicture = ps2x_places::art("looks/picture.txt");
inline void loadShared(const std::string &file, Look &look)
{
    std::ifstream in(file);
    int only = 0;
    for (std::string line; std::getline(in, line);)
        if (std::sscanf(line.c_str(), " [mission %d]", &only) != 1 && (only == 0 || only == look.mission))
            lookLine(look, line);
}

// False: that mission has none yet.
inline bool loadLook(int mission, Look &look)
{
    look = Look{};
    look.mission = mission;
    char name[80];
    std::snprintf(name, sizeof(name), "looks/mission%02d.txt", mission);
    std::ifstream in(ps2x_places::art(name));
    if (!in)
        return mission == 2;
    for (std::string line; std::getline(in, line);)
        lookLine(look, line);
    loadShared(kPlaneLight, look);
    loadShared(kPicture, look);
    return true;
}

// For tests: lines while the game runs (ps2_remote.inl).
std::mutex s_lookMutex;
std::vector<std::string> s_lookLines;

// How much of each place of the map is water, 0..255: runs of three bytes, the value and how many follow (16 bits).
inline std::vector<uint8_t> loadWater(int number, uint32_t side)
{
    std::vector<uint8_t> out;
    if (number <= 0)
        return out;
    char name[80];
    std::snprintf(name, sizeof(name), "looks/water%02d.bin", number);
    if (FILE *f = std::fopen(ps2x_places::art(name).c_str(), "rb"))
    {
        uint8_t run[3];
        while (std::fread(run, 1, 3, f) == 3)
            out.insert(out.end(), run[1] | run[2] << 8, run[0]);
        std::fclose(f);
    }
    if (out.size() != static_cast<size_t>(side) * side)
    {
        std::fprintf(stderr, "[look] %s does not add up: no water\n", name);
        out.assign(static_cast<size_t>(side) * side, 0u);
    }
    return out;
}
