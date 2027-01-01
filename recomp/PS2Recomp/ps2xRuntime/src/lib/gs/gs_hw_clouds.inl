// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Clouds for the PC renderer: cumulus of many sizes and heights, a deck of small puffs above them and thin ice clouds high up.
// They belong to the mission's world, drift with the wind, change their shape, can be flown through and hide what is behind them.
// Each pixel of a smaller picture is marched through; the pattern of that is evened out (psBlend); then it is
// laid over the game's picture (psPut). The ground shader takes the shadows from the same clouds (kCloudShape).
// Included by gs_hw_renderer.inl.
//
// Axes here: x and z in metres over the map (tile * 512; z is the map's downward direction), y up.

constexpr uint32_t kCloudWide = 512u, kCloudTall = 96u, kCloudNoise = 128u, kCloudFolds = 32u;

// Shared by the clouds and the ground. body: makeCloudBodies(). wind: xy drift in metres, z drift of the shapes' change, w amount 0..1.
const char kCloudShape[] = R"HLSL(
static const float kCloudLow = 1300.0, kCloudHigh = 8980.0; // as in makeCloudBodies
// Metres to the nearest cloud's skin, without billows; less than 0 inside.
float cloudSkin(Texture3D body, SamplerState wrap, float3 p, float4 wind)
{
    float h = (p.y - kCloudLow) / (kCloudHigh - kCloudLow);
    float2 q = (p.xz + wind.xy) / 32768.0;
    return body.SampleLevel(wrap, float3(q.x, clamp(h, 0.008, 0.992), q.y), 0).r * 1200.0 - 400.0 + lerp(330.0, -70.0, wind.w);
}
// The air over a desert: dust, thick over the ground and thin higher up, under a blue sky. dust: how much per metre at the ground.
#define kDustScale lSkyTop.w
// What lies between the eye and something so many metres away. up: how steeply one looks, -1..1.
float dustAlong(float height, float up, float metres, float dust)
{
    float k = clamp(metres * up / kDustScale, -9.0, 60.0);
    return dust * exp(-max(height, 0.0) / kDustScale) * metres * (abs(k) < 1e-3 ? 1.0 : (1.0 - exp(-k)) / k) + metres / lSkyLow.w;
}
// The sky's colour, 0..1; also what the ground fades into. toSun: 1 = straight into the sun. layers: how much dust just there, 1 = the mean.
float3 skyColour(float up, float toSun, float height, float dust, float layers)
{
    float high = saturate(height / 9000.0), sunny = saturate(toSun * 0.5 + 0.5);
    float3 top = lerp(lSkyTop.rgb, lSkyTopHigh.rgb, high);
    float3 low = lerp(lSkyLow.rgb, lSkyLowHigh.rgb, high);
    float3 sand = lerp(lHaze.rgb, lHazeSun.rgb, sunny * sunny);
    float3 sky = lerp(low, top, 1.0 - exp(-max(up, 0.0) * lSkyTopHigh.w));
    sky = lerp(sky, sand * lHaze.w, lSkyLowHigh.w * smoothstep(0.03, -0.16, up)); // below the horizon, where the game draws no more land
    float above = exp(-max(height, 0.0) / kDustScale);
    float thick = dust * kDustScale * layers * lerp(1.0 - above, above, smoothstep(-0.12, 0.12, up)) / sqrt(up * up + 0.006);
    sky = lerp(sky, sand, 1.0 - exp(-thick));
    float glow = lGlow.w * pow(sunny, lGlowNear.z) + lGlowNear.x * pow(sunny, lGlowNear.y);
    return min(sky + lGlow.rgb * glow, 1.0);
}
// What a mirror at a place on the map (metres, y up) sees that way: the sky with the clouds that really hang there, and the land under the horizon.
// blur: 0 glass .. 1 dull paint. Clouds only where the look has "gloss".
float3 skyMirror(Texture3D body, SamplerState wrap, float4 wind, float3 from, float3 d, float dust, float blur)
{
    float3 sky = skyColour(max(d.y, 0.015) + blur * 0.05, dot(d, lToSun.xyz), 300.0, dust, 1.0);
    if (lToSun.w > 0.0 && d.y > 0.02)
    {
        float cover = 0.0;
        [unroll] for (int s = 0; s < 4; ++s)
        {
            float t = max(1900.0 + 450.0 * s - from.y, 0.0) / max(d.y, 0.05);
            cover += saturate((-cloudSkin(body, wrap, from + d * t, wind) - 20.0) / lerp(180.0, 420.0, blur));
        }
        float sunny = saturate(dot(d, lToSun.xyz));
        float3 under = lerp(lCloudLow.rgb, lCloudHigh.rgb, 0.35) * 0.92 + lCloudSun.rgb * 0.35 * pow(sunny, 6.0);
        sky = lerp(sky, under, (1.0 - exp(-cover * 1.7)) * smoothstep(0.02, 0.22, d.y) * lerp(0.95, 0.6, blur));
    }
    float3 land = lerp(lStone.rgb, lMirrorLand.rgb, lMirrorLand.w) * (lSunLight.rgb * 0.55 + lShade.rgb);
    land = lerp(land, sky, 0.55 * smoothstep(-0.35, 0.0, d.y)); // hazy toward the horizon
    float edge = lerp(0.025, 0.55, blur);
    return lerp(land, sky, smoothstep(-edge, edge, d.y));
}
)HLSL";
// The two shaders that use it have this line where it goes.
inline std::string withCloudShape(const char *shader)
{
    std::string s = shader;
    const std::string mark = "// CLOUD SHAPE\n";
    s.replace(s.find(mark), mark.size(), std::string(kLookShape) + kCloudShape);
    return s;
}

const char kCloudShader[] = R"HLSL(
cbuffer Clouds : register(b0)
{
    float4 gRight, gDown, gAhead;  // the camera's axes; w: 1 / pixels for a slope of 1 across, 1 / the same down, -
    float4 gEye;                   // w: how sunny
    float4 gToSun;
    float4 gMiddle;                // xy: middle of the view, zw: 1 / size of the view
    float4 gZ;                     // stored depth = (x + y / distance) / 2^32; z: haze per metre; w: how much of the sky is ours
    float4 gHaze;                  // x: seconds; y: strength of beams, wisps and dust devils; w: dust per metre at the ground
    float4 gSmall;                 // xy: size of the small picture, zw: 1 / size
    float4 gWind;                  // see cloudShape
    float4 gDevil[8];              // foot x, y, z; height
    float4 gDevilLook[8];          // x: how thick 0..1; y: its own number 0..1
};
#ifdef MANY
Texture2DMS<float> gDepth : register(t0);
float depthAt(int2 p) { return gDepth.Load(p, 0); }
#else
Texture2D<float> gDepth : register(t0);
float depthAt(int2 p) { return gDepth.Load(int3(p, 0)); }
#endif
Texture3D gBody : register(t1);
Texture3D gNoise : register(t2);
Texture2D gCloud : register(t3);
Texture2D<float4> gFar : register(t4);
Texture3D gFolds : register(t5);
SamplerState gWrap : register(s0);
// CLOUD SHAPE
float4 vsMain(uint id : SV_VertexID) : SV_Position
{
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? -3.0 : 1.0, 0.0, 1.0);
}
static const float kFar = 60000.0;
float metres(float stored)
{
    if (stored * 4294967296.0 < 8.0)
        return kFar; // nothing there but sky; by the scale it would be 24.6 km away
    float q = (stored * 4294967296.0 - gZ.x) / gZ.y;
    return q < 1.0 / 40000.0 ? kFar : 1.0 / q;
}
static const float kBillow = 230.0, kFold = 75.0; // how far they stand out from the skin, metres
// Density 0..1. skin: from cloudSkin; away: distance from the eye, for the noise's mipmaps.
float density(float3 p, float skin, float away)
{
    if (skin > kBillow + kFold)
        return 0.0;
    float3 at = float3(p.x + gWind.x, p.y - gWind.z, p.z + gWind.y);
    float big = gNoise.SampleLevel(gWrap, at / 2340.0, max(log2(away / 15000.0), 0.0)).r;
    float d = skin + (0.62 - big) * kBillow * 1.6 + 30.0;
    if (d > kFold)
        return 0.0;
    at.y -= gWind.z * 1.5;
    float3 f = gFolds.SampleLevel(gWrap, at / 455.0 + big * 0.22, max(log2(away / 11000.0), 0.0)).rgb;
    d += (0.55 - (f.r * 0.55 + f.g * 0.29 + f.b * 0.16)) * kFold * 2.4;
    return saturate(-d / 85.0);
}
float hg(float c, float g)
{
    return (1.0 - g * g) / pow(abs(1.0 + g * g - 2.0 * g * c), 1.5);
}
)HLSL" R"HLSL( // (the compiler takes no longer pieces)
// Light beams: in the dusty air under the clouds their shadows and the sun between them can be seen.
void beams(float3 dir, float end, float toSun, float jitter, inout float3 light, inout float seen)
{
    // They fade out before the game's land ends: beyond it they would lie on the empty air only and cut the last hills out.
    static const float kLast = 9000.0;
    float from = 0.0, to = min(end, kLast);
    if (gEye.y > 2500.0)
        from = dir.y < -1e-3 ? (2500.0 - gEye.y) / dir.y : 1e9;
    else if (dir.y > 1e-3)
        to = min(to, (2500.0 - gEye.y) / dir.y);
    if (to <= from + 50.0 || gHaze.w <= 0.0 || gWind.w <= 0.0)
        return;
    float wide = (to - from) / 14.0, shade = 0.0, sun = 0.0;
    [loop] for (int i = 0; i < 14; ++i)
    {
        float t = from + (i + jitter) * wide;
        float3 p = gEye.xyz + dir * t;
        float cover = 0.0;
        [unroll] for (int k = 0; k < 2; ++k)
        {
            float3 at = p + gToSun.xyz * ((2850.0 + 750.0 * k - p.y) / gToSun.y);
            cover = max(cover, saturate((90.0 - cloudSkin(gBody, gWrap, at, gWind)) / 220.0));
        }
        float dust = exp(-max(p.y, 0.0) / 1500.0) * gHaze.w * wide * (1.0 - smoothstep(4000.0, kLast, t));
        shade += dust * cover;
        sun += dust * (1.0 - cover);
    }
    float sunny = saturate(toSun * 0.5 + 0.5);
    float dark = (1.0 - exp(-shade * 3.2)) * min(lBeam.w * gHaze.y, 0.8);
    light += seen * dark * lerp(lBeam.rgb, lBeamSun.rgb, sunny);
    seen *= 1.0 - dark;
    float shaft = saturate(shade * 9.0) * (1.0 - exp(-sun * 3.0)) * pow(sunny, 5.0) * lBeamSun.w * gHaze.y; // only where there is shadow beside it
    light += seen * shaft * lShaft.rgb;
}
// Dust devils, marched through: a turning column that widens upward, in a low skirt of dust that lies on the ground whatever its slope.
void devils(float3 dir, float end, float jitter, inout float3 light, inout float seen)
{
    float flat = max(dot(dir.xz, dir.xz), 1e-5);
    [loop] for (int k = 0; k < 8; ++k)
    {
        float4 d = gDevil[k], look = gDevilLook[k];
        if (look.x < 0.01)
            continue;
        float2 o = gEye.xz - d.xz;
        float wide = d.w * 0.42, along = dot(o, dir.xz), inside = along * along - flat * (dot(o, o) - wide * wide);
        if (inside <= 0.0)
            continue;
        inside = sqrt(inside);
        float t0 = max((-along - inside) / flat, 15.0), t1 = min((inside - along) / flat, end);
        float2 slab = (float2(d.y - 60.0, d.y + d.w) - gEye.y) / (abs(dir.y) < 1e-4 ? 1e-4 : dir.y);
        t0 = max(t0, min(slab.x, slab.y));
        t1 = min(t1, max(slab.x, slab.y));
        if (t1 <= t0)
            continue;
        float pace = (t1 - t0) / 20.0, sum = 0.0, bright = 0.0, lod = max(log2(t0 / 1800.0), 0.0);
        float T = gHaze.x + look.y * 50.0;
        [loop] for (int i = 0; i < 20; ++i)
        {
            float3 p = gEye.xyz + dir * (t0 + (i + jitter) * pace);
            float h = p.y - d.y, up = saturate(h / d.w);
            // It leans with the wind; slow bends climb it, none at the foot.
            float2 middle = d.w * (lWind.xy * 0.20 * up * up + 0.040 * up * float2(sin(up * 4.2 - T * 0.33), cos(up * 3.1 - T * 0.27)));
            float2 q = p.xz - d.xz - middle;
            float r = length(q) / d.w;
            float column = smoothstep(1.0, 0.15, r / (0.034 + 0.115 * pow(up, 1.2))) * (1.0 - smoothstep(0.30, 1.0, up));
            float skirt = 0.75 * exp(-max(h, 0.0) / (d.w * 0.055)) * exp(-r * r / 0.017);
            float there = (column + skirt) * smoothstep(-60.0, -5.0, h);
            if (there < 0.01)
                continue;
            float sn, cs;
            sincos(T * 0.62 + up * 4.0, sn, cs); // the dust goes round and up
            float3 at = float3(q.x * cs - q.y * sn, h - T * 13.0, q.x * sn + q.y * cs);
            float n = gNoise.SampleLevel(gWrap, at / float3(260.0, 420.0, 260.0) + look.y, lod).r * 0.6 + gNoise.SampleLevel(gWrap, at / float3(95.0, 150.0, 95.0), lod).r * 0.4;
            float some = there * saturate(n * 2.2 - 0.45) * pace;
            sum += some;
            bright += some * (0.80 + 0.35 * n + 0.5 * dot(q / d.w, gToSun.xz));
        }
        if (sum <= 0.0)
            continue;
        float thick = (1.0 - exp(-sum * 30.0 / d.w * look.x * gHaze.y)) * 0.85 * exp(-0.7 * dustAlong(gEye.y, dir.y, t0, gHaze.w));
        light += seen * thick * (lDrift.rgb * float3(0.914, 0.956, 1.036)) * bright / sum;
        seen *= 1.0 - thick;
    }
}
// Shreds of vapour near clouds and of dust low down: they rush past and show how fast one flies.
void wisps(float3 dir, float end, float jitter, inout float3 light, inout float seen)
{
    [loop] for (int i = 0; i < 7; ++i)
    {
        float t = 70.0 * pow(17.0, (i + jitter) / 7.0);
        if (t > end)
            break;
        float3 p = gEye.xyz + dir * t;
        float cloudy = gWind.w > 0.0 ? saturate((650.0 - cloudSkin(gBody, gWrap, p, gWind)) / 450.0) : 0.0;
        float low = exp(-max(p.y, 0.0) / 700.0) * lWispCloud.w;
        float where = max(cloudy, low);
        if (where < 0.02)
            continue;
        float3 q = float3(p.x * lWind.x + p.z * lWind.y, p.y, p.z * lWind.x - p.x * lWind.y);
        float n = gNoise.SampleLevel(gWrap, q / float3(760.0, 210.0, 330.0), 0).r * 0.65 + gNoise.SampleLevel(gWrap, q / float3(290.0, 90.0, 130.0), 0).r * 0.35;
        float thin = smoothstep(0.60, 0.92, n) * where * min(lWispLow.w * gHaze.y, 0.3) * smoothstep(60.0, 160.0, t);
        light += seen * thin * lerp(lWispLow.rgb, lWispCloud.rgb, cloudy);
        seen *= 1.0 - thin;
    }
}
// VAPOUR
struct Out
{
    float4 cloud : SV_Target0; // rgb: light from the clouds, a: what is seen through them
    float4 far : SV_Target1;    // the distance the march stopped at
};
// Lightning inside the clouds: every six seconds or so somewhere round the sky, a glow that comes up twice and dies away.
float lightning(float3 dir)
{
    float sum = 0.0;
    [unroll] for (int k = 0; k < 2; ++k)
    {
        float T = gHaze.x + k * 5.3, turn = floor(T / 9.0);
        float3 h = frac(sin(turn * float3(12.9898, 78.233, 37.719) + k * 4.7) * 43758.5453);
        float t = T - turn * 9.0 - h.x * 7.0, again = t - 0.16 - 0.14 * h.z;
        if (t < 0.0)
            continue;
        float glow = saturate(t / 0.05) * exp(-t * 9.0) + 0.8 * saturate(again / 0.05) * exp(-max(again, 0.0) * 4.5);
        float2 to = float2(cos(h.y * 6.2832), sin(h.y * 6.2832));
        float near_ = saturate(dot(normalize(dir.xz + 1e-5), to));
        sum += glow * (0.10 + 0.90 * pow(near_, 10.0)) * (0.5 + 0.8 * h.z);
    }
    return sum * 1.5;
}
Out psMarch(float4 pos : SV_Position)
{
    Out o;
    int2 at = int2(pos.xy * gSmall.zw / gMiddle.zw);
    float end = metres(depthAt(at));
    float2 s = (pos.xy * gSmall.zw / gMiddle.zw - gMiddle.xy) * float2(gRight.w, gDown.w);
    float3 ray = gRight.xyz * s.x + gDown.xyz * s.y + gAhead.xyz; // a step of 1 is a metre straight ahead, like the depth
    float len = length(ray);
    float3 dir = ray / len;
    o.far = float4(end, -1.0, -1.0, -1.0); // y, z, w: where along the view a cloud begins, is half through and ends (fireSeen); -1 = none
    o.cloud = float4(0.0, 0.0, 0.0, 1.0);
    float seen = 1.0;
    float3 light = 0.0;
    float toSun = dot(dir, gToSun.xyz);
    float a = 0.0, b = min(end * len, 42000.0);
    if (abs(dir.y) > 1e-5)
    {
        float t0 = (kCloudLow - gEye.y) / dir.y, t1 = (kCloudHigh - gEye.y) / dir.y;
        a = max(a, min(t0, t1));
        b = min(b, max(t0, t1));
    }
    else if (gEye.y < kCloudLow || gEye.y > kCloudHigh)
        b = -1.0;
    // Forward and backward scattering; the bright rims toward the sun are held back.
    float phase = min(0.72 + 0.20 * hg(toSun, 0.55) + 0.08 * hg(toSun, -0.3), 1.12);
    float jitter = frac(52.9829189 * frac(dot(floor(pos.xy), float2(0.06711056, 0.00583715))));
    // What is nearer than the clouds: from below nearly all of it, from above only the wisps.
    float3 nearLight = 0.0;
    float nearSeen = 1.0;
    bool under = gEye.y < 2300.0;
    if (gHaze.y > 0.0)
    {
        wisps(dir, end * len, jitter, nearLight, nearSeen);
        if (under)
        {
            devils(dir, end * len, jitter, nearLight, nearSeen);
            beams(dir, end * len, toSun, jitter, nearLight, nearSeen);
        }
    }
    if (b > a && gWind.w > 0.0)
    {
        float mean = 0.0, weight = 0.0, first = -1.0, last = 0.0;
        bool shift = true; // the steps toward a skin end at the same place whatever they began with: shifted anew at each
        float t = a + jitter * (12.0 + a * 0.006);
        [loop] for (int i = 0; i < 240 && t < b && seen > 0.015; ++i)
        {
            float3 p = gEye.xyz + dir * t;
            float skin = cloudSkin(gBody, gWrap, p, gWind);
            float pace = 14.0 + min(t, 26000.0) * 0.0034;
            if (skin > kBillow + kFold)
            {
                t += max((skin - kBillow - kFold) * 0.9, pace);
                shift = true;
                continue;
            }
            if (shift)
            {
                shift = false;
                t += pace * jitter;
                continue;
            }
            float here = density(p, skin, t);
            if (here > 0.0)
            {
                // How much cloud lies between here and the sun.
                float depth = 0.0, l = 30.0, before = 0.0;
                [unroll] for (int k = 0; k < 6; ++k)
                {
                    float3 up = p + gToSun.xyz * l;
                    float s = up.y > kCloudHigh ? 999.0 : cloudSkin(gBody, gWrap, up, gWind);
                    depth += (k < 3 ? density(up, s, max(t, 8000.0)) : saturate((40.0 - s) / 200.0)) * (l - before);
                    before = l;
                    l *= 2.05;
                }
                depth *= 0.0125;
                // Light scattered many times goes deeper; hollows facing us are darker.
                float sun = 0.56 * exp(-depth) + 0.27 * exp(-depth * 0.28) + 0.17 * exp(-depth * 0.06);
                sun *= lerp(1.0, 1.0 - exp(-here * 6.0), 0.35);
                float open = saturate((6400.0 - p.y) / 5000.0); // the higher, the more sky around
                float inner = saturate((skin + 150.0) / 350.0);     // edges get more of it than hollows
                float3 sky = lerp(lCloudHigh.rgb, lCloudLow.rgb, open) * (0.76 + 0.24 * inner);
                sky += lCloudBelow.rgb * open; // the bright sand lights them from below
                float3 lit = lCloudSun.rgb * sun * phase * gEye.w + sky * lerp(0.86, 1.12, inner);
                lit = lCloudSun.w * (1.0 - exp(-lit * 1.45)); // white, but never burnt out
                float through = exp(-here * 0.045 * pace);
                float part = seen * (1.0 - through);
                light += part * lit;
                mean += part * t;
                weight += part;
                if (first < 0.0)
                    first = t;
                if (part > 0.002)
                    last = t + pace;
                seen *= through;
            }
            t += pace;
        }
        if (weight > 0.0)
        {
            // Air between here and the cloud; no hard end in the distance.
            float away = mean / weight;
            o.far.yzw = float3(first, away, max(last, away + 1.0)) / len;
            float fade = exp(-max(away - 3000.0, 0.0) * gZ.z * 1.15 - dustAlong(gEye.y, dir.y, away, gHaze.w) * gZ.w * 0.7) * (1.0 - smoothstep(20000.0, 40000.0, away)); // into the sky behind it
            light *= fade;
            if (lNight.z > 0.0)
                light *= 1.0 + lightning(dir) * lNight.z; // the cloud's own folds light up
            // Far clouds fade into the sky behind them. By day it may simply be seen through them; at night its stars, the moon and the northern
            // lights would shine through, so there the cloud takes the sky's colour and stays as thick as it is.
            if (lNight.x > 0.0)
                light += (1.0 - fade) * (1.0 - seen) * skyColour(dir.y, toSun, gEye.y, gHaze.w, 1.0);
            else
                seen = lerp(1.0, seen, fade);
        }
    }
    if (lNight.w > 0.0) // where the clouds are thin the sky behind them lights up too
        light += seen * lightning(dir) * lNight.w * 0.16 * lSkyLow.rgb * smoothstep(5000.0, 14000.0, end * len) * smoothstep(-0.03, 0.05, dir.y);
    if (gHaze.y > 0.0 && !under)
    {
        beams(dir, end * len, toSun, jitter, light, seen);
        devils(dir, end * len, jitter, light, seen);
    }
    // From above: sheets of dust drifting over the desert, on the land and on what lies beyond it alike.
    if (gZ.w > 0.0 && lWind.w > 0.0 && dir.y < -0.01 && gEye.y > 1100.0 && seen > 0.02)
    {
        float t = (gEye.y - 800.0) / -dir.y;
        if (t < end * len)
        {
            float2 q = gEye.xz + dir.xz * t + gWind.xy * 0.8;
            float2 along = float2(q.x * lWind.x + q.y * lWind.y, q.y * lWind.x - q.x * lWind.y);
            float lod = max(log2(t / 9000.0), 0.0) + 1.0;
            along.y += (gNoise.SampleLevel(gWrap, float3(q.x / 41000.0, 0.15, q.y / 41000.0), 3).r - 0.5) * 6000.0;
            float n = gNoise.SampleLevel(gWrap, float3(along.x / 27000.0, 0.37, along.y / 9500.0), lod + 1.0).r * 0.6 +
                      gNoise.SampleLevel(gWrap, float3(along.x / 9100.0, 0.81, along.y / 3300.0), lod).r * 0.4;
            float strength = saturate(gHaze.w * 9000.0) * saturate((gEye.y - 1100.0) / 1500.0) * smoothstep(1500.0, 6000.0, t) * (1.0 - smoothstep(22000.0, 55000.0, t)) * gZ.w * lWind.w;
            float thin = (0.10 + 0.40 * smoothstep(0.35, 0.80, n)) * strength;
            float sunny = saturate(toSun * 0.5 + 0.5);
            light += seen * thin * lerp(lHaze.rgb * float3(0.952, 0.914, 0.866), lHazeSun.rgb * float3(1.047, 1.051, 1.058), saturate(n * 1.3 - 0.25) * 0.7 + 0.3 * sunny * sunny);
            seen *= 1.0 - thin;
        }
    }
    // Ice clouds: thin streaks along the wind at 10 km.
    if (end >= kFar && seen > 0.02)
    {
        float up = 10000.0 - gEye.y, t = up / (abs(dir.y) > 1e-4 ? dir.y : 1e-4);
        if (t > 0.0 && t < 90000.0)
        {
            float2 q = gEye.xz + dir.xz * t + gWind.xy * 2.6;
            float2 along = float2(q.x * lWind.x + q.y * lWind.y, q.y * lWind.x - q.x * lWind.y);
            along.y += (gNoise.SampleLevel(gWrap, float3(q / 90000.0, 0.7).xzy, 3).r - 0.5) * 5000.0;
            float lod = max(log2(t / 40000.0), 0.0) + 1.0;
            float n = gNoise.SampleLevel(gWrap, float3(along.x / 32768.0, 0.21, along.y / 8192.0), lod).r * 0.65 +
                      gNoise.SampleLevel(gWrap, float3(along.x / 11000.0, 0.63, along.y / 2731.0), lod).r * 0.35;
            float where = gNoise.SampleLevel(gWrap, float3(q.x / 70000.0, 0.45, q.y / 70000.0), 3).r;
            float thin = smoothstep(0.40, 1.0, n) * saturate((where - 0.35) * 2.0) * 0.34 * saturate(gWind.w * 1.5) * lIce.w;
            thin *= (1.0 - smoothstep(35000.0, 85000.0, t)) * saturate(abs(up) / 600.0 - 0.3);
            float3 lit = lIce.rgb * (0.86 + 0.10 * phase);
            light += seen * thin * min(lit, 1.0);
            seen *= 1.0 - thin;
        }
    }
    o.cloud = float4(nearLight + nearSeen * light, nearSeen * seen);
    return o;
}
// The vapour on the player's plane alone (gs_hw_vapour.inl): laid over the finished plane, which the game draws after the clouds.
Out psVapour(float4 pos : SV_Position)
{
    Out o;
    int2 at = int2(pos.xy * gSmall.zw / gMiddle.zw);
    float2 s = (pos.xy * gSmall.zw / gMiddle.zw - gMiddle.xy) * float2(gRight.w, gDown.w);
    float3 ray = gRight.xyz * s.x + gDown.xyz * s.y + gAhead.xyz;
    float len = length(ray), seen = 1.0;
    float3 light = 0.0;
    o.far = float4(metres(depthAt(at)), -1.0, -1.0, -1.0);
    vapour(ray / len, o.far.x * len, frac(52.9829189 * frac(dot(floor(pos.xy), float2(0.06711056, 0.00583715)))), dot(ray / len, gToSun.xyz), light, seen);
    o.cloud = float4(light, seen);
    return o;
}
)HLSL" R"HLSL(
// The march starts a little further on in each pixel, so that its steps do not show; any 3 x 3 pixels hold the whole range of starts,
// and their mean is free of the pattern. (Mixing in earlier pictures was tried instead: it smeared the edges into boxy steps.)
float4 psBlend(float4 pos : SV_Position) : SV_Target
{
    int2 at = int2(pos.xy);
    float4 sum = 0.0;
    float all = 0.0, end = gFar.Load(int3(at, 0)).x;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
        {
            int3 there = int3(clamp(at + int2(x, y), int2(0, 0), int2(gSmall.xy) - 1), 0);
            float far = gFar.Load(there).x;
            float w = abs(1.0 - min(end, far) / max(end, far)) > 0.3 ? 0.001 : 1.0; // not across the edge of a plane or a hill
            sum += gCloud.Load(there) * w;
            all += w;
        }
    return sum / all;
}
// From the small picture: the four pixels around, those at another distance count little, so that planes and hills keep sharp edges.
float4 pick(float2 pos, float end)
{
    float2 at = pos * gMiddle.zw * gSmall.xy - 0.5;
    int2 corner = int2(floor(at));
    float2 f = at - corner;
    float4 sum = 0.0;
    float all = 0.0;
    for (int k = 0; k < 4; ++k)
    {
        int2 o = int2(k & 1, k >> 1);
        int2 p = clamp(corner + o, int2(0, 0), int2(gSmall.xy) - 1);
        float w = (o.x ? f.x : 1.0 - f.x) * (o.y ? f.y : 1.0 - f.y) + 1e-4;
        float far = gFar.Load(int3(p, 0)).x;
        float apart = abs(1.0 - min(end, far) / max(end, far));
        w /= 1.0 + 60.0 * max(apart - 0.15, 0.0);
        sum += gCloud.Load(int3(p, 0)) * w;
        all += w;
    }
    return sum / all;
}
// Where a plane's edge crosses a pixel, its near samples and its far ones each get their own clouds: no jagged edges.
struct Put
{
    float4 cloud : SV_Target;
#ifdef MANY
    uint samples : SV_Coverage;
#endif
};
// Stars: one in some cells of a grid on the faces of a cube, each at least a pixel wide so that none flickers.
float3 stars(float3 dir, float2 pos)
{
    float3 w = abs(dir);
    float2 face = w.x > w.y && w.x > w.z ? dir.yz / w.x : w.y > w.z ? dir.xz / w.y : dir.xy / w.z;
    float side = w.x > w.y && w.x > w.z ? sign(dir.x) : w.y > w.z ? 3.0 : 5.0 * sign(dir.z);
    float pixel = gRight.w * 1.1;
    float3 sum = 0.0;
    [unroll] for (int k = 0; k < 2; ++k)
    {
        float2 grid = face * (k == 0 ? 34.0 : 85.0), cell = floor(grid);
        float3 h = frac(sin(float3(dot(cell, float2(127.1, 311.7)), dot(cell, float2(269.5, 183.3)), dot(cell, float2(419.2, 371.9))) + side * 17.3 + k * 5.1) * 43758.5453);
        if (h.z > (k == 0 ? 0.55 : 0.42))
            continue;
        float2 off = (grid - cell - 0.15 - 0.7 * h.xy) / (k == 0 ? 34.0 : 85.0);
        float bright = (k == 0 ? 1.0 : 0.45) * (0.25 + 1.6 * pow(frac(h.z * 31.0), 4.0));
        float wide = max(pixel, 0.0011);
        sum += lerp(float3(0.75, 0.85, 1.0), float3(1.0, 0.90, 0.75), frac(h.z * 77.0)) * bright * saturate(1.5 - length(off) / wide) * min(0.0016 / wide, 1.0);
    }
    return sum;
}
// Curtains of green light, red at the top, that wave slowly.
float3 northernLights(float3 dir, float2 pos)
{
    float3 sum = 0.0;
    float T = gHaze.x;
    [loop] for (int i = 0; i < 18; ++i)
    {
        float up = (i + frac(52.9829189 * frac(dot(floor(pos), float2(0.06711056, 0.00583715))))) / 18.0; // no steps to be seen
        float2 at = dir.xz / (dir.y + 0.09) * (0.8 + 0.55 * up);
        float bend = gNoise.SampleLevel(gWrap, float3(at.x * 0.045, T * 0.0021, at.y * 0.045), 2).r - 0.5;
        // Two curtains on either side of the sky, laid in slow folds.
        float fold = 1.05 * sin(at.x * 0.55 + T * 0.022) + 0.42 * sin(at.x * 1.45 - T * 0.037 + 1.3) + 0.16 * sin(at.x * 3.7 + T * 0.06) + bend * 3.0;
        float far_ = abs(at.y + fold * 0.8);
        float line_ = exp(-abs(far_ - 2.3) * 6.5) + 0.55 * exp(-abs(far_ - 4.4 - bend * 2.0) * 4.0);
        line_ *= 0.35 + 0.65 * smoothstep(-0.6, 0.7, sin(at.x * 0.31 + 0.8 + T * 0.011)); // brighter and fainter along it
        float rays = 0.45 + 0.9 * gNoise.SampleLevel(gWrap, float3(at.x * 0.60 + bend * 2.0, 0.6 + T * 0.004, at.y * 0.08), 1).r;
        sum += line_ * rays * exp(-up * 2.6) * lerp(float3(0.10, 0.95, 0.48), float3(0.55, 0.16, 0.62), up * up);
    }
    return sum * 0.085 * smoothstep(0.0, 0.16, dir.y);
}
)HLSL" R"HLSL(
// Our sky in place of the game's: drawn over it at once, before planes, glass and smoke.
float4 psSky(float4 at4 : SV_Position) : SV_Target
{
    float2 pos = at4.xy;
    float2 s = (pos - gMiddle.xy) * float2(gRight.w, gDown.w);
    float3 dir = normalize(gRight.xyz * s.x + gDown.xyz * s.y + gAhead.xyz);
    // The dust lies in uneven layers, long and flat.
    float3 at = float3(dir.x * 0.42, dir.y * 2.3 + gEye.y / 9000.0, dir.z * 0.42) + float3(gWind.x, 0.0, gWind.y) / 900000.0;
    float n = gNoise.SampleLevel(gWrap, at, 3).r * 0.65 + gNoise.SampleLevel(gWrap, at * float3(2.3, 2.9, 2.3) + 0.37, 3).r * 0.35;
    float layers = 1.0 + (n - 0.5) * 1.1 * smoothstep(0.0, 0.06, abs(dir.y));
    float3 sky = skyColour(dir.y, dot(dir, gToSun.xyz), gEye.y, gHaze.w, layers);
    if (lNight.x > 0.0 && dir.y > 0.0)
        sky += stars(dir, pos) * lNight.x * smoothstep(0.02, 0.30, dir.y);
    if (lNight.y > 0.0 && dir.y > 0.0)
        sky += northernLights(dir, pos) * lNight.y;
    sky += (frac(52.9829189 * frac(dot(floor(pos), float2(0.06711056, 0.00583715)))) - 0.5) / 255.0; // no bands
    return float4(sky * gZ.w, 1.0 - gZ.w);
}
Put put(float4 pos, bool nearOnes)
{
    Put o;
#ifdef MANY
    uint w, h, n;
    gDepth.GetDimensions(w, h, n);
    float d[8], far = 0.0, near = kFar;
    n = min(n, 8u);
    uint k;
    for (k = 0; k < n; ++k)
    {
        d[k] = metres(gDepth.Load(int2(pos.xy), k));
        far = max(far, d[k]);
        near = min(near, d[k]);
    }
    uint mask = 0;
    for (k = 0; k < n; ++k)
        if ((d[k] < far * 0.6) == nearOnes)
            mask |= 1u << k;
    if (mask == 0)
        discard;
    o.samples = mask;
    o.cloud = pick(pos.xy, nearOnes ? near : far);
#else
    if (nearOnes)
        discard;
    o.cloud = pick(pos.xy, metres(depthAt(int2(pos.xy))));
#endif
    return o;
}
Put psPut(float4 pos : SV_Position) { return put(pos, false); }
Put psPutNear(float4 pos : SV_Position) { return put(pos, true); }
)HLSL";

struct CloudParams
{
    float right[4], down[4], ahead[4], eye[4], toSun[4], middle[4], z[4], haze[4], little[4], wind[4], devil[8][4], devilLook[8][4];
};

inline uint32_t cloudHash(int x, int y, int z, int cells, uint32_t seed)
{
    const auto wrap = [&](int v) { return static_cast<uint32_t>((v % cells + cells) % cells); };
    uint32_t h = wrap(x) * 374761393u + wrap(y) * 668265263u + wrap(z) * 3266489917u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// Random points, one in each cell of a grid that repeats: 1 - distance to the nearest, 0..1.
inline float cloudCells(float x, float y, float z, int cells, uint32_t seed)
{
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y)), cz = static_cast<int>(std::floor(z));
    float best = 1.0f;
    for (int k = -1; k <= 1; ++k)
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i)
            {
                const uint32_t h = cloudHash(cx + i, cy + j, cz + k, cells, seed);
                const float dx = cx + i + (h & 1023u) / 1023.0f - x, dy = cy + j + ((h >> 10) & 1023u) / 1023.0f - y;
                const float dz = cz + k + ((h >> 20) & 1023u) / 1023.0f - z;
                best = std::min(best, dx * dx + dy * dy + dz * dz);
            }
    return 1.0f - std::sqrt(best);
}

// Smooth hills and hollows (gradient noise), about -0.7..0.7; repeats.
inline float cloudWaves(float x, float y, float z, int cells, uint32_t seed)
{
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y)), cz = static_cast<int>(std::floor(z));
    const float fx = x - cx, fy = y - cy, fz = z - cz;
    const auto ease = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    const auto corner = [&](int i, int j, int k) {
        const uint32_t h = cloudHash(cx + i, cy + j, cz + k, cells, seed) & 15u;
        const float a = fx - i, b = fy - j, c = fz - k;
        const float u = h < 8u ? a : b, v = h < 4u ? b : h == 12u || h == 14u ? a : c;
        return ((h & 1u) ? -u : u) + ((h & 2u) ? -v : v);
    };
    const auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
    const float u = ease(fx), v = ease(fy), w = ease(fz);
    return mix(mix(mix(corner(0, 0, 0), corner(1, 0, 0), u), mix(corner(0, 1, 0), corner(1, 1, 0), u), v),
               mix(mix(corner(0, 0, 1), corner(1, 0, 1), u), mix(corner(0, 1, 1), corner(1, 1, 1), u), v), w);
}

template <class F>
inline void cloudParts(uint32_t count, F work)
{
    std::vector<std::future<void>> parts;
    for (uint32_t k = 0; k < 6u; ++k)
        parts.push_back(std::async(std::launch::async, work, count * k / 6u, count * (k + 1u) / 6u));
    for (auto &p : parts)
        p.get();
}

// Evenly spread values, 0..1.
inline void cloudSpread(std::vector<float> &v)
{
    std::vector<float> order = v;
    std::sort(order.begin(), order.end());
    for (float &f : v)
        f = static_cast<float>(std::lower_bound(order.begin(), order.end(), f) - order.begin()) / static_cast<float>(order.size());
}

inline uint32_t cloudByte(float f)
{
    return static_cast<uint32_t>(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// The clouds themselves. Stormy (kept for a darker mission): heaps of round puffs: small fair-weather ones, heaps, towers, a few storm clouds with a flat spread top, wide
// banks, two higher decks and torn scraps, each kind with its own heights and its own parts of the sky. Otherwise a desert's: few,
// white, flat below, with much open sky. Stored is the distance to their
// skin: 0 = 400 m inside .. 1 = 800 m outside. 512 x 96 x 512 (x, up, z) over 32768 x 7680 x 32768 m; repeats sideways.
inline std::vector<uint8_t> makeCloudBodies(int kind)
{
    const bool stormy = kind == 1, closed = kind >= 2;
    constexpr float kLow = 1300.0f, kCell = 64.0f, kUp = 80.0f, kOut = 800.0f;
    struct Puff
    {
        float x, y, z, r, flat, base; // flat: height / width; nothing below base
    };
    std::vector<Puff> puffs;
    uint32_t state = 20261223u;
    const auto chance = [&] {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / 16777216.0f;
    };
    const auto between = [&](float from, float to) { return from + (to - from) * chance(); };
    // Groups with open sky between them.
    const auto crowd = [](float x, float z, uint32_t seed) { return cloudWaves(x / 32768.0f * 5.0f, z / 32768.0f * 5.0f, 0.5f, 5, seed); };
    // dome: how fast it gets lower toward its rim.
    const auto heap = [&](float x, float z, float base, float wide, float tall, float dome, int count) {
        const float turn = between(0, 3.14159f), narrow = between(0.45f, 1.0f), lean = between(-0.25f, 0.25f);
        for (int k = 0; k < count; ++k)
        {
            const bool core = k * 4 < count; // big ones up the middle: no holes
            const float out = std::sqrt(chance()) * (core ? 0.35f : 1.0f), way = between(0, 6.28318f);
            const float r = std::min(wide * (core ? between(0.42f, 0.58f) : between(0.20f, 0.42f)) * (1.0f - 0.45f * out), core ? 900.0f : 680.0f) + 70.0f;
            const float up = std::max(tall * std::pow(1.0f - out * out * 0.92f, dome) - r, r * 0.25f) * (core ? (k + 0.7f) * 4.0f / count : std::pow(chance(), 0.7f));
            const float a = std::cos(way) * out * wide + lean * up, b = std::sin(way) * out * wide * narrow;
            puffs.push_back({x + a * std::cos(turn) - b * std::sin(turn), base + r * 0.25f + up, z + a * std::sin(turn) + b * std::cos(turn), r, 1.0f, base + between(-1, 1) * (stormy ? 110.0f : 45.0f)}); // not ruler-straight below
        }
    };
    const auto places = [&](int tries, uint32_t seed, float least, float loose, auto &&make) {
        for (int n = 0; n < tries; ++n)
        {
            const float x = between(0, 32768), z = between(0, 32768), in = crowd(x, z, seed) + between(-loose, loose);
            if (in > least)
                make(x, z, in);
        }
    };
    if (closed)
    {
        // A closed layer, bumpy below, with rents where the light comes through (kind 3: more of them); torn scraps hang under it.
        for (int j = 0; j < 44; ++j)
            for (int i = 0; i < 44; ++i)
            {
                const float x = (i + between(0.1f, 0.9f)) * 32768.0f / 44.0f, z = (j + between(0.1f, 0.9f)) * 32768.0f / 44.0f, in = crowd(x, z, 43), low = crowd(z, x, 47);
                if (in < (kind == 2 ? -0.38f : -0.10f))
                    continue;
                puffs.push_back({x, 3150.0f + 420.0f * low + between(-120, 120), z, between(760, 1080), between(0.42f, 0.58f), 0.0f});
            }
        places(70, 51, 0.0f, 0.3f, [&](float x, float z, float) {
            const float wide = between(420, 760);
            heap(x, z, between(1750, 2350), wide, wide * between(0.35f, 0.6f) + 100.0f, 0.5f, 10);
        });
    }
    else if (!stormy)
    {
        // Small ones, a few of them lower.
        places(150, 43, 0.06f, 0.2f, [&](float x, float z, float) {
            const float wide = between(430, 800);
            heap(x, z, chance() < 0.25f ? between(1700, 2200) : between(2350, 2900), wide, wide * between(0.45f, 0.8f) + 130.0f, 0.5f, 12);
        });
        // Middling heaps.
        places(62, 46, 0.02f, 0.3f, [&](float x, float z, float) {
            const float s = chance(), wide = 750.0f + 750.0f * s * s;
            heap(x, z, between(2500, 3700), wide, wide * between(0.45f, 0.95f) + 150.0f, 0.55f, 16 + static_cast<int>(wide / 45.0f));
        });
        // Four that grew taller, far apart.
        for (int n = 0; n < 4; ++n)
            heap(16384.0f * ((n & 1) + between(0.15f, 0.85f)), 16384.0f * ((n >> 1) + between(0.15f, 0.85f)), between(2300, 2700), between(950, 1300), between(1700, 2500), 1.1f, 44);
        // Long thin banks along the wind.
        places(22, 48, 0.0f, 0.3f, [&](float x, float z, float) {
            const float height = between(3900, 5000), wide = between(1500, 3300), turn = between(0.2f, 0.6f);
            for (int k = 0; k < 15; ++k)
            {
                const float a = between(-1, 1) * wide, b = between(-0.22f, 0.22f) * wide;
                puffs.push_back({x + a * std::cos(turn) - b * std::sin(turn), height + between(-50, 50), z + a * std::sin(turn) + b * std::cos(turn), between(520, 840), between(0.36f, 0.46f), 0.0f});
            }
        });
    }
    else
    {
    // Small fair-weather clouds, low.
    places(190, 43, 0.02f, 0.2f, [&](float x, float z, float) {
        const float wide = between(420, 760);
        heap(x, z, between(1350, 2100), wide, wide * between(0.6f, 1.0f) + 150.0f, 0.5f, 12);
    });
    // Heaps, from low to middle heights.
    places(150, 46, -0.05f, 0.35f, [&](float x, float z, float) {
        const float s = chance(), wide = 600.0f + 1250.0f * s * s;
        heap(x, z, between(1600, 3900), wide, wide * between(0.5f, 1.3f) + 150.0f, 0.5f, 14 + static_cast<int>(wide / 45.0f));
    });
    // Towers.
    places(46, 47, -0.02f, 0.4f, [&](float x, float z, float) {
        const float wide = between(650, 1500);
        heap(x, z, between(1500, 2600), wide, between(2300, 4600), 1.5f, 34 + static_cast<int>(wide / 40.0f));
    });
    // Storm clouds: three, far apart, with a flat top drawn out by the wind.
    for (int n = 0; n < 3; ++n)
    {
        const float x = 32768.0f * (n + between(0.2f, 0.8f)) / 3.0f, z = 32768.0f * ((n * 2 % 3) + between(0.2f, 0.8f)) / 3.0f, base = between(1450, 1800), top = between(7300, 8000);
        heap(x, z, base, between(2300, 3000), 3300.0f, 0.8f, 90);
        heap(x, z, base + 1200.0f, between(1300, 1700), top - base - 1300.0f, 0.45f, 90);
        for (int k = 0; k < 26; ++k) // the neck widens into the top
        {
            const float up = chance(), way = between(0, 6.28318f), out = (0.35f + 0.65f * up * up) * between(500, 1900);
            puffs.push_back({x + std::cos(way) * out - 500.0f * up, top - 1500.0f + 1300.0f * up, z + std::sin(way) * out - 200.0f * up, between(420, 760), 0.8f, 0.0f});
        }
        for (int k = 0; k < 40; ++k)
        {
            const float along = between(-2200, 4600), across = between(-1900, 1900) * (1.0f - 0.00010f * std::fabs(along));
            puffs.push_back({x - along * 0.92f + across * 0.38f, top + between(-260, 260), z - along * 0.38f - across * 0.92f, between(900, 1500), between(0.26f, 0.36f), 0.0f});
        }
    }
    // Wide flat banks.
    places(26, 48, 0.0f, 0.3f, [&](float x, float z, float) {
        const float height = between(2700, 4700), wide = between(1300, 2900), turn = between(0, 3.14159f);
        for (int k = 0; k < 16; ++k)
        {
            const float a = between(-1, 1) * wide, b = between(-0.45f, 0.45f) * wide;
            puffs.push_back({x + a * std::cos(turn) - b * std::sin(turn), height + between(-90, 90), z + a * std::sin(turn) + b * std::cos(turn), between(560, 950), between(0.36f, 0.5f), 0.0f});
        }
    });
    }
    // Two decks of small puffs, the upper one in rows.
    places(closed ? 0 : stormy ? 1900 : 1100, 44, stormy ? 0.27f : 0.32f, 0.06f, [&](float x, float z, float in) {
        puffs.push_back({x, between(5050, 5300) + 700.0f * crowd(x, z, 45), z, between(330, 470) * (0.75f + in * 0.7f), 0.75f, 0.0f});
    });
    places(closed ? 0 : 3400, 49, 0.27f, 0.05f, [&](float x, float z, float) {
        const float row = std::sin((x * 5.0f + z * 13.0f) / 32768.0f * 6.28318f + 2.0f * crowd(z, x, 50));
        if (row > 0.25f)
            puffs.push_back({x, between(6700, 6850) + 500.0f * crowd(x, z, 45), z, between(320, 420), 0.72f, 0.0f});
    });
    // Torn scraps at any height.
    places(stormy ? 70 : 0, 51, -0.2f, 0.4f, [&](float x, float z, float) {
        const float height = between(1500, 6000);
        for (int k = 0; k < 3; ++k)
            puffs.push_back({x + between(-420, 420), height + between(-90, 90), z + between(-420, 420), between(250, 340), between(0.7f, 1.0f), 0.0f});
    });
    std::vector<float> skin(kCloudWide * kCloudTall * kCloudWide, kOut);
    cloudParts(kCloudWide, [&](uint32_t from, uint32_t to) {
        for (const Puff &p : puffs)
        {
            const float reach = p.r + kOut;
            const int z0 = static_cast<int>(std::ceil((p.z - reach) / kCell - 0.5f)), z1 = static_cast<int>(std::floor((p.z + reach) / kCell - 0.5f));
            const int x0 = static_cast<int>(std::ceil((p.x - reach) / kCell - 0.5f)), x1 = static_cast<int>(std::floor((p.x + reach) / kCell - 0.5f));
            const int y0 = std::max(0, static_cast<int>((p.y - reach - kLow) / kUp)), y1 = std::min<int>(kCloudTall - 1, static_cast<int>((p.y + reach - kLow) / kUp));
            for (int zi = z0; zi <= z1; ++zi)
            {
                const uint32_t z = static_cast<uint32_t>(zi) & (kCloudWide - 1u);
                if (z < from || z >= to)
                    continue;
                const float dz = (zi + 0.5f) * kCell - p.z;
                for (int y = y0; y <= y1; ++y)
                {
                    const float height = kLow + (y + 0.5f) * kUp, dy = height - p.y, dy1 = dy / p.flat, dy2 = dy1 / p.flat, below = p.base - height;
                    for (int xi = x0; xi <= x1; ++xi)
                    {
                        const float dx = (xi + 0.5f) * kCell - p.x;
                        float &s = skin[(static_cast<size_t>(z) * kCloudTall + y) * kCloudWide + (static_cast<uint32_t>(xi) & (kCloudWide - 1u))];
                        const float side = dx * dx + dz * dz, k0 = std::sqrt(side + dy1 * dy1), k1 = std::sqrt(side + dy2 * dy2);
                        const float d = k1 > 1.0f ? k0 * (k0 - p.r) / k1 : -p.r * p.flat; // distance to a flattened ball, nearly
                        s = std::min(s, std::max(d, p.base > 0.0f ? below + 230.0f : -1e9f)); // the billows come out by about 230
                    }
                }
            }
        }
    });
    std::vector<uint8_t> out(skin.size());
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<uint8_t>(cloudByte((skin[i] + 400.0f) / 1200.0f));
    return out;
}

// Billows: rounded cells on smooth noise, evenly spread. 128 x 128 x 128, repeats.
inline std::vector<uint8_t> makeCloudNoise()
{
    std::vector<float> v(kCloudNoise * kCloudNoise * kCloudNoise);
    cloudParts(kCloudNoise, [&](uint32_t from, uint32_t to) {
        for (uint32_t z = from; z < to; ++z)
            for (uint32_t y = 0; y < kCloudNoise; ++y)
                for (uint32_t x = 0; x < kCloudNoise; ++x)
                {
                    const float a = (x + 0.5f) / kCloudNoise, b = (y + 0.5f) / kCloudNoise, c = (z + 0.5f) / kCloudNoise;
                    float waves = 0.0f, part = 1.0f;
                    for (int n = 4; n <= 32; n *= 2, part *= 0.55f)
                        waves += part * cloudWaves(a * n, b * n, c * n, n, 60u + n);
                    const float cells = cloudCells(a * 6, b * 6, c * 6, 6, 71) * 0.6f + cloudCells(a * 13, b * 13, c * 13, 13, 72) * 0.27f +
                                        cloudCells(a * 27, b * 27, c * 27, 27, 73) * 0.13f;
                    v[(z * kCloudNoise + y) * kCloudNoise + x] = waves * 0.55f + cells;
                }
    });
    cloudSpread(v);
    std::vector<uint8_t> out(v.size());
    for (size_t i = 0; i < v.size(); ++i)
        out[i] = static_cast<uint8_t>(cloudByte(v[i]));
    return out;
}

// Folds on their edges in three sizes. 32 x 32 x 32, repeats.
inline std::vector<uint32_t> makeCloudFolds()
{
    std::vector<uint32_t> out(kCloudFolds * kCloudFolds * kCloudFolds);
    cloudParts(kCloudFolds, [&](uint32_t from, uint32_t to) {
        for (uint32_t z = from; z < to; ++z)
            for (uint32_t y = 0; y < kCloudFolds; ++y)
                for (uint32_t x = 0; x < kCloudFolds; ++x)
                {
                    const float a = (x + 0.5f) / kCloudFolds, b = (y + 0.5f) / kCloudFolds, c = (z + 0.5f) / kCloudFolds;
                    const auto cells = [&](int n) { return cloudByte((cloudCells(a * n, b * n, c * n, n, 80u + n) - 0.15f) / 0.75f); };
                    out[(z * kCloudFolds + y) * kCloudFolds + x] = cells(3) | cells(6) << 8u | cells(11) << 16u | 0xFF000000u;
                }
    });
    return out;
}
