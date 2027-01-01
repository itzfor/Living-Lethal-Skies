// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// PC renderer, phase 1 (skeleton). Included at the end of gs_gpu_raster.cpp (which builds with windows.h).
// Draws GS primitives with the D3D11 graphics pipeline into scaled render targets. Phase 1: vertex colour,
// depth test/write and scissor only (no textures, blending, fog or alpha test yet).

#include "runtime/gs/gs_hw_renderer.h"
#include "runtime/gs/gs_texture_pack.h"
#include "ps2_graphics_settings.h"

#if !defined(_WIN32)

std::unique_ptr<GSHwRenderer> GSHwRenderer::Create(std::string &error)
{
    error = "the PC renderer needs Direct3D 11 (Windows only)";
    return nullptr;
}
GSHwRenderer *gsHwRendererInstance() { return nullptr; }

#else

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include "gs_shader_cache.h"
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace
{
    std::atomic<GSHwRenderer *> g_hwInstance{nullptr};

    template <typename T>
    void hwRelease(T *&p)
    {
        if (p)
        {
            p->Release();
            p = nullptr;
        }
    }

    const char kVu746cShader[] = R"HLSL(
cbuffer Params : register(b0)
{
    float2 gInvSize;
    float2 gUvScale;
    float4 gFog;
    uint gTme, gTfx, gTcc, gFge;
    uint gAte, gAtst, gAref, gInvert;
    float4 gRep;     // CLAMP REGION_REPEAT window, normalised: xy offset, zw size (0 = axis not repeated)
};
cbuffer VuParams : register(b1)
{
    float4 gMvp0;
    float4 gMvp1;
    float4 gMvp2;
    float4 gMvp3;
    float4 gLMat0;
    float4 gLMat1;
    float4 gLMat2;
    float4 gCMat0;
    float4 gCMat1;
    float4 gCMat2;
    float4 gAmb;
    float4 gFogParams; // x=fogA, y=fogB, z=255.0
    float4 gXform;     // x=ofx, y=ofy, z=sx, w=sy
    float4 gXform2;    // x=hudOff, y=zScale, z=0, w=0
    float4 gD29;       // xyz=D[29] half-vector (for 59f7), w=mode (0=746c, 1=59f7)
};
struct VuVSIn
{
    float4 pos : POSITION;
    float4 nrm : NORMAL;
    float4 col : COLOR;
    float4 stq : TEXCOORD0;
};
struct VSOut
{
    float4 pos : SV_Position;
    float4 col : COLOR;
    float3 stq : TEXCOORD0;
    float fog : FOG;
    nointerpolation float4 uvc : TEXCOORD1;
    nointerpolation float zb : ZBASE;
    noperspective float zd : ZDELTA;
    noperspective centroid float3 n : NORMAL;
    noperspective centroid float zc : ZINSIDE; // zd at a place inside the face
    noperspective float3 rim : RIM; // how far the three edges of the face are, 1 = as far as the console's rounding can move them
};
VSOut vsVu746c(VuVSIn i)
{
    VSOut o;
    o.n = 0.0, o.rim = 1e3;
    float4 clip = gMvp3 + gMvp0 * i.pos.x + gMvp1 * i.pos.y + gMvp2 * i.pos.z;
    if (clip.w <= 1e-6)
    {
        o.pos = float4(0.0, 0.0, -2.0, 1.0);
        o.col = 0;
        o.stq = float3(0.0, 0.0, 1.0);
        o.fog = 255.0;
        o.uvc = float4(-1e30, -1e30, 1e30, 1e30);
        o.zb = 0.0;
        o.zd = 0.0, o.zc = 0.0;
        return o;
    }
    float invW = 1.0 / clip.w;
    float3 scr = clip.xyz * invW;
    // Match Draw(): tx(x) = (x - ofx) * sx + hudOff + 0.5, ty(y) = (y - ofy) * sy + 0.5
    float2 px = float2((scr.x - gXform.x) * gXform.z + gXform2.x + 0.5,
                       (scr.y - gXform.y) * gXform.w + 0.5);
    float2 ndc = px * gInvSize * 2.0 - 1.0;
    float z = clamp(scr.z * gXform2.y, 0.0, 1.0);
    o.pos = float4(ndc.x, -ndc.y, z, 1.0);

    // Exact VU1 lighting: 746c (Lambert + ambient) vs 59f7 (exact 0888..0a78 diffuse + specular^2)
    float3 rgb;
    if (gD29.w > 0.5)
    {
        float3 v29 = gLMat0.xyz * i.nrm.x + gLMat1.xyz * i.nrm.y + gLMat2.xyz * i.nrm.z;
        v29 = v29 + v29;
        float3 v27 = v29 * i.nrm.x - gLMat0.xyz;
        float3 v26 = v29 * i.nrm.y - gLMat1.xyz;
        float3 v21 = v29 * i.nrm.z - gLMat2.xyz;
        v29 = max(v29, 0.0);
        float3 v28 = min(v29 * 0.8, 1.0);
        float3 sp = max(v27 * gD29.x + v26 * gD29.y + v21 * gD29.z, 0.0);
        sp = sp * sp;
        float3 li = sp * v28 + v29 * 0.2;
        float3 lcol = gAmb.rgb + gCMat0.rgb * li.x + gCMat1.rgb * li.y + gCMat2.rgb * li.z;
        rgb = min(max(i.col.rgb * lcol, 0.0), 255.0);
    }
    else
    {
        float3 ldir = max(gLMat0.xyz * i.nrm.x + gLMat1.xyz * i.nrm.y + gLMat2.xyz * i.nrm.z, 0.0);
        float3 lcol = gAmb.rgb + gCMat0.rgb * ldir.x + gCMat1.rgb * ldir.y + gCMat2.rgb * ldir.z;
        rgb = min(max(i.col.rgb * lcol, 0.0), 255.0);
    }
    float a = min(max(i.col.a, 0.0), 255.0);
    o.col = float4(rgb / 255.0, a / 255.0);

    // STQ perspective-corrected texture coords
    o.stq = float3(i.stq.xy * invW, invW);

    // Fog: VU1 computes 255 - 255*clamp(fogA + fogB*Q, 0, 1) (255 = no fog, 0 = full fog)
    float f = clamp(gFogParams.x + gFogParams.y * invW, 0.0, 1.0);
    o.fog = 255.0 - f * 255.0;
    o.uvc = float4(-1e30, -1e30, 1e30, 1e30);
    o.zb = 0.0; // this path has no per-triangle base: depth is interpolated whole (approximate)
    o.zd = z * 4294967296.0, o.zc = o.zd;
    return o;
}
)HLSL";

#include "gs_hw_look.inl"
#include "gs_hw_clouds.inl"
#include "gs_hw_vapour.inl"
#include "gs_hw_rocks.inl"
#include "gs_hw_runway.inl"
#include "gs_hw_models.inl"
#include "gs_hw_finish.inl"

    const char kHwShader[] = R"HLSL(
cbuffer Params : register(b0)
{
    float2 gInvSize; // 1 / target size in pixels
    float2 gUvScale; // render-to-texture: texture size / target size
    float4 gFog;     // fog colour, 0..255
    uint gTme, gTfx, gTcc, gFge;
    uint gAte, gAtst, gAref, gInvert;
    float4 gRep;     // CLAMP REGION_REPEAT window, normalised: xy offset, zw size (0 = axis not repeated)
    float4 gGround;  // xy: the tile's place on the map, z: strength of the added ground detail (0 = not ground), w: haze
    float4 gLight;   // ground: x sunlight and mountain shadows, y shadows of clouds (strengths)
    float4 gSun;     // toward the sun as the camera sees it: x right, y down, z ahead; w = 1 when known
    float4 gView;    // xy: middle of the view in pixels, zw: pixels for a slope of 1
    float4 gSky;     // x: the game's sun and lens flare, behind our clouds (1 = its colour is dimmed, 2 = its alpha), 3 = fire and smoke (fireSeen), 4 = a puff of a fireball (fireball), 5 = both; y: strength of the sun's glow in haze; z: how much of the sky is ours (skyColour); w: richer light on planes and buildings
    float4 gWind;    // see cloudShape
    float4 gAir;     // xyz: straight up as the camera sees it; w: its height in metres
    float4 gEast, gSouth; // the map's axes as the camera sees them, as gAir; w: which copy of the map this is, 0 = the map itself (tileCopy)
    float4 gBoom[4]; // light of explosions on the ground: xy place on the map, z height above the ground in tiles, w brightness
    float4 gPart;    // giant enemies: which part of the whole skin (gSurface) this texture is: from xy, size zw
};
Texture2D gTex : register(t0);
SamplerState gSamp : register(s0);
Texture2D gDetail : register(t1); // makeDetail(): shading of R rock, G sand and stones, A wide patches (0.5 = no change), B bushes (0 = none)
SamplerState gDetailSamp : register(s1);
Texture2D gLand : register(t2); // bakeLand(): the whole map; r = sunlight on the slope (0.5 = as on flat ground), g = in the sun, b = open to the sky
SamplerState gLandSamp : register(s2);
Texture3D gCloudBody : register(t3); // makeCloudBodies()
Texture2D gClouds : register(t4);   // this picture's clouds, small; a = how much is seen through them
Texture3D gCloudNoise : register(t5); // makeCloudNoise()
Texture2DArray gYardShade : register(t7); // the same for what stands round each radar base
Texture2D gBehind : register(t8);   // as gClouds: the distance to what stands there (land, rocks, planes)
Texture2DArray gPuffs : register(t9); // puffs.bin: r light on the smoke, g heat, b height toward us, a cover
Texture2D gWaves : register(t10); // makeWaves(): rg slope, b its square, a height of the crests
Texture2D gRockShade : register(t6); // r = shadows of the rocks, g = the ground at their feet
Texture2D gFloorShade : register(t11); // loadFloor(): what stands on a floor of the game's own does to it: r shadow, g close under something, b dust and dirt round our buildings, 1 - a their concrete
Texture2DArray gSlabs : register(t13); // loadMaterials(): the concrete round our own buildings (floorDust)
Texture2D gSurface : register(t12); // textures/f14_skin.py, linear: rg normal (OpenGL, +Y up), b roughness, a metallic; there when gLight.y = 2, or 5 for a giant enemy (and gLight.x = 0)
cbuffer Floor : register(b4) // the camera of the whole view, as CloudParams; bound only where there is such a floor
{
    float4 gFloorRight, gFloorDown, gFloorAhead, gFloorEye, gFloorMiddle;
    float4 gFloorAt;   // first corner on the map, metres; 1 / width, 1 / height
    float4 gFloorHigh; // x: height of the floor
};
cbuffer Rocks : register(b2)
{
    float4 gRockArea; // where that lies on the map, in tiles: first corner, 1 / side; w > 0 when there are rocks: how dark the ground at their feet is, 1 = as usual
    float4 gDish[7];  // radar dishes: x, z of the foot in metres over the map; z = 1: the big kind; w = 1 while the bowl is whole
    float4 gYard[7];  // first corner of gYardShade, metres over the map; 1 / side; w = 1 when it is there
};
// CLOUD SHAPE
// Past its edges the game lays the map out again, each copy the mirror image of the one before it. m: a place on the map, in tiles; where that copy has it.
float2 copied(float2 m)
{
    float2 n = float2(gEast.w, gSouth.w), odd = frac(abs(n) * 0.5) * 2.0;
    return (n + odd) * 40.0 + m * (1.0 - 2.0 * odd);
}
// The light on the ground, 1 = the photograph as it is: sun, softer light from the sky, shadows of mountains and clouds.
float3 groundLight(float2 uv)
{
    float2 m = gGround.xy + uv;
    float4 land = gLand.Sample(gLandSamp, m / 40.0);
    // The clouds between here and the sun (0.4866, 0.6444, 0.59 in the map's axes).
    float cloud = 0.0;
    if (gLight.y > 0.0)
    {
        [unroll] for (int s = 0; s < 5; ++s)
        {
            float up = 1900.0 + 500.0 * s;
            float2 at = copied(m) * 512.0 + lToSun.xz / lToSun.y * up;
            float big = gCloudNoise.SampleLevel(gDetailSamp, float3(at.x + gWind.x, up - gWind.z, at.y + gWind.y) / 2340.0, 1).r;
            cloud += saturate((-cloudSkin(gCloudBody, gDetailSamp, float3(at.x, up, at.y), gWind) - (0.62 - big) * 368.0 + 20.0) / 260.0);
        }
        cloud = (1.0 - exp(-cloud * 2.2)) * gLight.y;
    }
    float sun = land.r * 2.0 * land.g;
    sun = sun > 1.0 ? 1.0 + (sun - 1.0) / (1.0 + 2.2 * (sun - 1.0)) : sun; // slopes toward the sun: brighter, but dull earth does not shine
    float3 light = lSunLight.rgb * sun * (1.0 - lShade.w * cloud) + lShade.rgb * land.b * (1.0 - 0.10 * cloud);
    // The radar dishes: the bowl as a round plate, the pedestal as a post, seen from the ground toward the sun.
    // (Most missions have none, nor radar bases: asked once, not seven times a pixel.)
    [branch] if (gDish[0].w + gDish[1].w + gDish[2].w + gDish[3].w + gDish[4].w + gDish[5].w + gDish[6].w > 0.0)
    for (int d = 0; d < 7; ++d)
    {
        float2 off = m * 512.0 - gDish[d].xy;
        if (gDish[d].w > 0.0 && gDish[d].z > 0.0 && dot(off, off) < 90000.0)
        {
            // The big one: only the bowl; tower and buildings are in gYardShade. Numbers: make_big.py.
            const float3 toSun = lToSun.xyz, axis = float3(0.0, 0.57358, 0.81915);
            float3 from = float3(off.x - 0.3, -64.18, off.y - 30.516);
            float to = -dot(from, axis) / dot(toSun, axis);
            if (to > 0.0)
                light -= lSunLight.rgb * sun * (1.0 - lShade.w * cloud) * (1.0 - smoothstep(48.4, 51.4, length(from + toSun * to))) * 0.9;
        }
        else if (gDish[d].w > 0.0 && gDish[d].z <= 0.0 && dot(off, off) < 40000.0)
        {
            const float3 toSun = lToSun.xyz, axis = float3(-0.20953, 0.84031, -0.49997);
            float3 from = float3(off.x + 6.986, -59.017, off.y + 10.899); // from the middle of the rim
            float3 hit = from + toSun * (-dot(from, axis) / dot(toSun, axis));
            float dark = 1.0 - smoothstep(31.0, 33.6, length(hit)) ;
            float along = clamp(dot(off, toSun.xz) / -dot(toSun.xz, toSun.xz) , 0.0, 44.0 / toSun.y); // how far up the post the ray passes it closest
            float2 near_ = off + toSun.xz * along;
            float post = lerp(11.8, 8.0, saturate(along * toSun.y / 24.0));
            dark = max(dark, 1.0 - smoothstep(post - 1.2, post + 1.2, max(abs(near_.x), abs(near_.y))));
            light -= lSunLight.rgb * sun * (1.0 - lShade.w * cloud) * dark * 0.9 * gDish[d].w;
            light *= 1.0 - 0.22 * gDish[d].w * (1.0 - smoothstep(10.0, 19.0, max(abs(off.x), abs(off.y))));
        }
    }
    if (gRockArea.w > 0.0)
    {
        float2 rockAt = (m - gRockArea.xy) * gRockArea.z;
        float2 rocks = gRockShade.Sample(gLandSamp, rockAt).rg * all(rockAt == saturate(rockAt)); // the land goes on past the map's edge, the rocks do not
        light -= lSunLight.rgb * sun * (1.0 - lShade.w * cloud) * rocks.r * 0.92;
        light *= 1.0 - rocks.g * float3(0.16, 0.18, 0.20) * gRockArea.w;
    }
    float2 stepX = ddx(m) * 512.0, stepY = ddy(m) * 512.0;
    [branch] if (gYard[0].w > 0.0) // they are filled from the first on
    [loop] for (int y = 0; y < 7; ++y)
    {
        float2 at = (m * 512.0 - gYard[y].xy) * gYard[y].z;
        if (gYard[y].w > 0.0 && all(at > 0.0) && all(at < 1.0))
        {
            float2 yard = gYardShade.SampleGrad(gLandSamp, float3(at, y), stepX * gYard[y].z, stepY * gYard[y].z).rg;
            light -= min(lSunLight.rgb * sun * (1.0 - lShade.w * cloud) * yard.r * 0.9, max(light - 0.30, 0.0));
            light *= 1.0 - 0.45 * yard.g;
        }
    }
    light = lerp(float3(1.0, 1.0, 1.0), light, gLight.x);
    for (int k = 0; k < 4; ++k)
        if (gBoom[k].w > 0.0)
        {
            float2 d = m - gBoom[k].xy;
            float r = (dot(d, d) + gBoom[k].z * gBoom[k].z) / 0.028;
            light += float3(2.6, 1.35, 0.5) * gBoom[k].w * gLight.x / (1.0 + r * r);
        }
    return light;
}
)HLSL" R"HLSL(
// Streams of sand the wind drives over the ground. m: metres over the map; gFog.w: seconds.
float3 blowingSand(float3 rgb, float2 m)
{
    float t = gFog.w;
    float2 a = float2(m.x * lWind.x + m.y * lWind.y, m.y * lWind.x - m.x * lWind.y); // along the wind and across it
    float gust = gCloudNoise.Sample(gDetailSamp, float3(a.x - t * 24.0, 90.0, a.y) / float3(3300.0, 400.0, 2100.0)).r;
    a.y += 60.0 * (gCloudNoise.Sample(gDetailSamp, float3(a.x - t * 20.0, 300.0, a.y) / 1400.0).r - 0.5);
    float n = gCloudNoise.Sample(gDetailSamp, float3((a.x - t * 34.0) / 1900.0, t * 0.017 + a.y / 2900.0, a.y / 370.0)).r * 0.55 +
              gCloudNoise.Sample(gDetailSamp, float3((a.x - t * 46.0) / 830.0, 0.5 + t * 0.03 - a.y / 1700.0, a.y / 131.0)).r * 0.45;
    float sand = smoothstep(0.38, 0.95, n) * smoothstep(0.30, 0.85, gust) * min(0.62 * gLight.z * lWind.z, 0.9);
    return lerp(rgb, (lDrift.rgb * 255.0) * (0.55 + 0.45 * saturate(dot(rgb, float3(0.3, 0.59, 0.11)) / 90.0)), sand);
}
)HLSL" R"HLSL(
// The sea and lakes (lSea.w > 0): waves that mirror the sky and glitter in the sun, white caps, darker under clouds. photo: the ground's picture there,
// 0..1; m: metres over the map; light: groundLight there. The waves' picture evens out with the distance; its lost slopes then widen
// the glitter instead, so that nothing sparkles from one picture to the next.
float3 water(float3 photo, float2 m, float3 light, float shore, float2 pixel)
{
    float t = gFog.w;
    float3 ray = normalize(float3((pixel - gView.xy) / gView.zw, 1.0));
    float3 d = float3(dot(ray, gEast.xyz), dot(ray, gAir.xyz), dot(ray, gSouth.xyz));
    float2 a = float2(m.x * lWind.x + m.y * lWind.y, m.y * lWind.x - m.x * lWind.y); // along the wind and across it
    float4 w0 = gWaves.Sample(gDetailSamp, float2(a.x - t * 14.0, a.y) / 331.0);
    float4 w1 = gWaves.Sample(gDetailSamp, float2(a.x * 0.93 + a.y * 0.37 - t * 6.5, a.y * 0.93 - a.x * 0.37 + t * 1.2) / 83.0);
    float4 w2 = gWaves.Sample(gDetailSamp, float2(a.x * 0.88 - a.y * 0.47 - t * 26.0, a.y * 0.88 + a.x * 0.47) / 1510.0);
    float2 s1 = float2(w1.x * 0.93 - w1.y * 0.37, w1.y * 0.93 + w1.x * 0.37), s2 = float2(w2.x * 0.88 + w2.y * 0.47, w2.y * 0.88 - w2.x * 0.47);
    float2 s = (w0.xy + 0.85 * s1 + 0.55 * s2) * lWaves.x;
    float rough = (w0.z - dot(w0.xy, w0.xy) + 0.72 * (w1.z - dot(w1.xy, w1.xy)) + 0.30 * (w2.z - dot(w2.xy, w2.xy))) * lWaves.x * lWaves.x * 0.5 + 0.0018;
    s = float2(s.x * lWind.x - s.y * lWind.y, s.y * lWind.x + s.x * lWind.y);
    float3 n = normalize(float3(-s.x, 1.0, -s.y));
    float facing = saturate(dot(n, -d)), wide = sqrt(rough);
    float mirror = (0.02 + 0.98 * pow(1.0 - facing, 5.0 * exp(-2.69 * wide)) / (1.0 + 22.7 * pow(wide, 1.5))) * lWaves.w;
    float3 back = reflect(d, n);
    float open = saturate(dot(light, float3(0.3, 0.59, 0.11))); // darker under clouds and in the shadow of mountains
    float3 sky = (lToSun.w > 0.0 ? skyMirror(gCloudBody, gDetailSamp, gWind, float3(m.x, 0.0, m.y), normalize(float3(back.x, max(back.y, 0.0) + wide * 0.8, back.z)), gGround.w, 0.6) : skyColour(max(back.y, 0.0) + wide * 0.8, dot(back, lToSun.xyz), 300.0, gGround.w, 1.0)) * lerp(0.80, 1.0, open);
    float pale = saturate((dot(photo, float3(0.3, 0.59, 0.11)) - 0.13) * 6.0);
    float3 body = lerp(lSea.rgb, photo * lerp(0.85, 1.35, pale), lSeaShallow.w * lerp(0.35, 1.0, pale)) + lSeaShallow.rgb * 0.22 * saturate(w0.a * 0.5 + w2.a * 0.5) * lWaves.x;
    float3 rgb = lerp(body * light, sky, saturate(mirror));
    // The sun's glitter.
    float sunny = saturate((dot(light, float3(0.3, 0.59, 0.11)) - 0.45) / 0.5);
    float3 h = normalize(lToSun.xyz - d);
    float2 off = float2(-h.x, -h.z) / max(h.y, 0.05) - s;
    float glint = exp(-dot(off, off) / (2.0 * rough)) / (6.2832 * rough) * 0.028 / (4.0 * pow(max(h.y, 0.3), 4.0) * max(-d.y, 0.08));
    rgb += lGlow.rgb * lWaves.z * sunny * 0.62 * (1.0 - exp(-glint * 1.6));
    // White caps, more of them where the wind presses down.
    float gust = gCloudNoise.Sample(gDetailSamp, float3(a.x - t * 9.0, 40.0, a.y) / float3(2900.0, 500.0, 1900.0)).r;
    float crest = w0.a * 0.62 + w1.a * 0.38 + w2.a * 0.30;
    float near_ = saturate(rough < 0.0 ? 0.0 : 1.0 - length(fwidth(a)) / 9.0);
    float caps = smoothstep(0.62, 1.05, crest + (gust - 0.5) * 0.55 + (lWaves.y - 1.0) * 0.30) * near_ + 0.018 * gust * (1.0 - near_);
    // Foam is lace, not a white lump: torn along the wind, thin at the edges. (Far off the small pictures of the map give its mean: no flicker.)
    float lace = gWaves.Sample(gDetailSamp, float2(a.x * 0.6 - t * 1.5, a.y) / 23.0).a * 0.6 + gWaves.Sample(gDetailSamp, float2(a.y * 0.8 + a.x * 0.3, a.x * 0.5 - a.y * 0.2) / 9.0).a * 0.4;
    caps *= lerp(0.16, 1.0, smoothstep(0.34, 0.72, lace + caps * 0.12));
    float surf = smoothstep(0.30, 0.52, shore) * (1.0 - smoothstep(0.55, 0.90, shore)) * smoothstep(0.35, 0.75, w1.a * 0.4 + gust * 0.7 + 0.15 * sin(t * 0.5 + shore * 14.0));
    float foam = saturate(caps * min(lWaves.y, 1.0) + surf * 0.75);
    if (gRockArea.w > 0.0)
    {
        // Round what stands in the water.
        float feet = gRockShade.Sample(gLandSamp, (m / 512.0 - gRockArea.xy) * gRockArea.z).g;
        foam = max(foam, smoothstep(0.42, 0.85, feet * 0.75 + (w1.a - 0.5) * 0.55 + (gust - 0.5) * 0.35 + 0.10 * sin(t * 0.9 + feet * 9.0)) * step(0.02, feet) * 0.9 * lerp(0.35, 1.0, smoothstep(0.30, 0.62, lace + feet * 0.12)));
    }
    rgb = lerp(rgb, float3(0.80, 0.84, 0.86) * light, foam * 0.85);
    return rgb;
}
)HLSL" R"HLSL(
// Detail finer than the map's photograph. m counts tiles across the whole map, so it runs on over the tiles' edges.
// Its mipmaps even out, so it goes by itself where it is too far away to see.
float3 groundDetail(float3 rgb, float2 uv)
{
    float2 m = gGround.xy + uv;
    float2 turned = float2(m.x * 0.8 - m.y * 0.6, m.x * 0.6 + m.y * 0.8);
    float3 soft = gTex.SampleBias(gSamp, uv * gUvScale, 2.5).rgb * 255.0;
    float light = dot(soft, float3(0.3, 0.59, 0.11));
    // The rocks of the photograph are darker and greyer than its sand.
    float sand = saturate((light - 66.0) / 22.0) * saturate((soft.r - soft.b - 22.0) / 18.0), bushes = 1.0;
    float3 leaves = float3(0.40, 0.50, 0.42);
    if (lGround.x > 1.5)
    {
        // 2 grass and earth: soft; 3 snow (pale) and rock; 4 burnt earth: hard and cracked.
        sand = lGround.x < 2.5 ? 0.45 + 0.55 * saturate((light - 40.0) / 50.0) : lGround.x < 3.5 ? saturate((light - 85.0) / 50.0) : 0.25;
        bushes = lGround.x < 2.5 ? 1.25 : 0.0;
        leaves = float3(0.52, 0.62, 0.50);
    }
    float4 wide = gDetail.Sample(gDetailSamp, turned * 0.21) - 0.5;
    float4 near = gDetail.Sample(gDetailSamp, m * 1.0);
    float4 fine = gDetail.Sample(gDetailSamp, turned * 4.3);
    float bush = max(near.b, gDetail.Sample(gDetailSamp, turned * 1.63 + 0.37).b);
    float rock = (near.r - 0.5) * 1.5 + (fine.r - 0.5) * 0.9;
    float dune = (near.g - 0.5) * 0.8 + (fine.g - 0.5) * 0.8;
    if (abs(lGround.x - 3.0) < 0.5) // snow lies smooth, wind has only just marked it; the stones between are half covered
    {
        dune = (near.a - 0.5) * 0.5 + (fine.g - 0.5) * 0.14;
        rock *= 0.6;
    }
    if (lGround.x > 3.5) // burnt earth and rubble: grains and patches, the folds of the desert's rock would look like fur
    {
        rock = (near.a - 0.5) * 0.7 + (near.g - 0.5) * 0.45 + (fine.g - 0.5) * 0.5;
        dune = (near.a - 0.5) * 0.6 + (fine.g - 0.5) * 0.4;
    }
    float shade = lerp(rock, dune, sand) + wide.a * 0.55;
    if (lGround.x > 1.5 && lGround.x < 2.5)
    {
        // Shores: the photograph is bluish white there, like surf. On dry land that is pale sand and stone: no blue, and calmer.
        float shore = saturate((soft.b - soft.r - 2.0) / 16.0) * saturate((light - 55.0) / 35.0);
        rgb = lerp(rgb, lerp(light, dot(rgb, float3(0.3, 0.59, 0.11)), 0.45) * float3(0.98, 0.93, 0.80), shore * 0.85);
        shade *= 1.0 - 0.45 * shore;
    }
    rgb *= max(1.0 + shade * gGround.z, 0.0);
    // Wide patches also differ a little in colour: paler dust, redder earth.
    rgb *= 1.0 + float3(0.10, 0.0, -0.12) * wide.a * gGround.z;
    // Dry bushes, denser in some places, few among the rocks.
    bush *= saturate(0.55 - wide.a * 2.2) * lerp(0.35, 1.0, sand) * saturate(gGround.z) * bushes;
    rgb *= lerp(float3(1.0, 1.0, 1.0), leaves, saturate(bush)) * (1.0 + 0.08 * sand * saturate(gGround.z)); // as light as before on average
    return min(rgb, 255.0);
}
struct VSIn
{
    float2 pos : POSITION;
    float depth : DEPTH;
    float4 col : COLOR;
    float3 stq : TEXCOORD0;
    float fog : FOG;
    float4 uvc : TEXCOORD1;
    float zb : ZBASE;
    float zd : ZDELTA;
    float3 n : NORMAL;
    float3 rim : RIM;
};
struct VSOut
{
    float4 pos : SV_Position;
    float4 col : COLOR;
    float3 stq : TEXCOORD0;
    float fog : FOG;
    nointerpolation float4 uvc : TEXCOORD1;
    nointerpolation float zb : ZBASE;  // integer GS Z of the triangle's first vertex
    noperspective float zd : ZDELTA;   // GS Z minus zb, interpolated (small, so precise)
    noperspective centroid float3 n : NORMAL;   // roundCorners(), or 0. centroid: at the dot's middle, which may lie beside a narrow face, it was wrong: rows of sparks. So no ddx of it
    noperspective centroid float zc : ZINSIDE; // zd at a place inside the face
    noperspective float3 rim : RIM; // how far the three edges of the face are, 1 = as far as the console's rounding can move them
};
VSOut vsMain(VSIn i)
{
    VSOut o;
    float2 ndc = i.pos * gInvSize * 2.0 - 1.0;
    o.pos = float4(ndc.x, -ndc.y, i.depth, 1.0);
    o.col = i.col;
    o.stq = i.stq;
    o.fog = i.fog;
    o.uvc = i.uvc;
    o.zb = i.zb;
    o.zd = i.zd, o.zc = i.zd;
    o.n = i.n, o.rim = i.rim;
    return o;
}
// All colour maths in GS byte units (0..255; alpha 0x80 = 1.0), as the GS pixel pipeline does it.
// Depth: the GS interpolates Z and truncates it to an integer before the test, so a surface lying just above
// another (runways on the ground) ties with it and, under GEQUAL, the later draw wins. Unrounded depth let
// the ground poke through the airport in triangles that flickered with distance. Interpolating the whole Z
// in float is off by about one unit at Z near 2^24, which still flipped some ties, so each triangle carries
// its first vertex's integer Z (zb, flat) and only the small difference is interpolated (zd):
// floor(zb + zd) = zb + floor(zd) exactly. Depth is Z / 2^32. (SV_DepthLessEqual would keep early depth
// rejection, but fxc rejects it here.)
struct PSOut
{
    float4 col : SV_Target;
#ifdef GS_INT_DEPTH
    float depth : SV_Depth;
#endif
};
float4 psColour(VSOut i);
PSOut psMain(VSOut i)
{
    PSOut o;
    o.col = psColour(i);
#ifdef GS_INT_DEPTH
    // Planes: inside the F-14 walls end under its skin at every joint. The console rounds corners to a sixteenth of its big dots, so their edges stick out
    // through the skin by a drawn dot or so, now here, now there; and taken at the dot's middle, beside such a wall, its depth ran out through the skin too.
    // Rows of sparks and dashes along the joints, seen from close by. So depth is taken inside the face, and its very edge lies 6 mm farther back (2.5 cm: the flaps came through the wing): the wall
    // is behind the skin, while two pieces of skin that meet stay equal. 1.6e7: m_zScale. Exposure 1.001: the old way, for tests/flash.sh.
    float zd = floor(i.zd);
    if (gLight.y > 1.5 && gLight.y < 4.5 && gLight.x <= 0.0 && gSky.w > 0.0 && lPlaneFinish.y != 1.001)
        zd = floor(i.zc - saturate(2.0 - min(i.rim.x, min(i.rim.y, i.rim.z))) * 0.006 * 1.6e7 * i.stq.z * i.stq.z);
    // A flat roof higher than the eye shows its underside, hidden by the wall in front. But Z is written once for a whole pixel, as it is in the pixel's
    // middle, and in the last pixel of the wall the middle can lie past the roof's edge, where the roof's plane runs on toward us: dashes of
    // sunlit roof along the top of the wall. Such surfaces take the farthest Z in the pixel, and lose where both are the same whole number.
    float q = i.stq.z; // 1 / distance: even over the picture, as Z is
    float2 to = i.pos.xy - gView.xy;
    float3 face = float3(ddx(q) * gView.z, ddy(q) * gView.w, q - ddx(q) * to.x - ddy(q) * to.y); // points away from the eye
    if (gTme != 0 && gView.z > 0.0 && dot(face, gAir.xyz) > 0.98 * length(face) && dot(face, face) > 0.0)
        zd = floor(i.zd - 0.5 * (abs(ddx(i.zd)) + abs(ddy(i.zd)))) - 1.0;
    if (gLight.w > 1.35 && gLight.w < 1.45 && gAir.w > 1.0) // the splash round a ship: as if it lay 0.6 m over the sea
    {
        float up = min(0.6, gAir.w * 0.1);
        zd += floor(1.6e7 * i.stq.z * up / (gAir.w - up));
    }
    o.depth = clamp(i.zb + zd, 0.0, 4294967295.0) * (1.0 / 4294967296.0);
#endif
    return o;
}
// How squarely the pixel looks at the sun: 1 = straight into it.
float towardSun(float2 pixel)
{
    return dot(normalize(float3((pixel - gView.xy) / gView.zw, 1.0)), gSun.xyz);
}
// How much of the sun the clouds let through: the mean over its disc.
float sunSeen()
{
    if (gSun.w <= 0.0 || gSun.z <= 0.05)
        return 1.0;
    float2 at = gSun.xy / gSun.z;
    float sum = 0.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x)
        {
            float2 uv = (gView.xy + (at + float2(x, y) * 0.014) * gView.zw) / (gView.xy * 2.0);
            sum += gClouds.SampleLevel(gLandSamp, saturate(uv), 0).a;
        }
    return sum / 25.0;
}
float3 sunGlow(float c)
{
    c = saturate(c);
    return lGlow.rgb * float3(1.0, 0.977, 0.971) * (lGlowNear.w * pow(c, 9.0));
}
// Fire and smoke are drawn after our clouds: how much of them is seen, by the clouds in front of them, and how softly they end at
// the ground and at walls instead of along a straight line. gGround.xy: the game's depth = x + y / distance.
float metresTo(VSOut i) // only where gGround holds the game's depth: see above
{
    float q = (i.zb + i.zd - gGround.x) / gGround.y;
    return q < 1.0 / 40000.0 ? 40000.0 : 1.0 / q;
}
float fireSeen(VSOut i)
{
    float q = (i.zb + i.zd - gGround.x) / gGround.y;
    float away = q < 1.0 / 40000.0 ? 40000.0 : 1.0 / q; // straight ahead
    float2 uv = saturate(i.pos.xy / (gView.xy * 2.0));
    float4 round4 = gBehind.GatherRed(gLandSamp, uv);
    float behind = max(max(round4.x, round4.y), max(round4.z, round4.w)); // the farthest: no dark rim round a plane in front of it
    float3 ray = float3((i.pos.xy - gView.xy) / gView.zw, 1.0);
    float up = dot(ray, gAir.xyz); // metres it climbs for each metre ahead
    if (lSea.w > 0.0 && up < -1e-4 && gAir.w > 0.0) // the sea is not always in that picture: then it is the bottom, and smoke ended at the water in a hard line
        behind = min(behind, gAir.w / -up);
    // Looking along the ground, some metres behind are only a hand's breadth above it: the fade is by height, 6 m for a fireball, 2 for the rest.
    float soft = smoothstep(0.0, 1.0, (behind - away) / clamp((gSky.x > 4.5 ? 6.0 : 2.0) / max(-up, 0.02), 2.0, clamp(away * 0.12, 2.0, 60.0)));
    float from = 0.0, to = min(behind, 40000.0); // the part of the way that lies among the clouds
    if (abs(up) > 1e-5)
    {
        float a = (1300.0 - gAir.w) / up, b = (8980.0 - gAir.w) / up; // kCloudLow, kCloudHigh
        from = max(from, min(a, b));
        to = min(to, max(a, b));
    }
    else if (gAir.w < 1300.0 || gAir.w > 8980.0)
        to = -1.0;
    float part = to > from ? saturate((away - from) / max(to - from, 1.0)) : 0.0;
    // Where the clouds really are along the view (psMarch): before them nothing is hidden, behind them all that they hide. Of the four pixels round.
    float4 begin4 = gBehind.GatherGreen(gLandSamp, uv), mid4 = gBehind.GatherBlue(gLandSamp, uv), end4 = gBehind.GatherAlpha(gLandSamp, uv), seen4 = gClouds.GatherAlpha(gLandSamp, uv);
    float4 real4 = away < mid4 ? 0.5 * saturate((away - begin4) / max(mid4 - begin4, 1.0)) : 0.5 + 0.5 * saturate((away - mid4) / max(end4 - mid4, 1.0));
    float4 open4 = begin4 < 0.0 ? pow(max(seen4, 1e-4), part) : 1.0 - (1.0 - seen4) * real4;
    float2 small;
    gBehind.GetDimensions(small.x, small.y);
    float2 f = frac(uv * small - 0.5);
    // Dozens of puffs lie over one another, and each shone through a thick cloud by the few parts in a hundred that it lets through: together a dark smudge on the
    // cloud. So the cloud counts more than once for each of them; what is quite clear stays clear, and what is nearly hidden is hidden.
    float open = saturate(lerp(lerp(open4.w, open4.z, f.x), lerp(open4.x, open4.y, f.x), f.y) * 1.03 - 0.03);
    return soft * pow(open, gSky.x > 4.5 ? 2.2 : 1.6);
}
)HLSL" R"HLSL(
// Smoke is painted in its colours by day. At night it has only the light there is; without this it hung over the dark land brown and pale.
float3 smokeLight() { return min((lObjShade.rgb * 0.95 + lObjSun.rgb * 0.6) / float3(0.75, 0.76, 0.78), 1.0); }
// The game's fireballs are puffs, each laid on twice: once darkening, once in one orange, which burns out to flat yellow with a black
// rim. Here each is a simulated burst (living_skies/models/make_films.py) at its own age: the game fades a puff from 44 to 0, and the
// older ones of a trail are fainter. Colour comes times cover (kBlendPre).
float4 fireball(VSOut i)
{
    bool trail = i.col.g * 255.0 > 2.5 && i.col.g * 255.0 < 7.5; // behind a part of a destroyed plane: red its age, blue how hot, alpha how much
    bool water = trail && i.col.g * 255.0 > 3.5 && i.col.g * 255.0 < 4.5, dust = trail && i.col.g * 255.0 > 4.5 && i.col.g * 255.0 < 5.5; // thrown up by a crash (ps2_crash.inl)
    bool steam = trail && i.col.g * 255.0 > 6.5; // from the chimneys of a refinery (dogfight::hookSteam)
    float old = trail ? saturate((i.col.r * 255.0 - 10.0) / 200.0) : 0.0;
    float fuel = trail ? saturate((i.col.b * 255.0 - 150.0) / 80.0) : 0.0; // a whole tank of it (ps2_crash.inl): burns longer
    float life = trail ? 44.0 - 40.0 * saturate(pow(saturate(old / (lerp(0.08, 0.22, min(i.col.b * 255.0 / 128.0, 1.0)) + 0.18 * fuel)), lerp(0.7, 1.15, fuel))) : i.col.a * 255.0;
    float2 uv = trail ? i.stq.xy / i.stq.z : float2((i.stq.x / i.stq.z - 0.5) * 2.0, i.stq.y / i.stq.z);
    if (trail && i.col.g * 255.0 > 5.5)
    { // over a burning target (dogfight::putSmokes), steam: the picture holds two puffs, one over the other (4.1, 5.1) or side by side
        if (frac(gSky.x) > 0.05)
            uv.y = frac(min(uv.y, 0.9999) * 2.0);
        else
            uv.x = frac(min(uv.x, 0.9999) * 2.0);
    }
    float2 out2 = uv * 2.0 - 1.0;
    float at = clamp((44.0 - life) * 1.6 + 14.0 * dot(out2, out2), 0.0, 46.99); // it cools from the outside in
    float4 t = lerp(gPuffs.Sample(gLandSamp, float3(uv, floor(at))), gPuffs.Sample(gLandSamp, float3(uv, floor(at) + 1.0)), frac(at));
    // The puffs are turned every way: which side is up is seen on the picture.
    float2 dx = ddx(uv), dy = ddy(uv);
    float fine = gPuffs.CalculateLevelOfDetail(gLandSamp, uv);
    [branch] if (t.a < 0.003) // the empty part of a puff, a third of it and more: nothing to work out (many of them lie over one another)
        return 0.0;
    float step = 0.022;
    float2 right = dx / max(length(dx), 1e-9) * step, down = dy / max(length(dy), 1e-9) * step;
    float slice = floor(at);
    float across = gPuffs.SampleLevel(gLandSamp, float3(uv + right, slice), fine).b - gPuffs.SampleLevel(gLandSamp, float3(uv - right, slice), fine).b;
    float along = gPuffs.SampleLevel(gLandSamp, float3(uv + down, slice), fine).b - gPuffs.SampleLevel(gLandSamp, float3(uv - down, slice), fine).b;
    float lit = saturate(0.5 + (along * 0.9 + across * 0.45) * 5.5);
    float3 smoke = float3(0.105, 0.088, 0.075) + lit * float3(0.36, 0.30, 0.245) * (0.5 + 0.5 * t.r);
    bool fuelFire = trail && i.col.g * 255.0 > 5.5 && !steam; // the column over a burning target
    smoke *= fuelFire ? lerp(smokeLight(), 1.0, 0.25) : smokeLight();
    float h = t.g * clamp(0.6 + 0.4 * (life - 22.0) / 22.0, 0.3, 1.0) * (1.0 + 0.4 * saturate((life - 41.0) / 3.0)); // the last: the flash
    float3 fire = lerp(float3(0.05, 0.02, 0.01), float3(0.42, 0.09, 0.02), saturate(h / 0.22));
    fire = lerp(fire, float3(0.92, 0.34, 0.07), saturate((h - 0.22) / 0.23));
    fire = lerp(fire, float3(1.0, 0.60, 0.20), saturate((h - 0.45) / 0.23));
    fire = lerp(fire, float3(1.0, 0.84, 0.50), saturate((h - 0.68) / 0.18));
    fire = lerp(fire, float3(1.0, 0.96, 0.80), saturate((h - 0.86) / 0.14));
    float burning = saturate((h - 0.10) / 0.35);
    if (steam)
    {
        burning = 0.0;
        smoke = (lObjShade.rgb * 0.95 + lObjSun.rgb * (0.20 + 0.55 * lit)) * lerp(0.95, 0.75, old) * (0.80 + 0.20 * lit);
        if (gFge != 0) // steam has no colour of its own: it takes that of the air it stands in
        {
            float3 air = gFog.rgb / 255.0;
            float grey = dot(smoke, float3(0.3, 0.59, 0.11)), most = max(air.r, max(air.g, air.b));
            smoke = lerp(smoke, grey * lerp(1.0, air / max(most, 0.02), 0.75) * 1.25, saturate(most * 8.0) * 0.8);
        }
    }
    if (water || dust)
    {
        burning = 0.0;
        smoke = (lObjShade.rgb * 0.95 + lObjSun.rgb * (0.25 + 1.0 * lit)) * (water ? float3(0.90, 0.94, 0.96) : lDrift.rgb * 0.72);
    }
    float a = t.a * 0.92 * (trail ? i.col.a * 255.0 / 128.0 : pow(saturate(life / 26.0), 1.3));
    if (steam)
        a *= 1.0 - smoothstep(0.55, 0.98, length(out2)); // the late pictures of the burst reach the edge: no corners in the air
    if (trail && !steam)
        smoke *= lerp(0.55, 0.95, old); // burning fuel: nearly black at first
    if (fuelFire) // the flames under it light it from below
        smoke += float3(0.55, 0.20, 0.05) * (0.35 + 0.65 * saturate(0.5 - along * 5.0)) * exp(-old * 9.0) * saturate(i.col.b * 255.0 / 70.0);
    a *= lerp(1.0, saturate(burning * 1.4), fuel * saturate((life - 32.0) / 9.0)); // while it is all flame its puffs have no dark rims
    if (gSky.x > 4.5)
    {
        a *= fireSeen(i);
        if (trail) // it goes with the haze as what it rises from: over a base that could not be seen any more its smoke still hung in the air
            a *= gFge != 0 ? saturate(i.fog / 255.0) : gameFog(metresTo(i), 0.0);
    }
    float cover = a * lerp(0.75, 1.0, burning);
    float3 rgb = lerp(smoke, fire, burning);
    if (gFge != 0)
        rgb = lerp(gFog.rgb / 255.0, rgb, saturate(i.fog / 255.0));
    return float4(rgb * cover, cover);
}
)HLSL" R"HLSL(
// The floors and walls of the big bases have pictures of half a metre and more for each dot: a blur from close by. They get the grain
// and stains of concrete, laid on the picture itself so that it stays where it is. Fine pictures (planes, vehicles) are left alone,
// and far off the small versions of gDetail give its mean, no change.
float plainGrain(float2 uv, float away)
{
    uint w, h;
    gTex.GetDimensions(w, h);
    float2 dots = uv * float2(w, h) / (w > 512 ? 8.0 : 1.0); // our pictures are 8 times as fine as the game's
    float2 dx = ddx(dots), dy = ddy(dots);
    float a = dot(dx, dx), b = dot(dy, dy), c = dot(dx, dy);
    float across = sqrt(max((a + b - sqrt((a - b) * (a - b) + 4.0 * c * c)) * 0.5, 1e-12)); // dots in a pixel, the way the surface is not foreshortened
    float metre = away / gView.z / across; // the size of a dot, the same all over a surface
    if (metre < 0.18)
        return 1.0;
    // Stains and grain of one size in metres on every surface: between the two nearest doublings, so nothing jumps.
    float size = clamp(log2(metre), -2.5, 4.0), low = floor(size), grain = 0.0;
    for (int n = 0; n < 2; ++n)
    {
        float k = exp2(low + n);
        float2 m = dots * k, mx = dx * k, my = dy * k;
        float2x2 turn = float2x2(0.8, -0.6, 0.6, 0.8);
        float g = (gDetail.SampleGrad(gDetailSamp, mul(turn, m) / 61.0, mul(turn, mx) / 61.0, mul(turn, my) / 61.0).a - 0.5) * 0.22
                + (gDetail.SampleGrad(gDetailSamp, m / 17.0, mx / 17.0, my / 17.0).g - 0.5) * 0.34
                + (gDetail.SampleGrad(gDetailSamp, mul(turn, m) / 5.0, mul(turn, mx) / 5.0, mul(turn, my) / 5.0).g - 0.5) * 0.32;
        grain += g * (n == 0 ? 1.0 - (size - low) : size - low);
    }
    return 1.0 + smoothstep(0.18, 0.45, metre) * grain;
}
)HLSL" R"HLSL(
// The sky and the land in a plane's skin: soft, for it is dull paint; clearer the flatter one looks along it. In the canopy
// (pane) clear as in glass. The game sends no direction of its surfaces, so it is taken from the surface itself, and the panel lines of the picture
// bend it a little. Only on fine pictures (planes, vehicles), as in plainGrain. gGround.xy: the camera's place on the map, metres.
float4 skinSheen(float4 c, float2 uv, float2 pixel, float away, float sunny, bool pane, float3 skin)
{
    uint w, h;
    gTex.GetDimensions(w, h);
    float2 dots = uv * float2(w, h) / (w > 512 ? 8.0 : 1.0);
    float2 dx = ddx(dots), dy = ddy(dots);
    float a = dot(dx, dx), b = dot(dy, dy), k = dot(dx, dy);
    float metre = away / gView.z / sqrt(max((a + b - sqrt((a - b) * (a - b) + 4.0 * k * k)) * 0.5, 1e-12));
    float here = (1.0 - smoothstep(0.10, 0.18, metre)) * (1.0 - smoothstep(250.0, 900.0, away)) * lToSun.w;
    if (here <= 0.0)
        return c;
    float3 p = float3((pixel - gView.xy) / gView.zw, 1.0) * away, look = normalize(p), px = ddx(p), py = ddy(p);
    float3 n = cross(px, py);
    n /= max(length(n), 1e-12);
    n *= dot(n, look) > 0.0 ? -1.0 : 1.0;
    if (dot(skin, skin) > 0.2) // round where the model has flat faces
        n = normalize(skin);
    float det = dx.x * dy.y - dx.y * dy.x;
    if (!pane && abs(det) > 1e-12)
    {
        float2 e = 1.2 / float2(w, h);
        const float3 l = float3(0.3, 0.59, 0.11);
        float gu = dot(gTex.Sample(gSamp, (uv + float2(e.x, 0.0)) * gUvScale).rgb - gTex.Sample(gSamp, (uv - float2(e.x, 0.0)) * gUvScale).rgb, l);
        float gv = dot(gTex.Sample(gSamp, (uv + float2(0.0, e.y)) * gUvScale).rgb - gTex.Sample(gSamp, (uv - float2(0.0, e.y)) * gUvScale).rgb, l);
        float3 tu = (px * dy.y - py * dx.y) / det, tv = (py * dx.x - px * dy.x) / det; // the way the picture's x and y run
        n = normalize(n - (normalize(tu + 1e-9) * clamp(gu, -0.25, 0.25) + normalize(tv + 1e-9) * clamp(gv, -0.25, 0.25)) * 0.9);
    }
    float3 back = reflect(look, n);
    float facing = saturate(-dot(n, look)), grey = dot(c.rgb, float3(0.3, 0.59, 0.11)), sun = saturate(dot(back, gSun.xyz));
    float3 d = float3(dot(back, gEast.xyz), dot(back, gAir.xyz), dot(back, gSouth.xyz));
    float3 seen = skyMirror(gCloudBody, gDetailSamp, gWind, float3(gGround.x, gAir.w, gGround.y), d, gGround.w, pane ? 0.0 : 1.0);
    if (pane)
    {
        // 0.7 of this is seen, whatever is behind it (the game's blend).
        float much = (0.28 + 0.34 * pow(1.0 - facing, 3.0)) * here;
        c.rgb = lerp(c.rgb, seen * 1.3, much) + lGlow.rgb * (1.1 * pow(sun, 260.0) + 0.20 * pow(sun, 24.0)) * here;
        return c;
    }
    // Paint keeps its colour: what it mirrors makes it lighter and darker (times, not over it: laid over it like a veil, a black tail turned grey).
    // Only looked at along the skin does some of the sky itself lie on top.
    const float3 l = float3(0.3, 0.59, 0.11);
    float usual = max(dot(skyColour(0.45, 0.0, 300.0, gGround.w, 1.0), l), 0.05), bright = dot(seen, l);
    float3 by = clamp(lerp(float3(bright, bright, bright), seen, 0.35) / usual, 0.55, 1.6);
    c.rgb *= lerp(1.0, by, 0.40 * here);
    c.rgb += seen * (0.012 + 0.15 * pow(1.0 - facing, 4.0)) * here;
    c.rgb += lGlow.rgb * (0.20 * pow(sun, 7.0) + 0.05 * pow(sun, 30.0)) * here * (0.35 + 0.65 * sunny) * (0.20 + 0.80 * saturate(grey * 2.5));
    return c;
}
)HLSL" R"HLSL(
// PLANE LIGHT. The light on a plane whose surface is known (gSurface), instead of the game's one flat light a corner. c: what the drawing would have
// given; paint: its picture alone; game: the game's light, 1 = the picture as it is. Numbers: lPlane..., looks/plane.txt. Sums are made in light,
// not in screen brightness: colours squared here, the root taken at the end.
float4 planeLight(float4 c, float3 paint, float game, float2 uv, float2 pixel, float away, bool pane, float3 skin)
{
    float3 p = float3((pixel - gView.xy) / gView.zw, 1.0) * away, look = normalize(p), px = ddx(p), py = ddy(p);
    float3 n = cross(px, py);
    n /= max(length(n), 1e-12);
    n *= dot(n, look) > 0.0 ? -1.0 : 1.0;
    if (dot(skin, skin) > 0.2)
        n = normalize(skin);
    float4 made = gLight.y > 2.5 ? float4(0.5, 0.5, gLight.y > 3.5 ? lPlaneShape.w : lPlaneShape.z, 0.0) : gSurface.Sample(gSamp, uv * gUvScale); // a plane without maps of its own: even paint
    if (pane) made = float4(0.5, 0.5, 0.1216, 0.0); // glass is glass, whatever the maps say of that place
    float2 dx = ddx(uv), dy = ddy(uv);
    float det = dx.x * dy.y - dx.y * dy.x;
    if (abs(det) > 1e-14)
    {
        // No tangents come with the model: the way the picture runs over the skin is taken from the pixels next to it. The map's +Y is up in the
        // picture and our v runs down it (Direct3D), hence the minus at the second one.
        float3 tu = (px * dy.y - py * dx.y) / det, tv = -(py * dx.x - px * dy.x) / det;
        tu -= n * dot(n, tu), tv -= n * dot(n, tv);
        float2 bump = made.rg * (255.0 / 127.5) - 1.0;
        float deep = sqrt(saturate(1.0 - dot(bump, bump)));
        bump *= lPlaneMaps.x * saturate(-dot(n, look) * 2.5); // looked along, lines would only be scratches
        n = normalize(tu / max(length(tu), 1e-9) * bump.x + tv / max(length(tv), 1e-9) * bump.y + n * max(deep, 0.05));
    }
    float3 back = reflect(look, n), sunAt = lToSun.xyz, flat = normalize(float3(sunAt.x, 0.04, sunAt.z)); // the horizon under the sun
    float3 nw = float3(dot(n, gEast.xyz), dot(n, gAir.xyz), dot(n, gSouth.xyz)), bw = float3(dot(back, gEast.xyz), dot(back, gAir.xyz), dot(back, gSouth.xyz));
    float3 lw = float3(dot(look, gEast.xyz), dot(look, gAir.xyz), dot(look, gSouth.xyz));
    float nv = saturate(-dot(n, look)), edge = 1.0 - nv;
    float rough = clamp(made.b * lPlaneMaps.y, 0.05, 1.0), metal = pane ? 0.0 : saturate(made.a * lPlaneMaps.z);
    // What it mirrors: our sky with its clouds, the land, and the bright horizon under the sun, wider the duller the skin.
    float3 seen = skyMirror(gCloudBody, gDetailSamp, gWind, float3(gGround.x, gAir.w, gGround.y), bw, gGround.w, rough);
    seen *= seen;
    // Paint takes little of a blue sky's colour, or a grey jet turns blue; glass more of it.
    seen = lerp(dot(seen, float3(0.3, 0.59, 0.11)), seen, pane ? 0.5 + 0.5 * lPlanePaint.w : lPlanePaint.w);
    float lobe = pow(saturate(dot(bw, flat)), lerp(20.0, 2.5, rough)) * exp(-abs(bw.y - 0.04) * lerp(9.0, 2.5, rough));
    seen += lPlaneHorizon.rgb * lPlaneHorizon.w * lobe * lerp(1.0, 0.35, rough);
    seen *= lPlaneMaps.w;
    float3 h = normalize(sunAt - lw);
    float tight = 2.0 / max(pow(rough, 4.0), 1e-4), gleam = min((tight + 2.0) / 8.0, 60.0) * pow(saturate(dot(nw, h)), tight) * saturate(dot(nw, sunAt) * 4.0);
    if (pane)
    {
        float mirror = (0.05 + 0.75 * pow(edge, 4.0));
        float3 glass = lPlaneGlass.rgb * lPlaneGlass.rgb * (0.6 + 0.4 * saturate(game)) + seen * mirror + lPlaneSun.rgb * lPlaneSun.w * gleam * 0.05 * lPlaneShape.y;
        c.rgb = min(sqrt(glass * lPlaneFinish.y) / max(lPlaneGlass.w, 0.1), 1.0); // the drawing takes lPlaneGlass.w of this and lets the rest through
        return c;
    }
    paint = max(paint, 0.0);
    paint = pow(paint <= 0.04045 ? paint / 12.92 : pow((paint + 0.055) / 1.055, 2.4), lPlanePaint.x); // the picture is sRGB (the maps are not)
    paint = max(lerp(dot(paint, float3(0.3, 0.59, 0.11)), paint, lPlanePaint.y), 0.0);
    float up = nw.y * 0.5 + 0.5;
    float3 light = lerp(lPlaneGround.rgb * lPlaneGround.w, lPlaneSky.rgb * lPlaneSky.w, up * up * (3.0 - 2.0 * up));
    light += lPlaneSun.rgb * lPlaneSun.w * saturate((dot(nw, sunAt) + 0.12) / 1.12) + lPlaneFinish.w * game * game;
    // Paint mirrors 4 % and scatters the rest; bare metal scatters nothing and mirrors in its own colour. How much of the surroundings comes back
    // by roughness and angle: Karis' fit of the split sum.
    float3 bare = lerp(0.04, max(paint, 0.10), metal);
    float4 r = rough * float4(-1.0, -0.0275, -0.572, 0.022) + float4(1.0, 0.0425, 1.04, -0.04);
    float part = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    float3 mirror = bare * (-1.04 * part + r.z) + 1.04 * part + r.w;
    float3 sum = paint * light * (1.0 - metal) + seen * mirror + lPlaneSun.rgb * lPlaneSun.w * gleam * bare * lPlaneShape.y;
    float before = saturate(dot(lw, flat) * 0.6 + 0.4) * saturate(dot(nw, flat) + 0.75); // the edge has the bright horizon behind it, and leans to it
    sum += lPlaneRim.rgb * lPlaneRim.w * lPlanePaint.z * pow(edge, lPlaneShape.x) * before * (0.25 + 0.75 * saturate(dot(paint, 0.5)));
    sum *= lPlaneFinish.y;
    float3 bent = lPlaneFinish.z + (1.0 - lPlaneFinish.z) * (1.0 - exp(-max(sum - lPlaneFinish.z, 0.0) / max(1.0 - lPlaneFinish.z, 0.01)));
    c.rgb = sqrt(saturate(lerp(sum, bent, step(lPlaneFinish.z, sum))));
    return c;
}
)HLSL" R"HLSL(
// GIANT ENEMIES. They keep the light the game gives them (planeLight put its own in its place, and white pistons shone out of the dark); the maps only shape
// it: seams and rivets by how much more or less light a bent place gets than the flat skin round it, and bare metal mirrors sky and land.
float3 giantLight(float3 c, float3 paint, float game, float2 uv, float2 pixel, float away, float3 skin)
{
    float2 dx = ddx(uv), dy = ddy(uv), at = gPart.xy + frac(uv) * gPart.zw;
    float3 p = float3((pixel - gView.xy) / gView.zw, 1.0) * away, look = normalize(p), px = ddx(p), py = ddy(p);
    float4 made = gSurface.SampleGrad(gSamp, at, dx * gPart.zw, dy * gPart.zw);
    float det = dx.x * dy.y - dx.y * dy.x;
    if (any(at < 0.0) || any(at > 1.0) || abs(det) < 1e-14)
        return c;
    float3 n = cross(px, py);
    n /= max(length(n), 1e-12);
    n *= dot(n, look) > 0.0 ? -1.0 : 1.0;
    if (dot(skin, skin) > 0.2)
        n = normalize(skin);
    float3 tu = (px * dy.y - py * dx.y) / det, tv = -(py * dx.x - px * dy.x) / det; // as in planeLight
    tu -= n * dot(n, tu), tv -= n * dot(n, tv);
    float2 bump = made.rg * (255.0 / 127.5) - 1.0;
    float deep = sqrt(saturate(1.0 - dot(bump, bump)));
    bump *= lGiantLight.y * saturate(-dot(n, look) * 2.5);
    float3 bent = normalize(tu / max(length(tu), 1e-9) * bump.x + tv / max(length(tv), 1e-9) * bump.y + n * max(deep, 0.05));
    float3 key = normalize(gAir.xyz * 0.8 + lToSun.x * gEast.xyz * 0.5 + lToSun.z * gSouth.xyz * 0.5 - look * 0.6); // from above, a little from the sun and from the eye
    float relief = (0.35 + saturate(dot(bent, key))) / (0.35 + saturate(dot(n, key)));
    float3 back = reflect(look, bent), bw = float3(dot(back, gEast.xyz), dot(back, gAir.xyz), dot(back, gSouth.xyz));
    float rough = clamp(made.b * lPlaneMaps.y, 0.05, 1.0), metal = saturate(made.a * lPlaneMaps.z), nv = saturate(-dot(bent, look));
    float3 seen = skyMirror(gCloudBody, gDetailSamp, gWind, float3(gGround.x, gAir.w, gGround.y), bw, gGround.w, rough);
    seen *= seen;
    seen = lerp(dot(seen, float3(0.3, 0.59, 0.11)), seen, lPlanePaint.w);
    paint = max(paint * paint, 0.0);
    float3 bare = lerp(0.04, max(paint, 0.10), metal);
    float4 r = rough * float4(-1.0, -0.0275, -0.572, 0.022) + float4(1.0, 0.0425, 1.04, -0.04);
    float part = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    float3 mirror = bare * (-1.04 * part + r.z) + 1.04 * part + r.w;
    float up = dot(bent, gAir.xyz) * 0.5 + 0.5, lit = saturate(game);
    float3 sum = c * c * clamp(relief, 0.4, 1.8);
    sum += seen * mirror * lGiantLight.z * (0.35 + 0.65 * lit); // less in the game's shade: there other parts stand before the sky
    sum += paint * lerp(lPlaneGround.rgb * lPlaneGround.w, lPlaneSky.rgb * lPlaneSky.w, up) * lGiantLight.w * (1.0 - lit) * clamp(relief, 0.4, 1.8);
    return lerp(c, sqrt(saturate(sum)), lGiantLight.x > 1.5 ? step(gView.x, pixel.x) : lGiantLight.x); // 2, for tests/giantpair.sh: the right half of the picture only
}
)HLSL" R"HLSL(
// The air base's paving: the console's pale concrete becomes old asphalt, its paint worn, the land's sand (or snow) blown over it in long patches: there its
// own colour stays. rgb / paint is the light on it and is kept. strip: a runway, dark by itself, whose white is paint.
float3 paving(float3 rgb, float3 paint, float2 xz, float2 dx, float2 dy, float level, bool strip)
{
    float3 bend = float3(0.3, 0.59, 0.11);
    float l = dot(paint, bend), yellow = smoothstep(0.10, 0.22, paint.r - paint.b), white = strip ? smoothstep(0.44, 0.60, l) : 0.0;
    float stone = gSlabs.SampleGrad(gDetailSamp, float3(xz / 5.3, 2.0), dx / 5.3, dy / 5.3).g * 2.0, wide = gSlabs.SampleGrad(gDetailSamp, float3(xz.yx / 43.0, 0.0), dx.yx / 43.0, dy.yx / 43.0).g * 2.0;
    float2 far_ = float2(xz.x * 0.8 + xz.y * 0.6, (xz.y * 0.8 - xz.x * 0.6) * 0.4);
    float blown = gDetail.SampleGrad(gDetailSamp, far_ / 210.0, dx / 210.0, dy / 210.0).a * 0.6 + gDetail.SampleGrad(gDetailSamp, far_.yx / 67.0, dx.yx / 67.0, dy.yx / 67.0).a * 0.4;
    float old = lerp(1.0, stone, 0.40) * lerp(1.0, wide, 0.45);
    float3 tar = float3(0.285, 0.292, 0.305) * old * (strip ? lerp(1.0, l / 0.34, 0.7) * 0.92 : lerp(1.0, l / 0.62, 0.45));
    float worn = 1.0 - 0.75 * smoothstep(0.95, 1.35, stone * lerp(1.0, wide, 0.8)); // paint left
    tar = lerp(tar, paint * lerp(1.0, stone, 0.3) * 0.9, saturate(max(yellow, white)) * worn);
    float3 made = lerp(tar, paint * 0.80, smoothstep(0.50, 0.72, blown) * 0.55 + 0.10);
    return lerp(rgb, rgb * made / max(paint, 0.04), level);
}
// What is left of the light where our planes and trucks stand on this floor. By the pixel's own place on the map, so that it lies in the floor itself.
// dust: what of the dirt round our buildings lies here (floorDust), and where.
float3 floorShadow(float3 rgb, float2 pixel, float away, float3 paint, out float3 p, out float dust)
{
    float2 s = (pixel - gFloorMiddle.xy) * float2(gFloorRight.w, gFloorDown.w);
    p = gFloorEye.xyz + (gFloorRight.xyz * s.x + gFloorDown.xyz * s.y + gFloorAhead.xyz) * away;
    float3 dx = ddx(p), dy = ddy(p);
    float2 at = (p.xz - gFloorAt.xy) * gFloorAt.zw;
    float4 dark = gFloorShade.SampleGrad(gDetailSamp, at, dx.xz * gFloorAt.zw, dy.xz * gFloorAt.zw);
    float3 n = normalize(cross(dx, dy));
    float level = (1.0 - smoothstep(0.9, 1.4, abs(p.y - gFloorHigh.x) / (1.0 + away / 900.0))) * smoothstep(0.90, 0.97, abs(n.y)), here = all(at > 0.0) && all(at < 1.0) ? level * (1.0 - smoothstep(5000.0, 6500.0, away)) : 0.0;
    if (gLight.w > 2.05 && gFloorHigh.y > 0.5)
        rgb = paving(rgb, paint, p.xz, dx.xz, dy.xz, level, gLight.w > 2.25);
    float3 sun = lSunLight.rgb / max(lSunLight.rgb + lShade.rgb, 0.01);
    dust = here;
    return rgb * (1.0 - sun * dark.r * 0.9 * here) * (1.0 - 0.42 * dark.g * here);
}
// The land of missions 4 and 12: the game draws it as it does buildings, there is no picture of each tile that tells its place (groundLight). By the pixel's own place: the shadows
// of our rocks and trees, and the darker ground at their feet, without which they seem to hang in the air.
float3 openLand(float3 rgb, float2 pixel, float away)
{
    if (gRockArea.w <= 0.0)
        return rgb;
    float2 s = (pixel - gFloorMiddle.xy) * float2(gFloorRight.w, gFloorDown.w);
    float2 at = ((gFloorEye.xz + (gFloorRight.xz * s.x + gFloorDown.xz * s.y + gFloorAhead.xz) * away) / 512.0 - gRockArea.xy) * gRockArea.z;
    float2 dark = gRockShade.SampleGrad(gLandSamp, at, ddx(at), ddy(at)).rg * all(at == saturate(at));
    float3 sun = lSunLight.rgb / max(lSunLight.rgb + lShade.rgb, 0.01);
    return rgb * (1.0 - sun * dark.r * 0.75) * (1.0 - dark.g * float3(0.16, 0.18, 0.20) * gRockArea.w);
}
// Round our own buildings: dust and dirt, a broken concrete yard. Laid on last, lit as the dust on the walls is (psMain in gs_hw_rocks.inl), so that wall
// and ground meet in one colour. xz: metres on the map; here: how much of it; open: how much sun the map's own shadow leaves.
float3 floorDust(float3 rgb, float2 xz, float here, float open)
{
    float2 dx = ddx(xz), dy = ddy(xz), at = (xz - gFloorAt.xy) * gFloorAt.zw;
    float4 dark = gFloorShade.SampleGrad(gDetailSamp, at, dx * gFloorAt.zw, dy * gFloorAt.zw);
    if (gFloorHigh.y < 0.5 || here <= 0.0 || any(at <= 0.0) || any(at >= 1.0) || dark.b + 1.0 - dark.a < 0.004)
        return rgb;
    float3 light = (lObjSun.rgb * lToSun.y / 0.72 * min(1.0 - dark.r, open) + lObjShade.rgb * 1.55) * (1.0 - 0.42 * dark.g) * 255.0;
    // Photographs of worn concrete (loadMaterials; their mean is 0.5), once near and once large, so that no two slabs are alike. Dirt fills their low places first.
    float3 slab = gSlabs.SampleGrad(gDetailSamp, float3(xz / 3.7, 2.0), dx / 3.7, dy / 3.7).rgb * 2.0;
    float wide = gSlabs.SampleGrad(gDetailSamp, float3(xz.yx / 31.0, 0.0), dx.yx / 31.0, dy.yx / 31.0).g * 2.0;
    float3 yard = float3(0.50, 0.465, 0.42) * slab * lerp(1.0, wide, 0.45);
    yard = lerp(yard, dot(yard, float3(0.3, 0.59, 0.11)) * lEarth.rgb / dot(lEarth.rgb, float3(0.3, 0.59, 0.11)), 0.35); // the dust of the land in it
    float amount = here * lEarth.w, dirt = smoothstep(0.0, 1.0, dark.b * 1.7 - slab.g * wide * 0.35 * step(0.001, dark.b));
    // The dirt on it is the very ground round it: where it lies thick the ground's own colour stays, so the edge cannot show.
    return min(lerp(rgb * (1.0 - 0.25 * dark.g * amount), yard * light, (1.0 - dark.a) * (1.0 - 0.9 * dirt) * 0.92 * amount), 255.0);
}
// Where a point of a house or ship is: on the map (x, z) and over the sea (y), metres. gAir, gEast and gSouth are then those of the picture's own camera (cutCamera).
float3 overSea(VSOut i)
{
    float3 p = float3((i.pos.xy - gView.xy) / gView.zw, 1.0) / max(i.stq.z, 1e-9);
    return float3(gGround.x + dot(p, gEast.xyz), gAir.w + dot(p, gAir.xyz), gGround.y + dot(p, gSouth.xyz));
}
// The foot of what stands in the sea: weed and wet stone up to where the tide reaches, small waves that wash against it.
float3 seaFoot(float3 rgb, float3 at, float away)
{
    float near_ = 1.0 - smoothstep(700.0, 2200.0, away), t = gFog.w;
    if (at.y > 9.0 || near_ <= 0.0)
        return rgb;
    float big = gCloudNoise.SampleLevel(gDetailSamp, at / float3(47.0, 60.0, 47.0), 0).r, small_ = gCloudNoise.SampleLevel(gDetailSamp, at / float3(11.0, 23.0, 11.0) + 0.37, 0).r;
    float ragged = (big - 0.5) * 2.6 + (small_ - 0.5) * 0.9, l = dot(rgb, float3(0.3, 0.59, 0.11));
    float wet = 1.0 - smoothstep(1.5, 7.0, at.y + ragged), weed = 1.0 - smoothstep(0.3, 3.6, at.y + ragged);
    rgb = lerp(rgb, rgb * float3(0.58, 0.60, 0.60), wet * near_);
    rgb = lerp(rgb, float3(0.62, 0.78, 0.40) * (l * 0.55 + 5.0) * (0.6 + 0.8 * small_), weed * 0.7 * near_);
    float wave = gCloudNoise.SampleLevel(gDetailSamp, float3(at.x / 21.0 + t * 0.045, t * 0.05, at.z / 21.0 - t * 0.03), 0).r, lace = gCloudNoise.SampleLevel(gDetailSamp, float3(at.x / 5.0, at.y / 4.0 - t * 0.10, at.z / 5.0), 0).r;
    float high = 0.35 + 1.1 * saturate(wave * 1.8 - 0.4);
    float foam = (1.0 - smoothstep(0.0, high, at.y)) * lerp(0.55, 1.0, smoothstep(0.25, 0.65, lace));
    return lerp(rgb, float3(0.80, 0.84, 0.86) * min(lSunLight.rgb * 0.45 + lShade.rgb, 1.0) * 255.0, foam * 0.8 * near_);
}
// The console's alpha test; what it does not let through is drawn in a second pass with the test turned round (gInvert, see flush).
bool testFails(float a)
{
    uint ai = (uint)a;
    bool passed;
    switch (gAtst)
    {
    case 0: passed = false; break;
    case 1: passed = true; break;
    case 2: passed = ai < gAref; break;
    case 3: passed = ai <= gAref; break;
    case 4: passed = ai == gAref; break;
    case 5: passed = ai >= gAref; break;
    case 6: passed = ai > gAref; break;
    default: passed = ai != gAref; break;
    }
    return gInvert != 0 ? passed : !passed;
}
float4 psColour(VSOut i)
{
    if (gSky.x > 3.5)
        return fireball(i);
    // The game's houses in the sea go on to 100 m under it and win over it (drawn at 0.9 of their distance): pale glass and yellow triangles at their feet.
    if (gLight.w > 1.2 && gLight.w < 1.3 && gView.z > 0.0 && overSea(i).y < 0.0)
        discard;
    float4 f = round(i.col * 255.0);
    float3 rgb = f.rgb, paint = 1.0;
    float a = f.a;
    if (gTme != 0)
    {
        // uvc: sprites keep bilinear sampling inside their own texels (no bleed from atlas neighbours at
        // high resolution); everything else has an unbounded range.
        float2 uv = clamp(i.stq.xy / i.stq.z, i.uvc.xy, i.uvc.zw);
        float4 t;
        if (any(gRep.zw > 0.0))
        {
            // REGION_REPEAT: u = (u & MSK) | FIX, i.e. the coordinate wraps inside one tile of a larger texture
            // (canyon walls). Gradients come from the unwrapped coordinate so mip/aniso selection has no seams.
            float2 dx = ddx(uv) * gUvScale, dy = ddy(uv) * gUvScale;
            float2 w = uv;
            if (gRep.z > 0.0) w.x = gRep.x + frac((uv.x - gRep.x) / gRep.z) * gRep.z;
            if (gRep.w > 0.0) w.y = gRep.y + frac((uv.y - gRep.y) / gRep.w) * gRep.w;
            t = round(gTex.SampleGrad(gSamp, w * gUvScale, dx, dy) * 255.0);
        }
        else
            t = round(gTex.Sample(gSamp, uv * gUvScale) * 255.0);
        paint = t.rgb / 255.0;
        // At night the game's light is a strong blue (100, 124, 154) and our tint came on top: the cockpit, and those parts of the flying fortress
        // whose light is not painted on, turned blue. As bright as before, but nearly without colour, like the planes (planeLight).
        if (gSky.w > 0.0 && lNight.x > 0.0 && f.b > f.r)
            f.rgb = lerp(dot(f.rgb, float3(0.3, 0.59, 0.11)).xxx, f.rgb, 0.12);
        if (gTfx == 0)      { rgb = floor(f.rgb * t.rgb / 128.0); a = gTcc != 0 ? floor(f.a * t.a / 128.0) : f.a; }
        else if (gTfx == 1) { rgb = t.rgb; a = gTcc != 0 ? t.a : f.a; }
        else if (gTfx == 2) { rgb = floor(f.rgb * t.rgb / 128.0) + f.a; a = gTcc != 0 ? t.a + f.a : f.a; }
        else                { rgb = floor(f.rgb * t.rgb / 128.0) + f.a; a = gTcc != 0 ? t.a : f.a; }
        if (gSky.w > 0.0 && lSunLight.w < 1.0) // planes and buildings: the console cuts off what is brighter than white; bend it instead
        {
            float knee = 255.0 * lSunLight.w, room = (255.0 - knee) * 0.88;
            rgb = min(rgb, knee) + room * (1.0 - exp(-max(rgb - knee, 0.0) / room));
        }
        if (gSky.w != 0.0 && lSunLight.w < 1.0)
            rgb *= plainGrain(i.stq.xy / i.stq.z, 1.0 / max(i.stq.z, 1e-9));
        float3 floorAt = 0.0;
        float dusty = 0.0;
        if (gLight.w > 1.5 && gLight.w < 2.5)
            rgb = floorShadow(rgb, i.pos.xy, 1.0 / max(i.stq.z, 1e-9), paint, floorAt, dusty);
        else if (gLight.w > 3.4)
            rgb = openLand(rgb, i.pos.xy, 1.0 / max(i.stq.z, 1e-9));
        rgb = min(rgb, 255.0);
        a = min(a, 255.0);
        float2 tile = i.stq.xy / i.stq.z;
        float wet = 0.0; // water here, 0..1
        if (lSea.w > 0.0 && gLight.x > 0.0)
            wet = gLand.Sample(gLandSamp, (gGround.xy + tile) / 40.0).a;
        // Mission 3 draws all its ground in two passes: which pixels belong to this one is known here, before detail, light and water are worked out for them.
        if (gAte != 0 && gLight.x > 0.0 && gSky.w <= 0.0 && gSky.x == 0.0 && testFails(wet > 0.0 ? max(a, 128.0 * smoothstep(0.25, 0.60, wet) * lSea.w * gLight.x) : a))
            discard;
        float3 photo = rgb;
        if (gGround.z > 0.0 && wet < 1.0)
            rgb = lerp(groundDetail(rgb, tile), rgb, wet);
        if (gLight.x > 0.0)
        {
            float3 light = groundLight(tile);
            rgb = (rgb + 5.0 * lGround.w) * (1.0 + 2.0 * lGround.w * exp(-dot(rgb, float3(0.3, 0.59, 0.11)) / 42.0)); // land whose picture is nearly black in places: those lifted
            float3 lit = min(rgb * light, 255.0);
            if (wet > 0.25) // less counts for nothing, see smoothstep; the game's sea lets half of what is behind it through: dark near by, but our bright sky farther off, with a straight line between
                a = max(a, 128.0 * smoothstep(0.25, 0.60, wet) * lSea.w * gLight.x), lit = lerp(lit, min(water(photo / 255.0, copied(gGround.xy + tile) * 512.0, light, wet, i.pos.xy) * 255.0, 255.0), smoothstep(0.25, 0.60, wet) * lSea.w * gLight.x);
            rgb = lit;
        }
        if (gLight.z > 0.0 && lWind.z > 0.0)
            rgb = blowingSand(rgb, copied(gGround.xy + i.stq.xy / i.stq.z) * 512.0);
)HLSL" R"HLSL(
        if (gSky.w > 0.0)
        {
            // The console's light on planes and buildings is flat and grey. By how much of it falls here (f): warm and bright in
            // the sun, cooler in the shade.
            float l = dot(f.rgb, float3(0.3, 0.59, 0.11)) / 128.0;
            float sun = smoothstep(lGradeShade.w, lGradeSun.w, l);
            float3 grade = lerp(lGradeShade.rgb, lGradeSun.rgb, sun);
            if (lNight.x > 0.0)
                grade = lerp(dot(grade, float3(0.3, 0.59, 0.11)).xxx, grade, 0.25);
            rgb = min(rgb * lerp(float3(1.0, 1.0, 1.0), grade, gSky.w), 255.0);
            if (gLight.w > 1.2 && gLight.w < 1.3 && (gLight.y < 1.5 || gLight.y > 4.5)) // walls over the sea: the console leaves the sides away from the sun nearly black by day
                rgb += paint * 255.0 * lObjShade.rgb * 0.45 * (1.0 - smoothstep(0.15, 0.75, l));
            if (gLight.y > 1.5 && gLight.y < 4.5 && gLight.x <= 0.0)
            {
                rgb = lerp(rgb, planeLight(float4(rgb / 255.0, a / 128.0), paint, dot(f.rgb, float3(0.3, 0.59, 0.11)) / 128.0, i.stq.xy / i.stq.z, i.pos.xy, 1.0 / max(i.stq.z, 1e-9), gGround.z < 0.0, i.n).rgb * 255.0, min(lPlaneFinish.x, 1.0) * gSky.w);
                if (lPlaneFinish.x > 1.5) // for tests/flash.py: only how bright the skin is, on blue
                    rgb = float3((lPlaneFinish.x > 2.5 ? saturate(1.0 / max(i.stq.z, 1e-9) / 40.0) * 255.0 : dot(rgb, 1.0 / 3.0)).xx, 255.0); // 3: how far it is instead, 40 m = white
            }
            else if (lToSun.w > 0.0)
            {
                float4 shiny = skinSheen(float4(rgb / 255.0, a / 128.0), i.stq.xy / i.stq.z, i.pos.xy, 1.0 / max(i.stq.z, 1e-9), sun, gGround.z < 0.0, i.n);
                rgb = min(shiny.rgb * 255.0, 255.0), a = min(shiny.a * 128.0, 255.0);
            }
            if (gLight.y > 4.5 && gLight.x <= 0.0)
                rgb = lerp(rgb, giantLight(rgb / 255.0, paint, dot(f.rgb, float3(0.3, 0.59, 0.11)) / 128.0, i.stq.xy / i.stq.z, i.pos.xy, 1.0 / max(i.stq.z, 1e-9), i.n) * 255.0, gSky.w);
        }
        if (lEarth.w > 0.0 && gLight.w > 1.5 && gLight.w < 3.4)
        {
            const bool land = gLight.w > 2.5; // the open land: its picture says where it lies on the map
            rgb = floorDust(rgb, land ? (gGround.xy + tile) * 512.0 : floorAt.xz, land ? 1.0 : dusty, land ? gLand.SampleLevel(gLandSamp, (gGround.xy + tile) / 40.0, 0).g : 1.0);
        }
    }
    if (gLight.w > 1.2 && gLight.w < 1.3 && (gLight.y < 1.5 || gLight.y > 4.5))
        rgb = seaFoot(rgb, overSea(i), 1.0 / max(i.stq.z, 1e-9));
    if (gFge != 0)
    {
        float fog = i.fog;
        if (gGround.w > 0.0) // haze: starts nearer than the game's fog and grows evenly with the distance
        {
            float away = 1.0 / max(i.stq.z, 1e-9), thick = gGround.w * away;
            if (gSky.z > 0.0)
            {
                float3 ray = float3((i.pos.xy - gView.xy) / gView.zw, 1.0);
                float len = length(ray);
                float dusty = dustAlong(gAir.w, dot(ray, gAir.xyz) / len, away * len, gGround.w);
                if (gLight.x > 0.0) // the ground: drifting patches
                    dusty *= 0.65 + 0.7 * gCloudNoise.SampleLevel(gDetailSamp, float3((gGround.xy + i.stq.xy / i.stq.z) * 0.052 + gWind.xy / 26000.0, 0.3).xzy, 2).r;
                thick = lerp(thick, dusty, gSky.z);
                float clear = saturate(fog / 255.0); // the game's own fog only hides where its land ends
                fog = 255.0 * lerp(clear, 1.0 - pow(1.0 - clear, 2.2), gSky.z);
            }
            fog *= exp(-thick);
        }
        float3 far = gFog.rgb;
        if (gSky.y > 0.0) // the air is brighter toward the sun
            far = min(far + sunGlow(towardSun(i.pos.xy)) * 255.0 * gSky.y, 255.0);
        if (gSky.z > 0.0)
        {
            float3 dir = normalize(float3((i.pos.xy - gView.xy) / gView.zw, 1.0));
            far = lerp(far, 255.0 * skyColour(dot(dir, gAir.xyz), dot(dir, gSun.xyz), gAir.w, gGround.w, 1.0), gSky.z);
        }
        rgb = floor((fog * rgb + (255.0 - fog) * far) / 255.0);
    }
    if (gAte != 0)
    {
        if (testFails(a))
            discard;
    }
    if (gSky.x > 3.25 && gSky.x < 3.35) // a lamp on a tower: the corners say where in it, the fog how many metres away (Draw)
    {
        float r = min(length(i.stq.xy / i.stq.z), 1.0), rim = 1.0 - r;
        float glow = exp(-r * r * 13.0) * rim, core = exp(-r * r * lerp(11.0, 130.0, saturate(i.col.a * 1.54 - 0.54))); // far off a soft round point: a sharp one became a small cross
        float3 light = max(i.col.rgb, float3(0.06, 0.05, 0.04));
        rgb = light * 255.0 * (glow * 0.75 + core) + 255.0 * float3(0.85, 0.62, 0.50) * core * 0.8;
        a = 128.0 * i.col.a * pow(gameFog(i.fog, 0.0), 0.7);
    }
    else if (gSky.x > 2.5)
    {
        a *= fireSeen(i);
        if (gSky.x > 3.05 && gSky.x < 3.15) // a spark of a volcano (dogfight::hookSprites): red says how hot
        {
            float2 at = (i.stq.xy / i.stq.z - float2(0.5, 0.875)) / float2(0.469, 0.117);
            float r = length(at), heat = saturate((i.col.r * 255.0 - 40.0) / 200.0);
            float core = 1.0 - smoothstep(0.22, 0.42, r), halo = pow(saturate(1.0 - r), 2.2);
            float3 hot = lerp(float3(150.0, 18.0, 4.0), float3(255.0, 96.0, 16.0), saturate(heat * 1.8));
            hot = lerp(hot, float3(255.0, 205.0, 110.0), saturate(heat * 2.2 - 1.2));
            rgb = hot * core + float3(255.0, 60.0, 10.0) * halo * lerp(0.15, 0.55, heat);
            a *= 1.6 * gameFog(metresTo(i), 0.0);
        }
        if (gSky.x > 3.2) // the film of a big explosion: its smoke, not its fire
            rgb *= lerp(smokeLight(), 1.0, saturate(max((rgb.r - rgb.b - 46.0) / 50.0, (rgb.r - 122.0) / 38.0)));
    }
    else if (gSky.x > 0.0)
    {
        float seen = 0.85 * sunSeen();
        if (gSky.x < 1.5) rgb *= seen; else a *= seen;
    }
    else if (gSky.x < 0.0) // the moon (-1) and the shine round it (-2), drawn after the clouds though they are behind them
    {
        float seen = gClouds.SampleLevel(gLandSamp, saturate(i.pos.xy / (gView.xy * 2.0)), 0).a;
        if (gSky.x < -1.5)
            rgb *= lerp(0.25, 1.0, seen);
        else // the game adds it to the sky: the stars behind it showed. Now it covers them (kBlendPre).
        {
            // Its shape is a disc: by brightness its dark seas would be holes. The sky's own light lies over it, as before.
            float disc = 1.0 - smoothstep(0.445, 0.455, length(i.stq.xy / i.stq.z - 0.5));
            rgb = (rgb * a / 128.0 + disc * 127.5 * (lSkyTop.rgb + lSkyLow.rgb)) * seen;
            a = 128.0 * disc * seen;
        }
    }
    return float4(rgb / 255.0, saturate(a / 128.0));
}
)HLSL";

    struct HwVertex
    {
        float x, y, z;
        uint32_t rgba;
        float s, t, q;
        float fog; // 0..255
        float uvc[4] = {-1e30f, -1e30f, 1e30f, 1e30f}; // normalised texture-coordinate clamp (min s, t, max s, t)
        float zb = 0.0f; // integer GS Z of the triangle's first vertex (same for all three)
        float zd = 0.0f; // this vertex's GS Z minus zb
        float n[3] = {0.0f, 0.0f, 0.0f}; // which way the skin looks here, in the camera's axes; see roundCorners
        float rim[3] = {1e3f, 1e3f, 1e3f}; // see psMain; only on planes
    };

    // Per-batch pixel-pipeline state (the constant buffer after the target size).
    struct PixelState
    {
        float uvScale[2] = {1.0f, 1.0f};
        float fog[4] = {0, 0, 0, 0};
        uint32_t tme = 0, tfx = 0, tcc = 0, fge = 0;
        uint32_t ate = 0, atst = 0, aref = 0, afail = 0; // afail is not sent to the shader (pass 2 sets gInvert)
        float rep[4] = {0, 0, 0, 0}; // REGION_REPEAT window (normalised offset u, v; size u, v; 0 = off)
        float ground[4] = {0, 0, 0, 0}; // place on the map x, y; detail strength; haze per unit of distance
        float light[4] = {0, 0, 0, 0};  // sunlight and shadows, cloud shadows, clouds' drift x, y
        float sky[4] = {0, 0, 0, 0};    // gSky in the shader
        uint32_t window = 0;            // 1 = seen by the camera of the small picture at the bottom right
        float copy[2] = {0, 0};         // tileCopy
        float part[4] = {0, 0, 1, 1};   // gPart in the shader
    };

    // The sunlight on a mission's land (Ps2xLand): 1280 x 1280, see gLand in the shader.
    constexpr uint32_t kLandSize = 1280u;
    std::vector<uint32_t> bakeLand(Ps2xLand land, int waterFile)
    {
        const std::vector<uint8_t> water = loadWater(waterFile, kLandSize);
        constexpr int n = 321;
        // The game's hills have straight faces 64 units wide; smoothed a little, their edges do not show in the light.
        std::vector<float> h = land.heights, wide;
        auto blur = [&](std::vector<float> &v, int times) {
            std::vector<float> o(v.size());
            for (int pass = 0; pass < times; ++pass)
            {
                for (int y = 0; y < n; ++y)
                    for (int x = 0; x < n; ++x)
                        o[y * n + x] = 0.5f * v[y * n + x] + 0.25f * (v[y * n + std::max(x - 1, 0)] + v[y * n + std::min(x + 1, n - 1)]);
                for (int y = 0; y < n; ++y)
                    for (int x = 0; x < n; ++x)
                        v[y * n + x] = 0.5f * o[y * n + x] + 0.25f * (o[std::max(y - 1, 0) * n + x] + o[std::min(y + 1, n - 1) * n + x]);
            }
        };
        blur(h, 1);
        wide = h;
        blur(wide, 24);
        auto at = [&](const std::vector<float> &v, float x, float y) { // Catmull-Rom would overshoot at cliffs: smoothed bilinear
            x = std::clamp(x, 0.0f, n - 1.001f);
            y = std::clamp(y, 0.0f, n - 1.001f);
            const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
            const float u = x - x0, w = y - y0;
            const float *p = &v[y0 * n + x0];
            return (p[0] * (1 - u) + p[1] * u) * (1 - w) + (p[n] * (1 - u) + p[n + 1] * u) * w;
        };
        // Slopes at the grid's points, so that the light runs smoothly across the faces.
        std::vector<float> gx(h.size()), gy(h.size());
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
            {
                gx[y * n + x] = (h[y * n + std::min(x + 1, n - 1)] - h[y * n + std::max(x - 1, 0)]) / 128.0f;
                gy[y * n + x] = (h[std::min(y + 1, n - 1) * n + x] - h[std::max(y - 1, 0) * n + x]) / 128.0f;
            }
        // The game's axes: x right, y down, z against the map's rows. The sun is kept 12 to 60 degrees high.
        float sx = land.sun[0], sy = -land.sun[2], up = -land.sun[1];
        const float flat = std::max(std::hypot(sx, sy), 1e-3f);
        sx /= flat;
        sy /= flat;
        const float high = std::clamp(std::atan2(up, flat), 0.21f, 1.05f), sinH = std::sin(high), cosH = std::cos(high), tanH = sinH / cosH;
        std::vector<uint32_t> out(kLandSize * kLandSize);
        auto rows = [&](uint32_t from, uint32_t to) {
            for (uint32_t y = from; y < to; ++y)
                for (uint32_t x = 0; x < kLandSize; ++x)
                {
                    const float px = (x + 0.5f) * 0.25f, py = (y + 0.5f) * 0.25f;
                    constexpr float kRelief = 1.25f; // slopes count a little steeper than they are
                    const float dx = at(gx, px, py) * kRelief, dy = at(gy, px, py) * kRelief;
                    const float lit = std::max((sinH - (dx * sx + dy * sy) * cosH) / std::sqrt(1.0f + dx * dx + dy * dy), 0.0f) / sinH;
                    const float here = at(h, px, py);
                    float cover = 0.0f; // how far the land toward the sun stands above the ray, softer farther away
                    for (float t = 0.6f; t < 16.0f; t += 0.35f + t * 0.03f)
                        cover = std::max(cover, (at(h, px + sx * t, py + sy * t) - here - t * 64.0f * tanH) / (6.0f + t * 4.0f));
                    const float sun = 1.0f - std::clamp(cover, 0.0f, 1.0f);
                    const float open = std::clamp(1.0f + (here - at(wide, px, py)) / 220.0f, 0.62f, 1.12f);
                    auto byte = [](float f) { return static_cast<uint32_t>(std::clamp(f, 0.0f, 1.0f) * 255.0f + 0.5f); };
                    out[y * kLandSize + x] = byte(lit * 0.5f) | byte(sun) << 8u | byte(open) << 16u | static_cast<uint32_t>(water.empty() ? (waterFile < 0 ? 255u : 0u) : water[y * kLandSize + x]) << 24u;
                }
        };
        std::vector<std::future<void>> parts;
        for (uint32_t k = 0; k < 4u; ++k)
            parts.push_back(std::async(std::launch::async, rows, kLandSize * k / 4u, kLandSize * (k + 1u) / 4u));
        for (std::future<void> &p : parts)
            p.get();
        return out;
    }

    // A piece of the sea that repeats without seams, 512 x 512: slopes along the wind and across it, their squares' sum, height of the crests.
    constexpr uint32_t kWavesSize = 512u;
    std::vector<float> makeWaves()
    {
        constexpr uint32_t n = kWavesSize;
        std::vector<float> turn(n), out(n * n * 4u);
        for (uint32_t k = 0; k < n; ++k)
            turn[k] = std::sin(6.2831853f * k / n);
        struct Wave
        {
            int x, y;
            uint32_t phase;
            float slope;
        };
        std::vector<Wave> waves;
        uint32_t state = 7u;
        const auto chance = [&] {
            state = state * 1664525u + 1013904223u;
            return static_cast<float>(state >> 8) / 16777216.0f;
        };
        for (int k = 0; k < 90; ++k) // from long to short, most of them nearly along the wind
        {
            const float many = 3.0f * std::pow(32.0f, k / 89.0f), way = (chance() + chance() + chance() - 1.5f) * 1.25f;
            Wave w{static_cast<int>(std::lround(many * std::cos(way))), static_cast<int>(std::lround(many * std::sin(way))), static_cast<uint32_t>(chance() * n), 0.026f * std::pow(many / 3.0f, -0.18f)};
            if (w.x != 0 || w.y != 0)
                waves.push_back(w);
        }
        std::vector<std::future<void>> parts;
        for (uint32_t part = 0; part < 6u; ++part)
            parts.push_back(std::async(std::launch::async, [&, part] {
                for (uint32_t y = n * part / 6u; y < n * (part + 1u) / 6u; ++y)
                    for (uint32_t x = 0; x < n; ++x)
                    {
                        float sx = 0, sy = 0, up = 0;
                        for (const Wave &w : waves)
                        {
                            const uint32_t at = static_cast<uint32_t>(w.x * static_cast<int>(x) + w.y * static_cast<int>(y)) + w.phase;
                            const float long_ = std::hypot(static_cast<float>(w.x), static_cast<float>(w.y)), s = turn[(at + n / 4u) & (n - 1u)] * w.slope;
                            sx += s * w.x / long_, sy += s * w.y / long_;
                            up += turn[at & (n - 1u)] * w.slope / std::sqrt(long_);
                        }
                        float *const o = &out[(static_cast<size_t>(y) * n + x) * 4u];
                        o[0] = sx, o[1] = sy, o[2] = sx * sx + sy * sy, o[3] = up;
                    }
            }));
        for (auto &p : parts)
            p.get();
        double square = 0.0;
        for (size_t i = 3; i < out.size(); i += 4u)
            square += out[i] * out[i];
        const float even = static_cast<float>(0.42 / std::sqrt(square / (n * n)));
        for (size_t i = 3; i < out.size(); i += 4u)
            out[i] *= even;
        return out;
    }

    // The pattern of the ground detail, made once: 1024 x 1024, repeats without seams. Its shading is a relief lit from one side.
    constexpr uint32_t kDetailSize = 1024u;
    std::vector<uint32_t> makeDetail()
    {
        auto hash = [](uint32_t x, uint32_t y, uint32_t seed) {
            uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
            h = (h ^ (h >> 13)) * 1274126177u;
            return h ^ (h >> 16);
        };
        // Gradient noise that repeats after `period` cells, about -1..1.
        auto noise = [&](float x, float y, uint32_t period, uint32_t seed) {
            const float fx = std::floor(x), fy = std::floor(y);
            const float dx = x - fx, dy = y - fy;
            const auto wrap = [&](float v) { return static_cast<uint32_t>((static_cast<int64_t>(v) % period + period) % period); };
            const uint32_t x0 = wrap(fx), y0 = wrap(fy), x1 = (x0 + 1u) % period, y1 = (y0 + 1u) % period;
            auto corner = [&](uint32_t cx, uint32_t cy, float ox, float oy) {
                static const float gx[8] = {1, 0.7071f, 0, -0.7071f, -1, -0.7071f, 0, 0.7071f}, gy[8] = {0, 0.7071f, 1, 0.7071f, 0, -0.7071f, -1, -0.7071f};
                const uint32_t g = hash(cx, cy, seed) & 7u;
                return gx[g] * ox + gy[g] * oy;
            };
            const float u = dx * dx * dx * (dx * (dx * 6.0f - 15.0f) + 10.0f), v = dy * dy * dy * (dy * (dy * 6.0f - 15.0f) + 10.0f);
            const float a = corner(x0, y0, dx, dy), b = corner(x1, y0, dx - 1.0f, dy);
            const float c = corner(x0, y1, dx, dy - 1.0f), d = corner(x1, y1, dx - 1.0f, dy - 1.0f);
            return (a + (b - a) * u + (c + (d - c) * u - a - (b - a) * u) * v) * 1.5f;
        };
        // Round things scattered about: one in some of the cells, `share` of them, radius from least to most (in cells). 0..1, 1 in the middle.
        auto dots = [&](float u, float v, uint32_t cells, uint32_t seed, float share, float least, float most) {
            const float x = u * cells, y = v * cells;
            const int cx = static_cast<int>(x), cy = static_cast<int>(y);
            float best = 0.0f;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i)
                {
                    const uint32_t h = hash(static_cast<uint32_t>(cx + i + static_cast<int>(cells)) % cells, static_cast<uint32_t>(cy + j + static_cast<int>(cells)) % cells, seed);
                    if ((h & 0xFFu) > share * 255.0f)
                        continue;
                    const float px = cx + i + ((h >> 8) & 0xFFu) / 255.0f, py = cy + j + ((h >> 16) & 0xFFu) / 255.0f;
                    const float size = ((h >> 24) & 0xFFu) / 255.0f, radius = least + (most - least) * size * size;
                    const float d = std::hypot(x - px, y - py) / radius;
                    if (d < 1.0f)
                        best = std::max(best, std::sqrt(1.0f - d * d) * (0.5f + 0.5f * size));
                }
            return best;
        };
        constexpr uint32_t n = kDetailSize;
        std::vector<float> rock(n * n), sand(n * n), bush(n * n), wide(n * n);
        for (uint32_t y = 0; y < n; ++y)
            for (uint32_t x = 0; x < n; ++x)
            {
                const float u = static_cast<float>(x) / n, v = static_cast<float>(y) / n;
                const float bendX = noise(u * 5.0f, v * 5.0f, 5u, 1u), bendY = noise(u * 5.0f, v * 5.0f, 5u, 2u);
                float r = 0.0f, s = 0.0f, w = 0.0f, size = 1.0f;
                uint32_t cells = 6u;
                for (uint32_t o = 0; o < 6u; ++o, cells *= 2u, size *= 0.52f) // ridges and cracks
                {
                    const float k = 1.0f - std::fabs(noise((u + bendX * 0.03f) * cells, (v + bendY * 0.03f) * cells, cells, 10u + o));
                    r += k * k * size;
                }
                // Low bumps, with faint wind ripples in some places.
                const float where = std::clamp(noise(u * 6.0f, v * 6.0f, 6u, 30u) * 1.5f, 0.0f, 1.0f);
                s = 0.05f * where * std::sin(6.2831853f * (34.0f * v + 9.0f * u + bendX * 2.0f + 0.8f * noise(u * 24.0f, v * 24.0f, 24u, 31u)));
                s += 0.80f * noise(u * 7.0f, v * 7.0f, 7u, 32u) + 0.36f * noise(u * 19.0f, v * 19.0f, 19u, 33u) + 0.16f * noise(u * 47.0f, v * 47.0f, 47u, 34u) +
                     0.07f * noise(u * 120.0f, v * 120.0f, 120u, 35u);
                s += 0.22f * dots(u, v, 40u, 60u, 0.30f, 0.10f, 0.34f) + 0.12f * dots(u, v, 90u, 61u, 0.35f, 0.12f, 0.36f); // stones
                size = 1.0f;
                cells = 3u;
                for (uint32_t o = 0; o < 5u; ++o, cells *= 2u, size *= 0.5f)
                    w += noise(u * cells, v * cells, cells, 40u + o) * size;
                rock[y * n + x] = r;
                sand[y * n + x] = s;
                wide[y * n + x] = w;
                bush[y * n + x] = std::max(dots(u, v, 56u, 70u, 0.45f, 0.10f, 0.30f), dots(u, v, 100u, 71u, 0.35f, 0.14f, 0.30f));
            }
        // Light from the upper left: the slope toward it. Each channel is brought to the same strength around 0.5.
        auto lit = [&](const std::vector<float> &h) {
            std::vector<float> out(n * n);
            for (uint32_t y = 0; y < n; ++y)
                for (uint32_t x = 0; x < n; ++x)
                    out[y * n + x] = h[y * n + x] * 1.0f - h[((y + n - 2u) % n) * n + (x + n - 1u) % n];
            return out;
        };
        auto even = [&](std::vector<float> values, float spread) {
            double sum = 0.0, square = 0.0;
            for (float f : values)
                sum += f, square += static_cast<double>(f) * f;
            const double mean = sum / values.size(), dev = std::sqrt(std::max(square / values.size() - mean * mean, 1e-12));
            for (float &f : values)
                f = std::clamp(0.5f + static_cast<float>((f - mean) / dev) * spread, 0.0f, 1.0f);
            return values;
        };
        std::vector<float> rockLit = even(lit(rock), 0.13f), rockHigh = even(rock, 0.09f);
        const std::vector<float> g = even(lit(sand), 0.13f), a = even(wide, 0.17f);
        std::vector<uint32_t> out(n * n);
        for (size_t i = 0; i < out.size(); ++i)
        {
            const float r = std::clamp(rockLit[i] + rockHigh[i] - 0.5f, 0.0f, 1.0f); // hollows are darker as well
            auto byte = [](float f) { return static_cast<uint32_t>(f * 255.0f + 0.5f); };
            out[i] = byte(r) | byte(g[i]) << 8u | byte(std::min(bush[i] * 1.4f, 1.0f)) << 16u | byte(a[i]) << 24u;
        }
        return out;
    }

    // CLAMP.WMS/WMT = 3 (REGION_REPEAT): texel u' = (u & MINU) | MAXU. When MINU + 1 is a power of two and MAXU
    // has no bits inside it, that is a wrap inside the tile [MAXU, MAXU + MINU + 1): the shader does it.
    // Returns false when an axis uses a mask the shader cannot express.
    inline bool hwRegionRepeat(uint64_t cl, float W, float H, float rep[4])
    {
        bool ok = true;
        for (int axis = 0; axis < 2; ++axis)
        {
            if (((cl >> (axis * 2)) & 3u) != 3u)
                continue;
            const uint32_t msk = static_cast<uint32_t>((cl >> (4 + axis * 20)) & 0x3FFu);
            const uint32_t fix = static_cast<uint32_t>((cl >> (14 + axis * 20)) & 0x3FFu);
            if (((msk + 1u) & msk) != 0u || (fix & msk) != 0u)
            {
                ok = false;
                continue;
            }
            const float size = axis == 0 ? W : H;
            rep[axis] = static_cast<float>(fix) / size;
            rep[2 + axis] = static_cast<float>(msk + 1u) / size;
        }
        return ok;
    }

    constexpr uint32_t kVbVertices = 65536u;
    constexpr uint32_t kReadbackSlots = 3u;

    class D3D11HwRenderer final : public GSHwRenderer
    {
    public:
        ~D3D11HwRenderer() override
        {
            GSHwRenderer *self = this;
            g_hwInstance.compare_exchange_strong(self, nullptr);
            dropTargets();
            dropReadback();
            for (ID3D11DepthStencilState *&s : m_ds)
                hwRelease(s);
            hwRelease(m_rs);
            hwRelease(m_rsCullBack);
            hwRelease(m_rsCullFront);
            hwRelease(m_bs);
            for (auto &kv : m_blendStates)
                hwRelease(kv.second);
            dropTextures();
            for (ID3D11SamplerState *&smp : m_samplers)
                hwRelease(smp);
            hwRelease(m_cb);
            hwRelease(m_vb);
            hwRelease(m_vuCb);
            hwRelease(m_vuIb);
            hwRelease(m_vuVb);
            hwRelease(m_vuLayout);
            hwRelease(m_vu746cVS);
            hwRelease(m_layout);
            hwRelease(m_vs);
            hwRelease(m_ps);
            hwRelease(m_ctx1);
            hwRelease(m_ctx);
            if (m_rocksMade.valid())
                m_rocksMade.wait(); // uses the device
            if (m_skinsMade.valid())
                m_skins = m_skinsMade.get();
            if (m_floorMade.valid())
                m_floor = m_floorMade.get();
            hwRelease(m_skins);
            if (m_photosMade.valid())
                m_photos = m_photosMade.get();
            hwRelease(m_photos.srv[0]), hwRelease(m_photos.srv[1]);
            hwRelease(m_floor.srv);
            hwRelease(m_floorCb);
            hwRelease(m_yardShade);
            for (ID3D11Buffer **b : {&m_things, &m_modelVb, &m_modelIb, &m_modelAt, &m_modelDish})
                hwRelease(*b);
            hwRelease(m_modelVs);
            hwRelease(m_modelPs);
            hwRelease(m_modelLayout);
            hwRelease(m_finishVs), hwRelease(m_finishPs[0]), hwRelease(m_finishPs[1]), hwRelease(m_finishCb);
            hwRelease(m_glowSrv), hwRelease(m_glowRtv), hwRelease(m_glowTex);
            for (Surface &s : m_surfaces)
                hwRelease(s.srv);
            hwRelease(m_dev);
        }

        bool Init(std::string &error)
        {
            if (std::getenv("PS2X_HW_FORCE_FAIL"))
            {
                error = "forced";
                return false;
            }
            const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
            D3D_FEATURE_LEVEL got{};
            HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
                                           &m_dev, &got, &m_ctx);
            if (FAILED(hr))
                hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels + 1, 1, D3D11_SDK_VERSION,
                                       &m_dev, &got, &m_ctx);
            if (FAILED(hr))
            {
                error = "D3D11CreateDevice failed";
                return false;
            }
            // Textures may take a third of the card's memory, at most 3 GB
            IDXGIDevice *dxgi = nullptr;
            if (SUCCEEDED(m_dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void **>(&dxgi))))
            {
                IDXGIAdapter *adapter = nullptr;
                DXGI_ADAPTER_DESC desc{};
                if (SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc)))
                    m_textureLimit = std::clamp<uint64_t>(desc.DedicatedVideoMemory / 3u, 700ull << 20u, 3072ull << 20u);
                hwRelease(adapter);
                dxgi->Release();
            }
            // The window thread maps readback textures while the GS thread draws.
            ID3D11Multithread *mt = nullptr;
            if (SUCCEEDED(m_ctx->QueryInterface(__uuidof(ID3D11Multithread), reinterpret_cast<void **>(&mt))))
            {
                mt->SetMultithreadProtected(TRUE);
                mt->Release();
            }
            if (FAILED(m_ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), reinterpret_cast<void **>(&m_ctx1))))
            {
                error = "ID3D11DeviceContext1 unavailable";
                return false;
            }

            ID3DBlob *vsBlob = nullptr, *psBlob = nullptr, *errors = nullptr;
            auto compile = [&](const char *entry, const char *target, ID3DBlob **out) -> bool
            {
                hwRelease(errors);
                // GS integer depth (see psMain); PS2X_HW_FLOAT_DEPTH=1 turns it off for comparison.
                static const bool floatDepth = []() {
                    const char *e = std::getenv("PS2X_HW_FLOAT_DEPTH");
                    return e && e[0] == '1';
                }();
                static const D3D_SHADER_MACRO intDepth[] = {{"GS_INT_DEPTH", "1"}, {nullptr, nullptr}};
                static const std::string kWhole = withCloudShape(kHwShader);
                if (FAILED(cachedD3DCompile(kWhole.c_str(), kWhole.size(), "gs_hw_renderer.hlsl", floatDepth ? nullptr : intDepth, nullptr, entry, target,
                                      D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, out, &errors)))
                {
                    error = std::string("shader compile failed: ") +
                            (errors ? std::string(static_cast<const char *>(errors->GetBufferPointer()), errors->GetBufferSize()) : "");
                    return false;
                }
                return true;
            };
            const bool compiled = compile("vsMain", "vs_5_0", &vsBlob) && compile("psMain", "ps_5_0", &psBlob);
            hwRelease(errors);
            if (!compiled)
            {
                hwRelease(vsBlob);
                hwRelease(psBlob);
                return false;
            }
            hr = m_dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &m_vs);
            if (SUCCEEDED(hr))
                hr = m_dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &m_ps);
            const D3D11_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"DEPTH", 0, DXGI_FORMAT_R32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"FOG", 0, DXGI_FORMAT_R32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"ZBASE", 0, DXGI_FORMAT_R32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"ZDELTA", 0, DXGI_FORMAT_R32_FLOAT, 0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 56, D3D11_INPUT_PER_VERTEX_DATA, 0},
                {"RIM", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 68, D3D11_INPUT_PER_VERTEX_DATA, 0},
            };
            if (SUCCEEDED(hr))
                hr = m_dev->CreateInputLayout(layout, static_cast<UINT>(std::size(layout)), vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &m_layout);
            hwRelease(vsBlob);
            hwRelease(psBlob);
            if (FAILED(hr))
            {
                error = "shader objects failed";
                return false;
            }

            D3D11_BUFFER_DESC vbd{};
            vbd.ByteWidth = kVbVertices * sizeof(HwVertex);
            vbd.Usage = D3D11_USAGE_DYNAMIC;
            vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            D3D11_BUFFER_DESC cbd{};
            cbd.ByteWidth = 304u; // writeParams
            cbd.Usage = D3D11_USAGE_DYNAMIC;
            cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            if (FAILED(m_dev->CreateBuffer(&vbd, nullptr, &m_vb)) || FAILED(m_dev->CreateBuffer(&cbd, nullptr, &m_cb)))
            {
                error = "buffer creation failed";
                return false;
            }
            // Dedicated GPU vertex-transform pipeline for VU1 L_2a30 (PoC).
            {
                ID3DBlob *vuBlob = nullptr;
                ID3DBlob *vuErr = nullptr;
                if (SUCCEEDED(cachedD3DCompile(kVu746cShader, sizeof(kVu746cShader) - 1, "vu746c.hlsl", nullptr, nullptr,
                                         "vsVu746c", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vuBlob, &vuErr)))
                {
                    if (SUCCEEDED(m_dev->CreateVertexShader(vuBlob->GetBufferPointer(), vuBlob->GetBufferSize(), nullptr, &m_vu746cVS)))
                    {
                        const D3D11_INPUT_ELEMENT_DESC vuLayout[] = {
                            {"POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                            {"NORMAL", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
                            {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
                            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
                        };
                        m_dev->CreateInputLayout(vuLayout, 4, vuBlob->GetBufferPointer(), vuBlob->GetBufferSize(), &m_vuLayout);
                    }
                }
                else if (vuErr)
                {
                    std::fprintf(stderr, "[hw] vu746c shader failed: %.*s\n", (int)vuErr->GetBufferSize(),
                                 static_cast<const char *>(vuErr->GetBufferPointer()));
                }
                hwRelease(vuBlob);
                hwRelease(vuErr);

                D3D11_BUFFER_DESC vuvbd{};
                vuvbd.ByteWidth = kVuVbVerts * sizeof(GSHwVu746cVertex);
                vuvbd.Usage = D3D11_USAGE_DYNAMIC;
                vuvbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
                vuvbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                m_dev->CreateBuffer(&vuvbd, nullptr, &m_vuVb);

                D3D11_BUFFER_DESC vuibd{};
                vuibd.ByteWidth = kVuIbIndices * sizeof(uint16_t);
                vuibd.Usage = D3D11_USAGE_DYNAMIC;
                vuibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
                vuibd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                m_dev->CreateBuffer(&vuibd, nullptr, &m_vuIb);

                D3D11_BUFFER_DESC vucbd{};
                vucbd.ByteWidth = 240; // 15 * float4
                vucbd.Usage = D3D11_USAGE_DYNAMIC;
                vucbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                vucbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                m_dev->CreateBuffer(&vucbd, nullptr, &m_vuCb);
            }

            D3D11_RASTERIZER_DESC rd{};
            rd.FillMode = D3D11_FILL_SOLID;
            rd.CullMode = D3D11_CULL_NONE;
            rd.DepthClipEnable = FALSE;
            rd.ScissorEnable = TRUE;
            D3D11_BLEND_DESC bd{};
            bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(m_dev->CreateRasterizerState(&rd, &m_rs)) || FAILED(m_dev->CreateBlendState(&bd, &m_bs)))
            {
                error = "state creation failed";
                return false;
            }
            rd.CullMode = D3D11_CULL_BACK;
            m_dev->CreateRasterizerState(&rd, &m_rsCullBack);
            rd.CullMode = D3D11_CULL_FRONT;
            m_dev->CreateRasterizerState(&rd, &m_rsCullFront);
            // Depth states: index = func * 2 + write. func 0 NEVER, 1 ALWAYS, 2 GEQUAL, 3 GREATER (GS ZTST).
            const D3D11_COMPARISON_FUNC funcs[4] = {D3D11_COMPARISON_NEVER, D3D11_COMPARISON_ALWAYS,
                                                    D3D11_COMPARISON_GREATER_EQUAL, D3D11_COMPARISON_GREATER};
            for (int f = 0; f < 4; ++f)
                for (int w = 0; w < 2; ++w)
                {
                    D3D11_DEPTH_STENCIL_DESC dd{};
                    dd.DepthEnable = TRUE;
                    dd.DepthWriteMask = w ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
                    dd.DepthFunc = funcs[f];
                    if (FAILED(m_dev->CreateDepthStencilState(&dd, &m_ds[f * 2 + w])))
                    {
                        error = "depth state creation failed";
                        return false;
                    }
                }
            m_stats.last = std::chrono::steady_clock::now();
            g_hwInstance.store(this);
            return true;
        }

        void SetScale(uint32_t scale, uint32_t yMultiplier, bool widescreen, bool flat) override
        {
            m_same.valid = false;
            scale = std::clamp<uint32_t>(scale, 1u, 6u);
            const uint32_t sy = scale * std::clamp<uint32_t>(yMultiplier, 1u, 2u);
            // Widescreen: the game squeezes a 16:9 view into its 640 columns; drawing them 4/3 wider gives a
            // native-resolution 16:9 picture instead of a stretched one.
            const float sx = static_cast<float>(scale) * (widescreen ? 4.0f / 3.0f : 1.0f);
            m_menu = widescreen && flat;
            if (scale == m_scale && sy == m_scaleY && sx == m_sx)
                return;
            flush();
            dropTargets();
            m_scale = scale;
            m_scaleY = sy;
            m_sx = sx;
        }

        void SetOptions(uint32_t msaa, uint32_t texFilter) override
        {
            m_same.valid = false;
            msaa = msaa >= 8u ? 8u : msaa >= 4u ? 4u : msaa >= 2u ? 2u : 1u;
            while (msaa > 1u)
            {
                UINT levels = 0;
                if (SUCCEEDED(m_dev->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, msaa, &levels)) && levels > 0 &&
                    SUCCEEDED(m_dev->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, msaa, &levels)) && levels > 0)
                    break;
                msaa /= 2u;
            }
            texFilter = std::min<uint32_t>(texFilter, 2u);
            if (msaa != m_msaa)
            {
                flush();
                dropTargets();
                m_msaa = msaa;
            }
            if (texFilter != m_texFilter)
            {
                flush();
                m_key = BatchKey{};
                dropTextures();
                for (ID3D11SamplerState *&smp : m_samplers)
                    hwRelease(smp);
                m_texFilter = texFilter;
            }
        }

        void SetRemaster(bool hud, float lineWidth, bool world) override
        {
            m_same.valid = false;
            m_hudLine = hud ? std::clamp(lineWidth, 0.2f, 2.0f) : 0.0f;
            if (hud != m_remasterHud || world != m_remasterWorld)
            {
                flush();
                m_key = BatchKey{};
                dropTextures();
                m_remasterHud = hud;
                m_remasterWorld = world;
            }
            if (const uint32_t loaded = gs_texture_pack::loadedCount(); loaded != m_packLoaded)
            {
                m_packLoaded = loaded;
                dropWaiting();
            }
            if (const int signs = ps2xButtonSigns(); signs != m_signs)
            {
                m_signs = signs;
                for (auto *map : {&m_textures, &m_byContent})
                    for (auto &kv : *map)
                        kv.second.waiting = kv.second.waiting || kv.second.signs;
                dropWaiting();
            }
        }

        void SetScenery(float detail, float haze, float light, float shadows, float sky, float clouds, float wind, float life, bool rocks) override
        {
            m_same.valid = false;
            m_rocks = rocks;
            m_life = std::clamp(life, 0.0f, 2.0f) * m_look.lifted[0];
            m_cloudAmount = std::clamp(clouds * m_look.clouds[1], 0.0f, 1.0f);
            m_cloudWind = std::clamp(wind, 0.0f, 3.0f);
            m_sky = std::clamp(sky, 0.0f, 1.0f);
            if (m_cloudAmount > 0.0f || m_sky > 0.0f || m_life > 0.0f)
                cloudsReady(); // starts making them
            m_light = std::clamp(light, 0.0f, 1.0f);
            m_clouds = std::clamp(shadows, 0.0f, 1.0f);
            takeLand();
            ++m_picturesCounted;
            m_groundDetail = std::clamp(detail, 0.0f, 2.0f);
            m_haze = std::clamp(haze, 0.0f, 2.0f) * m_look.hazeSun[3];
        }

        // The whole flight long, whatever is in sight.
        // The picture's own mark says whether it shows the flight: the replay's map and the loading screens have no scenery. It comes with
        // the picture, so it cannot be one picture early or late.
        bool missionOn() const { return m_hasLook && g_ps2xInFlight.load(std::memory_order_relaxed) && !g_ps2xOpening.load(std::memory_order_relaxed); }
        bool sceneryOn() const { return m_viewMark == 2u && missionOn(); }
        void noteView(uint8_t mark)
        {
            if (mark == m_viewMark)
                return;
            m_viewMark = mark;
            m_puffQueue.clear();
            newPicture();
        }
        void newPicture()
        {
            m_points.clear(), m_pointsMore.clear();
            m_giantLamps.clear();
            m_windowCt = nullptr;
            m_windowDone = false;
            m_skyNext[0] = true;
            if (m_skyWrong > 20) // PS2X_SKY_LOG
                std::fprintf(stderr, "[skylog] %llu WRONG: before %d of the sky\n", (unsigned long long)m_frame, m_skyWrong);
            m_skyWrong = 0;
            if (static const bool log = std::getenv("PS2X_SKY_LOG") != nullptr; log && m_frame % 60u == 0u)
                std::fprintf(stderr, "[skylog] %llu wiped\n", (unsigned long long)m_frame);
            if (m_tileFar > 0.0f && m_frame % 20u == 0u)
                std::fprintf(stderr, "[tile] %llu window's land ends at %.0f m\n", (unsigned long long)m_frame, m_tileFar);
            m_tileFar = 0.0f;
            m_tileCamera = ps2xCamera(m_cameraSteps);
            m_vapourTried = false;
            if (static const bool log = std::getenv("PS2X_LAND_LOG") != nullptr; log && !m_heights.empty())
                landLog();
            if (static const bool log = std::getenv("PS2X_CAM_TEST") != nullptr; log && !m_paneQueue.empty())
                std::fprintf(stderr, "[glass] %llu WRONG: %zu pieces never drawn\n", (unsigned long long)m_frame, m_paneQueue.size());
            m_paneQueue.clear();
            m_cloudsTried = m_cloudsDrawn = m_cloudsFresh = m_rocksDrawn = false;
        }

        // What lies on something in the very same plane: the black strip on the white band round a carrier's deck, plates on the deck, the windows on its tower.
        // The console rounds the corners of every face by itself, so that now one, now the other lay a few millimetres nearer: they blinked. The game always
        // draws the upper one later. So a solid face that lies on an earlier one is lifted by 5 cm, more when far off. Whether a face does is found out in its first
        // pictures and remembered by its piece of texture; plain colours have none and are looked at each time (only against plain ones: a few dozen).
        struct SolidFace { float at[3][3], n[3], size; uint32_t rgb; int level; };
        struct OnTop { uint8_t looks = 0, yes = 0; uint64_t frame = 0; };
        std::vector<SolidFace> m_solid, m_solidPlain;
        std::unordered_map<uint64_t, OnTop> m_onTop;
        uint64_t m_solidFrame = ~0ull;
        uint32_t m_solidLooks = 0;
        int m_solidMission = -1;
        static bool liesOn(const SolidFace &f, const SolidFace &o)
        {
            const float turn = f.n[0] * o.n[0] + f.n[1] * o.n[1] + f.n[2] * o.n[2];
            if (turn < 0.985f)
                return false;
            float mid[3];
            for (int j = 0; j < 3; ++j)
                mid[j] = (f.at[0][j] + f.at[1][j] + f.at[2][j]) / 3.0f;
            const float apart = (mid[0] - o.at[0][0]) * o.n[0] + (mid[1] - o.at[0][1]) * o.n[1] + (mid[2] - o.at[0][2]) * o.n[2];
            if (std::fabs(apart) > 0.12f)
                return false;
            float side[3];
            for (int k = 0; k < 3; ++k)
            {
                const float *a = o.at[k], *b = o.at[(k + 1) % 3];
                const float e[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, w[3] = {mid[0] - a[0], mid[1] - a[1], mid[2] - a[2]};
                side[k] = (e[1] * w[2] - e[2] * w[1]) * o.n[0] + (e[2] * w[0] - e[0] * w[2]) * o.n[1] + (e[0] * w[1] - e[1] * w[0]) * o.n[2];
            }
            return (side[0] > 0.0f && side[1] > 0.0f && side[2] > 0.0f) || (side[0] < 0.0f && side[1] < 0.0f && side[2] < 0.0f);
        }
        void raiseOnTop(const GSPrimitiveBatch &batch, uint32_t tbp, bool plain, size_t first)
        {
            if (m_solidFrame != m_frame)
                m_solidFrame = m_frame, m_solidLooks = 0, m_solid.clear(), m_solidPlain.clear();
            if (m_solidMission != m_mission)
                m_solidMission = m_mission, m_onTop.clear();
            if (m_pending.size() < first + 3u || m_solid.size() >= 6000u || m_solidPlain.size() >= 600u)
                return;
            // In metres from the eye, along the camera's axes.
            SolidFace f{};
            float far_ = 0.0f;
            for (int k = 0; k < 3; ++k)
            {
                const GSVertex &v = batch.vertices[k];
                if (!(v.q > 1.0f / 900.0f && v.q < 1.0f))
                    return;
                f.at[k][0] = (v.x - 2048.0f) / m_viewX / v.q, f.at[k][1] = (v.y - 2048.0f) / m_viewY / v.q, f.at[k][2] = 1.0f / v.q;
                far_ = std::max(far_, f.at[k][2]);
            }
            float a[3], b[3];
            for (int j = 0; j < 3; ++j)
                a[j] = f.at[1][j] - f.at[0][j], b[j] = f.at[2][j] - f.at[0][j];
            const float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
            f.size = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (!(f.size > 0.04f)) // twice the area, square metres
                return;
            float off = (n[0] * f.at[0][0] + n[1] * f.at[0][1] + n[2] * f.at[0][2]) / f.size; // from the eye to its plane
            const float turn = off > 0.0f ? -1.0f : 1.0f; // toward the eye
            off = std::fabs(off);
            for (int j = 0; j < 3; ++j)
                f.n[j] = n[j] / f.size * turn;
            if (plain)
            {
                f.rgb = batch.vertices[0].r | batch.vertices[0].g << 8 | batch.vertices[0].b << 16;
                for (const SolidFace &o : m_solidPlain)
                    if (o.rgb != f.rgb && o.level >= f.level && liesOn(f, o))
                        f.level = o.level + 1;
                m_solidPlain.push_back(f);
            }
            else
            {
                uint64_t id[3], key = 0xCBF29CE484222325ull ^ tbp;
                for (int k = 0; k < 3; ++k)
                {
                    const GSVertex &v = batch.vertices[k];
                    id[k] = static_cast<uint64_t>(_mm_cvtss_si32(_mm_set_ss(v.s / v.q * 4096.0f)) & 0xFFFFFF) << 24u | static_cast<uint64_t>(_mm_cvtss_si32(_mm_set_ss(v.t / v.q * 4096.0f)) & 0xFFFFFF);
                }
                std::sort(id, id + 3);
                for (uint64_t i : id)
                    key = (key ^ i) * 0x100000001B3ull, key ^= key >> 29u;
                OnTop &known = m_onTop[key];
                if (known.looks < 8u && known.frame != m_frame && m_solidLooks < 60u)
                {
                    ++m_solidLooks, ++known.looks, known.frame = m_frame;
                    for (const SolidFace &o : m_solid)
                        if (o.size >= f.size && liesOn(f, o))
                        {
                            ++known.yes;
                            break;
                        }
                }
                f.level = known.yes >= 2u ? 1 : 0;
                m_solid.push_back(f);
            }
            if (f.level <= 0)
                return;
            const float lift = std::min(0.05f * std::min(f.level, 3) * std::max(1.0f, far_ * far_ / 40000.0f), 0.3f);
            if (off < lift * 3.0f) // seen along its own plane
                return;
            const double nearer = lift / (off - lift);
            for (size_t k = 0; k < 3u; ++k) // as deep as a face that much nearer to the eye would be
                m_pending[first + k].z += static_cast<float>(m_zScale * batch.vertices[k].q * nearer / 4294967296.0);
        }

        // For what the sea cuts off: the camera this picture is drawn with, found by its ground (drawn before the houses). The newest one, as takeCamera
        // has it, can be steps ahead: in fast low flight the line of the water slid up and down the walls.
        void cutCamera(PixelState &ps)
        {
            if (m_cutFrame != m_frame)
            {
                m_cutFrame = m_frame;
                placeCamera();
                const Ps2xCamera &c = m_camera;
                for (int k = 0; k < 3; ++k)
                    m_cut[0][k] = -c.axes[k][1], m_cut[1][k] = c.axes[k][0], m_cut[2][k] = -c.axes[k][2];
                m_cut[0][3] = -c.place[1];
                if (static const bool log = std::getenv("PS2X_CUT_LOG") != nullptr; log) // how far a line 300 m off would slide with the newest camera: metres
                    std::fprintf(stderr, "[cut] %llu steps %d fit %.2f slide %.2f\n", (unsigned long long)m_frame, m_cameraSteps, m_cameraOff, m_up[3] - m_cut[0][3] + 300.0f * (m_up[2] - m_cut[0][2]));
                m_cutAt[0] = c.place[0] - c.mapAt[0], m_cutAt[1] = -c.place[2] - c.mapAt[1];
            }
            ps.light[3] = 1.25f;
            ps.ground[0] = m_cutAt[0], ps.ground[1] = m_cutAt[1];
        }
        uint64_t m_cutFrame = ~0ull;
        float m_cut[3][4] = {}, m_cutAt[2] = {};

        // Where the sun is for the camera now.
        void takeCamera()
        {
            Ps2xCamera c = ps2xCamera();
            std::memcpy(m_boom, c.boom, sizeof(m_boom));
            m_sun[3] = c.known && (m_sunWorld[0] != 0.0f || m_sunWorld[1] != 0.0f) ? 1.0f : 0.0f;
            for (int k = 0; k < 3; ++k)
                m_sun[k] = c.axes[k][0] * m_sunWorld[0] + c.axes[k][1] * m_sunWorld[1] + c.axes[k][2] * m_sunWorld[2];
            for (int k = 0; k < 3; ++k)
                m_up[k] = -c.axes[k][1], m_mapAxes[0][0][k] = c.axes[k][0], m_mapAxes[0][1][k] = -c.axes[k][2];
            m_up[3] = -c.place[1];
            m_viewX = c.viewX;
            m_viewY = c.viewY;
            const Ps2xCamera w = ps2xCamera(0, true);
            m_windowSun[3] = w.known ? m_sun[3] : 0.0f;
            for (int k = 0; k < 3; ++k)
            {
                m_windowSun[k] = w.axes[k][0] * m_sunWorld[0] + w.axes[k][1] * m_sunWorld[1] + w.axes[k][2] * m_sunWorld[2];
                m_windowUp[k] = -w.axes[k][1], m_mapAxes[1][0][k] = w.axes[k][0], m_mapAxes[1][1][k] = -w.axes[k][2];
            }
            m_windowUp[3] = -w.place[1];
            m_windowView[0] = w.viewX;
            m_windowView[1] = w.viewY;
        }

        // Past the edge of the map the game lays it out again, mirrored. Waves, shadows of clouds and driving sand must run on there and not turn round
        // along a straight line: which copy of the map this triangle belongs to, by where its middle is.
        void tileCopy(float (&copy)[2], const GSPrimitiveBatch &batch) const
        {
            const Ps2xCamera &c = m_tileCamera;
            if (!c.known || !(c.viewX > 0.0f) || !(c.viewY > 0.0f) || batch.vertices.empty())
                return;
            const float middle = 2048.0f + 112.0f - (2048.0f - batch.state.context.xyoffset.ofy / 16.0f); // as groundPoint
            float x = 0.0f, y = 0.0f;
            const float perX = 1.0f / c.viewX, perY = 1.0f / c.viewY;
            for (const GSVertex &v : batch.vertices)
            {
                if (!(v.q > 0.0f))
                    return;
                const float away = 1.0f / v.q, e[3] = {(v.x - 2048.0f) * perX * away, (v.y - middle) * perY * away, away};
                const auto along = [&](int k) { return c.axes[0][k] * e[0] + c.axes[1][k] * e[1] + c.axes[2][k] * e[2] + c.place[k]; };
                x += along(0) - c.mapAt[0];
                y -= along(2) + c.mapAt[1];
            }
            const float size = 40.0f * 512.0f * static_cast<float>(batch.vertices.size());
            copy[0] = std::floor(x / size);
            copy[1] = std::floor(y / size);
        }

        // Ground detail and haze for a primitive whose texture textureView() has just returned. So far mission 2's map only.
        void scenery(PixelState &ps, bool perspective, bool wholeView)
        {
            if (m_srvGroundMap != 0 && m_hasLook && !g_ps2xOpening.load(std::memory_order_relaxed))
            {
                if (m_groundDetail > 0.0f && detailReady())
                {
                    ps.ground[0] = m_srvGround[0];
                    ps.ground[1] = m_srvGround[1];
                    ps.ground[2] = m_groundDetail;
                }
                if (m_light > 0.0f && m_landSrv && sceneryOn() && detailReady())
                {
                    ps.ground[0] = m_srvGround[0];
                    ps.ground[1] = m_srvGround[1];
                    ps.light[0] = m_light;
                    ps.light[1] = m_clouds;
                    ps.light[2] = cloudsReady() ? m_life : 0.0f;
                    if (m_cloudAmount <= 0.0f || !cloudsReady())
                        ps.light[1] = 0.0f;
                }
            }
            if (ps.fge && perspective && m_haze > 0.0f && sceneryOn())
                ps.ground[3] = m_haze * kHazePerUnit;
            if (ps.fge && perspective && wholeView && sceneryOn())
                ps.sky[2] = m_skyIn * m_sky;
        }

        ID3D11ShaderResourceView *madeTexture(const std::vector<uint32_t> &texels, uint32_t size)
        {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = td.Height = size;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            ID3D11Texture2D *tex = nullptr;
            ID3D11ShaderResourceView *srv = nullptr;
            if (SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &tex)) && SUCCEEDED(m_dev->CreateShaderResourceView(tex, nullptr, &srv)))
            {
                m_ctx->UpdateSubresource(tex, 0, nullptr, texels.data(), size * 4u, 0);
                m_ctx->GenerateMips(srv);
            }
            hwRelease(tex); // the view keeps it
            return srv;
        }

        // PS2X_GROUND_COST=1: every 5 s how many pixels each kind of draw shades, in whole pictures (slow: waits for the graphics card at each).
        uint32_t m_picturesCounted = 0u;
        void countedDraw(uint32_t count, uint32_t again)
        {
            static const bool on = std::getenv("PS2X_GROUND_COST") != nullptr;
            if (!on)
            {
                m_ctx->Draw(count, m_vbPos);
                return;
            }
            static ID3D11Query *query = nullptr;
            static std::map<std::string, std::pair<uint64_t, uint32_t>> sums;
            static auto from = std::chrono::steady_clock::now();
            uint32_t &pictures = m_picturesCounted;
            if (!query)
            {
                D3D11_QUERY_DESC qd{D3D11_QUERY_PIPELINE_STATISTICS, 0};
                m_dev->CreateQuery(&qd, &query);
            }
            m_ctx->Begin(query);
            m_ctx->Draw(count, m_vbPos);
            m_ctx->End(query);
            D3D11_QUERY_DATA_PIPELINE_STATISTICS got{};
            while (m_ctx->GetData(query, &got, sizeof(got), 0) == S_FALSE) {}
            char kind[160];
            std::snprintf(kind, sizeof(kind), "%s pass %u ate %u atst %u aref %u afail %u blend %x ds %u window %u sky %.1f/%.1f light %.1f/%.1f", m_key.ps.light[0] > 0.0f ? "GROUND" : "other", again, unsigned(m_key.ps.ate), unsigned(m_key.ps.atst), unsigned(m_key.ps.aref),
                          unsigned(m_key.ps.afail), unsigned(m_key.blend), unsigned(m_key.ds), unsigned(m_key.ps.window), m_key.ps.sky[0], m_key.ps.sky[3], m_key.ps.light[1], m_key.ps.light[3]);
            auto &sum = sums[kind];
            sum.first += got.PSInvocations;
            ++sum.second;
            if (std::chrono::steady_clock::now() - from < std::chrono::seconds(5))
                return;
            const double whole = 640.0 * 448.0 * m_sx * m_scaleY * std::max(pictures, 1u);
            for (const auto &[name, v] : sums)
                std::fprintf(stderr, "[groundcost] %s: %.3f pictures, %.0f draws\n", name.c_str(), v.first / whole, double(v.second) / std::max(pictures, 1u));
            sums.clear();
            pictures = 0u;
            from = std::chrono::steady_clock::now();
        }

        // Once a picture: a new flight's land is lit in the background; until it is ready the ground looks as before.
        void takeLand()
        {
            Ps2xLand land;
            if (!m_landMade.valid() && ps2xTakeLand(land))
            {
                m_firstPicture = true;
                m_skyIn = 0.0f;
                m_cameraSteps = 0;
                if (land.mission == m_mission && land.heights == m_heights && m_landSrv) // the same mission again
                    return;
                flush();
                m_key = BatchKey{};
                m_hasLook = loadLook(land.mission, m_look);
                // Where the game's sun picture stands in the sky (measured; it is not in the game's memory). In mission 2 it is 25
                // degrees from the light on the planes, land.sun, but shadows have to agree with the sun that is seen.
                std::copy_n(m_look.sun, 3, land.sun);
                std::copy_n(m_look.sun, 3, m_sunWorld);
                sendLook();
                m_heights = land.heights;
                m_mission = land.mission;
                hwRelease(m_landSrv);
                m_landMade = std::async(std::launch::async, bakeLand, std::move(land), static_cast<int>(m_look.water[0]));
            }
            // The numbers of the plane light or of the picture changed: read again when a file is saved.
            if (static uint32_t tick = 0; tick++ % 30u == 0u)
            {
                std::error_code ec;
                std::error_code none;
                const auto saved = std::max(std::filesystem::last_write_time(kPlaneLight, ec), std::filesystem::last_write_time(kPicture, none)); // a missing file: the earliest time
                if (!ec && saved != m_planeLightSaved && m_planeLightSaved != std::filesystem::file_time_type{} && m_hasLook)
                {
                    flush();
                    m_key = BatchKey{};
                    m_hasLook = loadLook(m_mission, m_look);
                    sendLook();
                    std::fprintf(stderr, "[look] plane light and picture read again\n");
                }
                if (!ec)
                    m_planeLightSaved = saved;
            }
            takeLookLines();
            landReady();
            wavesReady();
            bodyReady();
            if (g_ps2xHwBuildings.load(std::memory_order_relaxed))
                modelsReady();
            // Made in the background as soon as the game starts: from the mission's loading to its first picture there is no time for it.
            detailReady();
            if (m_rocks)
                rocksReady();
        }
        void sendLook()
        {
            hwRelease(m_lookCb);
            m_lookCb = madeBuffer(&m_look, kLookVectors * 16u, D3D11_BIND_CONSTANT_BUFFER);
            m_ctx->PSSetConstantBuffers(3, 1, &m_lookCb);
            if (m_look.sea[3] > 0.0f && !m_waves && !m_wavesMade.valid())
                m_wavesMade = std::async(std::launch::async, makeWaves);
        }
        // PS2X_REMOTE: the look changed while the game runs.
        void takeLookLines()
        {
            std::vector<std::string> lines;
            {
                std::lock_guard<std::mutex> lock(s_lookMutex);
                lines.swap(s_lookLines);
            }
            if (lines.empty())
                return;
            flush();
            m_key = BatchKey{};
            float before[3];
            std::copy_n(m_look.sun, 3, before);
            for (const std::string &line : lines)
                if (line == "reload")
                    m_hasLook = loadLook(m_mission, m_look);
                else
                    lookLine(m_look, line);
            std::copy_n(m_look.sun, 3, m_sunWorld);
            if (!std::equal(before, before + 3, m_look.sun) && !m_landMade.valid())
            {
                Ps2xLand land;
                land.heights = m_heights;
                land.mission = m_mission;
                std::copy_n(m_look.sun, 3, land.sun);
                m_landMade = std::async(std::launch::async, bakeLand, std::move(land), static_cast<int>(m_look.water[0]));
            }
            sendLook();
        }
        bool wavesReady()
        {
            if (!m_waves && m_wavesMade.valid() && m_wavesMade.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                const std::vector<float> texels = m_wavesMade.get();
                D3D11_TEXTURE2D_DESC td{};
                td.Width = td.Height = kWavesSize;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
                td.SampleDesc.Count = 1;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
                ID3D11Texture2D *tex = nullptr;
                if (SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &tex)) && SUCCEEDED(m_dev->CreateShaderResourceView(tex, nullptr, &m_waves)))
                {
                    m_ctx->UpdateSubresource(tex, 0, nullptr, texels.data(), kWavesSize * 16u, 0);
                    m_ctx->GenerateMips(m_waves);
                }
                hwRelease(tex);
            }
            return m_waves != nullptr;
        }
        bool landReady()
        {
            if (m_landMade.valid() && m_landMade.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                m_landSrv = madeTexture(m_landMade.get(), kLandSize);
            return m_landSrv != nullptr;
        }
        // The flight's first picture, still black: nothing of ours may come in later, before one's eyes. Mostly all is ready by now.
        void firstPicture()
        {
            m_firstPicture = false;
            m_dishes.clear();
            const auto start = std::chrono::steady_clock::now();
            const auto until = start + std::chrono::seconds(4);
            const auto wait = [&](const auto &made) { return !made.valid() || made.wait_until(until) == std::future_status::ready; };
            skinsReady(); // this mission's floor
            const bool all = wait(m_landMade) & wait(m_detailMade) & wait(m_cloudsMade) & wait(m_rocksMade) & wait(m_skinsMade) & wait(m_photosMade) & wait(m_floorMade) & wait(m_runwayMade) & wait(m_modelsMade) & wait(m_wavesMade) & wait(m_bodyMade);
            wavesReady();
            modelsReady();
            landReady();
            detailReady();
            if (m_cloudsMade.valid())
                cloudsReady();
            bodyReady();
            if (m_rocks)
                rocksReady();
            if (all)
                m_skyIn = 1.0f;
            std::fprintf(stderr, "[start] first picture: %s after waiting %lld ms\n", all ? "all ready" : "not all ready", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
        }

        bool detailReady()
        {
            if (m_detailSrv || m_detailFailed)
                return m_detailSrv != nullptr;
            if (!m_detailMade.valid())
                m_detailMade = std::async(std::launch::async, makeDetail), readSurfaces();
            if (m_detailMade.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return false;
            m_detailSrv = madeTexture(m_detailMade.get(), kDetailSize);
            m_detailFailed = m_detailSrv == nullptr;
            return !m_detailFailed;
        }

        // Fence, bunkers and sandbags round the seven radar bases of mission 2.
        bool yardShown() const { return m_mission == 2 && m_yardShade && m_modelLayout && sceneryOn() && g_ps2xHwBuildings.load(std::memory_order_relaxed); }

        // What stands on the ground and throws a shadow there: where the rocks' picture lies, and the dishes. Once a picture.
        ID3D11Buffer *thingsBuffer(bool rocks)
        {
            if (!m_things)
                m_things = madeBuffer(nullptr, 15u * 16u, D3D11_BIND_CONSTANT_BUFFER);
            if (!m_things || m_thingsFrame == m_frame)
                return m_things;
            m_thingsFrame = m_frame;
            float all[15][4] = {};
            for (uint32_t k = 0; yardShown() && k < m_model.yards; ++k)
            {
                const float *const y = m_model.yard[k];
                all[8u + k][0] = y[0] + y[4], all[8u + k][1] = y[2] + y[5];
                all[8u + k][2] = 1.0f / y[6], all[8u + k][3] = 1.0f;
            }
            if (rocks)
                std::copy_n(m_rockAreaIs, 4, all[0]);
            const Ps2xCamera c = ps2xCamera();
            if (!g_ps2xHwBuildings.load(std::memory_order_relaxed))
                m_dishes.clear();
            else if (c.known)
            {
                std::map<int, std::array<float, 4>> now;
                for (const Ps2xModel &m : ps2xModels(0))
                    if (m.object >= kYardObject && m.object < kYardObject + 7) // not the tanks: they have no such shadow
                    {
                        std::array<float, 4> &d = now[m.object];
                        if (m.piece == static_cast<int>(kPs2xBigPiece) + 14)
                            d[2] = 1.0f;
                        if (m.piece == 1 || m.piece == static_cast<int>(kPs2xBigPiece) + 14) // the pedestal, the floor: always there
                            d[0] = m.at[3][0] - c.mapAt[0], d[1] = -m.at[3][2] - c.mapAt[1];
                        else if (m.piece == 15 || m.piece == static_cast<int>(kPs2xBigPiece) + 18) // the bowl
                            d[3] = 1.0f;
                    }
                for (const auto &[who, d] : now)
                    m_dishes[who] = d;
            }
            size_t n = 1u;
            for (const auto &[who, d] : m_dishes) // also those out of sight: their shadows may not be
                if (n < 8u)
                    std::copy_n(d.data(), 4, all[n++]);
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(m_ctx->Map(m_things, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
            {
                std::memcpy(m.pData, all, sizeof(all));
                m_ctx->Unmap(m_things, 0);
            }
            return m_things;
        }

        // textures/remaster/models/puffs.bin (living_skies/models/pack_puffs.py). Without it the game's own fireballs stay.
        bool puffsReady()
        {
            if (m_puffsTried)
                return m_puffs != nullptr;
            m_puffsTried = true;
            if (std::getenv("PS2X_TEST_OLD_FIRE"))
                return false;
            FILE *f = std::fopen(ps2x_places::art("models/puffs.bin").c_str(), "rb");
            if (!f)
                return false;
            uint32_t head[4] = {};
            std::vector<uint8_t> texels;
            if (std::fread(head, 4, 4, f) == 4 && head[0] == 0x46465550u && head[1] == 1u && head[2] == 48u && head[3] == 128u)
            {
                texels.resize(static_cast<size_t>(head[2]) * head[3] * head[3] * 4u);
                if (std::fread(texels.data(), 1, texels.size(), f) != texels.size())
                    texels.clear();
            }
            std::fclose(f);
            if (texels.empty())
            {
                std::fprintf(stderr, "[fire] puffs.bin does not add up: left out\n");
                return false;
            }
            D3D11_TEXTURE2D_DESC td{};
            td.Width = td.Height = head[3];
            td.ArraySize = head[2];
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            ID3D11Texture2D *tex = nullptr;
            if (SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &tex)) && SUCCEEDED(m_dev->CreateShaderResourceView(tex, nullptr, &m_puffs)))
            {
                D3D11_TEXTURE2D_DESC made{};
                tex->GetDesc(&made);
                for (uint32_t k = 0; k < head[2]; ++k)
                    m_ctx->UpdateSubresource(tex, k * made.MipLevels, nullptr, texels.data() + static_cast<size_t>(k) * head[3] * head[3] * 4u, head[3] * 4u, 0);
                m_ctx->GenerateMips(m_puffs);
            }
            hwRelease(tex); // the view keeps it
            return m_puffs != nullptr;
        }

        // Buildings, paving and planes (sky[3]) read gDetail too, in plainGrain. The rocks, models and clouds use its place for pictures of their own and
        // leave it empty: what was drawn right after them was up to 44% too dark, now and then, by what happened to be in sight.
        bool needsDetail(const PixelState &ps) const { return ps.sky[3] != 0.0f && !m_detailOn && !m_oldGrain; }

        void bindDetail()
        {
            D3D11_SAMPLER_DESC sd{};
            if (!m_detailSmp)
            {
                sd.Filter = D3D11_FILTER_ANISOTROPIC;
                sd.MaxAnisotropy = 8;
                sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
                sd.MaxLOD = D3D11_FLOAT32_MAX;
                m_dev->CreateSamplerState(&sd, &m_detailSmp);
            }
            m_ctx->PSSetShaderResources(1, 1, &m_detailSrv);
            m_ctx->PSSetSamplers(1, 1, &m_detailSmp);
            if (!m_landSmp)
            {
                sd = D3D11_SAMPLER_DESC{};
                sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
                sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                sd.MaxLOD = D3D11_FLOAT32_MAX;
                m_dev->CreateSamplerState(&sd, &m_landSmp);
            }
            m_ctx->PSSetShaderResources(2, 1, &m_landSrv);
            m_ctx->PSSetSamplers(2, 1, &m_landSmp);
            m_ctx->PSSetShaderResources(3, 1, &m_cloudBody);
            m_ctx->PSSetShaderResources(4, 1, &m_cloudSrv[2]);
            m_ctx->PSSetShaderResources(8, 1, &m_cloudSrv[1]);
            m_ctx->PSSetShaderResources(9, 1, &m_puffs);
            m_ctx->PSSetShaderResources(5, 1, &m_cloudNoise);
            ID3D11ShaderResourceView *shade = m_rocks && m_rockCount ? m_rockShade : nullptr;
            ID3D11Buffer *const area = thingsBuffer(shade != nullptr);
            m_ctx->PSSetShaderResources(6, 1, &shade);
            m_ctx->PSSetShaderResources(7, 1, &m_yardShade);
            m_ctx->PSSetConstantBuffers(2, 1, &area);
            m_ctx->PSSetConstantBuffers(3, 1, &m_lookCb);
            m_ctx->PSSetShaderResources(10, 1, &m_waves);
            m_detailOn = m_detailSrv != nullptr;
        }

        void Reset() override
        {
            m_same.valid = false;
            m_pending.clear();
            dropTargets();
        }

        // Most triangles come in long runs in the very same state: pieces of the land and the sea, solid ones of buildings and planes. All that Draw() finds out for them
        // depends on the state alone but for a few things, looked at here again: is it the HUD's depth, painted light, which copy of the map, left out.
        // Taken only right after such a triangle; whatever else happens to the renderer ends the run (m_same.valid). PS2X_SAME_RUN=0: never.
        struct SameRun
        {
            bool valid = false, flat = false, points = false, giant = false, corners = false, tiled = false, litMatters = false, lit = false, gone = false, raise = false;
            uint32_t tbp0 = 0;
            float s = 1.0f, off = 0.0f, ofx = 0.0f, ofy = 0.0f, sink = 0.0f, uvc[4] = {};
            GSDrawState state{};
        } m_same;
        static bool isLit(const GSPrimitiveBatch &batch)
        {
            bool lit = false;
            for (uint32_t k = 0; k < batch.vertexCount; ++k)
                // All three colours, not red alone: a piece of a wing whose light happens to be just 80h in red lost the sun's colour for a moment (a teal patch).
                for (const uint8_t c : {batch.vertices[k].r, batch.vertices[k].g, batch.vertices[k].b})
                    lit = lit || (c != 0x80u && c != 0x7Fu);
            return lit;
        }
        static bool sameRunOn()
        {
            static const bool on = []() {
                if (const char *e = std::getenv("PS2X_SAME_RUN"); e && e[0] == '0')
                    return false;
                for (const char *log : {"PS2X_FLOOR_LOG", "PS2X_DEPTH_LOG", "PS2X_FOG_LOG", "PS2X_LAND_LOG", "PS2X_SKY_LOG", "PS2X_HUD_LOG", "PS2X_TILE_LOG", "PS2X_LAMP_LOG", "PS2X_PRIM_LOG"})
                    if (std::getenv(log)) // they look at every triangle
                        return false;
                return dumpFolder() == nullptr;
            }();
            return on;
        }
        bool DrawSame(const GSPrimitiveBatch &batch) override
        {
            const SameRun &r = m_same;
            if (!r.valid || batch.vertexCount != 3u || std::memcmp(&r.state, &batch.state, sizeof(GSDrawState)) != 0 || static_cast<uint32_t>(batch.vertices[0].z) >= 0xFFFFF0u ||
                (r.litMatters && isLit(batch) != r.lit))
                return false;
            if (r.tiled)
            {
                float copy[2] = {0.0f, 0.0f};
                tileCopy(copy, batch);
                if (copy[0] != m_key.ps.copy[0] || copy[1] != m_key.ps.copy[1])
                    return false;
            }
            ++m_stats.prims;
            ++m_samePrims;
            noteDraw(batch.state.context.frame.fbp);
            if (r.points)
                groundPoint(batch);
            if (r.corners && batch.vertices[0].a == 128u)
                landCorner(batch);
            if (r.giant)
                giantLamp(batch);
            if (r.gone && leftOut(batch, false))
                return true;
            const size_t first = m_pending.size();
            const float sy = static_cast<float>(m_scaleY);
            const GSVertex &last = batch.vertices[2];
            for (const GSVertex &v : batch.vertices)
            {
                const GSVertex &shade = r.flat ? last : v;
                HwVertex &o = m_pending.emplace_back();
                o.x = (v.x - r.ofx) * r.s + r.off, o.y = (v.y - r.ofy) * sy;
                o.x += o.x == 0.0f ? 0.0f : 0.5f, o.y += o.y == 0.0f ? 0.0f : 0.5f; // see tx in Draw
                o.z = static_cast<float>(v.z * (1.0 / 4294967296.0));
                if (r.sink > 0.0f)
                    o.z -= std::min(r.sink, o.z * 0.04f);
                o.rgba = static_cast<uint32_t>(shade.r) | (static_cast<uint32_t>(shade.g) << 8u) | (static_cast<uint32_t>(shade.b) << 16u) | (static_cast<uint32_t>(shade.a) << 24u);
                o.fog = static_cast<float>(v.fog);
                o.s = v.s, o.t = v.t, o.q = (std::fabs(v.q) > 1e-20f && std::isfinite(v.q)) ? v.q : 1e-20f;
                std::copy_n(r.uvc, 4, o.uvc);
            }
            if (r.corners && m_mission == 12 && trenchFloor(batch, false))
                darken(first);
            if (r.raise)
                raiseOnTop(batch, r.tbp0, false, first);
            if (m_pending.size() + 400u > kVbVertices)
                flush();
            return true;
        }
        uint64_t m_samePrims = 0;

        void Draw(const GSPrimitiveBatch &batch, const GSHwTexture &texture) override
        {
            m_same.valid = false;
            const GSDrawState &state = batch.state;
            const GSContext &ctx = state.context;
            if (ctx.frame.fbw == 0u || batch.vertexCount == 0u)
                return;
            if (!m_framing && ctx.frame.fbw == 10u && (state.prim.type == GS_PRIM_SPRITE || state.prim.type == GS_PRIM_LINESTRIP) && hudFrame(batch, texture))
                return;
            noteView(state.viewMark);
            m_viewStep = state.viewStep;
            if (!m_puffQueue.empty() && !m_puffsGoing && !(texture.width == 64u && texture.height == 32u && state.prim.abe))
                drawPuffs();
            ++m_stats.prims;

            // The game clears its depth buffer by drawing into it as a colour buffer. Such a draw becomes a
            // clear of the PC depth target(s) at that address, to the value drawn (the colour is the Z value).
            if (m_zbps.count(ctx.frame.fbp))
            {
                const GSVertex &v = batch.vertices[batch.vertexCount - 1u];
                const uint32_t z = static_cast<uint32_t>(v.r) | (static_cast<uint32_t>(v.g) << 8u) |
                                   (static_cast<uint32_t>(v.b) << 16u) | (static_cast<uint32_t>(v.a) << 24u);
                flush();
                for (auto &kv : m_depth)
                    if (kv.second.zbp == ctx.frame.fbp)
                        m_ctx->ClearDepthStencilView(kv.second.dsv, D3D11_CLEAR_DEPTH,
                                                     static_cast<float>(z * (1.0 / 4294967296.0)), 0);
                ++m_stats.depthClears;
                return;
            }

            const bool zte = ((ctx.test >> 16) & 1ull) != 0ull;
            const uint32_t ztst = zte ? static_cast<uint32_t>((ctx.test >> 17) & 3ull) : 1u;
            if (ztst == 0u)
                return; // NEVER: nothing is drawn
            bool zwrite = !ctx.zbuf.zmask;
            // Menu/2D UI draws use TEST=0x3180b (ZTST=ALWAYS, ATE=1, ATST=GEQUAL, AREF=128, AFAIL=FB_ONLY) at Z=147774.
            // On PC, backdrop quads with alpha=128 pass GEQUAL and write Z=147774 across the screen, slicing off the
            // rear half of 3D preview aircraft (Z=[103202..239189]) in HANGAR / INFO / NEW FIGHTER.
            if ((ctx.test & 0x7FFFFull) == 0x3180bull)
                zwrite = false;
            uint32_t writeMask = D3D11_COLOR_WRITE_ENABLE_ALL;

            // Alpha test. Phase 1 handles ATST=NEVER (the game uses it with AFAIL to draw colour without depth);
            // other comparisons need texture alpha and pass for now (phase 2).
            const bool ate = (ctx.test & 1ull) != 0ull;
            const uint32_t atst = static_cast<uint32_t>((ctx.test >> 1) & 7ull);
            const uint32_t afail = static_cast<uint32_t>((ctx.test >> 12) & 3ull);
            if (ate && atst == 0u)
            {
                switch (afail)
                {
                case 0: return;                                   // KEEP: nothing written
                case 1: zwrite = false; break;                    // FB_ONLY
                case 2: writeMask = 0; break;                     // ZB_ONLY
                default: zwrite = false;                          // RGB_ONLY
                    writeMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
                    break;
                }
            }
            // The lamps on towers and giants (missions 15 and 20): the game's round lamp picture, a flat disc that no haze touched. Here a small bright
            // lamp with a glow, never smaller than a point of the picture (lampLight in psMain). The runways' own are in gs_hw_runway.inl.
            bool lamp = false;
            if (texture.tbp0 == 15120u && state.prim.type == GS_PRIM_SPRITE && state.prim.tme && state.prim.abe && !state.prim.fst && batch.vertexCount >= 2u && ctx.frame.fbw == 10u && ctx.scissor.x0 == 0u && ctx.scissor.x1 >= 639u &&
                m_mission != 5 && m_mission != 19 && (ctx.alpha & 0xFFu) == 0x48u && m_zScale > 0.0 && sceneryOn())
            {
                const GSVertex &a = batch.vertices[0], &b = batch.vertices[1];
                lamp = std::fabs(a.s / a.q - 0.008f) < 0.01f && std::fabs(b.s / b.q - 0.242f) < 0.01f && std::fabs(a.t / a.q - 0.508f) < 0.01f && std::fabs(b.t / b.q - 0.742f) < 0.01f;
                zwrite = zwrite && !lamp; // its glow must not hide what is drawn later
            }
            const bool needDepth = (ztst != 1u || zwrite) && ctx.zbuf.zbp != ctx.frame.fbp;
            const uint32_t dsIndex = needDepth ? ztst * 2u + (zwrite ? 1u : 0u) : 2u; // 2 = ALWAYS, no write

            // Blending: Cv = (A - B) * C + D, A/B/D in {Cs, Cd, 0}, C in {As, Ad, FIX}.
            uint32_t blendMode = kBlendNone;
            float blendFix = 1.0f;
            if (state.prim.abe)
            {
                const uint64_t al = ctx.alpha;
                const uint32_t A = al & 3u, B = (al >> 2) & 3u, C = (al >> 4) & 3u, D = (al >> 6) & 3u;
                blendFix = static_cast<float>((al >> 32) & 0xFFu) / 128.0f;
                if (A == 0 && B == 1 && D == 1)
                    blendMode = C == 2 ? kBlendLerpFix : kBlendLerp;
                else if (A == 0 && B == 2 && D == 1)
                    blendMode = C == 2 ? kBlendAddFix : kBlendAdd;
                else if (A == 2 && B == 0 && D == 1)
                    blendMode = C == 2 ? kBlendSubFix : kBlendSub;
                else if (A == 0 && B == 2 && D == 2)
                    blendMode = C == 2 ? kBlendScaleFix : kBlendScale;
                else
                {
                    blendMode = kBlendLerp;
                    if (m_unknownAlpha.insert(al & 0xFF000000FFull).second)
                        std::fprintf(stderr, "[hw] unsupported ALPHA=0x%llx (drawn as normal blend)\n", (unsigned long long)al);
                }
            }
            if (blendMode != kBlendLerpFix && blendMode != kBlendAddFix && blendMode != kBlendSubFix && blendMode != kBlendScaleFix)
                blendFix = 1.0f;
            const bool wholeView = ctx.scissor.x0 == 0u && ctx.scissor.x1 >= 639u; // not the target's picture
            const bool window = ctx.frame.fbw == 2u && ctx.scissor.x0 == 0u && ctx.scissor.x1 == kWindowW - 1u && ctx.scissor.y1 == kWindowH - 1u && sceneryOn();
            // A puff of a fireball, from the picture of two puffs, laid on darkening (white) and then glowing (orange): see fireball().
            bool puff = false;
            if ((wholeView || window) && state.prim.tme && !state.prim.fst && state.prim.abe && texture.width == 64u && texture.height == 32u && (blendMode == kBlendSub || blendMode == kBlendAdd) &&
                sceneryOn() && detailReady() && puffsReady())
            {
                const GSVertex &v = batch.vertices[0];
                const bool dark = blendMode == kBlendSub && v.r == 0x80u && v.g == 0x80u && v.b == 0x80u, glow = blendMode == kBlendAdd && v.r == 0x80u && v.g == 0x40u && v.b == 0u;
                if ((dark || glow) && v.q > 0.0f && v.s / v.q > 0.49f)
                {
                    if (dark)
                        return;
                    if (!m_puffsGoing) // drawn together, the farthest first: see drawPuffs
                    {
                        float scale[2];
                        textureView(texture, nullptr, scale, state.linearFilter); // while its texels can still be read
                        m_puffQueue.push_back(batch);
                        m_puffTexture = texture;
                        return;
                    }
                    puff = true;
                    blendMode = kBlendPre;
                }
            }
            // The smoke behind the parts of a destroyed plane, written by dogfight::hookString: known by its colour (green 3, red the age).
            if ((texture.tbp0 == 0x3f40u || texture.tbp0 == 0x3a70u) && state.prim.tme && !state.prim.fst && state.prim.abe && (blendMode == kBlendLerp || (texture.tbp0 == 0x3a70u && batch.vertices[0].g == 7u && batch.vertices[0].b == 0u))) // 7: steam
                if (const GSVertex &v = batch.vertices[0]; (texture.tbp0 == 0x3f40u ? v.g >= 3u && v.g <= 5u : v.g == 6u || v.g == 7u) && v.r >= 10u && puffsReady())
                {
                    if (v.a == 0u)
                        return;
                    puff = true;
                    blendMode = kBlendPre;
                }
            uint32_t blendKey = blendMode | (writeMask << 8);

            ColorTarget *ct = colorTarget(ctx.frame.fbp, ctx.frame.fbw, ctx.frame.psm, ctx.scissor.y1 + 1u);
            noteDraw(ctx.frame.fbp);
            if (!ct)
                return;
            if (window)
                noteWindow(batch, ct), m_windowShown[0] = ctx.frame.fbp, m_windowShown[1] = ctx.frame.psm;
            if (ctx.frame.fbw == 10u && wholeView && !state.prim.tme && !state.prim.abe && state.prim.type == GS_PRIM_SPRITE && batch.vertices[0].z == 0u)
                ct->scene = ct->finished = false, ct->late = 0u; // the view is wiped
            else if (ctx.frame.fbw == 10u && pictureOn())
                beforeHud(batch, ct, wholeView);
            if (wholeView && (m_cloudAmount > 0.0f || m_sky > 0.0f || m_life > 0.0f) && sceneryOn() && ctx.frame.fbw == 10u && clouds(batch, texture, ct))
                return; // the game's own clouds
            if ((window || (wholeView && ctx.frame.fbw == 10u && sceneryOn())))
            {
                if (static const bool log = std::getenv("PS2X_SKY_LOG") != nullptr; log)
                {
                    m_skyPrim[0] = static_cast<int>(state.prim.type), m_skyPrim[1] = state.prim.abe, m_skyPrim[2] = static_cast<int>(batch.vertices.size()), m_skyPrim[3] = 0x7fffffff, m_skyPrim[4] = 0;
                    for (const GSVertex &q : batch.vertices)
                        m_skyPrim[3] = std::min(m_skyPrim[3], static_cast<int>(q.z)), m_skyPrim[4] = std::max(m_skyPrim[4], static_cast<int>(q.z));
                }
                skyBefore(ctx, state.prim.tme, static_cast<uint32_t>(batch.vertices[0].z), ct, window);
            }
            DepthTarget *dt = needDepth ? depthTarget(ctx.zbuf.zbp, ct->w, ct->h) : nullptr;
            // Widescreen HUD: the fixed HUD (drawn at the nearest depth, Z = max) keeps its 4:3 shape and is
            // anchored to the left edge, the right edge or the centre by where it sits; anything else, including
            // target markers (drawn at their target's depth), stays stretched with the 3D view. So does what the game
            // projects onto the cockpit: the target picture (perspective texture), and lines, bars and text on the
            // glass and the screens (hookGlass in ps2_dev_menu.inl puts those just below the nearest depth).
            float s = m_sx, hudOff = 0.0f;
            if (m_primLog)
                logPrim(batch, texture);
            const bool menu = m_menu && ctx.frame.fbw == 10u;
            if (menu)
            {
                menuGroup(batch);
                menuMap(s, hudOff);
            }
            else if (m_sx > static_cast<float>(m_scale) + 0.01f && ctx.frame.fbw == 10u && batch.vertexCount > 0u)
            {
                const double zTop = (ctx.zbuf.psm & 0xFu) == 0u ? 4294967295.0 : 16777215.0;
                const float nofx = static_cast<float>(ctx.xyoffset.ofx) / 16.0f;
                bool top = !(state.prim.tme && !state.prim.fst);
                float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
                const float nofy = static_cast<float>(ctx.xyoffset.ofy) / 16.0f;
                const uint32_t n = state.prim.type == GS_PRIM_POINT ? 1u
                                   : (state.prim.type == GS_PRIM_SPRITE || state.prim.type == GS_PRIM_LINE || state.prim.type == GS_PRIM_LINESTRIP) ? 2u
                                                                                                                                                    : 3u;
                for (uint32_t vi = 0; vi < n && vi < batch.vertexCount; ++vi)
                {
                    top = top && batch.vertices[vi].z >= zTop - 1.0;
                    minX = std::min(minX, batch.vertices[vi].x - nofx);
                    maxX = std::max(maxX, batch.vertices[vi].x - nofx);
                    minY = std::min(minY, batch.vertices[vi].y - nofy);
                    maxY = std::max(maxY, batch.vertices[vi].y - nofy);
                }
                // The replay lays a shade over the whole screen in squares of 32x32: they stay together, none is HUD.
                if (state.prim.type == GS_PRIM_SPRITE && state.prim.tme && maxX - minX > 30.0f && maxX - minX <= 32.0f && maxY - minY > 30.0f &&
                    maxY - minY <= 32.0f && std::fmod(minX, 32.0f) == 0.0f)
                    top = false;
                // What is cut to a box of the HUD goes where the box goes: the radar's backdrop is a sheet over the whole screen, and the pieces of its land
                // reach far beyond it. Placed by its own middle, such a piece stood as a pale strip in the middle of the screen, and was missing in the radar.
                const float sx0 = static_cast<float>(ctx.scissor.x0), sx1 = static_cast<float>(ctx.scissor.x1 + 1u);
                if (top && !((sx0 > minX || sx1 < maxX) && hudMap(sx0, sx1, s, hudOff)))
                    hudMap(minX, maxX, s, hudOff);
            }
            const float sy = static_cast<float>(m_scaleY);
            D3D11_RECT sc = scaledRect(ctx.scissor.x0, ctx.scissor.y0, ctx.scissor.x1 + 1u, ctx.scissor.y1 + 1u, *ct);
            if (s != m_sx)
            {
                // Anchored HUD: its scissor (the radar clips its rotating map to a box) moves with it.
                if (!menu || ctx.scissor.x0 > 0u)
                    sc.left = static_cast<LONG>(std::lround(ctx.scissor.x0 * s + hudOff));
                if (!menu || ctx.scissor.x1 + 1u < 640u)
                    sc.right = static_cast<LONG>(std::min<long>(std::lround((ctx.scissor.x1 + 1u) * s + hudOff), static_cast<long>(ct->w)));
            }
            sc.bottom -= radarSliver(ctx);
            if (sc.right <= sc.left || sc.bottom <= sc.top)
                return;

            PixelState ps;
            ID3D11ShaderResourceView *srv = nullptr;
            uint32_t sampler = 0;
            if (state.prim.tme && texture.key != 0)
            {
                ps.tme = 1;
                ps.tfx = ctx.tex0.tfx & 3u;
                ps.tcc = ctx.tex0.tcc ? 1u : 0u;
                srv = textureView(texture, ct, ps.uvScale, state.linearFilter);
                if (!srv)
                    ps.tme = 0;
                if ((ctx.clamp & 3u) == 3u || ((ctx.clamp >> 2) & 3u) == 3u)
                    hwRegionRepeat(ctx.clamp, static_cast<float>(std::max<uint32_t>(texture.width, 1u)),
                                   static_cast<float>(std::max<uint32_t>(texture.height, 1u)), ps.rep);
                const uint32_t clampU = static_cast<uint32_t>(ctx.clamp & 3u), clampV = static_cast<uint32_t>((ctx.clamp >> 2) & 3u);
                sampler = (state.linearFilter ? 1u : 0u) | (clampU == 0u ? 2u : 0u) | (clampV == 0u ? 4u : 0u);
                if (srv && m_srvRemaster)
                    sampler |= 9u; // sharp letters: always smooth, with their own mipmaps
                // Mipmapped / anisotropic sampling only for perspective 3D (STQ); HUD and menus keep level 0.
                if (state.linearFilter && !state.prim.fst && m_texFilter > 0u && srv && !m_srvIsTarget)
                    sampler |= 8u;
            }
            if (state.prim.fge)
            {
                ps.fge = 1;
                ps.fog[0] = state.fogR;
                ps.fog[1] = state.fogG;
                ps.fog[2] = state.fogB;
            }
            if (ps.tme)
                scenery(ps, !state.prim.fst, wholeView || window);
            if (static const bool log = std::getenv("PS2X_TILE_LOG") != nullptr; log && window && ps.light[0] > 0.0f && !state.prim.fst)
                for (const GSVertex &q : batch.vertices)
                    m_tileFar = std::max(m_tileFar, q.q > 0.0f ? 1.0f / q.q : 0.0f);
            if (ps.light[0] > 0.0f && !window && !state.prim.fst)
                tileCopy(ps.copy, batch);
            ps.window = window ? 1u : 0u;
            static const bool oldFire = std::getenv("PS2X_TEST_OLD_FIRE") != nullptr;
            if (!oldFire && ps.tme && wholeView && !window && m_cloudsFresh && ps.sky[0] == 0.0f && !state.prim.fst && state.prim.abe && ctx.frame.fbw == 10u && texture.tbp0 != 0x3a40u &&
                m_srvGroundMap == 0 && !m_srvIsTarget && ctx.zbuf.zmask != 0u && blendMode != kBlendLerpFix && blendMode != kBlendAddFix && blendMode != kBlendSubFix && blendMode != kBlendScaleFix && static_cast<uint32_t>(batch.vertices[0].z) < 0xFFFFF0u && sceneryOn())
            {
                ps.sky[0] = 3.0f; // fire and smoke after the clouds: see fireSeen
                ps.ground[0] = static_cast<float>(m_zBase);
                ps.ground[1] = static_cast<float>(m_zScale);
            }
            if (lamp)
                ps.sky[0] = 3.3f;
            else if (puff)
            {
                ps.sky[0] = ps.sky[0] == 3.0f ? 5.0f : 4.0f;
                if (batch.vertices[0].g >= 6u && batch.vertexCount >= 3u) // which half of the picture: the upper or lower one, or the left or right one
                {
                    float low = 1e9f, high = -1e9f;
                    for (uint32_t k = 0; k < 3u; ++k)
                    {
                        const float t = batch.vertices[k].t / batch.vertices[k].q;
                        low = std::min(low, t), high = std::max(high, t);
                    }
                    if (high - low < 0.7f)
                        ps.sky[0] += 0.1f;
                }
            }
            else if (ps.sky[0] == 3.0f && texture.tbp0 == 0x3b10u && state.prim.type == GS_PRIM_SPRITE && batch.vertexCount >= 2u && batch.vertices[1].g == 8u && batch.vertices[1].b == 0u && batch.vertices[1].r >= 40u)
                ps.sky[0] = 3.1f; // a spark
            else if (ps.sky[0] == 3.0f && blendMode == kBlendLerp && (texture.tbp0 == 0x1e80u || texture.tbp0 == 0x3a80u))
                ps.sky[0] = 3.5f; // the film of a big explosion
            // Missions with stars: the game's moon (a disc) and its halo.
            if (ps.tme && wholeView && !window && m_cloudsDrawn && m_cloudSrv[2] && m_look.night[0] > 0.0f && (texture.tbp0 == 0x3aa0u || texture.tbp0 == 0x3a90u) && !state.prim.fst && blendMode == kBlendAdd &&
                static_cast<uint32_t>(batch.vertices[0].z) < 0x2000u && sceneryOn())
            {
                ps.sky[0] = texture.tbp0 == 0x3aa0u ? -1.0f : -2.0f;
                if (texture.tbp0 == 0x3aa0u)
                    blendMode = kBlendPre, blendKey = blendMode | (writeMask << 8);
            }
            noteFire(state, texture, 0, static_cast<uint32_t>(batch.vertices[0].z), batch.vertexCount);
            static const char *const puffLog = std::getenv("PS2X_FIRE_LOG");
            if (puffLog && *puffLog == '2' && m_cloudsDrawn && state.prim.abe && ps.tme && !state.prim.fst && g_ps2xInFlight.load(std::memory_order_relaxed) && (texture.tbp0 == 0x3a70u || texture.tbp0 == 0x3a80u || texture.tbp0 == 0x1e80u))
            {
                std::fprintf(stderr, "[puff] %llu t%x blend %llx type %d", (unsigned long long)m_frame, texture.tbp0, (unsigned long long)(ctx.alpha & 0xFFu), static_cast<int>(state.prim.type));
                for (uint32_t k = 0; k < std::min<uint32_t>(batch.vertexCount, 4u); ++k)
                {
                    const GSVertex &v = batch.vertices[k];
                    std::fprintf(stderr, " | %.1f %.1f z %x uv %.3f %.3f q %.6g c %02x%02x%02x%02x", v.x - ctx.xyoffset.ofx / 16.0f, v.y - ctx.xyoffset.ofy / 16.0f, static_cast<uint32_t>(v.z), v.s / v.q, v.t / v.q, v.q, v.r, v.g, v.b, v.a);
                }
                std::fprintf(stderr, "\n");
            }
            if (ps.tme && wholeView && m_cloudsDrawn && m_cloudSrv[2] && texture.tbp0 == 0x3a40u && !state.prim.fst && state.prim.abe && // flat ones there are the HUD's
                sceneryOn())
            {
                const uint32_t kind = static_cast<uint32_t>(ctx.alpha & 0xFFu);
                ps.sky[0] = kind == 0x44u ? 2.0f : 1.0f; // drawn after the clouds: see sunSeen
                static const bool log = std::getenv("PS2X_CAM_TEST") != nullptr;
                if (log && !window && batch.vertexCount >= 3u)
                {
                    // Which way it stands in the world, from the camera: lens flares wander as one turns, the sun does not.
                    const Ps2xCamera cam = ps2xCamera(m_cameraSteps);
                    const uint32_t ofy = m_scaleY > m_scale ? (ctx.xyoffset.ofy & ~15u) : ctx.xyoffset.ofy;
                    const float px = (batch.vertices[1].x + batch.vertices[2].x) * 0.5f - 2048.0f, py = (batch.vertices[1].y + batch.vertices[2].y) * 0.5f - 2048.0f - (112.0f - (2048.0f - ofy / 16.0f));
                    float to[3] = {px / cam.viewX, py / cam.viewY, 1.0f};
                    const float along = std::sqrt(to[0] * to[0] + to[1] * to[1] + 1.0f);
                    float w[3] = {};
                    for (int c3 = 0; c3 < 3; ++c3)
                        for (int a = 0; a < 3; ++a)
                            w[c3] += cam.axes[a][c3] * to[a] / along;
                    static std::map<std::string, int> seen;
                    char where[80];
                    std::snprintf(where, sizeof(where), "%d %.2f %.2f %.2f", m_mission, w[0], w[1], w[2]);
                    if (const int n = ++seen[where]; n == 8 || n == 40 || n == 200)
                        std::fprintf(stderr, "[sun] mission, direction: %s (%d times) blend %x wide %.0f\n", where, n, kind, std::fabs(batch.vertices[1].x - batch.vertices[2].x));
                }
            }
            if (static const char *const log = std::getenv("PS2X_FOG_LOG"); log && *log == '2' && wholeView && state.prim.fge && !state.prim.fst && batch.vertices[0].q > 0.0f && g_ps2xInFlight.load(std::memory_order_relaxed))
            {
                static uint64_t n = 0;
                if (n++ % 97u == 0) // all that is in the fog, for land that is not known as such (mission 12)
                    std::fprintf(stderr, "[fogged] %d %.0f %d map %d texture %x blend %d type %d\n", m_mission, 1.0f / batch.vertices[0].q, static_cast<int>(batch.vertices[0].fog), m_srvGroundMap, static_cast<unsigned>(state.context.tex0.tbp0), state.prim.abe ? 1 : 0, static_cast<int>(state.prim.type));
            }
            if (ps.tme && (wholeView || window) && m_srvGroundMap != 0 && m_hasLook && !state.prim.fst)
            {
                // Two lists. With one, the window (drawn in the middle of the picture) threw away the whole view's points: its camera was
                // then only counted, and once the count was a step off, the floors of the bases sank into the ground for single pictures.
                if (window)
                    std::swap(m_points, m_other.points), std::swap(m_pointsMore, m_other.pointsMore);
                groundPoint(batch);
                if (window)
                    std::swap(m_points, m_other.points), std::swap(m_pointsMore, m_other.pointsMore);
            }
            if (ps.fge && (wholeView || window) && !state.prim.fst && m_sky > 0.0f && m_sun[3] > 0.0f && sceneryOn())
                ps.sky[1] = m_sky;
            bool pane = false; // a canopy (the F-14's): a fixed part of what is behind it shows through
            if (ps.tme && ps.sky[0] < 3.0f /* not smoke: its ground[] is fireSeen's */ && srv && !m_srvIsTarget && ps.light[0] <= 0.0f && m_srvGroundMap == 0 && m_light > 0.0f && (wholeView || window) && !state.prim.fst &&
                sceneryOn() && static_cast<int>(state.prim.type) <= 5 && (!state.prim.abe || (ctx.alpha & 0xFFu) == 0x44u || (pane = (ctx.alpha & 0xFFu) == 0x64u && ps.tfx == 2u && ps.fge && m_look.toSun[3] > 0.0f)) && needDepth && texture.tbp0 != 0x1a80u && texture.tbp0 != 0x1ea0u)
                ps.sky[3] = m_light, ps.ground[2] = pane ? -1.0f : ps.ground[2], ps.ground[0] = m_look.toSun[3] > 0.0f ? m_camera.place[0] - m_camera.mapAt[0] : 0.0f, ps.ground[1] = m_look.toSun[3] > 0.0f ? -m_camera.place[2] - m_camera.mapAt[1] : 0.0f; // planes, buildings (the place: skinSheen); explosions and smoke carry plain white light and are left out below
            if (ps.sky[3] > 0.0f && wholeView && m_look.sea[3] > 0.0f && ps.light[3] == 0.0f && m_camera.known)
            {
                cutCamera(ps); // nothing of it under the sea (overSea in the shader)
                // The splash round a ship is a sheet that lies 4 cm over the sea. Cut off there, it came and went from picture to picture, and got a wall's
                // weed. It is left whole, and lies firmly on the water (psMain).
                bool flat = state.prim.abe && batch.vertexCount >= 3u;
                for (uint32_t k = 0; k < batch.vertexCount && flat; ++k)
                {
                    const GSVertex &v = batch.vertices[k];
                    flat = v.q > 0.0f && std::fabs(m_cut[0][3] + (m_cut[0][0] * (v.x - 2048.0f) / m_viewX + m_cut[0][1] * (v.y - 2048.0f) / m_viewY + m_cut[0][2]) / v.q) < 1.5f;
                }
                if (flat)
                    ps.light[3] = 1.4f;
            }
            ID3D11ShaderResourceView *surface = nullptr;
            if (ps.sky[3] > 0.0f && m_srvSurface >= 0 && m_look.planeFinish[0] > 0.0f && (surface = surfaceView(m_srvSurface)) != nullptr)
            {
                ps.light[1] = 2.0f; // planeLight
                if (pane)
                    blendFix = std::clamp(m_look.planeGlass[3], 0.1f, 1.0f);
            }
            else if (ps.sky[3] > 0.0f && m_srvGiantSurface >= 0 && !pane && m_look.giantLight[0] > 0.0f && m_look.planeFinish[0] > 0.0f && (surface = surfaceView(m_srvGiantSurface)) != nullptr)
            {
                ps.light[1] = 5.0f; // giantLight
                std::copy_n(m_srvPart, 4, ps.part);
            }
            else if (ps.sky[3] > 0.0f && m_srvSurface <= kEvenPaint && !pane && m_look.planeFinish[0] > 0.0f && m_look.planeShape[m_srvSurface == kGiant ? 3 : 2] > 0.0f)
                ps.light[1] = m_srvSurface == kGiant ? 4.0f : 3.0f; // planeLight, even paint
            const bool plainPane = pane && ps.sky[3] > 0.0f && m_srvSurface == kEvenPaint && !m_srvRemaster && m_look.planeFinish[0] > 0.0f; // the canopy of a plane without HD picture: it was black
            if (plainPane)
            {
                ps.light[1] = 3.0f;
                blendFix = std::clamp(m_look.planeGlass[3], 0.1f, 1.0f);
            }
            // Under each house in the sea the game hangs plain sheets that thin out downward: the house as seen through the water. The two halves of a sheet
            // thin out differently: yellow triangles, and from afar houses of pale glass. Our sea cannot be seen through: they are left out.
            if (wholeView && !ps.tme && state.prim.abe && state.prim.fge && (ctx.alpha & 0xFFu) == 0x44u && !state.prim.fst && static_cast<int>(state.prim.type) >= 3 && static_cast<int>(state.prim.type) <= 5 && needDepth &&
                m_look.sea[3] > 0.0f && m_light > 0.0f && m_camera.known && sceneryOn())
            {
                bool under = batch.vertexCount > 0u;
                float lowest = 0.0f;
                for (uint32_t k = 0; k < batch.vertexCount && under; ++k)
                {
                    const GSVertex &v = batch.vertices[k];
                    const float high = v.q > 0.0f ? m_up[3] + (m_up[0] * (v.x - 2048.0f) / m_viewX + m_up[1] * (v.y - 2048.0f) / m_viewY + m_up[2]) / v.q : 1e9f;
                    under = high < 3.0f;
                    lowest = std::min(lowest, high);
                }
                if (under && lowest < -8.0f)
                    return;
            }
            // PS2X_DEPTH_LOG=1 (or the least difference, 0.002): what the game draws nearer (or farther) than it is: texture, depth test, how much of its true distance.
            if (static const bool depthLog = std::getenv("PS2X_DEPTH_LOG") != nullptr; depthLog && wholeView && !state.prim.fst && m_srvGroundMap == 0 && m_zScale > 0.0 && batch.vertexCount > 0u && batch.vertices[0].q > 0.0f)
            {
                static std::set<uint64_t> seen;
                static const double given = std::atof(std::getenv("PS2X_DEPTH_LOG")), least = given > 0.0 && given < 1.0 ? given : 0.02;
                const GSVertex &v = batch.vertices[0];
                const double ratio = v.q * m_zScale / std::max(static_cast<double>(v.z) - m_zBase, 1.0);
                const uint64_t what = (uint64_t(texture.tbp0) << 32) | (uint64_t((ctx.test >> 16) & 7u) << 24) | (static_cast<uint64_t>(std::clamp(ratio / least, 0.0, 60000.0)) & 0xFFFFu);
                if (std::fabs(ratio - 1.0) > least && seen.insert(what).second)
                    std::fprintf(stderr, "[depth] texture %x test %x: at %.0f m drawn at %.3f of it, see-through %d\n", texture.tbp0, static_cast<uint32_t>((ctx.test >> 16) & 7u), 1.0 / v.q, ratio, state.prim.abe ? 1 : 0);
            }
            const bool litMatters = ps.sky[3] > 0.0f && m_srvSurface < 0 && !plainPane;
            const bool lit = litMatters && isLit(batch);
            if (ps.sky[3] > 0.0f)
            {
                if (!lit && litMatters) // solid and in the fog: a building whose light is painted on. It gets the grain only (plainGrain).
                    ps.sky[3] = !state.prim.abe && state.prim.fge ? -1.0f : 0.0f;
            }
            if ((wholeView || window) && !m_gone.empty() && !state.prim.fst && ps.tme && ps.light[0] <= 0.0f && m_srvGroundMap == 0 && needDepth && sceneryOn() && leftOut(batch, window))
                return;
            // While the grass of the air base is still looked for (floorSink), every triangle has to be seen.
            const bool sheetSought = (m_mission == 5 || m_mission == 19) && state.prim.abe != 0 && (ctx.test & 0x7FFFFu) == 0x5310Du && static_cast<uint32_t>(texture.tbp0) != static_cast<uint32_t>(m_sheetTbp);
            const float sink = (m_mission == 5 || m_mission == 19) && (wholeView || window) && sceneryOn() ? floorSink(batch, texture.tbp0, window) : 0.0f;
            // PS2X_FLOOR_LOG=1: once a second everything flat drawn into the whole view, in its order: texture, test, how high it lies and where.
            if (static const bool floorLog = std::getenv("PS2X_FLOOR_LOG") != nullptr; floorLog && wholeView && m_frame % 60u == 0u && (!state.prim.fst || !ps.tme) && (ps.tme || std::atoi(std::getenv("PS2X_FLOOR_LOG")) == 2) && static_cast<int>(state.prim.type) <= 5 && needDepth && m_zScale > 0.0 && floorReady())
            {
                CloudParams c{};
                viewParams(c);
                struct Run { uint32_t tbp = 0, test = 0, abe = 0, n = 0; float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}; int fog = 0; int dark = 999, bright = 0; float ours = 0; int mist = 999; };
                static Run run;
                static uint64_t frame = 0;
                static const bool each = std::atoi(std::getenv("PS2X_FLOOR_LOG")) == 2; // 2: every triangle
                const uint32_t test = static_cast<uint32_t>(ctx.test & 0x7FFFFu);
                if (frame != m_frame || run.tbp != texture.tbp0 || run.test != test || run.abe != state.prim.abe)
                {
                    if (run.n)
                        std::fprintf(stderr, "[floor] %llu tbp %u test %x abe %u n %u x %.0f..%.0f z %.0f..%.0f high %.2f..%.2f fog %d colour %d..%d ours %.1f least clear %d\n", (unsigned long long)frame, run.tbp, run.test, run.abe, run.n, run.lo[0], run.hi[0], run.lo[2], run.hi[2], run.lo[1], run.hi[1], run.fog, run.dark, run.bright, run.ours, run.mist);
                    run = Run{};
                    run.tbp = texture.tbp0, run.test = test, run.abe = state.prim.abe, run.fog = state.prim.fge;
                    frame = m_frame;
                }
                for (uint32_t k = 0; k < batch.vertexCount; ++k)
                {
                    const GSVertex &v = batch.vertices[k];
                    run.dark = std::min<int>(run.dark, v.r), run.bright = std::max<int>(run.bright, v.r), run.ours = ps.sky[3], run.mist = std::min<int>(run.mist, v.fog);
                    const float d = ps.tme ? 1.0f / std::max(v.q, 1e-9f) : static_cast<float>(m_zScale / std::max(v.z - m_zBase, 1.0)); // plain colour: no distance is given, only the depth
                    const float sx = ((v.x - ctx.xyoffset.ofx / 16.0f) * m_sx + 0.5f - c.middle[0]) * c.right[3], sy = ((v.y - ctx.xyoffset.ofy / 16.0f) * m_scaleY + 0.5f - c.middle[1]) * c.down[3];
                    for (int a = 0; a < 3; ++a)
                    {
                        const float at = c.eye[a] + (c.right[a] * sx + c.down[a] * sy + c.ahead[a]) * d;
                        run.lo[a] = std::min(run.lo[a], at), run.hi[a] = std::max(run.hi[a], at);
                        if (each)
                            std::fprintf(stderr, "%s%.2f", a ? "," : k ? " " : "[tri] ", at);
                    }
                    if (each && k + 1u == batch.vertexCount)
                        std::fprintf(stderr, " %u %x %u %llu %u colour %u %u %u %u\n", ps.tme ? texture.tbp0 : 0u, test, static_cast<uint32_t>(state.prim.abe), (unsigned long long)m_frame, static_cast<uint32_t>(v.z), v.r, v.g, v.b, v.a); // texture 0: plain colour
                }
                ++run.n;
            }
            if (m_floor.srv && wholeView && ps.light[0] <= 0.0f && (state.prim.abe ? m_look.earth[3] > 0.0f && m_sheetTbp != 0u && texture.tbp0 == m_sheetTbp : ps.sky[3] != 0.0f) && floorReady()) // see-through: only the grass of the air base
                ps.light[3] = state.prim.abe ? 2.0f : texture.tbp0 == 8896u ? 2.2f : texture.tbp0 == 8832u ? 2.3f : 2.0f; // may be the floor our planes stand on: floorShadow; 2.2 apron and taxiways, 2.3 runways (paving, only where our own base stands)
            else if (m_floor.srv && wholeView && ps.light[0] > 0.0f && !state.prim.abe && m_look.earth[3] > 0.0f && floorPlace())
                ps.light[3] = 3.0f; // the land: floorDust only
            if ((m_mission == 4 || m_mission == 12) && wholeView && ps.tme && texture.tbp0 == 8768u && !state.prim.abe && !state.prim.fst && batch.vertexCount == 3u && batch.vertices[0].a == 128u && sceneryOn())
                landCorner(batch);
            if ((m_mission == 4 || m_mission == 12) && wholeView && ps.tme && texture.tbp0 == 8768u && !state.prim.abe && ps.light[0] <= 0.0f && ps.light[3] == 0.0f && ps.sky[3] != 0.0f && m_rocks && m_rockCount && floorReady())
                ps.light[3] = 3.5f; // openLand
            if (ate && atst != 0u && atst != 1u)
            {
                ps.ate = 1;
                ps.atst = atst;
                ps.aref = static_cast<uint32_t>((ctx.test >> 4) & 0xFFull);
                ps.afail = afail;
            }

            // The first thing after the ground: the rocks go in here, so that smoke, glass and lights come over them.
            // With little ground in sight: at the latest before the first see-through thing.
            if (!m_rocksDrawn && wholeView && ps.tme && !state.prim.fst && m_srvGroundMap == 0 && (m_points.size() >= 60u || (m_points.size() + m_pointsMore.size() > 0u && state.prim.abe)) && ctx.frame.fbw == 10u && dt && sceneryOn())
                drawRocks(ct, dt);
            // PS2X_LAMP_LOG=1: any lamp of the game's own (its picture 15120), and whether it is left out. PS2X_OLD_LAMPS=1: the game's lamps in place of ours.
            static const bool oldLamps = std::getenv("PS2X_OLD_LAMPS") != nullptr;
            if (static const bool lampLog = std::getenv("PS2X_LAMP_LOG") != nullptr; lampLog && texture.tbp0 == 15120u && ps.tme)
            {
                static std::map<std::string, uint64_t> seen;
                char text[200];
                std::snprintf(text, sizeof text, "mission %d kind %d flat %d test %x whole %d window %d scenery %d ready %d", m_mission, static_cast<int>(state.prim.type), static_cast<int>(state.prim.fst), static_cast<uint32_t>(ctx.test & 0x7FFFFu), wholeView ? 1 : 0, window ? 1 : 0, sceneryOn() ? 1 : 0, m_rocks && runwayReady() ? 1 : 0);
                if (++seen[text] == 1u || seen[text] % 20000u == 0u)
                    std::fprintf(stderr, "[lamp] picture %llu: %s, %llu so far\n", (unsigned long long)m_frame, text, (unsigned long long)seen[text]);
            }
            // The game's lamps along the runways: ours stand there instead.
            if ((m_mission == 5 || m_mission == 19) && texture.tbp0 == 15120u && static_cast<int>(state.prim.type) == 6 && ps.tme && !state.prim.fst && (ctx.test & 0x7FFFFu) == 0x5310du && (wholeView || window) && sceneryOn())
            {
                // Drawn once all solid things are in, whether these are in sight or not: clouds(), windowClouds().
                if (!oldLamps && m_rocks && runwayReady())
                {
                    m_runwaySeen = m_runwaySeen || window;
                    return;
                }
            }
            if (ct != m_key.ct || dt != m_key.dt || dsIndex != m_key.ds || blendKey != m_key.blend ||
                blendFix != m_key.fix || std::memcmp(&sc, &m_key.sc, sizeof(sc)) != 0 || srv != m_key.srv || surface != m_key.surface ||
                sampler != m_key.sampler || std::memcmp(&ps, &m_key.ps, sizeof(ps)) != 0)
            {
                // The smoke after the clouds, ours and the game's: into a picture of its own (gs_hw_smoke.inl).
                static const bool bigSmoke = std::getenv("PS2X_BIG_SMOKE") != nullptr;
                const bool soft = !bigSmoke && m_scale > 2 && wholeView && !window && ctx.frame.fbw == 10u && (puff ? ps.sky[0] > 4.5f : ps.sky[0] == 3.0f && texture.tbp0 == 0x3a70u) && (blendMode == kBlendPre || blendMode == kBlendLerp) &&
                                  !zwrite && dt && dt->srv && (!ps.ate || ps.afail == 0u);
                m_smokeNext = soft && ct == m_smokeCt && dt == m_smokeDt;
                flush();
                m_key.soft = soft;
                m_key.ct = ct;
                m_key.dt = dt;
                m_key.ds = dsIndex;
                m_key.sc = sc;
                m_key.blend = blendKey;
                m_key.fix = blendFix;
                m_key.srv = srv;
                m_key.surface = surface;
                m_key.sampler = sampler;
                m_key.ps = ps;
            }

            const bool giant = m_srvGiant && wholeView && ps.tme && !state.prim.fst && ctx.frame.fbw == 10u && m_zScale > 0.0 && static_cast<int>(state.prim.type) >= 3 && static_cast<int>(state.prim.type) <= 5 && sceneryOn();
            if (giant)
                giantLamp(batch);
            const float ofx = static_cast<float>(ctx.xyoffset.ofx) / 16.0f;
            // Interlaced FRAME mode: the game offsets alternate field buffers by half a field line (OFY +8/16)
            // and the TV shows alternate fields one frame line lower, which cancels it. Drawn at double
            // vertical scale that half line would be a visible bounce every frame, so the fraction is dropped:
            // both fields land where the TV put them.
            const uint32_t ofyRaw = m_scaleY > m_scale ? (ctx.xyoffset.ofy & ~15u) : ctx.xyoffset.ofy;
            const float ofy = static_cast<float>(ofyRaw) / 16.0f;
            // GS samples pixel (x, y) at its top-left corner; D3D at its centre. +0.5 target pixel aligns the
            // first sub-pixel of each PS2 pixel with the GS sample point.
            MenuPlace place;
            if (menu)
                place = menuPlace(batch, ps.tme && m_srvIsTarget, s, hudOff);
            auto atX = [&](float x) { // from the PS2's column
                if (place.left && x <= 0.5f)
                    return 0.0f;
                if (place.right && x >= 639.0f)
                    return std::max(x * s + hudOff, 640.0f * m_sx);
                return x * s + hudOff;
            };
            auto atY = [&](float y) { return (y + (y - 112.0f) * place.zoom) * sy; };
            // What begins at the screen's edge begins there: half a pixel further in, a veil over the whole picture (the pause menu's) covered the first row and column
            // only by half once the edges are smoothed, and left a bright line at the top and on the left.
            auto tx = [&](float x) { const float at = atX(x - ofx); return at == 0.0f ? 0.0f : at + 0.5f; };
            auto ty = [&](float y) { const float at = atY(y - ofy); return at == 0.0f ? 0.0f : at + 0.5f; };
            auto depth = [](double z) { return static_cast<float>(z * (1.0 / 4294967296.0)); };
            auto colour = [](const GSVertex &v) {
                return static_cast<uint32_t>(v.r) | (static_cast<uint32_t>(v.g) << 8u) | (static_cast<uint32_t>(v.b) << 16u) |
                       (static_cast<uint32_t>(v.a) << 24u);
            };
            const GSVertex &last = batch.vertices[batch.vertexCount - 1u];
            const bool flat = !state.prim.iip;
            const bool fst = state.prim.fst;
            // Coordinates are normalised to the full texture; a sub-rectangle texture is mapped onto at the end.
            const uint32_t fullW = std::max<uint32_t>(texture.fullWidth ? texture.fullWidth : texture.width, 1u);
            const uint32_t fullH = std::max<uint32_t>(texture.fullWidth ? texture.fullHeight : texture.height, 1u);
            const float invW = 1.0f / static_cast<float>(fullW);
            const float invH = 1.0f / static_cast<float>(fullH);
            // Texture coordinates as (s, t, q): UV mode becomes normalised s, t with q = 1.
            auto stq = [&](const GSVertex &v, float &os, float &ot, float &oq) {
                if (fst)
                {
                    os = static_cast<float>(v.u) * (1.0f / 16.0f) * invW;
                    ot = static_cast<float>(v.v) * (1.0f / 16.0f) * invH;
                    oq = 1.0f;
                }
                else
                {
                    os = v.s;
                    ot = v.t;
                    oq = (std::fabs(v.q) > 1e-20f && std::isfinite(v.q)) ? v.q : 1e-20f;
                }
            };
            auto mk = [&](const GSVertex &v, float x, float y, const GSVertex &shade) {
                HwVertex o{x, y, depth(shade.z), colour(shade), 0, 0, 1, static_cast<float>(v.fog)};
                stq(v, o.s, o.t, o.q);
                return o;
            };
            auto vert = [&](const GSVertex &v, float x, float y) {
                // Written where it stays: copied there from a local one, the processor waited for each (6 % of this thread).
                HwVertex &o = m_pending.emplace_back();
                o.x = x, o.y = y, o.z = depth(v.z), o.rgba = colour(flat ? last : v), o.fog = static_cast<float>(v.fog);
                stq(v, o.s, o.t, o.q);
            };
            // Axis-aligned quad between a (top-left source) and b: each corner takes x/s from one vertex and
            // y/t from the other, as the GS interpolates sprite coordinates.
            const bool clampSprite = ps.tme && (sampler & 1u) != 0u;
            // REGION_CLAMP (CLAMP.WMS/WMT = 2): texel coordinates are clamped to [MIN, MAX] of one region of a
            // shared texture. Menus draw 12-pixel strips from slices of one big texture this way; without it,
            // bilinear taps read the next slice's border and drew a dark line every strip.
            float region[4] = {-1e30f, -1e30f, 1e30f, 1e30f};
            if (ps.tme)
            {
                const uint64_t cl = ctx.clamp;
                const float W = static_cast<float>(fullW);
                const float H = static_cast<float>(fullH);
                if ((cl & 3u) == 2u)
                {
                    region[0] = (static_cast<float>((cl >> 4) & 0x3FFu) + 0.5f) / W;
                    region[2] = (static_cast<float>((cl >> 14) & 0x3FFu) + 0.5f) / W;
                }
                if (((cl >> 2) & 3u) == 2u)
                {
                    region[1] = (static_cast<float>((cl >> 24) & 0x3FFu) + 0.5f) / H;
                    region[3] = (static_cast<float>((cl >> 34) & 0x3FFu) + 0.5f) / H;
                }
                float repTmp[4] = {0, 0, 0, 0};
                if (((cl & 3u) == 3u || ((cl >> 2) & 3u) == 3u) && !hwRegionRepeat(cl, W, H, repTmp) && m_unknownAlpha.insert(0xC1A3F00000000000ull | (cl & 0xFFFFFFFFFFull)).second)
                    std::fprintf(stderr, "[hw] REGION_REPEAT clamp=0x%llx with a non power-of-two mask (drawn as clamp)\n", (unsigned long long)cl);
            }
            if (ps.tme && dumpFolder())
            {
                float a[4] = {1e30f, 1e30f, -1e30f, -1e30f};
                for (uint32_t vi = 0; vi < std::min<uint32_t>(batch.vertexCount, state.prim.type == GS_PRIM_SPRITE ? 2u : 3u); ++vi)
                {
                    float u, v, q;
                    stq(batch.vertices[vi], u, v, q);
                    u = u / q * static_cast<float>(fullW);
                    v = v / q * static_cast<float>(fullH);
                    a[0] = std::min(a[0], u); a[1] = std::min(a[1], v); a[2] = std::max(a[2], u); a[3] = std::max(a[3], v);
                }
                dumpArea(texture, static_cast<int>(state.prim.type), a[0], a[1], a[2], a[3], state.linearFilter);
            }
            const size_t firstNew = m_pending.size();
            // Mission 12: the game's shadow of a launch tower and its base is one flat sheet 1 to 3 m over the ground, higher from farther away, and the base's edge rises from 0: from
            // above the sheet covered part of the base, up to a line that wandered over it. The land is drawn at 1.0 of its distance, base and sheet at 0.98: the sheet goes between them.
            // The floor of the base's trench lies as low as its edge and comes out of the sheet with it: trenchFloor shades it.
            static const bool sheetAsWas = std::getenv("PS2X_NO_SHEETS") != nullptr; // to compare
            const bool shadowSheet = m_mission == 12 && (wholeView || window) && !ps.tme && state.prim.abe && (ctx.test & 0x7FFFFu) == 0x7D001u && batch.vertexCount == 3u && batch.vertices[2].r == 0 && batch.vertices[2].g == 0 &&
                batch.vertices[2].b == 0 && m_zScale > 0.0 && sceneryOn() && !sheetAsWas;
            const bool trench = !sheetAsWas && !shadowSheet && m_mission == 12 && (wholeView || window) && ps.tme && texture.tbp0 == 8768u && !state.prim.abe && !state.prim.fst && batch.vertexCount == 3u && sceneryOn() && trenchFloor(batch, window);
            const auto sunk = [&]() {
                if (trench)
                    darken(firstNew);
                if (shadowSheet)
                {
                    const double base = (window ? m_other.zBase : m_zBase) / 4294967296.0;
                    for (size_t k = firstNew; k < m_pending.size(); ++k)
                        m_pending[k].z = static_cast<float>(base + (m_pending[k].z - base) / 1.011);
                }
                for (size_t k = firstNew; k < m_pending.size() && sink > 0.0f; ++k)
                    m_pending[k].z -= std::min(sink, m_pending[k].z * 0.04f);
            };
            auto quad = [&](float x0, float y0, float x1, float y1, const GSVertex &a, const GSVertex &b) {
                float s0, t0, q0, s1, t1, q1;
                stq(a, s0, t0, q0);
                stq(b, s1, t1, q1);
                s0 /= q0; t0 /= q0; s1 /= q1; t1 /= q1;
                const float z = depth(b.z), f = static_cast<float>(b.fog);
                const uint32_t c = colour(b);
                HwVertex p00{x0, y0, z, c, s0, t0, 1, f}, p10{x1, y0, z, c, s1, t0, 1, f}, p01{x0, y1, z, c, s0, t1, 1, f},
                    p11{x1, y1, z, c, s1, t1, 1, f};
                m_pending.insert(m_pending.end(), {p00, p10, p01, p10, p11, p01});
            };

            switch (state.prim.type)
            {
            case GS_PRIM_TRIANGLE:
            case GS_PRIM_TRISTRIP:
            case GS_PRIM_TRIFAN:
                if (batch.vertexCount < 3u)
                    return;
                if (place.tiled)
                {
                    // The picture is zoomed, the squares that light it up stay on the grid: each square shows its share of
                    // the tile, with the light it had when it was last drawn (at most one picture ago).
                    const MenuTile now{{place.u0, place.v0, place.box[0], place.box[1]}, {place.box[2], place.box[3]}, colour(last), m_shows};
                    if (std::memcmp(now.at, m_lastTile.at, sizeof(now.at)) == 0 && now.rgba == m_lastTile.rgba && m_lastTile.shown == m_shows)
                    {
                        m_lastTile.shown = ~0ull; // the other half of the tile
                        return;
                    }
                    m_lastTile = now;
                    auto known = std::find_if(m_tiles.begin(), m_tiles.end(), [&](const MenuTile &t) { return std::memcmp(t.at, now.at, sizeof(t.at)) == 0; });
                    if (known == m_tiles.end())
                    {
                        if (m_tiles.size() > 2000u)
                            m_tiles.clear();
                        m_tiles.push_back(now);
                    }
                    else
                        *known = now;
                    const float side = 320.0f * (m_sx / m_scale - 1.0f), k = m_sx / m_scale;
                    auto wide = [&](float x) { return -side + x * k; };
                    auto high = [&](float y) { return 112.0f + (y - 112.0f) * k; };
                    for (const MenuTile &t : m_tiles)
                    {
                        if (t.at[0] != now.at[0] || t.at[1] != now.at[1] || t.shown + 2u < m_shows)
                            continue;
                        const float x0 = std::max(wide(now.at[2]), t.at[2] <= 0.0f ? -side : t.at[2]);
                        const float x1 = std::min(wide(now.end[0]), t.end[0] >= 640.0f ? 640.0f + side : t.end[0]);
                        const float y0 = std::max(high(now.at[3]), t.at[3]), y1 = std::min(high(now.end[1]), t.end[1]);
                        if (x1 <= x0 || y1 <= y0)
                            continue;
                        auto corner = [&](float x, float y) {
                            return HwVertex{x * s + hudOff, y * sy, depth(last.z), t.rgba, (now.at[0] + (x + side) / k * 0.5f) * invW,
                                            (now.at[1] + 112.0f + (y - 112.0f) / k) * invH, 1, static_cast<float>(last.fog)};
                        };
                        const HwVertex p00 = corner(x0, y0), p10 = corner(x1, y0), p01 = corner(x0, y1), p11 = corner(x1, y1);
                        m_pending.insert(m_pending.end(), {p00, p10, p01, p10, p11, p01});
                    }
                    break;
                }
                for (uint32_t i = 0; i < 3u; ++i)
                    vert(batch.vertices[i], tx(batch.vertices[i].x), ty(batch.vertices[i].y));
                sunk();
                if (wholeView && !state.prim.abe && !fst && needDepth && batch.vertexCount == 3u && m_zScale > 0.0 && m_look.sea[3] > 0.0f && m_camera.known && ps.light[0] <= 0.0f &&
                    m_srvGroundMap == 0 && (!ps.tme || (m_srvSurface == -1 && (ps.light[1] < 1.5f || ps.light[1] > 4.5f))) && sceneryOn())
                    raiseOnTop(batch, texture.tbp0, !ps.tme, firstNew);
                break;
            case GS_PRIM_SPRITE:
            {
                if (batch.vertexCount < 2u)
                    return;
                const GSVertex &v0 = batch.vertices[0], &v1 = batch.vertices[1];
                if (lamp)
                {
                    const float midX = ((v0.x + v1.x) * 0.5f - ofx) * s, midY = ((v0.y + v1.y) * 0.5f - ofy) * sy;
                    const float wideX = std::fabs(v1.x - v0.x) * 0.5f * s * 4.5f, wideY = std::fabs(v1.y - v0.y) * 0.5f * sy * 4.5f; // the glow: 4.5 times the game's disc
                    const float halfX = std::max(wideX, 640.0f * s / 1920.0f * 7.0f), halfY = std::max(wideY, 224.0f * sy / 1080.0f * 7.0f);
                    const double q = std::max((static_cast<double>(v1.z) - m_zBase) / m_zScale, 1.0 / 40000.0), away = 1.0 / q;
                    const double nearer = m_zBase + m_zScale / std::max(away - std::max(3.0, away * 0.006), away * 0.5); // or the tower's edge cuts it in half
                    const float z = depth(std::max(nearer, static_cast<double>(v1.z))), f = static_cast<float>(away);
                    const float weak = std::clamp(0.35f + 0.65f * wideX / halfX, 0.0f, 1.0f);
                    const uint32_t c = (colour(v1) & 0xFFFFFFu) | (static_cast<uint32_t>(weak * 255.0f) << 24u);
                    const HwVertex p00{midX - halfX, midY - halfY, z, c, -1, -1, 1, f}, p10{midX + halfX, midY - halfY, z, c, 1, -1, 1, f}, p01{midX - halfX, midY + halfY, z, c, -1, 1, 1, f}, p11{midX + halfX, midY + halfY, z, c, 1, 1, 1, f};
                    m_pending.insert(m_pending.end(), {p00, p10, p01, p10, p11, p01});
                    break;
                }
                // The GS covers pixel (x, y) when x0 <= x < x1 at integer sample points, so a sprite edge at a
                // fractional position snaps to the next whole pixel. Menus place tiles at half pixels: drawn at
                // their exact edges at high resolution, neighbouring tiles left thin gaps. Edges are snapped as the
                // GS does, then scaled; each target sub-pixel of PS2 pixel x samples around the PS2 sample point.
                const float nx0 = std::min(v0.x, v1.x) - ofx, nx1 = std::max(v0.x, v1.x) - ofx;
                const float ny0 = std::min(v0.y, v1.y) - ofy, ny1 = std::max(v0.y, v1.y) - ofy;
                float px0 = std::ceil(nx0), px1 = std::ceil(nx1), py0 = std::ceil(ny0), py1 = std::ceil(ny1);
                if (const ScreenCopy *c = ps.tme ? m_srvCopy : nullptr;
                    c && px0 == static_cast<float>(c->sx) && px1 == static_cast<float>(c->sx + c->w) && py0 == static_cast<float>(c->sy) && py1 == static_cast<float>(c->sy + c->h))
                {
                    // Put back where it was, pixel for pixel. The texture coordinates are still multiplied by uvScale.
                    const float ue = (c->x1 - c->x0) / static_cast<float>(c->texW) / ps.uvScale[0], ve = static_cast<float>(c->h * m_scaleY) / static_cast<float>(c->texH) / ps.uvScale[1];
                    const float z = depth(v1.z), f = static_cast<float>(v1.fog), y0 = py0 * sy, y1 = py1 * sy;
                    const uint32_t c1 = colour(v1);
                    const HwVertex p00{c->x0, y0, z, c1, 0, 0, 1, f}, p10{c->x1, y0, z, c1, ue, 0, 1, f}, p01{c->x0, y1, z, c1, 0, ve, 1, f}, p11{c->x1, y1, z, c1, ue, ve, 1, f};
                    m_pending.insert(m_pending.end(), {p00, p10, p01, p10, p11, p01});
                    break;
                }
                // A sprite thinner than a pixel on an axis is drawn one pixel wide there, at its truncated position,
                // sampling the middle of its texture range, as the PS2 renderer does (DrawSprite: span >= 1,
                // texel at (x + 0.5) / span). Distant runway lights are 3D sprites about 1/8 pixel wide; snapped to
                // nothing they vanished from the PC picture.
                const bool thinX = px1 <= px0, thinY = py1 <= py0;
                // Names and distances of targets follow them in steps smaller than a PS2 pixel (ps2_smooth_marks.inl).
                constexpr double kSmoothSpriteZ = 0xFFFFFB;
                if (v0.z == kSmoothSpriteZ && v1.z == kSmoothSpriteZ && !thinX && !thinY)
                {
                    px0 = nx0;
                    px1 = nx1;
                    py0 = ny0;
                    py1 = ny1;
                }
                if (thinX) { px0 = std::floor(nx0); px1 = px0 + 1.0f; }
                if (thinY) { py0 = std::floor(ny0); py1 = py0 + 1.0f; }
                float s0, t0, q0, s1, t1, q1;
                stq(v0, s0, t0, q0);
                stq(v1, s1, t1, q1);
                s0 /= q0; t0 /= q0; s1 /= q1; t1 /= q1;
                // Texture coordinate at native position p along an axis (v0 -> v1 interpolation).
                const float ax0 = v0.x - ofx, ax1 = v1.x - ofx, ay0 = v0.y - ofy, ay1 = v1.y - ofy;
                auto alongAxis = [](float p, float a, float b, float ca, float cb) {
                    return b != a ? ca + (p - a) * (cb - ca) / (b - a) : ca;
                };
                auto alongX = [&](float p) { return thinX ? (s0 + s1) * 0.5f : alongAxis(p, ax0, ax1, s0, s1); };
                auto alongY = [&](float p) { return thinY ? (t0 + t1) * 0.5f : alongAxis(p, ay0, ay1, t0, t1); };
                // A remastered texture is shown texel for texel in the PS2 pixels where the GS showed the original:
                // without filtering, a pixel shows the whole texel it samples, wherever in it the sample falls.
                float backX = 0.5f, backY = 0.5f;
                if (ps.tme && m_srvRemaster && !state.linearFilter)
                {
                    const float u = alongX(px0) * static_cast<float>(fullW), v = alongY(py0) * static_cast<float>(fullH);
                    backX = std::fabs(u - std::round(u)) < 0.25f ? 0.0f : 0.5f;
                    backY = std::fabs(v - std::round(v)) < 0.25f ? 0.0f : 0.5f;
                }
                const float sL = alongX(px0 - backX), sR = alongX(px1 - backX);
                const float tT = alongY(py0 - backY), tB = alongY(py1 - backY);
                const float X0 = atX(px0), X1 = atX(px1), Y0 = atY(py0), Y1 = atY(py1);
                const float z = depth(v1.z), f = static_cast<float>(v1.fog);
                const uint32_t c = colour(v1);
                HwVertex p00{X0, Y0, z, c, sL, tT, 1, f}, p10{X1, Y0, z, c, sR, tT, 1, f}, p01{X0, Y1, z, c, sL, tB, 1, f},
                    p11{X1, Y1, z, c, sR, tB, 1, f};
                if (clampSprite)
                {
                    // Bilinear taps stay within what the GS sampled: first to last PS2 pixel's sample point.
                    float sa = alongX(px0), sb = alongX(px1 - 1.0f);
                    float ta = alongY(py0), tb = alongY(py1 - 1.0f);
                    const float W = static_cast<float>(fullW);
                    const float H = static_cast<float>(fullH);
                    if (m_srvRemaster)
                    {
                        // Small texels: up to the edges of the area, less half a small texel.
                        const float ku = 0.125f / W, kv = 0.0625f / H;
                        sa = std::min(sL, sR) + ku;
                        sb = std::max(sL, sR) - ku;
                        ta = std::min(tT, tB) + kv;
                        tb = std::max(tT, tB) - kv;
                    }
                    float uvc[4] = {std::min(sa, sb), std::min(ta, tb), std::max(sa, sb), std::max(ta, tb)};
                    if (v1.z < 0xFFFFF0 && !thinX && !thinY)
                    {
                        // Things in the world (exhaust flames, smoke): one part of a picture with others beside it. An edge snapped to the next whole
                        // PS2 pixel read up to a texel of the neighbour, and the smaller mip levels mix the two: bright lines along the edges,
                        // sparkling as the camera moved. So never nearer to the part's edge than half a texel of the mip level used.
                        const float px = std::max({std::fabs(s1 - s0) * W / std::max(X1 - X0, 1.0f), std::fabs(t1 - t0) * H / std::max(Y1 - Y0, 1.0f), 0.5f});
                        auto within = [px](float &lo, float &hi, float a, float b, float size) {
                            const float from = std::min(a, b) * size, to = std::max(a, b) * size, in = std::min(px, (to - from) * 0.25f);
                            lo = std::max({lo, from / size, (std::floor(from + 0.01f) + in) / size});
                            hi = std::max(lo, std::min({hi, to / size, (std::ceil(to - 0.01f) - in) / size}));
                        };
                        within(uvc[0], uvc[2], s0, s1, W);
                        within(uvc[1], uvc[3], t0, t1, H);
                    }
                    // A sprite tiling a repeating texture more than once keeps its full range.
                    if ((uvc[2] - uvc[0]) * W > W + 0.01f || !std::isfinite(uvc[0]) || !std::isfinite(uvc[2]))
                    {
                        uvc[0] = -1e30f;
                        uvc[2] = 1e30f;
                    }
                    if ((uvc[3] - uvc[1]) * H > H + 0.01f || !std::isfinite(uvc[1]) || !std::isfinite(uvc[3]))
                    {
                        uvc[1] = -1e30f;
                        uvc[3] = 1e30f;
                    }
                    for (HwVertex *pv : {&p00, &p10, &p01, &p11})
                        std::memcpy(pv->uvc, uvc, sizeof(uvc));
                }
                m_pending.insert(m_pending.end(), {p00, p10, p01, p10, p11, p01});
                break;
            }
            case GS_PRIM_LINE:
            case GS_PRIM_LINESTRIP:
            {
                if (batch.vertexCount < 2u)
                    return;
                const GSVertex &a = batch.vertices[0], &b = batch.vertices[1];
                const float x0 = tx(a.x), y0 = ty(a.y), x1 = tx(b.x), y1 = ty(b.y);
                float dx = x1 - x0, dy = y1 - y0;
                const float len = std::sqrt(dx * dx + dy * dy);
                if (len < 1e-4f)
                    return;
                const GSVertex &ca = flat ? b : a;
                // HUD lines have one colour (rain and tracers fade along the line) and blend with source alpha.
                if (m_hudLine > 0.0f && flat && !ps.tme && (blendMode == kBlendLerp || blendMode == kBlendAdd))
                {
                    // A solid core with soft edges one output pixel wide in all.
                    const float half = s * 0.5f * m_hudLine, soft = std::min(half, std::max(0.75f, s * 0.2f));
                    const float ux = -dy / len, uy = dx / len;
                    // Ends reach half a line further, so the corners of boxes stay closed.
                    const float ex = dx / len * half, ey = dy / len * half;
                    const float at[4] = {-half - soft * 0.5f, -half + soft * 0.5f, half - soft * 0.5f, half + soft * 0.5f};
                    HwVertex p[2][4];
                    for (int i = 0; i < 4; ++i)
                    {
                        p[0][i] = mk(a, x0 - ex + ux * at[i], y0 - ey + uy * at[i], ca);
                        p[1][i] = mk(b, x1 + ex + ux * at[i], y1 + ey + uy * at[i], b);
                        if (i == 0 || i == 3)
                        {
                            p[0][i].rgba &= 0x00FFFFFFu;
                            p[1][i].rgba &= 0x00FFFFFFu;
                        }
                    }
                    for (int i = 0; i < 3; ++i)
                        m_pending.insert(m_pending.end(), {p[0][i], p[1][i], p[0][i + 1], p[1][i], p[1][i + 1], p[0][i + 1]});
                    break;
                }
                const float h = s * 0.5f;
                const float nx = -dy / len * h, ny = dx / len * h;
                const HwVertex p0 = mk(a, x0 + nx, y0 + ny, ca), p1 = mk(a, x0 - nx, y0 - ny, ca), p2 = mk(b, x1 + nx, y1 + ny, b),
                               p3 = mk(b, x1 - nx, y1 - ny, b);
                m_pending.insert(m_pending.end(), {p0, p2, p1, p2, p3, p1});
                break;
            }
            case GS_PRIM_POINT:
            {
                const GSVertex &a = batch.vertices[0];
                const float x = tx(a.x) - 0.5f, y = ty(a.y) - 0.5f;
                quad(x, y, x + std::max(1.0f, std::floor(s)), y + sy, a, a);
                break;
            }
            default:
                return;
            }
            if (region[0] > -1e29f || region[1] > -1e29f)
                for (size_t vi = firstNew; vi < m_pending.size(); ++vi)
                {
                    float *u = m_pending[vi].uvc;
                    u[0] = std::max(u[0], region[0]);
                    u[1] = std::max(u[1], region[1]);
                    u[2] = std::min(u[2], region[2]);
                    u[3] = std::min(u[3], region[3]);
                    if (u[2] < u[0])
                        u[0] = u[2] = std::min(std::max(u[0], region[0]), region[2]);
                    if (u[3] < u[1])
                        u[1] = u[3] = std::min(std::max(u[1], region[1]), region[3]);
                }
            if (ps.tme && texture.fullWidth != 0u && !m_srvIsTarget)
            {
                // Full-texture coordinates onto the sub-rectangle: u' = (u * fullW - x0) / width. Perspective
                // coordinates carry q (s = u * q), so s' = s * fullW / width - q * x0 / width.
                const float ku = static_cast<float>(fullW) / static_cast<float>(texture.width);
                const float kv = static_cast<float>(fullH) / static_cast<float>(texture.height);
                const float ou = static_cast<float>(texture.x0) / static_cast<float>(texture.width);
                const float ov = static_cast<float>(texture.y0) / static_cast<float>(texture.height);
                for (size_t vi = firstNew; vi < m_pending.size(); ++vi)
                {
                    HwVertex &pv = m_pending[vi];
                    pv.s = pv.s * ku - pv.q * ou;
                    pv.t = pv.t * kv - pv.q * ov;
                    float *u = pv.uvc;
                    u[0] = u[0] * ku - ou;
                    u[2] = u[2] * ku - ou;
                    u[1] = u[1] * kv - ov;
                    u[3] = u[3] * kv - ov;
                }
            }
            if (const uint32_t type = static_cast<uint32_t>(state.prim.type); type >= 3u && type <= 5u && batch.vertexCount == 3u && (!state.prim.abe || (m_srvGroundMap != 0 && ps.sky[0] == 0.0f)) /* see-through: only land and sea, none of the smoke, glass and lights */ && ps.tme && !fst && srv && !m_srvIsTarget && !m_srvCopy && texture.fullWidth == 0u &&
                wholeView && !window && !menu && ctx.frame.fbw == 10u && needDepth && !puff && !m_primLog && !sheetSought && m_pending.size() == firstNew + 3u && m_puffQueue.empty() && !m_windowCt &&
                static_cast<uint32_t>(batch.vertices[0].z) < 0xFFFFF0u && sameRunOn())
            {
                m_same.valid = true;
                m_same.flat = flat;
                m_same.points = m_srvGroundMap != 0 && m_hasLook;
                m_same.tiled = ps.light[0] > 0.0f;
                m_same.corners = (m_mission == 4 || m_mission == 12) && texture.tbp0 == 8768u && ps.tme && !state.prim.abe && sceneryOn();
                m_same.litMatters = litMatters, m_same.lit = lit;
                m_same.gone = !m_gone.empty() && m_goneWorn[texture.tbp0 & 0x3FFFu] && ps.light[0] <= 0.0f && m_srvGroundMap == 0 && sceneryOn();
                m_same.raise = m_zScale > 0.0 && m_look.sea[3] > 0.0f && m_camera.known && ps.light[0] <= 0.0f && m_srvGroundMap == 0 && m_srvSurface == -1 && (ps.light[1] < 1.5f || ps.light[1] > 4.5f) && !state.prim.abe && sceneryOn();
                m_same.tbp0 = texture.tbp0, m_same.sink = sink, m_same.giant = giant;
                m_same.s = s, m_same.off = hudOff, m_same.ofx = ofx, m_same.ofy = ofy;
                std::copy_n(m_pending[firstNew].uvc, 4, m_same.uvc);
                std::memcpy(&m_same.state, &state, sizeof(GSDrawState));
            }
            for (const float by : place.repeat)
                if (by != 0.0f)
                    for (size_t vi = firstNew, end = firstNew + (m_pending.size() - firstNew) / (place.repeat[0] != 0.0f && by == place.repeat[1] ? 2u : 1u); vi < end; ++vi)
                    {
                        HwVertex copy = m_pending[vi];
                        copy.x += by;
                        m_pending.push_back(copy);
                    }
            if (m_pending.size() + 400u > kVbVertices)
                flush();
        }

        // Menus in widescreen: everything keeps its 4:3 shape, in the middle (menuGroup, menuPlace: what goes to the sides).
        void menuMap(float &s, float &off) const
        {
            s = static_cast<float>(m_scale);
            off = (320.0f + m_menuShift) * (m_sx - s);
        }

        // Width and height of what a primitive covers, and of the part of the texture on it. False if it is not upright.
        static bool upright(const GSPrimitiveBatch &batch, float (&box)[4], float (&uv)[4])
        {
            const auto &prim = batch.state.prim;
            const GSContext &ctx = batch.state.context;
            const uint32_t n = prim.type == GS_PRIM_SPRITE ? 2u : 3u;
            if (prim.type < GS_PRIM_TRIANGLE || prim.type > GS_PRIM_SPRITE || batch.vertexCount < n)
                return false;
            box[0] = box[1] = uv[0] = uv[1] = 1e30f;
            box[2] = box[3] = uv[2] = uv[3] = -1e30f;
            for (uint32_t i = 0; i < n; ++i)
            {
                const GSVertex &v = batch.vertices[i];
                const float at[4] = {v.x - ctx.xyoffset.ofx / 16.0f, v.y - ctx.xyoffset.ofy / 16.0f, v.u / 16.0f, v.v / 16.0f};
                for (int k = 0; k < 2; ++k)
                {
                    box[k] = std::min(box[k], at[k]);
                    box[k + 2] = std::max(box[k + 2], at[k]);
                    uv[k] = std::min(uv[k], at[k + 2]);
                    uv[k + 2] = std::max(uv[k + 2], at[k + 2]);
                }
            }
            for (uint32_t i = 0; i < n; ++i)
            {
                const float x = batch.vertices[i].x - ctx.xyoffset.ofx / 16.0f, y = batch.vertices[i].y - ctx.xyoffset.ofy / 16.0f;
                if ((x != box[0] && x != box[2]) || (y != box[1] && y != box[3]))
                    return false;
            }
            return true;
        }

        // The menus lie on sheets that slide over one another. A sheet begins with its curved left edge (48 x 448 texels):
        // at column 379 when it is the panel on the right of the mission list, at column 1 when it covers the screen. The
        // panel stands at the right side of the wide screen, with all that lies on it. The training list has a smaller one.
        void menuGroup(const GSPrimitiveBatch &batch)
        {
            float box[4], uv[4];
            if (!batch.state.prim.tme || !batch.state.prim.fst || !upright(batch, box, uv))
                return;
            if (box[2] - box[0] >= 639.0f)
                m_menuShift = 0.0f; // the lines over the whole screen
            else if (box[2] - box[0] == 48.0f && uv[2] - uv[0] == 48.0f && uv[3] - uv[1] == 448.0f && box[3] - box[1] == 224.0f)
                m_menuShift = 320.0f * std::clamp((box[0] - 1.0f) / 378.0f, 0.0f, 1.0f);
            else if (box[2] - box[0] == 54.0f && uv[2] - uv[0] == 54.0f && box[3] - box[1] == 101.5f)
                m_menuShift = 320.0f * std::clamp((box[0] - 1.0f) / 368.0f, 0.0f, 1.0f);
        }

        struct MenuPlace
        {
            bool left = false, right = false; // ends at the edge of the 4:3 screen: goes on to the edge of the wide one
            float zoom = 0.0f;                // this much higher too, from the middle
            float repeat[2] = {0.0f, 0.0f};   // drawn again beside it
            bool tiled = false;               // a tile of a picture of the whole screen, that begins at u0, v0 of the texture
            float u0 = 0.0f, v0 = 0.0f, box[4] = {};
        };
        struct MenuTile
        {
            float at[4]; // where the picture begins in the texture, where the tile begins on the screen
            float end[2];
            uint32_t rgba;
            uint64_t shown; // m_shows when it was drawn
        };
        std::vector<MenuTile> m_tiles;
        MenuTile m_lastTile{{}, {}, 0u, ~0ull};
        uint64_t m_shows = 0;
        MenuPlace menuPlace(const GSPrimitiveBatch &batch, bool fromTarget, float &s, float &off) const
        {
            MenuPlace p;
            const GSContext &ctx = batch.state.context;
            float b[4], uv[4];
            if (!upright(batch, b, uv))
                return p;
            if (ctx.scissor.x0 > 0u || ctx.scissor.x1 < 639u)
                return p;
            const float side = 320.0f * (m_sx / m_scale - 1.0f); // columns the wide screen has more at each side
            const float w = b[2] - b[0], h = b[3] - b[1];
            if (!batch.state.prim.tme || !batch.state.prim.fst)
            {
                p.left = p.right = !batch.state.prim.tme;
                // The grid of the main menu has its marks every 105 columns
                const GSVertex &v = batch.vertices[0];
                if (p.left && v.r == 0xF0u && v.g == 0xF0u && v.b == 0xF0u && ((w == 16.0f && h == 1.0f) || (w == 2.0f && h == 8.0f)))
                {
                    if (b[0] == 25.0f || b[0] == 32.0f)
                        p.repeat[0] = -105.0f * s;
                    else if (b[0] == 550.0f || b[0] == 557.0f)
                        p.repeat[0] = 105.0f * s;
                }
                return p;
            }
            if (fromTarget)
            {
                // A picture of the screen itself fills it; a film (in a buffer 768 wide) stays as it is.
                for (const auto &kv : m_color)
                    if (kv.second.fbp * 32u == ctx.tex0.tbp0 && kv.second.fbw == 10u)
                    {
                        s = m_sx;
                        off = 0.0f;
                        return p;
                    }
                return p;
            }
            const float uw = uv[2] - uv[0], vh = uv[3] - uv[1];
            auto cover = [&](float x0, float x1) { // x0..x1: the whole picture
                const float to0 = x0 <= 1.0f ? -side : x0, to1 = std::max(x1, 640.0f + side), k = (to1 - to0) / (x1 - x0);
                const float middle = 320.0f * (m_sx - m_scale);
                off = middle + (to0 - x0 * k) * m_scale;
                s = m_scale * k;
                p.zoom = k - 1.0f;
            };
            // Pictures of 320 x 224 for the whole screen, also in tiles
            if (std::fabs(w - 2.0f * uw) < 1.0f && std::fabs(h - vh) < 1.0f && uw > 0.0f &&
                std::fabs(std::fmod(std::floor(uv[0]), 320.0f) * 2.0f - b[0]) < 1.5f)
            {
                if (h >= 224.0f)
                    cover(0.0f, 640.0f);
                else
                {
                    // The main menu lights the picture up tile by tile, on the grid its buttons stand on
                    p.left = p.right = p.tiled = true;
                    p.u0 = std::floor(uv[0]) - b[0] * 0.5f;
                    p.v0 = std::floor(uv[1]) - b[1];
                    std::copy(b, b + 4, p.box);
                }
            }
            else if (h >= 223.0f && w == 320.0f && uw == 320.0f && (b[0] == 0.0f || b[0] == 320.0f))
                cover(0.0f, 640.0f); // one half of a picture for the whole screen
            else if (h >= 200.0f && b[1] < 20.0f && w >= 300.0f && b[2] >= 639.0f)
                cover(b[0], std::min(b[2], 640.0f + side) < 640.0f + side ? b[2] : 640.0f + side);
            else if (w == 640.0f && uw >= 639.0f && vh == 256.0f && std::fmod(std::floor(uv[1]), 256.0f) == 0.0f)
                ; // the credits: strips of writing, in the middle
            else if (w >= 639.0f && w <= 641.0f && uw >= 639.0f)
            {
                // The world map, that goes round, and the lines over the whole screen
                if (b[0] <= 0.0f && b[0] > -side)
                    p.repeat[0] = -640.0f * s;
                if (b[2] >= 640.0f && b[2] < 640.0f + side)
                    p.repeat[p.repeat[0] != 0.0f] = 640.0f * s;
            }
            else if (h <= 2.0f && vh == 3.0f && std::floor(uv[1]) == 562.0f)
            {
                p.repeat[0] = -640.0f * s; // a dashed line that moves: both its pieces go on
                p.repeat[1] = 640.0f * s;
            }
            else
            {
                p.left = b[0] <= 0.5f && b[0] >= -1.0f;
                p.right = b[2] >= 639.0f;
            }
            return p;
        }
        float m_menuShift = 0.0f; // of the sheet being drawn, 0..320

        // PS2X_PRIM_LOG=<ms>: every so many ms, all that is drawn for one picture.
        bool m_primLog = false;
        void logPrim(const GSPrimitiveBatch &batch, const GSHwTexture &texture)
        {
            const GSContext &ctx = batch.state.context;
            const auto &prim = batch.state.prim;
            const uint32_t n = std::min<uint32_t>(batch.vertexCount, prim.type == GS_PRIM_SPRITE || prim.type == GS_PRIM_LINE || prim.type == GS_PRIM_LINESTRIP ? 2u : 3u);
            const float w = static_cast<float>(texture.fullWidth ? texture.fullWidth : texture.width), h = static_cast<float>(texture.fullWidth ? texture.fullHeight : texture.height);
            std::fprintf(stderr, "[prim] %d f%u/%u z%x s%u,%u,%u,%u b%x.%llx c%llx t%x", static_cast<int>(prim.type), ctx.frame.fbp, ctx.frame.fbw, static_cast<uint32_t>(batch.vertices[0].z),
                         ctx.scissor.x0, ctx.scissor.y0, ctx.scissor.x1, ctx.scissor.y1, prim.abe ? 1u : 0u, (unsigned long long)(ctx.alpha & 0xFF000000FFull), (unsigned long long)ctx.clamp,
                         prim.tme ? ctx.tex0.tbp0 : 0xFFFFFu);
            for (uint32_t i = 0; i < n; ++i)
            {
                const GSVertex &v = batch.vertices[i];
                const float u = prim.fst ? v.u / 16.0f : v.s / v.q * w, t = prim.fst ? v.v / 16.0f : v.t / v.q * h;
                std::fprintf(stderr, " (%.2f,%.2f %.1f,%.1f %02x%02x%02x%02x)", v.x - ctx.xyoffset.ofx / 16.0f, v.y - ctx.xyoffset.ofy / 16.0f, u, t, v.r, v.g, v.b, v.a);
            }
            std::fprintf(stderr, "\n");
        }

        // Widescreen HUD placement for an element spanning native x [minX, maxX]: unstretched scale, anchored
        // to the left edge, the right edge or the centre by where it sits. Wide elements stay stretched.
        bool hudMap(float minX, float maxX, float &s, float &off) const
        {
            if (maxX - minX > 400.0f)
                return false;
            s = static_cast<float>(m_scale);
            const float extra = 640.0f * (m_sx - s); // target pixels gained by widescreen
            const float centre = (minX + maxX) * 0.5f;
            off = centre < 160.0f ? 0.0f : centre >= 480.0f ? extra : extra * 0.5f;
            return true;
        }

        // A fireball: every flying piece draws a string of up to 15 puffs behind it, one more each step, each turned and sized at random. A new
        // one takes the front place each step: blurred, that shimmers; with detail it is flicker. The places in a string, though, move and fade
        // evenly, so shape, size and turn belong to the place here. Drawn the farthest first: the game's order laid old smoke over new fire,
        // but not where a flying piece hides the smoke, and the piece showed as a flat orange slab.
        void drawPuffs()
        {
            m_puffsGoing = true;
            struct Puff
            {
                GSPrimitiveBatch part[2];
                float z = 0;
            };
            std::vector<Puff> puffs;
            puffs.reserve(m_puffQueue.size() / 2u + 1u);
            const bool window = m_puffQueue[0].state.context.frame.fbw == 2u;
            const float viewX = std::max(window ? m_windowView[0] : m_viewX, 1.0f), viewY = std::max(window ? m_windowView[1] : m_viewY, 1.0f);
            std::vector<float> &sizes = m_puffSizes[window ? 1 : 0];
            uint64_t &last = m_puffPicture[window ? 1 : 0];
            if (m_frame > last + 3u)
                sizes.clear();
            last = m_frame;
            const float time = static_cast<float>(m_lifeTime);
            size_t string = 0, begin = 0;
            std::vector<float> size; // of each puff of this string, metres (across the picture, times its distance)
            const auto away = [&](const GSVertex &v) { return static_cast<float>(m_zScale / std::max(static_cast<double>(v.z) - m_zBase, 1.0)); };
            const auto finish = [&]() {
                if (size.empty())
                    return;
                float mean = 0;
                for (const float s : size)
                    mean += s / static_cast<float>(size.size());
                if (string >= sizes.size())
                    sizes.resize(string + 1u, mean);
                sizes[string] += (mean - sizes[string]) * 0.08f; // the mean of some random sizes jumps too
                for (size_t k = begin; k < puffs.size(); ++k)
                {
                    const float place = static_cast<float>(k - begin);
                    const float turn = place * 2.4f + static_cast<float>(string % 7u) * 0.9f + ((k - begin) % 2u ? 0.45f : -0.45f) * time;
                    Puff &q = puffs[k];
                    const GSVertex v0 = q.part[0].vertices[0];
                    const float mx = (q.part[0].vertices[1].x + q.part[0].vertices[2].x) * 0.5f, my = (q.part[0].vertices[1].y + q.part[0].vertices[2].y) * 0.5f;
                    const float half = sizes[string] * 0.5f * (1.05f + 0.2f * std::sin(place * 1.7f + 0.6f)) / away(v0);
                    const float c = std::cos(turn) * half, s = std::sin(turn) * half;
                    GSVertex corner[4] = {v0, v0, v0, v0};
                    for (int i = 0; i < 4; ++i)
                    {
                        const float u = i & 1 ? 1.0f : -1.0f, v = i & 2 ? 1.0f : -1.0f;
                        corner[i].x = mx + (u * c - v * s) * viewX;
                        corner[i].y = my + (u * s + v * c) * viewY;
                        corner[i].s = (0.75f + u * 0.242f) * v0.q;
                        corner[i].t = (0.5f + v * 0.484f) * v0.q;
                    }
                    for (int i = 0; i < 3; ++i)
                    {
                        q.part[0].vertices[i] = corner[i];
                        q.part[1].vertices[i] = corner[i + 1];
                    }
                }
                size.clear();
                begin = puffs.size();
                ++string;
            };
            int before = 0;
            for (size_t k = 0; k + 1u < m_puffQueue.size(); ++k)
            {
                const GSPrimitiveBatch &a = m_puffQueue[k], &b = m_puffQueue[k + 1u];
                if (a.vertexCount != 3u || b.vertexCount != 3u || a.vertices[1].x != b.vertices[0].x || a.vertices[1].y != b.vertices[0].y || a.vertices[2].x != b.vertices[1].x)
                    continue; // not the two halves of one puff
                ++k;
                const int life = a.vertices[0].a;
                if (!size.empty() && (before - life < 1 || before - life > 5))
                    finish(); // the next string
                before = life;
                const auto side = [&](int i) { return std::hypot((a.vertices[i].x - a.vertices[0].x) / viewX, (a.vertices[i].y - a.vertices[0].y) / viewY); };
                size.push_back(std::sqrt(side(1) * side(2)) * away(a.vertices[0]));
                puffs.push_back({{a, b}, static_cast<float>(a.vertices[0].z)});
            }
            finish();
            m_puffQueue.clear();
            std::stable_sort(puffs.begin(), puffs.end(), [](const Puff &l, const Puff &r) { return l.z < r.z; });
            for (const Puff &q : puffs)
                for (const GSPrimitiveBatch &half : q.part)
                    Draw(half, m_puffTexture);
            m_puffsGoing = false;
        }

        // PS2X_FIRE_LOG=1: everything see-through in the whole view, by the way it is drawn, its texture and how it is laid over the picture.
        void noteFire(const GSDrawState &state, const GSHwTexture &texture, int path, uint32_t z, uint32_t count)
        {
            static const bool log = std::getenv("PS2X_FIRE_LOG") != nullptr;
            if (!log || !state.prim.abe || !state.prim.tme || state.prim.fst || state.context.frame.fbw != 10u || !g_ps2xInFlight.load(std::memory_order_relaxed))
                return;
            std::fprintf(stderr, "[fire] %llu path %d t%x %ux%u psm %x blend %llx z %x n %u clouds %d remaster %d zmask %u\n", (unsigned long long)m_frame, path, texture.tbp0, texture.width, texture.height, texture.psm,
                         (unsigned long long)(state.context.alpha & 0xFF000000FFull), z, count, m_cloudsDrawn ? 1 : 0, m_srvRemaster ? 1 : 0, state.context.zbuf.zmask);
        }

        void DrawVu746c(const GSDrawState &state, const GSHwTexture &texture, const GSHwVu746cParams &params,
                        const GSHwVu746cVertex *verts) override
        {
            m_same.valid = false;
            if (!m_vu746cVS || !m_vuLayout || !m_vuVb || !m_vuIb || !m_vuCb || !verts || params.count < 3u)
                return;
            noteView(state.viewMark);
            m_viewStep = state.viewStep;
            if (!m_puffQueue.empty())
                drawPuffs();
            const GSContext &ctx = state.context;
            if (ctx.frame.fbw == 0u || m_zbps.count(ctx.frame.fbp) != 0u)
                return;
            // Build triangle-list indices from the strip, restarting the strip whenever ADC != 0 (matching VU1 vi13)
            // and dropping any triangle with a vertex behind/on the camera plane (prevents cockpit spikes).
            auto clipW = [&](const GSHwVu746cVertex &v) -> float {
                return params.mvp[3][3] + params.mvp[0][3] * v.pos[0] + params.mvp[1][3] * v.pos[1] + params.mvp[2][3] * v.pos[2];
            };
            const uint32_t n = params.count;
            uint16_t idx[384];
            uint32_t idxCount = 0;
            int stripLen = 0;
            for (uint32_t k = 0u; k < n && idxCount + 3u <= 384u; ++k)
            {
                uint32_t adcBits = 0;
                std::memcpy(&adcBits, &verts[k].stq[3], 4);
                if ((adcBits & 0xFFFFu) != 0u)
                {
                    stripLen = 1;
                    continue;
                }
                ++stripLen;
                if (stripLen < 3)
                    continue;
                if (clipW(verts[k - 2u]) <= 0.001f || clipW(verts[k - 1u]) <= 0.001f || clipW(verts[k]) <= 0.001f)
                    continue;
                idx[idxCount++] = static_cast<uint16_t>((stripLen & 1) ? (k - 2u) : (k - 1u));
                idx[idxCount++] = static_cast<uint16_t>((stripLen & 1) ? (k - 1u) : (k - 2u));
                idx[idxCount++] = static_cast<uint16_t>(k);
            }
            if (idxCount == 0u)
                return;

            flush();

            const uint64_t test = ctx.test;
            const bool date = ((test >> 14) & 1ull) != 0ull;
            const bool zte = ((test >> 16) & 1ull) != 0ull;
            const uint32_t ztst = zte ? static_cast<uint32_t>((test >> 17) & 3ull) : 1u;
            const bool zWrite = ctx.zbuf.zmask == 0u && zte;
            const bool needDepth = zWrite || ztst != 1u;
            if (needDepth)
                m_zbps.insert(ctx.zbuf.zbp);
            uint32_t writeMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            const uint32_t fbmsk = ctx.frame.fbmsk;
            if (fbmsk != 0u)
            {
                writeMask = 0u;
                if ((fbmsk & 0x000000FFu) != 0x000000FFu) writeMask |= D3D11_COLOR_WRITE_ENABLE_RED;
                if ((fbmsk & 0x0000FF00u) != 0x0000FF00u) writeMask |= D3D11_COLOR_WRITE_ENABLE_GREEN;
                if ((fbmsk & 0x00FF0000u) != 0x00FF0000u) writeMask |= D3D11_COLOR_WRITE_ENABLE_BLUE;
                if ((fbmsk & 0xFF000000u) != 0xFF000000u) writeMask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
            }
            const bool ate = (test & 1ull) != 0ull;
            const uint32_t atst = static_cast<uint32_t>((test >> 1) & 7ull);
            const uint32_t aref = static_cast<uint32_t>((test >> 4) & 0xFFull);
            const uint32_t afail = static_cast<uint32_t>((test >> 12) & 3ull);
            if (date)
                return;
            uint32_t blendMode = kBlendNone;
            float blendFix = 1.0f;
            if (state.prim.abe)
            {
                const uint64_t al = ctx.alpha;
                const uint32_t A = al & 3u, B = (al >> 2) & 3u, C = (al >> 4) & 3u, D = (al >> 6) & 3u;
                blendFix = static_cast<float>((al >> 32) & 0xFFu) / 128.0f;
                if (A == 0 && B == 1 && D == 1)      blendMode = C == 2 ? kBlendLerpFix : kBlendLerp;
                else if (A == 0 && B == 2 && D == 1) blendMode = C == 2 ? kBlendAddFix : kBlendAdd;
                else if (A == 2 && B == 0 && D == 1) blendMode = C == 2 ? kBlendSubFix : kBlendSub;
                else if (A == 0 && B == 2 && D == 2) blendMode = C == 2 ? kBlendScaleFix : kBlendScale;
                else                                 blendMode = kBlendLerp;
            }
            if (blendMode != kBlendLerpFix && blendMode != kBlendAddFix && blendMode != kBlendSubFix && blendMode != kBlendScaleFix)
                blendFix = 1.0f;

            ColorTarget *ct = colorTarget(ctx.frame.fbp, ctx.frame.fbw, ctx.frame.psm, ctx.scissor.y1 + 1u);
            noteDraw(ctx.frame.fbp);
            if (!ct)
                return;
            if (ctx.scissor.x0 == 0u && ctx.scissor.x1 >= 639u && ctx.frame.fbw == 10u && sceneryOn())
                skyBefore(ctx, state.prim.tme, 1u, ct, false);
            DepthTarget *dt = needDepth ? depthTarget(ctx.zbuf.zbp, ct->w, ct->h) : nullptr;
            const D3D11_RECT sc = scaledRect(ctx.scissor.x0, ctx.scissor.y0, ctx.scissor.x1 + 1u, ctx.scissor.y1 + 1u, *ct);
            if (sc.right <= sc.left || sc.bottom <= sc.top)
                return;

            PixelState ps;
            ID3D11ShaderResourceView *srv = nullptr;
            uint32_t sampler = 0;
            if (state.prim.tme && texture.key != 0)
            {
                ps.tme = 1;
                ps.tfx = ctx.tex0.tfx & 3u;
                ps.tcc = ctx.tex0.tcc ? 1u : 0u;
                srv = textureView(texture, ct, ps.uvScale, state.linearFilter);
                if (!srv)
                    ps.tme = 0;
                if ((ctx.clamp & 3u) == 3u || ((ctx.clamp >> 2) & 3u) == 3u)
                    hwRegionRepeat(ctx.clamp, static_cast<float>(std::max<uint32_t>(texture.width, 1u)),
                                   static_cast<float>(std::max<uint32_t>(texture.height, 1u)), ps.rep);
                const uint32_t clampU = static_cast<uint32_t>(ctx.clamp & 3u), clampV = static_cast<uint32_t>((ctx.clamp >> 2) & 3u);
                sampler = (state.linearFilter ? 1u : 0u) | (clampU == 0u ? 2u : 0u) | (clampV == 0u ? 4u : 0u);
                if (state.linearFilter && !state.prim.fst && m_texFilter > 0u && srv && !m_srvIsTarget)
                    sampler |= 8u;
            }
            if (state.prim.fge)
            {
                ps.fge = 1;
                ps.fog[0] = state.fogR;
                ps.fog[1] = state.fogG;
                ps.fog[2] = state.fogB;
            }
            if (ps.tme)
                scenery(ps, !state.prim.fst, ctx.scissor.x0 == 0u && ctx.scissor.x1 >= 639u);
            noteFire(state, texture, 1, 0u, n);
            if (m_light > 0.0f && sceneryOn())
                ps.sky[3] = m_light;
            if (ps.sky[3] > 0.0f && m_look.sea[3] > 0.0f && m_camera.known && ps.light[0] <= 0.0f && ctx.scissor.x0 == 0u && ctx.scissor.x1 >= 639u)
                cutCamera(ps); // nothing of it under the sea, as in Draw()
            if (ate && atst != 0u && atst != 1u)
            {
                ps.ate = 1;
                ps.atst = atst;
                ps.aref = aref;
                ps.afail = afail;
            }
            m_key.ct = ct;

            // Upload raw vertices & strip indices into dynamic ring buffers.
            D3D11_MAP vMap = D3D11_MAP_WRITE_NO_OVERWRITE;
            if (m_vuVbPos + n > kVuVbVerts) { vMap = D3D11_MAP_WRITE_DISCARD; m_vuVbPos = 0; }
            D3D11_MAPPED_SUBRESOURCE mv{};
            if (FAILED(m_ctx->Map(m_vuVb, 0, vMap, 0, &mv)))
                return;
            std::memcpy(static_cast<GSHwVu746cVertex *>(mv.pData) + m_vuVbPos, verts, n * sizeof(GSHwVu746cVertex));
            m_ctx->Unmap(m_vuVb, 0);

            D3D11_MAP iMap = D3D11_MAP_WRITE_NO_OVERWRITE;
            if (m_vuIbPos + idxCount > kVuIbIndices) { iMap = D3D11_MAP_WRITE_DISCARD; m_vuIbPos = 0; }
            D3D11_MAPPED_SUBRESOURCE mi{};
            if (FAILED(m_ctx->Map(m_vuIb, 0, iMap, 0, &mi)))
                return;
            std::memcpy(static_cast<uint16_t *>(mi.pData) + m_vuIbPos, idx, idxCount * sizeof(uint16_t));
            m_ctx->Unmap(m_vuIb, 0);

            // Upload VU1 constants (b1)
            struct VuCbData
            {
                float mvp[4][4];
                float lmat[3][4];
                float cmat[3][4];
                float amb[4];
                float fog[4];
                float xform[4];
                float xform2[4];
                float d29[4];
            } cb{};
            std::memcpy(cb.mvp, params.mvp, sizeof(cb.mvp));
            std::memcpy(cb.lmat, params.lmat, sizeof(cb.lmat));
            std::memcpy(cb.cmat, params.cmat, sizeof(cb.cmat));
            std::memcpy(cb.amb, params.amb, sizeof(cb.amb));
            std::memcpy(cb.fog, params.fog, sizeof(cb.fog));
            std::memcpy(cb.d29, params.pad, 12);
            cb.d29[3] = params.fog[3];
            const uint32_t ofyRaw = m_scaleY > m_scale ? (ctx.xyoffset.ofy & ~15u) : ctx.xyoffset.ofy;
            float s = m_sx, off = 0.0f;
            if (m_menu && ctx.frame.fbw == 10u)
                menuMap(s, off);
            cb.xform[0] = static_cast<float>(ctx.xyoffset.ofx) / 16.0f - off / s;
            cb.xform[1] = static_cast<float>(ofyRaw) / 16.0f;
            cb.xform[2] = s;
            cb.xform[3] = static_cast<float>(m_scaleY);
            cb.xform2[0] = 0.0f;
            cb.xform2[1] = 1.0f / 4294967296.0f;
            D3D11_MAPPED_SUBRESOURCE mc{};
            if (FAILED(m_ctx->Map(m_vuCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mc)))
                return;
            std::memcpy(mc.pData, &cb, sizeof(cb));
            m_ctx->Unmap(m_vuCb, 0);

            writeParams(ps, 0u);
            if (ps.ground[2] > 0.0f || ps.light[0] > 0.0f || needsDetail(ps))
                bindDetail();
            if (!m_vuBound)
            {
                const UINT stride = sizeof(GSHwVu746cVertex), offset = 0;
                m_ctx->IASetVertexBuffers(0, 1, &m_vuVb, &stride, &offset);
                m_ctx->IASetIndexBuffer(m_vuIb, DXGI_FORMAT_R16_UINT, 0);
                m_ctx->IASetInputLayout(m_vuLayout);
                m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                m_ctx->VSSetShader(m_vu746cVS, nullptr, 0);
                ID3D11Buffer *vcb[2] = {m_cb, m_vuCb};
                m_ctx->VSSetConstantBuffers(0, 2, vcb);
                m_ctx->PSSetShader(m_ps, nullptr, 0);
                m_ctx->PSSetConstantBuffers(0, 1, &m_cb);
                static const int cullMode = []() {
                    const char *e = std::getenv("PS2X_VU_CULL");
                    return e ? std::atoi(e) : 0; // 0=none (keeps all building walls intact), 1=back, 2=front
                }();
                ID3D11RasterizerState *rs = (cullMode == 1 && m_rsCullBack) ? m_rsCullBack
                                          : (cullMode == 2 && m_rsCullFront) ? m_rsCullFront
                                                                             : m_rs;
                m_ctx->RSSetState(rs);
                m_vuLastCt = nullptr;
                m_vuLastDt = nullptr;
                m_vuLastDs = 0xFFFFFFFFu;
                m_vuLastBlend = 0xFFFFFFFFu;
                m_vuLastFix = -1.0f;
                m_vuLastSrv = reinterpret_cast<ID3D11ShaderResourceView *>(~uintptr_t{0});
                m_vuLastSampler = 0xFFFFFFFFu;
                m_vuLastSc = D3D11_RECT{-1, -1, -1, -1};
                m_vuBound = true;
            }
            if (sampler != m_vuLastSampler)
            {
                ID3D11SamplerState *smp = samplerState(sampler);
                m_ctx->PSSetSamplers(0, 1, &smp);
                m_vuLastSampler = sampler;
            }
            if (ct != m_vuLastCt || dt != m_vuLastDt)
            {
                D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(ct->w), static_cast<float>(ct->h), 0.0f, 1.0f};
                m_ctx->RSSetViewports(1, &vp);
                m_ctx->OMSetRenderTargets(1, &ct->rtv, dt ? dt->dsv : nullptr);
                m_vuLastCt = ct;
                m_vuLastDt = dt;
            }
            if (sc.left != m_vuLastSc.left || sc.top != m_vuLastSc.top ||
                sc.right != m_vuLastSc.right || sc.bottom != m_vuLastSc.bottom)
            {
                m_ctx->RSSetScissorRects(1, &sc);
                m_vuLastSc = sc;
            }
            const uint32_t blendKey = blendMode | (writeMask << 8);
            const float bf = std::min(blendFix, 1.0f);
            if (blendKey != m_vuLastBlend || bf != m_vuLastFix)
            {
                const float blendFactor[4] = {bf, bf, bf, bf};
                ID3D11BlendState *bs = blendState(blendKey);
                m_ctx->OMSetBlendState(bs ? bs : m_bs, blendFactor, 0xFFFFFFFFu);
                m_vuLastBlend = blendKey;
                m_vuLastFix = bf;
            }
            const uint32_t dsIdx = ztst * 2u + (zWrite ? 1u : 0u);
            if (dsIdx != m_vuLastDs)
            {
                m_ctx->OMSetDepthStencilState(m_ds[dsIdx], 0);
                m_vuLastDs = dsIdx;
            }
            ID3D11ShaderResourceView *psrv = ps.tme ? srv : nullptr;
            if (psrv != m_vuLastSrv)
            {
                m_ctx->PSSetShaderResources(0, 1, &psrv);
                m_vuLastSrv = psrv;
            }
            m_ctx->DrawIndexed(idxCount, m_vuIbPos, static_cast<INT>(m_vuVbPos));

            m_vuVbPos += n;
            m_vuIbPos += idxCount;
            ct->dirty = true;
            ++m_stats.draws;
            ++m_vuDraws;
            m_vuPrims += idxCount / 3u;
            m_stats.prims += idxCount / 3u;
        }

        void Clear(const GSContext &ctx, uint32_t rgba) override
        {
            m_same.valid = false;
            if (ctx.frame.fbw == 0u)
                return;
            flush();
            ColorTarget *ct = colorTarget(ctx.frame.fbp, ctx.frame.fbw, ctx.frame.psm, ctx.scissor.y1 + 1u);
            noteDraw(ctx.frame.fbp);
            if (!ct)
                return;
            if (ctx.frame.fbw == 10u && ctx.scissor.x0 == 0u && ctx.scissor.x1 >= 639u && ctx.scissor.y0 == 0u && ctx.scissor.y1 >= 200u)
                ct->scene = ct->finished = false, ct->late = 0u;
            const float c[4] = {static_cast<float>(rgba & 0xFFu) / 255.0f, static_cast<float>((rgba >> 8) & 0xFFu) / 255.0f,
                                static_cast<float>((rgba >> 16) & 0xFFu) / 255.0f, static_cast<float>((rgba >> 24) & 0xFFu) / 255.0f};
            D3D11_RECT r = scaledRect(ctx.scissor.x0, ctx.scissor.y0, ctx.scissor.x1 + 1u, ctx.scissor.y1 + 1u, *ct);
            r.bottom -= radarSliver(ctx);
            float hs = m_sx, hoff = 0.0f;
            // Widescreen: a small clear on the screen buffers is a HUD panel (the radar clears its box this way).
            if (m_primLog)
                std::fprintf(stderr, "[prim] clear f%u/%u s%u,%u,%u,%u %08x\n", ctx.frame.fbp, ctx.frame.fbw, ctx.scissor.x0, ctx.scissor.y0, ctx.scissor.x1, ctx.scissor.y1, rgba);
            if (ctx.scissor.x1 - ctx.scissor.x0 >= 639u)
                m_menuShift = 0.0f;
            if (m_menu && ctx.frame.fbw == 10u)
            {
                menuMap(hs, hoff);
                if (ctx.scissor.x0 > 0u)
                    r.left = static_cast<LONG>(std::lround(ctx.scissor.x0 * hs + hoff));
                if (ctx.scissor.x1 + 1u < 640u)
                    r.right = static_cast<LONG>(std::lround((ctx.scissor.x1 + 1u) * hs + hoff));
            }
            else if (m_sx > static_cast<float>(m_scale) + 0.01f && ctx.frame.fbw == 10u &&
                hudMap(static_cast<float>(ctx.scissor.x0), static_cast<float>(ctx.scissor.x1 + 1u), hs, hoff))
            {
                r.left = static_cast<LONG>(std::lround(ctx.scissor.x0 * hs + hoff));
                r.right = static_cast<LONG>(std::min<long>(std::lround((ctx.scissor.x1 + 1u) * hs + hoff), static_cast<long>(ct->w)));
            }
            if (r.right > r.left && r.bottom > r.top)
            {
                m_ctx1->ClearView(ct->rtv, c, &r, 1);
                ct->dirty = true;
            }
            ++m_stats.clears;
        }

        // One frame for the three pictures of the flight: the radar (its own frame was hardly to be seen), the target's picture and the map of the pause menu
        // (both had none). A thin line with stronger corners, laid on as light like the HUD's boxes, in the colour the box of the speed has just now (it differs
        // from mission to mission). It lies outside the picture, so what the radar draws later does not cover it. True: the batch is done with.
        bool m_framing = false;
        uint8_t m_hudColour[3] = {0x0F, 0x5E, 0x90};
        bool hudFrame(const GSPrimitiveBatch &batch, const GSHwTexture &texture)
        {
            const GSContext &ctx = batch.state.context;
            const auto &prim = batch.state.prim;
            if (batch.vertexCount < 2u)
                return false;
            const float ofx = ctx.xyoffset.ofx / 16.0f, ofy = (m_scaleY > m_scale ? (ctx.xyoffset.ofy & ~15u) : ctx.xyoffset.ofy) / 16.0f; // as in Draw
            const GSVertex &v0 = batch.vertices[0], &v1 = batch.vertices[1];
            float x0 = std::min(v0.x, v1.x) - ofx, x1 = std::max(v0.x, v1.x) - ofx, y0 = std::min(v0.y, v1.y) - ofy, y1 = std::max(v0.y, v1.y) - ofy;
            const auto &c = ctx.scissor;
            const auto on = [](float a, float b) { return std::fabs(a - b) < 1.1f; };
            bool map = false;
            if (prim.type == GS_PRIM_LINESTRIP)
            {
                if (prim.tme)
                    return false;
                if (c.x0 == 0u && on(x0, 20.0f) && on(x1, 90.0f) && on(y0, 82.0f) && on(y1, 82.0f))
                    m_hudColour[0] = v1.r, m_hudColour[1] = v1.g, m_hudColour[2] = v1.b; // the box of the speed
                if (c.x0 != 10u || c.x1 != 116u || c.y1 != c.y0 + 48u)
                    return false;
                const float top = static_cast<float>(c.y0), bottom = static_cast<float>(c.y1);
                const bool across = on(x0, 10.0f) && on(x1, 116.0f) && on(y0, y1) && (on(y0, top) || on(y0, bottom));
                const bool down = on(y0, top) && on(y1, bottom) && on(x0, x1) && (on(x0, 10.0f) || on(x0, 116.0f));
                if (!across && !down)
                    return false;
                if (!across || !on(y0, top))
                    return true; // the other three sides: drawn with the first
                x0 = 10.0f, x1 = 117.0f, y0 = top, y1 = bottom + 1.0f - 0.72f; // radarSliver
            }
            else if (prim.tme && prim.fst && ctx.tex0.tbp0 == 0x3E40u && std::fabs(x0 - 525.0f) < 2.0f && std::fabs(x1 - 627.0f) < 2.0f && y1 - y0 > 40.0f && y1 - y0 < 52.0f)
                ;
            else if (prim.tme && prim.fst && ctx.tex0.tbp0 == 0x1A40u && std::fabs(x0 - 160.0f) < 2.0f && std::fabs(x1 - 479.0f) < 3.0f && y1 - y0 > 140.0f && ps2xPauseShown())
                map = true;
            else
                return false;

            m_framing = true;
            if (prim.type == GS_PRIM_SPRITE)
            {
                Draw(batch, texture);
                x0 = std::ceil(x0), x1 = std::ceil(x1), y0 = std::ceil(y0), y1 = std::ceil(y1); // where Draw put its edges
            }
            GSPrimitiveBatch part = batch;
            part.vertexCount = 3;
            part.state.prim.type = GS_PRIM_TRIANGLE; // sprites are snapped to the PS2's pixels
            part.state.prim.tme = part.state.prim.fge = part.state.prim.iip = false;
            part.state.prim.abe = part.state.prim.fst = true;
            part.state.context.alpha = 0x48u; // added
            part.state.context.test = 0x30000u; // whatever the depth
            part.state.context.zbuf.zmask = 1;
            part.state.context.scissor.x0 = 0, part.state.context.scissor.x1 = 639;
            part.state.context.scissor.y0 = 0, part.state.context.scissor.y1 = 223;
            // All in pixels of the target; Draw brings them back (hudMap for the two at the nearest depth, the map is stretched with the view).
            float s = m_sx, off = 0.0f;
            const float sy = static_cast<float>(m_scaleY);
            if (!map && m_sx > static_cast<float>(m_scale) + 0.01f)
                hudMap(x0, x1, s, off);
            const float l = std::round(x0 * s + off), r = std::round(x1 * s + off), t = std::round(y0 * sy), b = std::round(y1 * sy);
            const auto bar = [&](float ax, float ay, float bx, float by) {
                for (int half = 0; half < 2; ++half)
                {
                    for (int i = 0; i < 3; ++i)
                    {
                        GSVertex &v = part.vertices[i];
                        v = v0;
                        const int corner = half + i; // 0 1 2 and 1 2 3
                        v.x = ofx + (((corner & 1) ? bx : ax) - 0.5f - off) / s, v.y = ofy + (((corner & 2) ? by : ay) - 0.5f) / sy;
                        v.r = m_hudColour[0], v.g = m_hudColour[1], v.b = m_hudColour[2], v.a = 0x80;
                    }
                    Draw(part, texture);
                }
            };
            const float thin = std::max(1.0f, std::round(0.36f * sy)), thick = std::max(2.0f, std::round(0.75f * sy)), arm = std::round((map ? 9.0f : 4.5f) * sy);
            bar(l + arm, t - thin, r - arm, t);
            bar(l + arm, b, r - arm, b + thin);
            bar(l - thin, t + arm, l, b - arm);
            bar(r, t + arm, r + thin, b - arm);
            for (const bool low : {false, true})
            {
                const float ya = low ? b : t - thick, yb = low ? b + thick : t, za = low ? b - arm : t, zb = low ? b : t + arm;
                bar(l - thick, ya, l + arm, yb);
                bar(r - arm, ya, r + thick, yb);
                bar(l - thick, za, l, zb);
                bar(r, za, r + thick, zb);
            }
            m_framing = false;
            return true;
        }
        static bool ps2xPauseShown()
        {
            const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            return now - g_ps2xPauseLiveMs.load(std::memory_order_relaxed) < 400 && !g_ps2xPausePage.load(std::memory_order_relaxed);
        }

        // The radar (centerPanelPut 0x12F230: x 10 to 116, 49 lines): the lower line of its frame fills the last of the console's lines there. Here it is thinner,
        // and a strip of the dark panel showed below it: that much is cut off.
        template <typename Context>
        LONG radarSliver(const Context &ctx) const
        {
            const auto &c = ctx.scissor;
            return c.x0 == 10u && c.x1 == 116u && c.y1 == c.y0 + 48u && ctx.frame.fbw == 10u ? static_cast<LONG>(std::lround(0.72f * m_scaleY)) : 0;
        }

        // PS2X_HITCH_LOG: draws to each buffer so far, and at the time each buffer was last shown. A capture of a
        // buffer nothing was drawn to since it was last shown puts the same picture on screen again (judder).
        std::unordered_map<uint32_t, uint64_t> m_drawsTo, m_drawsToAtShow; // only with PS2X_HITCH_LOG: see Capture
        void noteDraw(uint32_t fbp)
        {
            static const bool hitchLog = std::getenv("PS2X_HITCH_LOG") != nullptr;
            if (hitchLog)
                ++m_drawsTo[fbp];
        }
        // ---- Clouds (gs_hw_clouds.inl) ----
        struct ColorTarget;
        struct DepthTarget;
        // The camera this picture was drawn with. The game steps on while the GPU draws, so it is found again from the ground: of the
        // last steps' cameras, the one that puts the ground's corners where they were drawn. Past the edge of the map the game repeats
        // its tiles in other places and none fits: then it is the newest.
        void placeCamera()
        {
            // Until enough ground is in sight to work it out: the game draws the land with one depth, all else as if at 0.98 of its distance. The missions that start on a carrier
            // (1, 11, 20) have the second only. With the first there, our jets sank into the deck all through the film before the take-off, which shows no ground.
            if (m_mission != m_zMission)
            {
                m_zMission = m_mission;
                const bool carrier = m_mission == 1 || m_mission == 11 || m_mission == 20;
                m_zBase = m_other.zBase = carrier ? -670.9 : -657.5;
                m_zScale = m_other.zScale = carrier ? 1.65005e7 : 1.6170e7;
            }
            // Only sky in sight: one step after the picture before, as every picture is; if that one is gone, as many steps ago as last time.
            // The camera is looked for again within a picture: m_placedFrame keeps that from counting twice.
            if (!m_window && m_placedFrame != m_frame)
            {
                m_placedFrame = m_frame;
                m_stepBefore = m_stepShown;
                // PS2X_TEST_LATE=<step>: from that step on the count runs one behind, as after a picture the game shows twice.
                static const uint64_t late = std::getenv("PS2X_TEST_LATE") ? std::strtoull(std::getenv("PS2X_TEST_LATE"), nullptr, 10) : 0u;
                static bool made = false;
                if (late != 0u && !made && m_stepBefore >= late)
                    m_stepBefore -= 1u, made = true;
            }
            for (int k = 0; !m_window && m_stepBefore != 0u && k < 6; ++k)
                if (ps2xCamera(k).step == m_stepBefore + 1u)
                    m_cameraSteps = k;
            // The game's own list says which step it was begun in (GSDrawState::viewStep); the picture shows the camera of two steps later: so in
            // 3690 of 3694 pictures of missions 2 and 3, else one off for a few. The count bridges those, the mark puts a wrong count right.
            // Where there is no ground to fit (missions 4 and 12: land made of models) this alone finds the camera.
            if (!m_window && m_viewMark == 2u && m_marked != m_frame)
            {
                m_marked = m_frame;
                for (int k = 0; k < 6; ++k)
                    if (const uint64_t step = ps2xCamera(k).step; static_cast<uint8_t>(step) == static_cast<uint8_t>(m_viewStep + 2u))
                    {
                        const uint64_t counted = ps2xCamera(m_cameraSteps).step;
                        const bool near_ = counted == step || counted + 1u == step || counted == step + 1u;
                        m_apartFor = counted == step ? 0 : m_apartFor + 1;
                        if (!near_ || m_apartFor > 3)
                            m_cameraSteps = k, m_apartFor = 0;
                        break;
                    }
            }
            for (int k = 0; !m_window && m_cornerFit && m_cornerFrame == m_frame && k < 6; ++k)
                if (ps2xCamera(k).step == m_cornerStep)
                    m_cameraSteps = k; // landCorner knows
            m_camera = ps2xCamera(m_cameraSteps, m_window);
            if (!m_window)
                m_stepShown = m_camera.step;
            // Little ground in sight (looking up at a tall thing close by): the right camera fits to a twentieth of a pixel, so that one
            // corner tells it from the others.
            const bool few = m_points.size() < 25u;
            std::vector<GroundPoint> &points = few ? m_pointsFew : m_points;
            if (few)
            {
                points = m_points;
                points.insert(points.end(), m_pointsMore.begin(), m_pointsMore.end());
            }
            if (!m_window)
                m_pointsUsed = static_cast<int>(points.size()), m_fitted = false;
            if (m_blind)
                return;
            if (points.empty())
                return;
            // Where a corner is, seen from camera c, in c's axes. False: drawn somewhere else
            // altogether.
            const auto seenFrom = [](const Ps2xCamera &c, const GroundPoint &g, float (&e)[3]) {
                const float at[3] = {g.sx / (c.viewX * g.q), g.sy / (c.viewY * g.q), 1.0f / g.q};
                // Past the map's edge the land goes on as in a mirror, with the same heights: a corner at 0.75 is seen at -0.75 too, one at 39.12 at 40.88.
                // Taken for wrong ones, those corners left nothing to find the camera by near the border: it was only counted, and one step off
                // all of ours floated whenever the view tipped.
                float tile[2] = {g.x, g.y};
                for (int k = 0; k < 2; ++k)
                {
                    const float drawn = ((k ? -1.0f : 1.0f) * (c.place[k * 2] + c.axes[0][k * 2] * at[0] + c.axes[1][k * 2] * at[1] + c.axes[2][k * 2] * at[2]) - c.mapAt[k]) / 512.0f;
                    if (drawn < 0.5f && std::fabs(drawn + tile[k]) < std::fabs(drawn - tile[k]))
                        tile[k] = -tile[k];
                    else if (drawn > 39.5f && std::fabs(drawn - 80.0f + tile[k]) < std::fabs(drawn - tile[k]))
                        tile[k] = 80.0f - tile[k];
                }
                float p[3] = {tile[0] * 512.0f + c.mapAt[0] - c.place[0], -g.up - c.place[1], -(tile[1] * 512.0f + c.mapAt[1]) - c.place[2]};
                for (int k = 0; k < 3; k += 2)
                {
                    const float drawn = c.axes[0][k] * at[0] + c.axes[1][k] * at[1] + c.axes[2][k] * at[2];
                    if (std::fabs(drawn - p[k]) > 1500.0f)
                        return false;
                }
                for (int a = 0; a < 3; ++a)
                    e[a] = c.axes[a][0] * p[0] + c.axes[a][1] * p[1] + c.axes[a][2] * p[2];
                return true;
            };
            std::vector<float> &apart = m_apart;
            const auto middle = [&](const Ps2xCamera &c, float half = 0.0f) { // the middle error, in the PS2's pixels
                apart.clear();
                for (const GroundPoint &g : points)
                {
                    float e[3];
                    if (!seenFrom(c, g, e))
                        continue;
                    apart.push_back(e[2] > 1.0f ? std::hypot(e[0] / e[2] * c.viewX - g.sx, e[1] / e[2] * c.viewY - g.sy + half) + std::fabs(e[2] * g.q - 1.0f) * 300.0f : 1000.0f);
                }
                if (apart.size() < (few ? (points.size() + 1u) / 2u : 25u))
                    return 1e9f;
                std::nth_element(apart.begin(), apart.begin() + apart.size() / 2, apart.end());
                return apart[apart.size() / 2];
            };
            float best = 1e9f;
            int bestSteps = 0;
            for (int k = 0; k < 6; ++k)
            {
                const Ps2xCamera c = ps2xCamera(k, m_window);
                const float off = c.known ? middle(c) : 1e9f;
                if (!m_window)
                    m_fits[k] = std::min(off, 999.0f);
                if (off < best)
                {
                    best = off;
                    bestSteps = k;
                }
            }
            if (best >= (few ? 0.5f : 1.5f))
                return; // none fits (land repeated past the map's edge): as counted above
            if (!m_window)
                m_fitted = true;
            m_cameraOff = best;
            m_cameraSteps = bestSteps;
            m_camera = ps2xCamera(m_cameraSteps, m_window);
            if (!m_window)
                m_stepShown = m_camera.step;
            if (static const bool each = std::getenv("PS2X_ROCK_LOG") != nullptr; each && !m_window)
            {
                // How well the cameras of the last steps fit, now and with the half line counted.
                float fit[2][3];
                for (int k = 0; k < 6; ++k)
                    fit[k / 3][k % 3] = middle(ps2xCamera(k % 3), k / 3 ? m_pointHalf : 0.0f);
                std::fprintf(stderr, "[fit] %llu half %.1f steps %d now %.3f %.3f %.3f before %.3f %.3f %.3f\n", (unsigned long long)m_frame, m_pointHalf, m_cameraSteps, fit[0][0], fit[0][1], fit[0][2],
                             fit[1][0], fit[1][1], fit[1][2]);
            }
            double sq = 0, sz = 0, sqq = 0, sqz = 0;
            for (const GroundPoint &g : m_points)
            {
                sq += g.q;
                sz += g.z;
                sqq += static_cast<double>(g.q) * g.q;
                sqz += g.q * g.z;
            }
            const double n = static_cast<double>(m_points.size()), d = n * sqq - sq * sq;
            if (!few && d > n * n * 1e-10)
            {
                m_zScale = (n * sqz - sq * sz) / d;
                m_zBase = (sz - m_zScale * sq) / n;
            }
            static const bool log = std::getenv("PS2X_CAM_TEST") != nullptr;
            if (log && m_frame % 30u == 0u)
                std::fprintf(stderr, "[cam%s] picture %llu, %zu points, %d steps ago, %.2f pixels off, eye %.0f %.0f %.0f\n", m_window ? " window" : "", (unsigned long long)m_frame, m_points.size(), m_cameraSteps, best, m_camera.place[0],
                             m_camera.place[1], m_camera.place[2]);
        }

        struct CloudCode
        {
            ID3DBlob *code[7] = {};
            uint32_t msaa = 0;
            void release()
            {
                for (ID3DBlob *&b : code)
                    hwRelease(b);
            }
        };
        struct CloudsMade
        {
            std::vector<uint8_t> body, noise;
            std::vector<uint32_t> folds;
            CloudCode code;
        };
        // Takes a while: done in the background, see cloudsReady.
        static CloudCode compileClouds(uint32_t msaa)
        {
            CloudCode made;
            made.msaa = msaa;
            const D3D_SHADER_MACRO many[] = {{"MANY", "1"}, {nullptr, nullptr}};
            const char *entry[7] = {"vsMain", "psMarch", "psBlend", "psPut", "psPutNear", "psSky", "psVapour"};
            std::string whole = withCloudShape(kCloudShader);
            const std::string mark = "// VAPOUR\n";
            whole.replace(whole.find(mark), mark.size(), kVapourShader);
            for (int k = 0; k < 7; ++k)
            {
                ID3DBlob *errors = nullptr;
                if (FAILED(cachedD3DCompile(whole.c_str(), whole.size(), "gs_hw_clouds.hlsl", msaa > 1u ? many : nullptr, nullptr, entry[k], k == 0 ? "vs_5_0" : "ps_5_0",
                                      D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &made.code[k], &errors)))
                    std::fprintf(stderr, "[hw] clouds off, shader compile failed: %s\n", errors ? static_cast<const char *>(errors->GetBufferPointer()) : "");
                hwRelease(errors);
            }
            return made;
        }

        ID3D11ShaderResourceView *madeVolume(const void *texels, uint32_t size, uint32_t tall, uint32_t bytes, DXGI_FORMAT format)
        {
            D3D11_TEXTURE3D_DESC td{};
            td.Width = td.Depth = size;
            td.Height = tall;
            td.Format = format;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            ID3D11Texture3D *tex = nullptr;
            ID3D11ShaderResourceView *view = nullptr;
            if (SUCCEEDED(m_dev->CreateTexture3D(&td, nullptr, &tex)) && SUCCEEDED(m_dev->CreateShaderResourceView(tex, nullptr, &view)))
            {
                m_ctx->UpdateSubresource(tex, 0, nullptr, texels, size * bytes, size * tall * bytes);
                m_ctx->GenerateMips(view);
            }
            hwRelease(tex);
            return view;
        }

        // The mission's kind of clouds, made anew when the last one's was another.
        void bodyReady()
        {
            const int kind = static_cast<int>(m_look.clouds[0]);
            if (m_bodyMade.valid() && m_bodyMade.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                const std::vector<uint8_t> made = m_bodyMade.get();
                if (m_bodyNext == kind)
                {
                    flush();
                    m_key = BatchKey{};
                    hwRelease(m_cloudBody);
                    m_cloudBody = madeVolume(made.data(), kCloudWide, kCloudTall, 1u, DXGI_FORMAT_R8_UNORM);
                    m_bodyKind = kind;
                }
            }
            if (m_cloudBody && !m_bodyMade.valid() && m_bodyKind != kind)
            {
                m_bodyNext = kind;
                m_bodyMade = std::async(std::launch::async, makeCloudBodies, kind);
            }
        }
        bool cloudsReady()
        {
            if (m_cloudBody && m_cloudNoise)
                return true;
            if (m_cloudsFailed)
                return false;
            if (!m_cloudsMade.valid())
                m_cloudsMade = std::async(std::launch::async, [msaa = m_msaa] { return CloudsMade{makeCloudBodies(0), makeCloudNoise(), makeCloudFolds(), compileClouds(msaa)}; });
            if (m_cloudsMade.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return false;
            const CloudsMade made = m_cloudsMade.get();
            m_cloudCode = made.code;
            m_cloudBody = madeVolume(made.body.data(), kCloudWide, kCloudTall, 1u, DXGI_FORMAT_R8_UNORM);
            m_cloudNoise = madeVolume(made.noise.data(), kCloudNoise, kCloudNoise, 1u, DXGI_FORMAT_R8_UNORM);
            m_cloudFolds = madeVolume(made.folds.data(), kCloudFolds, kCloudFolds, 4u, DXGI_FORMAT_R8G8B8A8_UNORM);
            m_cloudsFailed = !m_cloudBody || !m_cloudNoise || !m_cloudFolds;
            return !m_cloudsFailed;
        }

        // Shaders and the smaller pictures the clouds are drawn in: 0 the new clouds, 1 their distances, 2 evened out.
        bool cloudTargets(const ColorTarget &ct)
        {
            if (m_cloudsFailed)
                return false;
            if (!m_cloudPs[0] || m_cloudMsaa != m_msaa)
            {
                hwRelease(m_cloudVs);
                for (ID3D11PixelShader *&s : m_cloudPs)
                    hwRelease(s);
                m_cloudMsaa = m_msaa;
                if (m_cloudCode.msaa != m_msaa) // the setting was changed since they were made
                {
                    m_cloudCode.release();
                    m_cloudCode = compileClouds(m_msaa);
                }
                ID3DBlob *const *code = m_cloudCode.code;
                bool ok = code[0] && SUCCEEDED(m_dev->CreateVertexShader(code[0]->GetBufferPointer(), code[0]->GetBufferSize(), nullptr, &m_cloudVs));
                for (int k = 0; k < 6; ++k)
                    ok = ok && code[k + 1] && SUCCEEDED(m_dev->CreatePixelShader(code[k + 1]->GetBufferPointer(), code[k + 1]->GetBufferSize(), nullptr, &m_cloudPs[k]));
                if (!m_cloudCb)
                {
                    D3D11_BUFFER_DESC bd{};
                    bd.ByteWidth = sizeof(CloudParams);
                    bd.Usage = D3D11_USAGE_DYNAMIC;
                    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                    m_dev->CreateBuffer(&bd, nullptr, &m_cloudCb);
                    D3D11_BLEND_DESC b{};
                    b.RenderTarget[0].BlendEnable = TRUE;
                    b.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
                    b.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_ALPHA; // what is seen through the clouds
                    b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
                    b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
                    b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
                    b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
                    m_dev->CreateBlendState(&b, &m_cloudBlend);
                }
                if (!ok || !m_cloudCb || !m_cloudBlend)
                {
                    m_cloudsFailed = true;
                    return false;
                }
            }
            // Over the view only: the game's two picture buffers can be of different height, and the clouds would be sharp in one
            // and stretched in the other.
            uint32_t w = std::clamp(static_cast<uint32_t>(320.0f * m_sx), 1u, 1280u), h = std::clamp(112u * m_scaleY, 1u, 720u);
            if (m_window)
            {
                w = static_cast<uint32_t>(kWindowW / 2u * m_sx);
                h = kWindowH / 2u * m_scaleY;
            }
            if (w == m_cloudW && h == m_cloudH)
                return true;
            for (int k = 0; k < 3; ++k)
            {
                hwRelease(m_cloudSrv[k]);
                hwRelease(m_cloudRtv[k]);
                hwRelease(m_cloudTex[k]);
                D3D11_TEXTURE2D_DESC td{};
                td.Width = w;
                td.Height = h;
                td.MipLevels = td.ArraySize = 1;
                td.Format = k != 1 ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R32G32B32A32_FLOAT;
                td.SampleDesc.Count = 1;
                td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &m_cloudTex[k])) || FAILED(m_dev->CreateRenderTargetView(m_cloudTex[k], nullptr, &m_cloudRtv[k])) ||
                    FAILED(m_dev->CreateShaderResourceView(m_cloudTex[k], nullptr, &m_cloudSrv[k])))
                {
                    m_cloudsFailed = true;
                    return false;
                }
            }
            std::fprintf(stderr, "[clouds] %ux%u for a picture of %ux%u\n", w, h, ct.w, ct.h);
            m_cloudW = w;
            m_cloudH = h;
            return true;
        }

        // Dust devils: here and there on the map one rises, wanders with the wind for a minute or two and falls. The nearest eight.
        void devils(CloudParams &p) const
        {
            constexpr float kCell = 2600.0f;
            struct Devil
            {
                float away, at[4], look[4];
            };
            std::vector<Devil> all;
            const int cx = static_cast<int>(std::floor(p.eye[0] / kCell)), cz = static_cast<int>(std::floor(p.eye[2] / kCell));
            for (int j = cz - 3; m_life > 0.0f && m_look.devils[0] > 0.0f && !m_heights.empty() && j <= cz + 3; ++j)
                for (int i = cx - 3; i <= cx + 3; ++i)
                {
                    const uint32_t h = cloudHash(i, j, 7, 1 << 12, 90u);
                    const double life = 80.0 + (h & 63u), round = (m_lifeTime + (h >> 6 & 127u)) / life;
                    const uint32_t g = cloudHash(i, j, static_cast<int>(round), 1 << 12, 91u);
                    const float age = static_cast<float>(round - std::floor(round));
                    if (g % 5u > 1u) // two in five places at any time
                        continue;
                    const float x = (i + 0.15f + 0.7f * (g >> 4 & 255u) / 255.0f) * kCell + (age - 0.5f) * 500.0f, z = (j + 0.15f + 0.7f * (g >> 12 & 255u) / 255.0f) * kCell + (age - 0.5f) * 210.0f;
                    const float mx = x / 64.0f, mz = z / 64.0f;
                    if (mx < 1.0f || mz < 1.0f || mx > 318.0f || mz > 318.0f)
                        continue;
                    const size_t c = static_cast<size_t>(mz) * 321u + static_cast<size_t>(mx);
                    const float fx = mx - std::floor(mx), fz = mz - std::floor(mz);
                    const float low = (m_heights[c] * (1 - fx) + m_heights[c + 1] * fx) * (1 - fz) + (m_heights[c + 321] * (1 - fx) + m_heights[c + 322] * fx) * fz;
                    const float strong = std::min({age * 7.0f, (1.0f - age) * 4.0f, 1.0f}), away = std::hypot(x - p.eye[0], z - p.eye[2]);
                    const float thick = strong * strong * (3.0f - 2.0f * strong) * std::clamp((7800.0f - away) / 1500.0f, 0.0f, 1.0f); // comes and goes softly
                    all.push_back({away, {x, low, z, (190.0f + (g >> 20 & 255u) * 1.5f) * (0.6f + 0.4f * strong)}, {thick, (g >> 8 & 1023u) / 1023.0f, 0, 0}});
                }
            std::sort(all.begin(), all.end(), [](const Devil &a, const Devil &b) { return a.away < b.away; });
            for (size_t k = 0; k < std::min<size_t>(all.size(), 8u); ++k)
            {
                if (all.size() > 8u) // the ninth is not drawn: those about as far fade out
                    all[k].look[0] *= std::clamp((all[8].away - all[k].away) / 700.0f, 0.0f, 1.0f);
                std::copy_n(all[k].at, 4, p.devil[k]);
                std::copy_n(all[k].look, 4, p.devilLook[k]);
            }
        }

        // The camera, the sun and the air of the view being drawn.
        void viewParams(CloudParams &p) const
        {
            const Ps2xCamera &c = m_camera;
            float *axes[3] = {p.right, p.down, p.ahead};
            for (int a = 0; a < 3; ++a)
            {
                axes[a][0] = c.axes[a][0];
                axes[a][1] = -c.axes[a][1];
                axes[a][2] = -c.axes[a][2];
            }
            p.right[3] = 1.0f / (c.viewX * m_sx);
            p.down[3] = 1.0f / (c.viewY * m_scaleY);
            p.eye[0] = c.place[0] - c.mapAt[0];
            p.eye[1] = -c.place[1];
            p.eye[2] = -c.place[2] - c.mapAt[1];
            p.eye[3] = 1.0f;
            p.toSun[0] = m_sunWorld[0];
            p.toSun[1] = -m_sunWorld[1];
            p.toSun[2] = -m_sunWorld[2];
            p.middle[0] = (m_window ? m_windowMid[0] : 320.0f) * m_sx + 0.5f;
            p.middle[1] = (m_window ? m_windowMid[1] : 112.0f) * m_scaleY + 0.5f;
            // On the maps of missions 5 (19) and 7 (16) the game draws all but the land at 0.9 of its distance (found with PS2X_DEPTH_LOG),
            // so that the air base and the city always win over the land under them. What we fasten to them has to follow.
            p.middle[3] = m_mission == 5 || m_mission == 19 || m_mission == 7 || m_mission == 16 ? 1.0f / 0.9f : m_mission == 1 || m_mission == 11 || m_mission == 20 ? 1.0f : 1.0f / 0.98f; // see placeCamera
            if (ps2xTestVar("PS2X_TEST_NO_NEARER"))
                p.middle[3] = 1.0f; // to compare: ours at the true distance
            p.z[0] = static_cast<float>(m_zBase);
            p.z[1] = static_cast<float>(m_zScale);
            p.z[2] = 1.0f / 34000.0f + m_haze * kHazePerUnit * 0.12f;
            p.z[3] = m_skyIn * m_sky;
            p.haze[3] = m_haze * kHazePerUnit;
        }

        // ---- Rocks (gs_hw_rocks.inl) ----
        ID3D11Buffer *madeBuffer(const void *data, size_t bytes, UINT use)
        {
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = static_cast<UINT>(bytes);
            bd.Usage = data ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DYNAMIC;
            bd.BindFlags = use;
            bd.CPUAccessFlags = data ? 0u : D3D11_CPU_ACCESS_WRITE;
            D3D11_SUBRESOURCE_DATA from{data, 0, 0};
            ID3D11Buffer *made = nullptr;
            m_dev->CreateBuffer(&bd, data ? &from : nullptr, &made);
            return made;
        }

        bool ownBuildings() const { return g_ps2xHwBuildings.load(std::memory_order_relaxed) && m_photos.srv[0] && m_photos.srv[1]; }
        // A triangle of a building in whose place ours stands (loadGone): not drawn, once ours can be.
        bool leftOut(const GSPrimitiveBatch &batch, bool window)
        {
            if (window)
                exchangeViews();
            const bool out = leftOut(batch);
            if (window)
                exchangeViews();
            return out;
        }
        bool leftOut(const GSPrimitiveBatch &batch)
        {
            const GSDrawState &state = batch.state;
            if (!m_goneWorn[state.context.tex0.tbp0 & 0x3FFFu] || m_gone.empty() || !m_rockCount || m_zScale <= 0.0 || batch.vertexCount < 3u || static_cast<int>(state.prim.type) < 3 || static_cast<int>(state.prim.type) > 5 || !ownBuildings())
                return false;
            GoneView &view = m_goneView[m_window ? 1 : 0];
            if (view.frame != m_frame)
            {
                view.frame = m_frame;
                placeCamera();
                view.known = m_camera.known;
                if (view.known)
                    viewParams(view.at);
            }
            if (!view.known)
                return false;
            const CloudParams &c = view.at;
            float mid[3] = {};
            for (uint32_t k = 0; k < 3u; ++k)
            {
                const GSVertex &v = batch.vertices[k];
                const float d = 1.0f / std::max(v.q, 1e-6f);
                const float sx = ((v.x - state.context.xyoffset.ofx / 16.0f) * m_sx + 0.5f - c.middle[0]) * c.right[3], sy = ((v.y - state.context.xyoffset.ofy / 16.0f) * m_scaleY + 0.5f - c.middle[1]) * c.down[3];
                for (int a = 0; a < 3; ++a)
                    mid[a] += (c.eye[a] + (c.right[a] * sx + c.down[a] * sy + c.ahead[a]) * d) / 3.0f;
            }
            const uint32_t worn = static_cast<uint32_t>(state.context.tex0.tbp0);
            for (const auto &[b, textures] : m_gone)
                if (mid[0] > b[0] && mid[0] < b[1] && mid[2] > b[2] && mid[2] < b[3] && mid[1] > b[4] && mid[1] < b[5] && std::find(textures.begin(), textures.end(), worn) != textures.end())
                {
                    // PS2X_GONE_LOG=1: what lies in those boxes: texture, whether the game lights it, blending, fog.
                    if (static const bool log = std::getenv("PS2X_GONE_LOG") != nullptr; log)
                    {
                        bool lit = false;
                        for (uint32_t k = 0; k < batch.vertexCount; ++k)
                            lit = lit || (batch.vertices[k].r != 0x80u && batch.vertices[k].r != 0x7Fu);
                        static std::map<std::array<uint32_t, 5>, uint32_t> seen;
                        const uint32_t n = ++seen[{static_cast<uint32_t>(m_mission), static_cast<uint32_t>(state.context.tex0.tbp0), lit ? 1u : 0u, state.prim.abe ? 1u : 0u, state.prim.fge ? 1u : 0u}];
                        if (n == 1u || n % 5000u == 0u)
                            std::fprintf(stderr, "[gone] mission %d texture %u lit %d blend %d fog %d n %u at %.0f %.0f %.0f window %d\n", m_mission, static_cast<uint32_t>(state.context.tex0.tbp0), lit ? 1 : 0, state.prim.abe ? 1 : 0, state.prim.fge ? 1 : 0, n, mid[0], mid[1], mid[2], m_window ? 1 : 0);
                    }
                    return true;
                }
            return false;
        }
        // The parked planes' paint, and the shadows on the floor they stand on.
        void skinsReady()
        {
            if (!m_skinsTried && !m_skinsMade.valid())
                m_skinsMade = std::async(std::launch::async, loadSkins, m_dev);
            if (m_skinsMade.valid() && m_skinsMade.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                m_skins = m_skinsMade.get(), m_skinsTried = true;
            if (!m_photosTried && !m_photosMade.valid())
                m_photosMade = std::async(std::launch::async, loadMaterials, m_dev);
            if (m_photosMade.valid() && m_photosMade.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                m_photos = m_photosMade.get(), m_photosTried = true;
            if (m_mission != 0 && m_floorFile != m_mission && !m_floorMade.valid())
            {
                m_floorFile = m_mission;
                m_floorMade = std::async(std::launch::async, loadFloor, m_dev, m_floorFile);
            }
            // The lights of another mission that nobody took (runwayReady() is only asked in 5 and 19): away with them, or a flight that began
            // elsewhere and came here by F10 would keep the game's lamps for good.
            if (m_mission != 0 && m_runwayFile != m_mission && m_runwayMade.valid())
                for (ID3DBlob *b : m_runwayMade.get().code)
                    hwRelease(b);
            if (m_mission != 0 && m_runwayFile != m_mission && !m_runwayMade.valid())
            {
                m_runwayFile = m_mission;
                m_runwayMade = std::async(std::launch::async, loadRunway, m_runwayFile);
            }
            if (m_floorMade.valid() && m_floorMade.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                flush();
                m_key = BatchKey{};
                hwRelease(m_floor.srv);
                m_floor = m_floorMade.get();
            }
        }
        // The lights of the air base (gs_hw_runway.inl), drawn when all solid things are in, before the clouds.
        // False: there are none, and the game's stay.
        bool runwayReady()
        {
            if (m_runwayFile != m_mission)
                return false;
            if (!m_runwayMade.valid())
                return m_runwayCount != 0u;
            if (m_runwayMade.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return false;
            flush();
            m_key = BatchKey{};
            m_runwayCount = 0u;
            hwRelease(m_runwayVb), hwRelease(m_runwayLayout), hwRelease(m_runwayVs), hwRelease(m_runwayPs);
            RunwayMade r = m_runwayMade.get();
            if (!r.lamps.empty())
            {
                m_runwayVb = madeBuffer(r.lamps.data(), r.lamps.size(), D3D11_BIND_VERTEX_BUFFER);
                const D3D11_INPUT_ELEMENT_DESC in[] = {{"PLACE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"SIZE", 0, DXGI_FORMAT_R32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 20, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 24, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
                if (m_runwayVb && SUCCEEDED(m_dev->CreateVertexShader(r.code[0]->GetBufferPointer(), r.code[0]->GetBufferSize(), nullptr, &m_runwayVs)) &&
                    SUCCEEDED(m_dev->CreatePixelShader(r.code[1]->GetBufferPointer(), r.code[1]->GetBufferSize(), nullptr, &m_runwayPs)) &&
                    SUCCEEDED(m_dev->CreateInputLayout(in, 4, r.code[0]->GetBufferPointer(), r.code[0]->GetBufferSize(), &m_runwayLayout)))
                    m_runwayCount = static_cast<uint32_t>(r.lamps.size() / kLamp);
                std::fprintf(stderr, "[runway] %u lights%s\n", static_cast<uint32_t>(r.lamps.size() / kLamp), m_runwayCount ? "" : ": could not be made");
            }
            for (ID3DBlob *&b : r.code)
                hwRelease(b);
            return m_runwayCount != 0u;
        }
        bool drawRunway(ColorTarget *ct, DepthTarget *dt)
        {
            if (!m_rocks || !dt || !dt->dsv || !runwayReady() || !detailReady() || !m_cloudCb || !m_cloudBlend)
                return false;
            placeCamera();
            if (!m_camera.known)
                return true;
            flush();
            m_key = BatchKey{};
            CloudParams p{};
            viewParams(p);
            p.little[0] = static_cast<float>(ct->w);
            p.little[1] = static_cast<float>(ct->h);
            // The least size of a lamp: 1.9 points of the picture, or of one 1080 lines high if that is coarser.
            p.haze[2] = 1.9f * std::max({p.right[3], p.down[3], (m_window ? kWindowH : 224u) / m_camera.viewY / 1080.0f});
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_cloudCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return true;
            std::memcpy(m.pData, &p, sizeof(p));
            m_ctx->Unmap(m_cloudCb, 0);
            const UINT stride = static_cast<UINT>(kLamp), zero = 0u;
            m_ctx->IASetVertexBuffers(0, 1, &m_runwayVb, &stride, &zero);
            m_ctx->IASetInputLayout(m_runwayLayout);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_runwayVs, nullptr, 0);
            m_ctx->PSSetShader(m_runwayPs, nullptr, 0);
            m_ctx->VSSetConstantBuffers(0, 1, &m_cloudCb);
            m_ctx->PSSetConstantBuffers(0, 1, &m_cloudCb);
            m_ctx->RSSetState(m_rs);
            m_ctx->OMSetDepthStencilState(m_ds[4], 0); // GEQUAL, writes nothing
            const float none[4] = {};
            m_ctx->OMSetBlendState(m_cloudBlend, none, 0xFFFFFFFFu);
            const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(ct->w), static_cast<float>(ct->h), 0.0f, 1.0f};
            const D3D11_RECT all{0, 0, static_cast<LONG>((m_window ? kWindowW : 640u) * m_sx), static_cast<LONG>((m_window ? kWindowH : 224u) * m_scaleY)};
            m_ctx->RSSetViewports(1, &vp);
            m_ctx->RSSetScissorRects(1, &all);
            m_ctx->OMSetRenderTargets(1, &ct->rtv, dt->dsv);
            m_ctx->DrawInstanced(6, m_runwayCount, 0, 0);
            ct->dirty = true;
            m_vuBound = false;
            m_vuLastCt = nullptr;
            m_vuLastDt = nullptr;
            return true;
        }

        // The ground of the air base lies in three sheets a hand's breadth apart, drawn from the lowest up: the grass, the taxiways and the apron, the
        // runways. The game's corners stand on sixteenths of its coarse pixels: from high up that shifts a sheet's depth by more than what lies
        // between them, and stripes of the lower ones came through, others in every picture. The two lower ones are sunk by as much as that error can be.
        // Returned: how far, in stored depth.
        float floorSink(const GSPrimitiveBatch &batch, uint32_t tbp, bool window)
        {
            const GSDrawState &state = batch.state;
            static const bool off = std::getenv("PS2X_NO_SHEETS") != nullptr; // to compare
            FloorSheets &f = m_sheets[window ? 1 : 0];
            if (off || state.prim.fst || !state.prim.tme || static_cast<int>(state.prim.type) < 3 || static_cast<int>(state.prim.type) > 5 || batch.vertexCount < 3u)
                return 0.0f;
            const uint32_t test = static_cast<uint32_t>(state.context.test & 0x7FFFFu);
            if (f.frame != m_frame)
                f = FloorSheets{m_frame, 0, 0u, 0.0f};
            if (test == 0x5310Du && state.prim.abe)
            {
                if (!window && m_sheetTbp != tbp && m_zScale > 0.0 && floorReady())
                {
                    // Which texture is the grass: the one with triangles hundreds of metres long.
                    CloudParams c{};
                    viewParams(c);
                    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                    for (uint32_t k = 0; k < 3u; ++k)
                    {
                        const GSVertex &v = batch.vertices[k];
                        const float d = 1.0f / std::max(v.q, 1e-6f);
                        const float sx = ((v.x - state.context.xyoffset.ofx / 16.0f) * m_sx + 0.5f - c.middle[0]) * c.right[3], sy = ((v.y - state.context.xyoffset.ofy / 16.0f) * m_scaleY + 0.5f - c.middle[1]) * c.down[3];
                        for (int a = 0; a < 3; ++a)
                        {
                            const float at = c.eye[a] + (c.right[a] * sx + c.down[a] * sy + c.ahead[a]) * d;
                            lo[a] = std::min(lo[a], at), hi[a] = std::max(hi[a], at);
                        }
                    }
                    if (std::max(hi[0] - lo[0], hi[2] - lo[2]) > 600.0f && lo[0] > 8000.0f && hi[0] < 12000.0f && lo[2] > 6500.0f && hi[2] < 12000.0f && hi[1] - lo[1] < 40.0f)
                        m_sheetTbp = tbp;
                }
                if (tbp != m_sheetTbp)
                    return 0.0f;
                if (f.sheet == 0)
                {
                    const Ps2xCamera cam = ps2xCamera(window ? m_other.steps : m_cameraSteps, window);
                    const double scale = window ? m_other.zScale : m_zScale;
                    const float up = std::max(-cam.place[1] - 19.0f, 15.0f); // the camera over the ground
                    // 1 / distance changes by 1 / up for each unit of slope: that times two sixteenths of a pixel; and two of the depth's whole steps.
                    f.sink = cam.known && cam.viewY > 0.0f ? static_cast<float>((scale / 0.9 * (2.0 / 16.0) / cam.viewY / up + 2.0) / 4294967296.0) : 0.0f;
                    f.sheet = 1;
                }
                return f.sheet == 1 ? f.sink * 2.0f : 0.0f;
            }
            if (f.sheet == 1 && !state.prim.abe) // the first run after it: taxiways and apron
                f.sheet = 2, f.tbp = tbp;
            if (f.sheet == 2 && f.tbp != tbp)
                f.sheet = 3;
            return f.sheet == 2 ? f.sink : 0.0f;
        }

        // Where the floor's picture lies, for the land, which is drawn before this picture's camera is known (and needs none).
        bool floorPlace()
        {
            if (m_floorFile != m_mission || m_floorMade.valid())
                return false;
            if (m_floorFrame == m_frame && m_floorKnown)
                return true;
            if (m_floorPlaced == m_frame)
                return true;
            if (!m_floorCb)
                m_floorCb = madeBuffer(nullptr, 7u * 16u, D3D11_BIND_CONSTANT_BUFFER);
            D3D11_MAPPED_SUBRESOURCE m{};
            if (!m_floorCb || FAILED(m_ctx->Map(m_floorCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return false;
            float all[7][4] = {};
            std::copy_n(m_floor.at, 4, all[5]);
            all[6][0] = m_floor.height, all[6][1] = ownBuildings() ? 1.0f : 0.0f;
            std::memcpy(m.pData, all, sizeof(all));
            m_ctx->Unmap(m_floorCb, 0);
            m_ctx->PSSetConstantBuffers(4, 1, &m_floorCb);
            m_ctx->PSSetShaderResources(11, 1, &m_floor.srv);
            m_ctx->PSSetShaderResources(13, 1, &m_photos.srv[0]);
            m_floorPlaced = m_frame;
            return true;
        }

        // The camera for floorShadow: once a picture.
        bool floorReady()
        {
            if (m_floorFile != m_mission || m_floorMade.valid())
                return false;
            if (m_floorFrame == m_frame)
                return m_floorKnown;
            m_floorFrame = m_frame;
            m_floorKnown = false;
            if (!m_floorCb)
                m_floorCb = madeBuffer(nullptr, 7u * 16u, D3D11_BIND_CONSTANT_BUFFER);
            placeCamera();
            D3D11_MAPPED_SUBRESOURCE m{};
            if (!m_floorCb || !m_camera.known || FAILED(m_ctx->Map(m_floorCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return false;
            CloudParams p{};
            viewParams(p);
            float all[7][4] = {};
            std::copy_n(p.right, 4, all[0]), std::copy_n(p.down, 4, all[1]), std::copy_n(p.ahead, 4, all[2]), std::copy_n(p.eye, 4, all[3]), std::copy_n(p.middle, 4, all[4]);
            std::copy_n(m_floor.at, 4, all[5]);
            all[6][0] = m_floor.height, all[6][1] = ownBuildings() ? 1.0f : 0.0f;
            std::memcpy(m.pData, all, sizeof(all));
            m_ctx->Unmap(m_floorCb, 0);
            m_ctx->PSSetConstantBuffers(4, 1, &m_floorCb);
            m_ctx->PSSetShaderResources(11, 1, &m_floor.srv);
            m_ctx->PSSetShaderResources(13, 1, &m_photos.srv[0]);
            m_floorKnown = true;
            return true;
        }

        bool rocksReady()
        {
            skinsReady();
            const int wanted = m_look.things[0] > 0.0f ? static_cast<int>(m_look.things[0]) : m_mission ? m_mission : 2; // before the first flight: mission 2's, the largest
            if (m_rockFile != wanted && !m_rocksMade.valid())
            {
                if (m_rockFile != 0)
                {
                    flush();
                    m_key = BatchKey{};
                    ps2xSetRockHeights(nullptr);
                    m_rockCount = 0u;
                    m_gone.clear(), m_goneWorn.assign(m_goneWorn.size(), 0u);
                    hwRelease(m_rockVb), hwRelease(m_rockIb), hwRelease(m_rockAt), hwRelease(m_rockArea), hwRelease(m_rockShade);
                    hwRelease(m_rockVs), hwRelease(m_rockPs), hwRelease(m_rockLayout);
                }
                m_rockFile = wanted;
                m_rocksTried = false;
            }
            if (m_rockCount && m_rockFile == wanted)
                return true;
            if (m_rocksTried)
                return false;
            if (!m_rocksMade.valid())
                m_rocksMade = std::async(std::launch::async, loadRocks, m_dev, m_rockFile);
            if (m_rocksMade.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return false;
            m_rocksTried = true;
            m_rock = m_rocksMade.get();
            RocksMade &r = m_rock;
            if (r.places)
            {
                const uint8_t *d = r.file.data();
                m_rockParts.resize(size_t(r.kinds) * r.levels);
                std::memcpy(m_rockParts.data(), d + r.partsAt, m_rockParts.size() * sizeof(RockPart));
                m_rockPlaces.resize(r.places);
                std::memcpy(m_rockPlaces.data(), d + r.placesAt, r.places * sizeof(RockPlace));
                m_rockVb = madeBuffer(d + r.verticesAt, size_t(r.vertices) * kRockVertex, D3D11_BIND_VERTEX_BUFFER);
                m_rockIb = madeBuffer(d + r.indicesAt, size_t(r.indices) * 2u, D3D11_BIND_INDEX_BUFFER);
                m_rockAt = madeBuffer(nullptr, r.places * sizeof(RockPlace) * 2u, D3D11_BIND_VERTEX_BUFFER); // two shapes of each at most
                const float area[4] = {r.area[0] / 512.0f, r.area[1] / 512.0f, 512.0f / r.area[2], m_mission == 12 ? 2.8f : 1.0f}; // the storm's light is dim: a fainter ring is not seen, and the rocks seem to float
                std::copy_n(area, 4, m_rockAreaIs);
                m_rockArea = madeBuffer(area, sizeof(area), D3D11_BIND_CONSTANT_BUFFER);
                m_rockShade = std::exchange(r.shadeSrv, nullptr);
                const D3D11_INPUT_ELEMENT_DESC in[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                       {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_SNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                       {"COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                       {"PLACE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"TURN", 0, DXGI_FORMAT_R32G32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"FADE", 0, DXGI_FORMAT_R32_FLOAT, 1, 24, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 28, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
                if (SUCCEEDED(m_dev->CreateVertexShader(r.code[0]->GetBufferPointer(), r.code[0]->GetBufferSize(), nullptr, &m_rockVs)) &&
                    SUCCEEDED(m_dev->CreatePixelShader(r.code[1]->GetBufferPointer(), r.code[1]->GetBufferSize(), nullptr, &m_rockPs)) &&
                    SUCCEEDED(m_dev->CreateInputLayout(in, 7, r.code[0]->GetBufferPointer(), r.code[0]->GetBufferSize(), &m_rockLayout)) && m_rockVb && m_rockIb && m_rockAt && m_rockArea && m_rockShade)
                {
                    m_rockCount = r.places;
                    m_gone = loadGone(m_rockFile);
                    m_goneWorn.assign(m_goneWorn.size(), 0u);
                    for (const auto &box : m_gone)
                        for (const uint32_t t : box.textures)
                            m_goneWorn[t & 0x3FFFu] = 1u;
                    ps2xSetRockHeights(std::move(r.heights));
                }
                std::fprintf(stderr, "[rocks] %u of %u kinds%s\n", r.places, r.kinds, m_rockCount ? "" : ": could not be made");
            }
            hwRelease(r.shadeSrv); // when there are no places
            for (ID3DBlob *&b : r.code)
                hwRelease(b);
            r.file = {};
            return m_rockCount != 0u;
        }

        // ---- Detailed targets (gs_hw_models.inl) ----
        bool modelsReady()
        {
            if (m_modelLayout)
                return true;
            if (m_modelsTried)
                return false;
            if (!m_modelsMade.valid())
                m_modelsMade = std::async(std::launch::async, loadModels);
            if (m_modelsMade.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return false;
            m_modelsTried = true;
            m_model = m_modelsMade.get();
            ModelsMade &r = m_model;
            if (r.pieces)
            {
                const uint8_t *d = r.file.data();
                m_modelParts.resize(size_t(r.pieces) * r.levels);
                std::memcpy(m_modelParts.data(), d + r.partsAt, m_modelParts.size() * sizeof(RockPart));
                std::vector<uint8_t> corners(d + r.verticesAt, d + r.verticesAt + size_t(r.vertices) * 20u), order(d + r.indicesAt, d + r.indicesAt + size_t(r.indices) * 4u);
                if (r.fits)
                {
                    const uint8_t *e = r.fitFile.data();
                    corners.insert(corners.end(), e + r.fitVerticesAt, e + r.fitVerticesAt + size_t(r.fitVertices) * 20u);
                    order.insert(order.end(), e + r.fitIndicesAt, e + r.fitIndicesAt + size_t(r.fitIndices) * 4u);
                    std::vector<RockPart> more(size_t(r.fits) * r.levels);
                    std::memcpy(more.data(), e + r.fitPartsAt, more.size() * sizeof(RockPart));
                    for (RockPart &part : more)
                        part.firstIndex += r.indices, part.firstVertex += r.vertices;
                    m_modelParts.insert(m_modelParts.end(), more.begin(), more.end());
                    r.pieces += r.fits;
                    r.fitFile = {};
                }
                m_modelVb = madeBuffer(corners.data(), corners.size(), D3D11_BIND_VERTEX_BUFFER);
                m_modelIb = madeBuffer(order.data(), order.size(), D3D11_BIND_INDEX_BUFFER);
                m_modelAt = madeBuffer(nullptr, kModelMost * sizeof(ModelAt), D3D11_BIND_VERTEX_BUFFER);
                float fixed[13][4] = {}; // cbuffer Model
                std::memcpy(fixed, r.dish, sizeof(r.dish));
                for (uint32_t k = 0; k < r.yards; ++k)
                    fixed[6u + k][0] = r.yard[k][0] + r.yard[k][4], fixed[6u + k][1] = r.yard[k][2] + r.yard[k][5], fixed[6u + k][2] = 1.0f / r.yard[k][6], fixed[6u + k][3] = 1.0f;
                m_modelDish = madeBuffer(fixed, sizeof(fixed), D3D11_BIND_CONSTANT_BUFFER);
                const D3D11_INPUT_ELEMENT_DESC in[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                       {"NORMAL", 0, DXGI_FORMAT_R8G8B8A8_SNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                       {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                                       {"ROW", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"ROW", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"ROW", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
                                                       {"LOOK", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1}};
                if (m_modelVb && m_modelIb && m_modelAt && m_modelDish && SUCCEEDED(m_dev->CreateVertexShader(r.code[0]->GetBufferPointer(), r.code[0]->GetBufferSize(), nullptr, &m_modelVs)) &&
                    SUCCEEDED(m_dev->CreatePixelShader(r.code[1]->GetBufferPointer(), r.code[1]->GetBufferSize(), nullptr, &m_modelPs)))
                    m_dev->CreateInputLayout(in, 7, r.code[0]->GetBufferPointer(), r.code[0]->GetBufferSize(), &m_modelLayout);
                if (m_modelLayout)
                    ps2xSetFittings(r.fitTo);
                std::fprintf(stderr, "[models] radar dishes and bases: %u pieces, %u corners; on other targets %u parts, %u corners%s\n", r.pieces - r.fits, r.vertices, r.fits, r.fitVertices, m_modelLayout ? "" : ": could not be made");
            }
            if (m_modelLayout && r.yards && r.yardShade)
            {
                // Every size of the picture down to one point, so that it does not flicker from far.
                std::vector<std::vector<uint8_t>> sizes;
                const size_t bytes = size_t(r.yardShade) * r.yardShade * 2u;
                for (uint32_t yard = 0; yard < r.yards; ++yard)
                {
                sizes.emplace_back(r.file.begin() + r.yardShadeAt + yard * bytes, r.file.begin() + r.yardShadeAt + (yard + 1u) * bytes);
                for (uint32_t side = r.yardShade; side > 1u; side /= 2u)
                {
                    const std::vector<uint8_t> &big = sizes.back();
                    const uint32_t half = side / 2u;
                    std::vector<uint8_t> less(size_t(half) * half * 2u);
                    for (uint32_t y = 0; y < half; ++y)
                        for (uint32_t x = 0; x < half; ++x)
                            for (uint32_t c = 0; c < 2u; ++c)
                            {
                                const auto of = [&](uint32_t dx, uint32_t dy) { return uint32_t(big[((size_t(y) * 2u + dy) * side + x * 2u + dx) * 2u + c]); };
                                less[(size_t(y) * half + x) * 2u + c] = static_cast<uint8_t>((of(0, 0) + of(1, 0) + of(0, 1) + of(1, 1) + 2u) / 4u);
                            }
                    sizes.push_back(std::move(less));
                }
                }
                const size_t levels = sizes.size() / r.yards;
                std::vector<D3D11_SUBRESOURCE_DATA> data;
                for (size_t k = 0; k < sizes.size(); ++k)
                    data.push_back({sizes[k].data(), std::max(r.yardShade >> (k % levels), 1u) * 2u, 0u});
                D3D11_TEXTURE2D_DESC td{};
                td.Width = td.Height = r.yardShade;
                td.MipLevels = static_cast<UINT>(levels);
                td.ArraySize = r.yards;
                td.Format = DXGI_FORMAT_R8G8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_IMMUTABLE;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                ID3D11Texture2D *t = nullptr;
                if (SUCCEEDED(m_dev->CreateTexture2D(&td, data.data(), &t)))
                {
                    D3D11_SHADER_RESOURCE_VIEW_DESC vd{};
                    vd.Format = td.Format;
                    vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY; // also when there is only one
                    vd.Texture2DArray.MipLevels = td.MipLevels;
                    vd.Texture2DArray.ArraySize = td.ArraySize;
                    m_dev->CreateShaderResourceView(t, &vd, &m_yardShade);
                }
                hwRelease(t);
                if (m_yardShade)
                    ps2xSetYardHeights(r.yardTops);
            }
            for (ID3DBlob *&b : r.code)
                hwRelease(b);
            r.file = {};
            return m_modelLayout != nullptr;
        }
        // Right after the ground, like the rocks. Whatever the game put on its list in the step this picture belongs to.
        void drawModels(ColorTarget *ct, DepthTarget *dt)
        {
            if (!g_ps2xHwBuildings.load(std::memory_order_relaxed) || !dt || !dt->dsv || !modelsReady() || !detailReady() || !m_landSrv || !m_cloudCb || !m_cloudBlend)
                return;
            // PS2X_TEST_BLIND=<n>: every n-th picture the targets find no fitting camera and take the counted one; -n: the one a step before it.
            static const int blind = std::getenv("PS2X_TEST_BLIND") ? std::atoi(std::getenv("PS2X_TEST_BLIND")) : 0;
            m_blind = blind != 0 && !m_window && m_frame % static_cast<uint64_t>(std::abs(blind)) == 0u;
            placeCamera();
            if (m_blind && blind < 0)
                m_camera = ps2xCamera(++m_cameraSteps);
            m_blind = false;
            if (!m_camera.known)
                return;
            if (!m_window)
                m_modelsStep = m_camera.step, m_modelsFitted = m_fitted, m_modelsPoints = m_pointsUsed, std::copy(m_fits, m_fits + 4, m_modelsFits);
            ps2xModelsShown();
            std::vector<Ps2xModel> all = ps2xModels(m_cameraSteps);
            // PS2X_PIECE_LOG=<object, or 0 for all>: which of its pieces the game sent for this picture, how many fly, and where the first stands.
            if (static const char *const who = std::getenv("PS2X_PIECE_LOG"); who != nullptr)
            {
                static const int wanted = std::atoi(who);
                for (int object = wanted ? wanted : kYardObject; object < (wanted ? wanted + 1 : kYardObject + 7); ++object)
                {
                unsigned long long mask = 0;
                int flying = 0;
                float sum = 0.0f;
                for (const Ps2xModel &m : all)
                    if (m.object == object)
                    {
                        mask |= 1ull << (m.piece & 63);
                        for (const auto &row : m.at)
                            sum += std::fabs(row[0]) + std::fabs(row[1]) + std::fabs(row[2]);
                    }
                    else
                        flying += m.object < 0;
                if (wanted || mask != 0)
                    std::fprintf(stderr, "[pieces] %llu mask %llx flying %d sum %.2f object %d\n", (unsigned long long)m_frame, mask, flying, sum, object);
                }
            }
            bool bowl[7] = {}; // is the dish of each base whole
            for (const Ps2xModel &m : all)
                if ((m.piece == 15 || m.piece == static_cast<int>(kPs2xBigPiece) + 18) && m.object >= kYardObject && m.object < kYardObject + 7)
                    bowl[m.object - kYardObject] = true;
            for (const auto &[who, d] : m_dishes)
                if (who >= kYardObject && who < kYardObject + 7 && d[3] > 0.0f)
                    bowl[who - kYardObject] = true;
            for (uint32_t k = 0; yardShown() && k < m_model.yards; ++k) // they stand there by themselves, seen or not by the game
            {
                const float *const at = m_model.yard[k];
                Ps2xModel y{};
                y.object = kYardObject + static_cast<int>(k);
                y.piece = static_cast<int>(kYardPiece + k);
                y.at[0][0] = y.at[1][1] = y.at[2][2] = 1.0f;
                y.at[3][0] = at[0] + m_camera.mapAt[0], y.at[3][1] = -at[1], y.at[3][2] = -at[2] - m_camera.mapAt[1];
                y.bright = 1.0f;
                all.push_back(y);
            }
            static const bool each = std::getenv("PS2X_ROCK_LOG") != nullptr;
            if (each && m_frame % 60u == 0u)
                std::fprintf(stderr, "[models] picture %llu: steps %d, pieces in the last steps %zu %zu %zu, one at %.1f %.1f %.1f\n", (unsigned long long)m_frame, m_cameraSteps, ps2xModels(0).size(), ps2xModels(1).size(), ps2xModels(2).size(),
                             all.empty() ? 0.0f : all[0].at[3][0], all.empty() ? 0.0f : all[0].at[3][1], all.empty() ? 0.0f : all[0].at[3][2]);
            if (all.empty())
                return;
            CloudParams p{};
            viewParams(p);
            // Finer shapes while they differ by about a pixel: see kFiner in drawRocks. The levels differ by 0.35 and 1.1 m.
            struct Put
            {
                uint32_t part;
                ModelAt at;
            };
            std::vector<Put> puts;
            const float dots = m_camera.viewX * m_sx;
            for (const Ps2xModel &m : all)
            {
                if (m.piece < 0 || static_cast<uint32_t>(m.piece) >= m_model.pieces)
                    continue;
                // The file's axes are the object's with y and z turned round; the map's likewise.
                ModelAt a{};
                constexpr float kTurn[3] = {1.0f, -1.0f, -1.0f};
                const float corner[3] = {-m_camera.mapAt[0], 0.0f, -m_camera.mapAt[1]};
                for (int r = 0; r < 3; ++r)
                {
                    for (int c = 0; c < 3; ++c)
                        a.rows[r][c] = kTurn[r] * m.at[c][r] * kTurn[c];
                    a.rows[r][3] = kTurn[r] * m.at[3][r] + corner[r];
                }
                a.look[1] = m.bright;
                if (m.piece >= static_cast<int>(kPs2xFitPiece))
                {
                    // Fastened to one of the game's own targets: rails and the like first, from farther less and less.
                    const std::array<float, 4> &round = m_model.fitRound[m.piece - kPs2xFitPiece];
                    float off = 0.0f;
                    for (int r = 0; r < 3; ++r)
                    {
                        const float e = a.rows[r][0] * round[0] + a.rows[r][1] * round[1] + a.rows[r][2] * round[2] + a.rows[r][3] - p.eye[r];
                        off += e * e;
                    }
                    const float dense = dots / std::max(std::sqrt(off) - round[3] * 0.6f, 1.0f); // pixels of a metre
                    constexpr float kFrom[3] = {5.0f, 1.3f, 0.12f};
                    a.look[3] = -2.0f;
                    float left = 1.0f; // the finer ones cover so much already
                    for (uint32_t level = 0; level < 3u && left > 0.0f; ++level)
                    {
                        const float in = std::clamp((dense / kFrom[level] - 0.85f) / 0.3f, 0.0f, 1.0f);
                        const uint32_t part = static_cast<uint32_t>(m.piece) * m_model.levels + level;
                        if (in <= 0.0f)
                            continue;
                        if (m_modelParts[part].indices != 0u && puts.size() < kModelMost)
                        {
                            a.look[0] = left < 1.0f ? -(1.0f - left) : in;
                            puts.push_back({part, a});
                        }
                        left = in >= 1.0f ? 0.0f : 1.0f - in;
                    }
                    continue;
                }
                const bool tank = m.piece >= static_cast<int>(kPs2xTankPiece);
                const bool yard = !tank && m.piece >= static_cast<int>(kYardPiece);
                const int part_ = m.piece - static_cast<int>(kPs2xBigPiece); // of the big dish
                const bool big = yard ? m.piece - static_cast<int>(kYardPiece) < 3 : !tank && part_ >= 0;
                const bool under = !yard && big && m.object >= kYardObject && (part_ == 10 || part_ == 11 || part_ == 12 || part_ == 14 || part_ == 15); // stands below the bowl
                a.look[2] = tank ? 100.0f : yard ? 100.0f + m_model.yard[m.piece - kYardPiece][3] : big ? -1.0f : 0.0f;
                a.look[3] = tank ? -1.0f : (yard && bowl[m.piece - kYardPiece]) || (under && bowl[m.object - kYardObject]) ? (big ? 2.0f : 1.0f) : 0.0f;
                constexpr float kTankMid[3] = {0.0f, 6.0f, 0.0f}; // of the turret, times 0.6
                const float *mid = tank ? kTankMid : m_model.dish + (big ? 12 : 0);
                float away = 0.0f;
                for (int r = 0; r < 3; ++r)
                {
                    const float e = a.rows[r][0] * mid[0] + a.rows[r][1] * mid[1] * 0.6f + a.rows[r][2] * mid[2] + a.rows[r][3] - p.eye[r];
                    away += e * e;
                }
                const float pixels = dots / std::max(std::sqrt(away), 1.0f); // of a metre
                if (yard && pixels < 0.35f) // some 5 km: comes in slowly, hardly a pixel high
                {
                    if (const float in = (pixels - 0.22f) / 0.13f; in > 0.0f && m_modelParts[m.piece * m_model.levels + 2u].indices && puts.size() < kModelMost)
                    {
                        a.look[0] = in;
                        puts.push_back({m.piece * m_model.levels + 2u, a});
                    }
                    continue;
                }
                const float kFiner[2] = {tank ? 2.6f : 1.0f, tank ? 9.0f : 3.2f}; // the tank's levels differ by 0.1 and 0.35 m
                uint32_t level = 2u;
                float finer = 0.0f;
                for (int step = 0; step < 2; ++step)
                    if (const float in = (pixels / kFiner[step] - 0.85f) / 0.3f; in > 0.0f)
                    {
                        level = 2u - step;
                        finer = std::min(in, 1.0f);
                    }
                const auto add = [&](uint32_t shape, float fade) {
                    const uint32_t part = static_cast<uint32_t>(m.piece) * m_model.levels + shape;
                    if (m_modelParts[part].indices == 0u || puts.size() >= kModelMost)
                        return;
                    a.look[0] = fade;
                    puts.push_back({part, a});
                };
                if (finer <= 0.0f || finer >= 1.0f)
                    add(finer > 0.0f ? level - 1u : level, 1.0f);
                else
                {
                    add(level - 1u, finer);
                    add(level, -finer);
                }
            }
            if (puts.empty())
                return;
            m_modelsPut = puts.size();
            std::stable_sort(puts.begin(), puts.end(), [](const Put &a, const Put &b) { return a.part < b.part; });
            flush();
            m_key = BatchKey{};
            bindDetail();
            p.little[0] = static_cast<float>(ct->w);
            p.little[1] = static_cast<float>(ct->h);
            p.little[2] = m_light;
            p.little[3] = m_cloudBody && m_cloudNoise && m_cloudAmount > 0.0f ? m_clouds : 0.0f;
            for (int k = 0; k < 3; ++k)
                p.wind[k] = m_drift[k];
            p.wind[3] = m_cloudAmount;
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_cloudCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return;
            std::memcpy(m.pData, &p, sizeof(p));
            m_ctx->Unmap(m_cloudCb, 0);
            if (FAILED(m_ctx->Map(m_modelAt, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return;
            for (size_t k = 0; k < puts.size(); ++k)
                static_cast<ModelAt *>(m.pData)[k] = puts[k].at;
            m_ctx->Unmap(m_modelAt, 0);
            ID3D11Buffer *const vb[2] = {m_modelVb, m_modelAt};
            const UINT strides[2] = {20u, sizeof(ModelAt)}, offsets[2] = {0u, 0u};
            m_ctx->IASetVertexBuffers(0, 2, vb, strides, offsets);
            m_ctx->IASetIndexBuffer(m_modelIb, DXGI_FORMAT_R32_UINT, 0);
            m_ctx->IASetInputLayout(m_modelLayout);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_modelVs, nullptr, 0);
            m_ctx->PSSetShader(m_modelPs, nullptr, 0);
            ID3D11Buffer *const constants[2] = {m_cloudCb, m_modelDish};
            ID3D11Buffer *before = nullptr;
            m_ctx->PSGetConstantBuffers(1, 1, &before);
            m_ctx->VSSetConstantBuffers(0, 1, constants);
            m_ctx->PSSetConstantBuffers(0, 2, constants);
            m_ctx->RSSetState(m_rs);
            m_ctx->OMSetDepthStencilState(m_ds[5], 0); // GEQUAL, writes
            const float none[4] = {};
            m_ctx->OMSetBlendState(m_cloudBlend, none, 0xFFFFFFFFu);
            const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(ct->w), static_cast<float>(ct->h), 0.0f, 1.0f};
            const D3D11_RECT whole{0, 0, static_cast<LONG>(640.0f * m_sx), static_cast<LONG>(224.0f * m_scaleY)};
            m_ctx->RSSetViewports(1, &vp);
            m_ctx->RSSetScissorRects(1, &whole);
            ID3D11ShaderResourceView *in[7] = {};
            m_ctx->PSSetShaderResources(0, 7, in);
            in[0] = m_detailSrv, in[1] = m_cloudBody, in[2] = m_cloudNoise, in[3] = m_landSrv, in[4] = m_yardShade, in[5] = m_skins;
            m_ctx->PSSetShaderResources(0, 6, in);
            ID3D11SamplerState *const samplers[2] = {m_detailSmp, m_landSmp};
            m_ctx->PSSetSamplers(0, 2, samplers);
            m_ctx->OMSetRenderTargets(1, &ct->rtv, dt->dsv);
            for (size_t k = 0; k < puts.size();)
            {
                size_t end = k;
                while (end < puts.size() && puts[end].part == puts[k].part)
                    ++end;
                const RockPart &part = m_modelParts[puts[k].part];
                m_ctx->DrawIndexedInstanced(part.indices, static_cast<UINT>(end - k), part.firstIndex, static_cast<INT>(part.firstVertex), static_cast<UINT>(k));
                k = end;
            }
            std::fill_n(in, 7, nullptr);
            m_ctx->PSSetShaderResources(0, 7, in);
            m_detailOn = false;
            m_ctx->PSSetConstantBuffers(1, 1, &before);
            hwRelease(before);
            ID3D11Buffer *const noVb = nullptr;
            const UINT zero = 0u;
            m_ctx->IASetVertexBuffers(1, 1, &noVb, &zero, &zero);
            ct->dirty = true;
            m_vuBound = false;
            m_vuLastCt = nullptr;
            m_vuLastDt = nullptr;
        }

        void drawRocks(ColorTarget *ct, DepthTarget *dt)
        {
            if (!m_window)
            {
                m_rocksDrawn = true;
                drawModels(ct, dt);
            }
            // cloudTargets made what is shared: the constants and the blend state that leaves alpha alone.
            if (!m_rocks || !dt || !dt->dsv || !rocksReady() || !detailReady() || !m_landSrv || !m_cloudCb || !m_cloudBlend)
                return;
            placeCamera();
            if (!m_camera.known)
                return;
            CloudParams p{};
            viewParams(p);
            // What is in sight, nearest shapes in most detail, sorted by shape.
            std::vector<RockSeen> &order = m_rockOrder;
            order.clear();
            const float sideX = (m_window ? kWindowW : 640u) * 0.5f / m_camera.viewX, sideY = (m_window ? kWindowH : 224u) * 0.5f / m_camera.viewY;
            const float lean = std::hypot(1.0f, std::max(sideX, sideY)), dots = m_camera.viewX * m_sx * 2.0f;
            float farEnd = 9300.0f; // where the game's fog has closed: nothing may vanish before
            while (farEnd > 7800.0f && m_look.fog[static_cast<int>(farEnd / 300.0f) - 1] <= 0.004f)
                farEnd -= 300.0f;
            if (m_window) // the game's land ends 3000 m away there: what stands farther off would hang over its edge
                farEnd = std::min(farEnd, 2700.0f);
            for (uint32_t k = 0; k < m_rockCount; ++k)
            {
                const RockPlace &r = m_rockPlaces[k];
                if (m_window && m_look.water[0] >= 0.0f && (r.tint >> 24) < 254u) // windowClouds()
                    continue;
                if (m_window && (r.tint >> 24) == 1u) // roofs and masts on the game's own buildings, which it leaves out there: they hung in the air
                    continue;
                if ((r.tint >> 24) == 254u && !ownBuildings()) // ours in place of a building of the game's
                    continue;
                const float e[3] = {r.at[0] - p.eye[0], r.at[1] - p.eye[1], r.at[2] - p.eye[2]}, big = r.at[3] * 1.6f;
                const auto along = [&](const float *a) { return e[0] * a[0] + e[1] * a[1] + e[2] * a[2]; };
                const float ahead = along(p.ahead);
                if (ahead < -big || ahead > farEnd || std::fabs(along(p.right)) > std::max(ahead, 0.0f) * sideX + big * lean || std::fabs(along(p.down)) > std::max(ahead, 0.0f) * sideY + big * lean)
                    continue;
                const float seen = r.at[3] * dots / std::max(std::hypot(e[0], e[1], e[2]), 1.0f); // its width in pixels, the same wherever one looks
                if (seen < 1.5f || r.kind >= m_rock.kinds)
                    continue;
                // A finer shape comes in over a stretch of the way, sample by sample (samplesOf() in the shader).
                // Early, while the two differ by about a pixel (living_skies/tests/levels.py): later the outlines of the rocks ahead crawl
                // as one flies at them. Pixels wide: shape 1 from here on, shape 0.
                constexpr float kFiner[2] = {36.0f, 80.0f};
                uint32_t level = 2u;
                float finer = 0.0f;
                for (int step = 0; step < 2; ++step)
                    if (const float in = (seen / kFiner[step] - 0.85f) / 0.3f; in > 0.0f)
                    {
                        level = 2u - step;
                        finer = std::min(in, 1.0f);
                    }
                const auto add = [&](uint32_t shape, float fade) { order.push_back({r.kind * m_rock.levels + std::min(shape, m_rock.levels - 1u), k, fade}); };
                if (finer <= 0.0f || finer >= 1.0f || level >= m_rock.levels)
                    add(finer > 0.0f ? level - 1u : level, 1.0f);
                else
                {
                    add(level - 1u, finer);
                    add(level, -finer);
                }
            }
            if (order.empty())
                return;
            std::sort(order.begin(), order.end(), [](const RockSeen &a, const RockSeen &b) { return a.shape != b.shape ? a.shape < b.shape : a.place < b.place; });
            flush();
            m_key = BatchKey{};
            bindDetail(); // makes the samplers
            p.little[0] = static_cast<float>(ct->w);
            p.little[1] = static_cast<float>(ct->h);
            p.little[2] = m_light;
            p.little[3] = m_cloudBody && m_cloudNoise && m_cloudAmount > 0.0f ? m_clouds : 0.0f;
            for (int k = 0; k < 3; ++k)
                p.wind[k] = m_drift[k];
            p.wind[3] = m_cloudAmount;
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_cloudCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return;
            std::memcpy(m.pData, &p, sizeof(p));
            m_ctx->Unmap(m_cloudCb, 0);
            if (FAILED(m_ctx->Map(m_rockAt, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return;
            for (size_t k = 0; k < order.size(); ++k)
            {
                RockPlace r = m_rockPlaces[order[k].place];
                std::memcpy(&r.kind, &order[k].fade, sizeof(float));
                static_cast<RockPlace *>(m.pData)[k] = r;
            }
            m_ctx->Unmap(m_rockAt, 0);
            ID3D11Buffer *const vb[2] = {m_rockVb, m_rockAt};
            const UINT strides[2] = {kRockVertex, sizeof(RockPlace)}, offsets[2] = {0u, 0u};
            m_ctx->IASetVertexBuffers(0, 2, vb, strides, offsets);
            m_ctx->IASetIndexBuffer(m_rockIb, DXGI_FORMAT_R16_UINT, 0);
            m_ctx->IASetInputLayout(m_rockLayout);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_rockVs, nullptr, 0);
            m_ctx->PSSetShader(m_rockPs, nullptr, 0);
            m_ctx->VSSetConstantBuffers(0, 1, &m_cloudCb);
            m_ctx->PSSetConstantBuffers(0, 1, &m_cloudCb);
            m_ctx->RSSetState(m_rs);
            m_ctx->OMSetDepthStencilState(m_ds[5], 0); // GEQUAL, writes
            const float none[4] = {};
            m_ctx->OMSetBlendState(m_cloudBlend, none, 0xFFFFFFFFu);
            const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(ct->w), static_cast<float>(ct->h), 0.0f, 1.0f};
            const D3D11_RECT all{0, 0, static_cast<LONG>((m_window ? kWindowW : 640u) * m_sx), static_cast<LONG>((m_window ? kWindowH : 224u) * m_scaleY)};
            m_ctx->RSSetViewports(1, &vp);
            m_ctx->RSSetScissorRects(1, &all);
            ID3D11ShaderResourceView *in[7] = {};
            m_ctx->PSSetShaderResources(0, 7, in);
            in[0] = m_detailSrv, in[1] = m_cloudBody, in[2] = m_cloudNoise, in[3] = m_landSrv, in[4] = m_skins, in[5] = m_photos.srv[0], in[6] = m_photos.srv[1];
            m_ctx->PSSetShaderResources(0, 7, in);
            ID3D11SamplerState *const samplers[2] = {m_detailSmp, m_landSmp};
            m_ctx->PSSetSamplers(0, 2, samplers);
            m_ctx->OMSetRenderTargets(1, &ct->rtv, dt->dsv);
            for (size_t k = 0; k < order.size();)
            {
                size_t end = k;
                while (end < order.size() && order[end].shape == order[k].shape)
                    ++end;
                const RockPart &part = m_rockParts[order[k].shape];
                m_ctx->DrawIndexedInstanced(part.indices, static_cast<UINT>(end - k), part.firstIndex, static_cast<INT>(part.firstVertex), static_cast<UINT>(k));
                k = end;
            }
            std::fill_n(in, 7, nullptr);
            m_ctx->PSSetShaderResources(0, 7, in);
            m_detailOn = false;
            ID3D11Buffer *const noVb = nullptr;
            const UINT zero = 0u;
            m_ctx->IASetVertexBuffers(1, 1, &noVb, &zero, &zero);
            ct->dirty = true;
            m_vuBound = false;
            m_vuLastCt = nullptr;
            m_vuLastDt = nullptr;
            static const bool each = std::getenv("PS2X_ROCK_LOG") != nullptr; // every picture
            if (each && !m_window)
                std::fprintf(stderr, "[rock] %llu n %zu points %zu steps %d off %.3f z %.1f %.6g eye %.2f %.2f %.2f\n", (unsigned long long)m_frame, order.size(), m_points.size(), m_cameraSteps,
                             m_cameraOff, m_zBase, m_zScale, p.eye[0], p.eye[1], p.eye[2]);
            static const bool log = std::getenv("PS2X_CAM_TEST") != nullptr;
            if (log && m_frame % 60u == 0u)
                std::fprintf(stderr, "[rocks%s] %zu in sight, first shape %u, %.2f pixels off\n", m_window ? " window" : "", order.size(), order[0].shape, m_cameraOff);
        }

        // The vapour of the step in this picture (gs_hw_vapour.inl). None: the shader goes past it.
        void bindVapour()
        {
            if (!m_vapourCb)
            {
                D3D11_BUFFER_DESC bd{};
                bd.ByteWidth = sizeof(VapourParams) * Ps2xCamera::kVapours;
                bd.Usage = D3D11_USAGE_DYNAMIC;
                bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                m_dev->CreateBuffer(&bd, nullptr, &m_vapourCb);
                D3D11_TEXTURE2D_DESC td{};
                td.Width = Ps2xVapour::kWide;
                td.Height = Ps2xVapour::kLong;
                td.MipLevels = 1;
                td.ArraySize = Ps2xCamera::kVapours;
                td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
                td.SampleDesc.Count = 1;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &m_vapourTex)))
                    m_dev->CreateShaderResourceView(m_vapourTex, nullptr, &m_vapourSrv);
            }
            if (!m_vapourCb)
                return;
            VapourParams all[Ps2xCamera::kVapours]{};
            for (size_t k = 0; k < std::min(m_camera.vapours.size(), Ps2xCamera::kVapours) && !m_window && m_vapourSrv; ++k)
            {
                VapourParams &q = all[k];
                const Ps2xVapour *const v = m_camera.vapours[k].get();
                std::copy_n(v->side, 3, q.side);
                std::copy_n(v->up, 3, q.up);
                std::copy_n(v->nose, 3, q.nose);
                std::copy_n(v->at, 3, q.at);
                q.side[3] = v->wings, q.up[3] = v->beside, q.nose[3] = v->seconds;
                q.at[3] = m_mission == 5 || m_mission == 19 || m_mission == 7 || m_mission == 16 ? 1.0f / 0.9f : 1.0f / 0.98f; // see viewParams; elsewhere planes are drawn at 0.98 of their distance: 40 cm, as deep as the vapour is
                q.map[0] = v->half, q.map[1] = v->front, q.map[2] = v->back;
                q.body[0] = v->noseTip, q.body[1] = v->noseEnd, q.body[2] = v->bodyHalf, q.body[3] = v->bodyUp;
                m_ctx->UpdateSubresource(m_vapourTex, static_cast<UINT>(k), nullptr, v->plan, Ps2xVapour::kWide * 16u, 0);
            }
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(m_ctx->Map(m_vapourCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
            {
                std::memcpy(m.pData, all, sizeof(all));
                m_ctx->Unmap(m_vapourCb, 0);
            }
            m_ctx->PSSetConstantBuffers(7, 1, &m_vapourCb);
            m_ctx->PSSetShaderResources(20, 1, &m_vapourSrv);
        }

        bool drawClouds(ColorTarget *ct, DepthTarget *dt, bool skyOnly = false, bool vapourOnly = false)
        {
            if (!dt || !dt->srv || !detailReady() || !cloudsReady() || !cloudTargets(*ct))
                return false;
            if (skyOnly)
                m_camera = ps2xCamera(m_cameraSteps, m_window); // the ground is not drawn yet
            else if (!vapourOnly)
                placeCamera();
            if (!m_camera.known)
                return false;
            flush();
            m_key = BatchKey{};
            bindDetail(); // makes the sampler
            CloudParams p{};
            viewParams(p);
            const float wide = (m_window ? kWindowW : 640u) * m_sx, tall = static_cast<float>((m_window ? kWindowH : 224u) * m_scaleY);
            p.middle[2] = 1.0f / wide;
            p.middle[3] = 1.0f / tall;
            static const bool log = std::getenv("PS2X_CAM_TEST") != nullptr;
            if (log && m_frame % 60u < 2u)
                std::fprintf(stderr, "[clouds] into %ux%u, view %.0fx%.0f, depth %.1f + %.1f / metres, empty at %.0f m, sky %.2f\n", ct->w, ct->h, 640.0f * m_sx, 224.0f * m_scaleY, m_zBase, m_zScale, -m_zScale / m_zBase, m_skyIn);
            if (!m_window && !skyOnly && !vapourOnly)
                m_skyIn = std::min(m_skyIn + 1.0f / 60.0f, 1.0f); // no sudden change once it is ready
            p.haze[0] = static_cast<float>(m_lifeTime);
            p.haze[1] = m_life;
            devils(p);
            // The wind blows while the camera moves: not while the game is paused.
            const float moved = std::fabs(p.eye[0] - m_cloudEye[0]) + std::fabs(p.eye[1] - m_cloudEye[1]) + std::fabs(p.eye[2] - m_cloudEye[2]);
            if (moved > 1e-3f && !m_window && !skyOnly && !vapourOnly)
            {
                const double step = m_cloudWind / 60.0;
                m_lifeTime = std::fmod(m_lifeTime + 1.0 / 60.0, 3600.0);
                m_driftExact[0] = std::fmod(m_driftExact[0] + m_look.clouds[2] * step, 32768.0 * 1024.0);
                m_driftExact[1] = std::fmod(m_driftExact[1] + m_look.clouds[3] * step, 32768.0 * 1024.0);
                m_driftExact[2] = std::fmod(m_driftExact[2] + 7.0 * step, 4096.0 * 683.0);
                for (int k = 0; k < 3; ++k)
                    m_drift[k] = static_cast<float>(m_driftExact[k]);
            }
            for (int k = 0; k < 3; ++k)
                p.wind[k] = m_drift[k];
            p.wind[3] = m_cloudAmount;
            p.little[0] = static_cast<float>(m_cloudW);
            p.little[1] = static_cast<float>(m_cloudH);
            p.little[2] = 1.0f / m_cloudW;
            p.little[3] = 1.0f / m_cloudH;
            if (!m_window && !skyOnly)
                std::copy_n(p.eye, 3, m_cloudEye);
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_cloudCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return false;
            std::memcpy(m.pData, &p, sizeof(p));
            m_ctx->Unmap(m_cloudCb, 0);
            if (vapourOnly)
                bindVapour();
            m_ctx->IASetInputLayout(nullptr);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_cloudVs, nullptr, 0);
            m_ctx->PSSetConstantBuffers(0, 1, &m_cloudCb);
            m_ctx->RSSetState(m_rs);
            // The sky lies at the depth of the wiped view and is tested against it: only where nothing has been drawn. Whatever makes it come late
            // (mission 14, landed on the base: after all of the land), it never covers land, buildings or planes.
            const bool behind = skyOnly && dt->dsv;
            m_ctx->OMSetDepthStencilState(m_ds[behind ? 4 : 2], 0);
            ID3D11ShaderResourceView *in[6] = {};
            m_ctx->PSSetSamplers(0, 1, &m_detailSmp); // repeats in all three directions
            for (int pass = skyOnly ? 4 : 0; pass < (skyOnly ? 5 : m_msaa > 1u ? 4 : 3); ++pass)
            {
                const bool little = pass < 2;
                const uint32_t w = little ? m_cloudW : ct->w, h = little ? m_cloudH : ct->h;
                const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
                const D3D11_RECT all{0, 0, m_window && !little ? static_cast<LONG>(wide) : static_cast<LONG>(w), m_window && !little ? static_cast<LONG>(tall) : static_cast<LONG>(h)};
                std::fill_n(in, 6, nullptr);
                m_ctx->PSSetShaderResources(0, 6, in);
                m_ctx->RSSetViewports(1, &vp);
                m_ctx->RSSetScissorRects(1, &all);
                const float none[4] = {};
                m_ctx->OMSetBlendState(little ? nullptr : m_cloudBlend, none, 0xFFFFFFFFu);
                if (pass == 0)
                    m_ctx->OMSetRenderTargets(2, m_cloudRtv, nullptr);
                else
                    m_ctx->OMSetRenderTargets(1, pass == 1 ? &m_cloudRtv[2] : &ct->rtv, behind ? dt->dsv : nullptr);
                in[0] = behind ? nullptr : dt->srv;
                in[1] = m_cloudBody;
                in[2] = m_cloudNoise;
                in[3] = pass == 0 ? nullptr : m_cloudSrv[pass == 1 ? 0 : 2];
                in[4] = pass == 0 ? nullptr : m_cloudSrv[1];
                in[5] = m_cloudFolds;
                m_ctx->PSSetShaderResources(0, 6, in);
                m_ctx->PSSetShader(m_cloudPs[pass == 0 && vapourOnly ? 5 : pass], nullptr, 0);
                m_ctx->Draw(3, 0);
            }
            std::fill_n(in, 6, nullptr);
            m_ctx->PSSetShaderResources(0, 6, in);
            m_detailOn = false;
            ct->dirty = true;
            m_vuBound = false;
            m_vuLastCt = nullptr;
            m_vuLastDt = nullptr;
            return true;
        }

        // The small picture at the bottom right: drawn first, into a buffer of its own, by a camera of its own.
        static constexpr uint32_t kWindowW = 104u, kWindowH = 48u;
        void noteWindow(const GSPrimitiveBatch &batch, ColorTarget *ct)
        {
            const GSContext &ctx = batch.state.context;
            // The game adds a last few things (a plane's flames) after the whole view was begun. They are no new picture: the sky, laid over it
            // once more, hid the plane.
            if (m_windowDone)
                return;
            if (!m_windowCt)
                m_other.points.clear(), m_other.pointsMore.clear(); // its first draw
            if (!m_windowCt)
                m_skyNext[1] = true;
            m_windowCt = ct;
            m_windowZbp = ctx.zbuf.zbp;
            m_windowMid[0] = 2048.0f - ctx.xyoffset.ofx / 16.0f;
            m_windowMid[1] = 2048.0f - ctx.xyoffset.ofy / 16.0f;
        }
        void exchangeViews()
        {
            m_window = !m_window;
            std::swap(m_cameraSteps, m_other.steps);
            std::swap(m_cameraOff, m_other.off);
            std::swap(m_camera, m_other.camera);
            std::swap(m_zBase, m_other.zBase);
            std::swap(m_zScale, m_other.zScale);
            std::swap(m_points, m_other.points);
            std::swap(m_pointsMore, m_other.pointsMore);
            std::swap(m_cloudTex, m_other.tex);
            std::swap(m_cloudRtv, m_other.rtv);
            std::swap(m_cloudSrv, m_other.srv);
            std::swap(m_cloudW, m_other.w);
            std::swap(m_cloudH, m_other.h);
        }
        // Before each draw into the whole view or the window: once the game's sky is in (its depth is wiped after it), ours goes over it.
        void skyBefore(const GSContext &ctx, bool textured, uint32_t z, ColorTarget *ct, bool window)
        {
            bool &next = m_skyNext[window ? 1 : 0];
            // PS2X_SKY_LOG=1: once a second, everything drawn into the view round the moment our sky goes in (the game's sky must be before it, the land after it).
            // The game's sky has no texture and leaves the depth alone (alpha test "never", colour only); the wiping before it writes depth without
            // a test. By its distance it cannot be told: seen from high up its nearest corners are nearer than land far off.
            const uint32_t test = static_cast<uint32_t>(ctx.test);
            const bool never = (test & 0xFu) == 1u && ((test >> 12) & 3u) != 2u, wiping = ((test >> 17) & 3u) == 1u;
            const bool land = !ctx.zbuf.zmask && ((test >> 16) & 1u) != 0u && !never && !wiping;
            if (static const bool log = std::getenv("PS2X_SKY_LOG") != nullptr; log && !window)
            {
                m_skyWrong += !next && !textured && never && m_skyPrim[1] == 0;
            }
            if (static const bool log = std::getenv("PS2X_SKY_LOG") != nullptr; log && !window && m_frame % 60u == 0u)
            {
                // One line for each run of draws of the same kind.
                const uint32_t kind = test | (textured ? 1u << 24 : 0u) | (m_skyPrim[1] ? 1u << 25 : 0u) | (ctx.zbuf.zmask ? 1u << 26 : 0u) | (next ? 1u << 27 : 0u) | (z == 1u ? 1u << 28 : 0u);
                if (kind != m_skyKind)
                {
                    std::fprintf(stderr, "[skylog] %llu %u of kind %x, next z %x\n", (unsigned long long)m_frame, m_skyLogged, m_skyKind, z);
                    m_skyKind = kind, m_skyLogged = 0;
                }
                ++m_skyLogged;
            }
            if (!next || !(textured || land))
                return;
            next = false;
            if (m_firstPicture)
                firstPicture();
            if (m_sky <= 0.0f || m_cloudsFailed || !(detailReady() & cloudsReady()))
                return;
            if (window)
                exchangeViews();
            const bool drawn = drawClouds(ct, depthTarget(ctx.zbuf.zbp, ct->w, ct->h), true);
            if (window)
                windowNote("sky", drawn);
            if (window)
                exchangeViews();
        }
        // PS2X_WINDOW_LOG=1: what became of our sky and clouds in the small picture, and which camera they were drawn with.
        void windowNote(const char *what, bool drawn) const
        {
            if (static const bool log = std::getenv("PS2X_WINDOW_LOG") != nullptr; log)
                std::fprintf(stderr, "[window] %llu %s %d steps %d step %llu known %d zoom %.2f ahead %.3f %.3f %.3f place %.0f %.0f %.0f points %zu z %.1f %.1f\n", (unsigned long long)m_frame, what, drawn ? 1 : 0, m_cameraSteps, (unsigned long long)m_camera.step,
                             m_camera.known ? 1 : 0, m_camera.viewX, m_camera.axes[2][0], m_camera.axes[2][1], m_camera.axes[2][2], m_camera.place[0], m_camera.place[1], m_camera.place[2], m_points.size(), m_zBase, m_zScale);
        }
        void windowClouds()
        {
            ColorTarget *const ct = m_windowCt;
            m_windowCt = nullptr;
            m_windowDone = true;
            if (!ct || m_cloudsFailed || !(detailReady() & cloudsReady()))
                return;
            exchangeViews();
            // No rocks here: the game draws simpler land in the window, without the mountains far off, and they would hang in the air. But where all
            // is open sea (missions 1, 11, 20) nothing can hang: there the drowned houses, ships and platforms belong into it.
            // And the buildings in place of the game's own, with what stands on that floor (drawRocks).
            if (m_look.water[0] < 0.0f || !m_gone.empty())
                drawRocks(ct, depthTarget(m_windowZbp, ct->w, ct->h));
            if (std::exchange(m_runwaySeen, false))
                drawRunway(ct, depthTarget(m_windowZbp, ct->w, ct->h));
            windowNote("clouds", drawClouds(ct, depthTarget(m_windowZbp, ct->w, ct->h)));
            exchangeViews();
        }

        // The canopy of the player's plane. The game draws it with the plane, before its clouds; it leaves no depth, so our clouds covered it wherever the
        // sky was behind it, and the glass seemed gone (looking up at the plane, as in the high-G turn). Now it is laid over them. Only close by: a plane
        // far off may have clouds before it.
        static constexpr float kPaneNear = 100.0f;
        void drawPanes()
        {
            if (m_paneQueue.empty())
                return;
            const auto panes = std::exchange(m_paneQueue, {});
            for (const auto &q : panes)
                Draw(q.first, q.second);
            if (!m_puffQueue.empty() && !m_puffsGoing)
                drawPuffs(); // before the HUD, whose first draw brought us here
        }

        // Called for everything drawn into the whole view in a mission with scenery. The game draws the sky, the ground, planes, its
        // clouds and then the HUD: ours go in before the first of its clouds or, when it has none in sight, before the HUD.
        // True = this is one of the game's clouds and must not be drawn.
        bool clouds(const GSPrimitiveBatch &batch, const GSHwTexture &texture, ColorTarget *ct)
        {
            const GSDrawState &state = batch.state;
            const GSVertex &v = batch.vertices[0];
            const uint32_t z = static_cast<uint32_t>(v.z);
            if (m_windowCt) // it is drawn between the wiping and the rest: finished now
            {
                windowClouds(); // the ground of the whole view, some of it already drawn, keeps its own points: see groundPoint
            }
            if (z == 0u && !state.prim.tme && static_cast<int>(state.prim.type) == 6)
            {
                // PS2X_MODEL_LOG=1: for every picture, whether the detailed targets could be drawn into the one before.
                if (static const bool log = std::getenv("PS2X_MODEL_LOG") != nullptr; log && g_ps2xInFlight.load(std::memory_order_relaxed))
                    std::fprintf(stderr, "[seen] %llu points %zu drawn %d put %zu steps %d off %.2f lists %zu %zu %zu %zu more %zu step %llu glow %d %d own %d used %d fitted %d newest %llu models %llu %d with %d fits %.2f %.2f %.2f %.2f\n", (unsigned long long)m_frame, m_points.size(), m_rocksDrawn ? 1 : 0, m_modelsPut, m_cameraSteps,
                                 std::min(m_cameraOff, 999.0f), ps2xModels(0).size(), ps2xModels(1).size(), ps2xModels(2).size(), ps2xModels(3).size(), m_pointsMore.size(), m_stepShown, m_glows[0], m_glows[1], m_cloudsByOwn ? 1 : 0, m_pointsUsed, m_fitted ? 1 : 0, static_cast<unsigned long long>(ps2xCamera().step), static_cast<unsigned long long>(m_modelsStep), m_modelsFitted ? 1 : 0, m_modelsPoints, m_modelsFits[0], m_modelsFits[1], m_modelsFits[2], m_modelsFits[3]);
                m_modelsPut = 0;
                m_glows[0] = m_glows[1] = 0;
                newPicture(); // the view is wiped
                return false;
            }
            const bool space = state.prim.tme && !state.prim.fst && state.prim.abe;
            const uint32_t blend = static_cast<uint32_t>(state.context.alpha & 0xFFu);
            const bool own = space && ((texture.tbp0 == 0x1ea0u && texture.width == 64u && texture.height == 64u && (blend == 0x44u || blend == 0x48u)) ||
                                       (texture.tbp0 == 0x1a80u && texture.width == 256u && texture.height == 256u && blend == 0x48u));
            // The glass of a plane close by waits until our clouds are in: see drawPanes.
            if (!m_cloudsTried && m_cloudAmount > 0.0f && space && blend == 0x64u && state.prim.fge && (state.context.tex0.tfx & 3u) == 2u && v.q > 1.0f / kPaneNear)
            {
                float scale[2];
                textureView(texture, nullptr, scale, state.linearFilter); // while its texels can still be read
                m_paneQueue.push_back({batch, texture});
                return true;
            }
            // So do fire and smoke: they leave no depth, so the clouds behind them were laid over them. fireSeen hides them behind the clouds in front.
            if (!m_cloudsTried && m_cloudAmount > 0.0f && space && !own && z < 0xFFFFF0u && state.context.zbuf.zmask != 0u && texture.tbp0 != 0x3a40u &&
                (blend == 0x44u || blend == 0x48u || blend == 0x42u))
            {
                float scale[2];
                textureView(texture, nullptr, scale, state.linearFilter);
                m_paneQueue.push_back({batch, texture});
                return true;
            }
            if (!m_cloudsTried && (own || z >= 0xFFFFF0u))
            {
                m_cloudsTried = true;
                m_cloudsByOwn = own;
                static const bool again = std::getenv("PS2X_SKY_AGAIN") != nullptr; // test: the sky comes once more after all of the land
                m_skyNext[0] |= again;
                skyBefore(state.context, true, z, ct, false); // with no ground in sight nothing was drawn since the game's sky: ours would come after the clouds and hide them
                // While they are being made (the flight's first moments) the sky stays clear, rather than changing before one's eyes.
                if (!m_rocksDrawn && (m_points.size() >= 25u || (g_ps2xInFlight.load(std::memory_order_relaxed) && m_cameraOff < 1.5f))) // also with no ground in sight at all
                    drawRocks(ct, depthTarget(state.context.zbuf.zbp, ct->w, ct->h));
                if (m_mission == 5 || m_mission == 19)
                    drawRunway(ct, depthTarget(state.context.zbuf.zbp, ct->w, ct->h));
                drawGiantLamps(ct, state.context.zbuf.zbp);
                const bool made = detailReady() & cloudsReady();
                m_cloudsFresh = made && drawClouds(ct, depthTarget(state.context.zbuf.zbp, ct->w, ct->h));
                const bool drawn = !m_cloudsFailed; // whatever happens, never the game's clouds and ours in turns
                static const bool log = std::getenv("PS2X_CAM_TEST") != nullptr;
                static bool was = false;
                if (log && (drawn != was || !made))
                    std::fprintf(stderr, "[clouds] picture %llu: %s, %zu points, camera %d, %.1f pixels off, %d steps, zoom %.1f %.1f, eye %.0f %.0f %.0f\n", (unsigned long long)m_frame, !made ? "not ready" : drawn ? "ours" : "the game's", m_points.size(), m_camera.known ? 1 : 0, m_cameraOff, m_cameraSteps, m_camera.viewX, m_camera.viewY, m_camera.place[0], m_camera.place[1], m_camera.place[2]);
                was = drawn;
                m_cloudsDrawn = drawn;
                drawPanes();
            }
            // The vapour goes over the plane, and that is drawn after the game's clouds: just before the HUD, which begins with a flat picture
            // (missions 5 and 19 lay a haze without one over the land before the planes come).
            if (z >= 0xFFFFF0u && state.prim.fst && state.prim.tme && !std::exchange(m_vapourTried, true) && m_cloudsFresh && m_camera.known && !m_camera.vapours.empty())
                drawClouds(ct, depthTarget(state.context.zbuf.zbp, ct->w, ct->h), false, true);
            if (space && !own && z < 0xFFFFF0u && texture.tbp0 != 0x3a40u)
                ++m_glows[m_cloudsTried ? 1 : 0]; // fire, smoke: drawn before or after the clouds
            return own && m_cloudsDrawn && m_cloudAmount > 0.0f;
        }

        // PS2X_LAND_LOG=1: squares of land (512 m) in sight that changed between their fine and their rough shape since the picture before, and by how many
        // metres the ground moved there at most. Rough = no corner on the odd lines of the 64 m grid.
        std::map<int, int> m_landShape[2];
        void landLog()
        {
            int fine = 0, rough = 0, changed = 0;
            float most = 0.0f;
            for (const auto &[tile, bits] : m_landShape[0])
            {
                const bool isFine = (bits & 1) != 0;
                ++(isFine ? fine : rough);
                const auto was = m_landShape[1].find(tile);
                if (was == m_landShape[1].end() || ((was->second & 1) != 0) == isFine || (bits >> 1) < 24 || (was->second >> 1) < 24)
                    continue;
                ++changed;
                const int x0 = tile % 40 * 8, y0 = tile / 40 * 8;
                const auto high = [&](int x, int y) { return m_heights[static_cast<size_t>(y) * 321u + static_cast<size_t>(x)]; };
                for (int y = y0; y < y0 + 8; y += 2)
                    for (int x = x0; x < x0 + 8; x += 2)
                        most = std::max({most, std::fabs(high(x + 1, y) - (high(x, y) + high(x + 2, y)) * 0.5f), std::fabs(high(x, y + 1) - (high(x, y) + high(x, y + 2)) * 0.5f)});
            }
            if (fine + rough > 0)
                std::fprintf(stderr, "[landshape] %llu fine %d rough %d changed %d by %.1f m\n", (unsigned long long)m_frame, fine, rough, changed, most);
            m_landShape[1] = std::exchange(m_landShape[0], {});
        }
        void landNote(const GSPrimitiveBatch &batch)
        {
            for (uint32_t k = 0; k < batch.vertexCount; ++k)
            {
                const GSVertex &v = batch.vertices[k];
                if (!(v.q > 0.0f))
                    continue;
                const float x = (m_srvGround[0] + v.s / v.q) * 8.0f, y = (m_srvGround[1] + v.t / v.q) * 8.0f, cx = std::round(x), cy = std::round(y);
                const int tx = static_cast<int>(m_srvGround[0]), ty = static_cast<int>(m_srvGround[1]);
                if (tx < 0 || ty < 0 || tx >= 40 || ty >= 40 || std::fabs(x - cx) > 0.02f || std::fabs(y - cy) > 0.02f)
                    continue;
                int &bits = m_landShape[0][ty * 40 + tx];
                bits = (bits + 2) | (((static_cast<int>(cx) | static_cast<int>(cy)) & 1) != 0 ? 1 : 0);
            }
        }

        // The walking tank (missions 10 and 19) has red lamps on its hull, and below it the eye that is its weak spot: flat red faces of its skin. Each is
        // known by the piece of the picture it wears; a glow as that of the lamps on towers (lampLight, sky 3.3) goes over its middle.
        struct GiantLamp
        {
            float x, y, z, away, half, strong; // in the picture: the middle, depth in the game's numbers, metres, half the glow's height; 0..1
        };
        std::vector<GiantLamp> m_giantLamps;
        void giantLamp(const GSPrimitiveBatch &batch)
        {
            if (batch.vertexCount != 3u)
                return;
            const auto wears = [&](uint32_t k, float u, float v) { const GSVertex &p = batch.vertices[k]; return std::fabs(p.s - u * p.q) < 0.0012f * p.q && std::fabs(p.t - v * p.q) < 0.0024f * p.q; };
            // One triangle of each: of a lamp's six the one with these corners (some lamps are cut along the other diagonal), of the eye's lens the one between these.
            constexpr float face[3][3][2] = {{{0.69893f, 0.7123f}, {0.69893f, 0.6418f}, {0.68135f, 0.7123f}}, {{0.69893f, 0.7123f}, {0.69893f, 0.6418f}, {0.68135f, 0.6418f}}, {{0.8328f, 0.8925f}, {0.8104f, 0.7867f}, {0.8554f, 0.7867f}}};
            for (int kind = 0; kind < 3; ++kind)
            {
                const bool eye = kind == 2;
                const int across = kind == 0 ? 1 : 0; // the diagonal goes from here to the third corner
                int at[3] = {-1, -1, -1};
                for (int c = 0; c < 3; ++c)
                    for (uint32_t k = 0; k < 3u && at[c] < 0; ++k)
                        if (batch.vertices[k].q > 0.0f && wears(k, face[kind][c][0], face[kind][c][1]))
                            at[c] = static_cast<int>(k);
                if (at[0] < 0 || at[1] < 0 || at[2] < 0)
                    continue;
                float p[3][3];
                for (int c = 0; c < 3; ++c)
                {
                    const GSVertex &v = batch.vertices[at[c]];
                    p[c][0] = (v.x - 2048.0f) / m_viewX / v.q, p[c][1] = (v.y - 2048.0f) / m_viewY / v.q, p[c][2] = 1.0f / v.q;
                }
                float mid[3], a[3], b[3];
                for (int j = 0; j < 3; ++j)
                    mid[j] = eye ? p[0][j] : (p[across][j] + p[2][j]) * 0.5f, a[j] = p[1][j] - p[0][j], b[j] = p[2][j] - p[0][j];
                float strong = 1.0f, half = 13.0f;
                if (!eye)
                {
                    const float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
                    const float along = (n[0] * mid[0] + n[1] * mid[1] + n[2] * mid[2]) / std::max(std::sqrt((n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) * (mid[0] * mid[0] + mid[1] * mid[1] + mid[2] * mid[2])), 1e-9f);
                    strong = std::clamp(along / 0.35f, 0.0f, 1.0f); // from the side it fades, from behind there is none
                    half = std::hypot(p[2][0] - p[across][0], p[2][1] - p[across][1], p[2][2] - p[across][2]) * 0.27f * 8.0f; // eight times the red disc
                }
                if (strong <= 0.0f || mid[2] < 1.0f)
                    return;
                const GSContext &ctx = batch.state.context;
                const uint32_t ofy = m_scaleY > m_scale ? (ctx.xyoffset.ofy & ~15u) : ctx.xyoffset.ofy;
                const GSVertex &v = batch.vertices[at[0]];
                const double pull = std::min(eye ? std::max(7.0, mid[2] * 0.01) : std::max(1.5, mid[2] * 0.006), mid[2] * 0.5); // nearer, or its own housing would cut it
                m_giantLamps.push_back({(mid[0] / mid[2] * m_viewX + 2048.0f - ctx.xyoffset.ofx / 16.0f) * m_sx + 0.5f, (mid[1] / mid[2] * m_viewY + 2048.0f - ofy / 16.0f) * m_scaleY + 0.5f,
                                        static_cast<float>(m_zBase + (static_cast<double>(v.z) - m_zBase) / static_cast<double>(v.q) / (mid[2] - pull)), mid[2], half / mid[2] * m_viewY * m_scaleY, strong});
                return;
            }
        }
        void drawGiantLamps(ColorTarget *ct, uint32_t zbp)
        {
            if (m_giantLamps.empty())
                return;
            const std::vector<GiantLamp> lamps = std::exchange(m_giantLamps, {});
            // PS2X_LAMP_LOG=1: the walking tank's lamps, once a second.
            if (static const bool log = std::getenv("PS2X_LAMP_LOG") != nullptr; log && m_frame % 60u == 0u)
                for (const GiantLamp &l : lamps)
                    std::fprintf(stderr, "[giant lamp] at %.0f,%.0f z %.0f away %.0f half %.1f strong %.2f\n", l.x, l.y, l.z, l.away, l.half, l.strong);
            m_same.valid = false;
            flush();
            m_key = BatchKey{};
            m_key.ct = ct;
            m_key.dt = depthTarget(zbp, ct->w, ct->h);
            m_key.ds = 4u; // GEQUAL, writes nothing
            m_key.sc = scaledRect(0, 0, 640, 224, *ct);
            m_key.blend = kBlendAdd | (D3D11_COLOR_WRITE_ENABLE_ALL << 8);
            m_key.ps.sky[0] = 3.3f;
            for (const GiantLamp &l : lamps)
            {
                const float least = 224.0f * m_scaleY / 1080.0f * 7.0f, high = std::max(l.half, least), wide = high * (m_viewX * m_sx) / (m_viewY * m_scaleY);
                const float weak = std::clamp(0.35f + 0.65f * l.half / high, 0.0f, 1.0f) * l.strong, z = l.z * static_cast<float>(1.0 / 4294967296.0);
                const uint32_t c = 0x0C18FFu | static_cast<uint32_t>(weak * 255.0f) << 24u; // red
                const HwVertex p00{l.x - wide, l.y - high, z, c, -1, -1, 1, l.away}, p10{l.x + wide, l.y - high, z, c, 1, -1, 1, l.away}, p01{l.x - wide, l.y + high, z, c, -1, 1, 1, l.away}, p11{l.x + wide, l.y + high, z, c, 1, 1, 1, l.away};
                for (int twice = 0; twice < 2; ++twice) // the haze of light round it is faint
                    m_pending.insert(m_pending.end(), {p00, p10, p01, p10, p11, p01});
            }
            flush();
            m_key = BatchKey{};
        }

        // A corner of the ground just looked up by textureView(), for placeCamera().
        // Mission 12: a triangle of the floor of the trench in a launch tower's base: all of it lower than anything else of the base but its edge, which slopes up.
        bool trenchFloor(const GSPrimitiveBatch &batch, bool window) const
        {
            static const bool asWas = std::getenv("PS2X_NO_SHEETS") != nullptr;
            if (batch.vertices[0].a != 64u || asWas)
                return false;
            const Ps2xCamera c = window ? ps2xCamera(m_other.steps, true) : m_camera;
            if (!c.known || !(c.viewX > 0.0f) || !(c.viewY > 0.0f))
                return false;
            const auto &ctx = batch.state.context;
            const float middle = 2048.0f + (window ? 0.0f : 112.0f - (2048.0f - ctx.xyoffset.ofy / 16.0f));
            for (uint32_t k = 0; k < 3u; ++k)
            {
                const GSVertex &v = batch.vertices[k];
                if (!(v.q > 0.0f) || -(c.place[1] + (c.axes[0][1] * (v.x - 2048.0f) / c.viewX + c.axes[1][1] * (v.y - middle) / c.viewY + c.axes[2][1]) / v.q) > 1.4f)
                    return false;
            }
            return true;
        }
        void darken(size_t first)
        {
            for (size_t k = first; k < m_pending.size(); ++k)
            {
                uint32_t &c = m_pending[k].rgba;
                c = (c & 0xFF000000u) | ((c & 0xFFu) * 45u / 100u) | (((c >> 8u & 0xFFu) * 45u / 100u) << 8u) | (((c >> 16u & 0xFFu) * 45u / 100u) << 16u);
            }
        }
        // Missions 4 and 12: their land is drawn as buildings are, no texture tells a corner's place, and which camera a picture was drawn with was only counted: up to three pictures
        // could be one step off, and in mission 12's storm all of ours jumped against the land. But every corner of the land lies on a grid of 64 m: the right camera puts them there.
        void landCorner(const GSPrimitiveBatch &batch)
        {
            constexpr size_t kEnough = 16;
            if (m_cornerFrame != m_frame)
                m_cornerFrame = m_frame, m_corners.clear(), m_cornerFit = false;
            const GSVertex &v = batch.vertices[0];
            const auto &ctx = batch.state.context;
            if (m_corners.size() >= kEnough || !(v.q > 1.0f / 1500.0f) || !(v.q < 1.0f / 40.0f))
                return;
            const uint32_t ofy = m_scaleY > m_scale ? (ctx.xyoffset.ofy & ~15u) : ctx.xyoffset.ofy; // see groundPoint
            const std::array<float, 3> c{v.x - 2048.0f, v.y - 2048.0f - (112.0f - (2048.0f - ofy / 16.0f)), v.q};
            if (std::fabs(c[0]) > 330.0f || std::fabs(c[1]) > 120.0f || std::find(m_corners.begin(), m_corners.end(), c) != m_corners.end())
                return;
            m_corners.push_back(c);
            if (m_corners.size() < kEnough)
                return;
            placeCamera();
            float off[6], best = 1e9f;
            int found = 0;
            for (int k = 0; k < 6; ++k)
            {
                const Ps2xCamera cam = ps2xCamera(k);
                off[k] = 1e9f;
                if (!cam.known || !(cam.viewX > 0.0f) || !(cam.viewY > 0.0f))
                    continue;
                float apart[kEnough];
                for (size_t n = 0; n < kEnough; ++n)
                {
                    const float d = 1.0f / m_corners[n][2], e[3] = {m_corners[n][0] / cam.viewX * d, m_corners[n][1] / cam.viewY * d, d};
                    const auto along = [&](int a) { return cam.axes[0][a] * e[0] + cam.axes[1][a] * e[1] + cam.axes[2][a] * e[2] + cam.place[a]; };
                    const float x = (along(0) - cam.mapAt[0]) / 64.0f, z = (-along(2) - cam.mapAt[1]) / 64.0f;
                    apart[n] = std::hypot(x - std::round(x), z - std::round(z)) * 64.0f;
                }
                std::nth_element(apart, apart + kEnough / 2, apart + kEnough);
                off[k] = apart[kEnough / 2];
                if (off[k] < best)
                    best = off[k], found = k;
            }
            const int counted = m_cameraSteps;
            static const bool asWas = std::getenv("PS2X_NO_CORNERS") != nullptr, log = std::getenv("PS2X_CORNER_LOG") != nullptr;
            if (!asWas && best < 4.0f && (found == counted || best < off[counted] * 0.6f))
            {
                m_cornerFit = true, m_cornerStep = ps2xCamera(found).step;
                if (found != counted)
                {
                    flush(); // what is pending was shaded by the other camera
                    m_floorFrame = ~0ull;
                    placeCamera();
                    floorReady();
                }
            }
            if (log)
                std::fprintf(stderr, "[corner] %llu counted %d found %d used %d off %.2f %.2f %.2f %.2f %.2f %.2f\n", (unsigned long long)m_frame, counted, found, m_cameraSteps, off[0], off[1], off[2], off[3], off[4], off[5]);
        }
        void groundPoint(const GSPrimitiveBatch &batch)
        {
            const GSVertex &v = batch.vertices[0];
            if (static const bool log = std::getenv("PS2X_LAND_LOG") != nullptr; log && !m_window && batch.state.context.frame.fbw == 10u && !m_heights.empty())
                landNote(batch);
            if (static const bool log = std::getenv("PS2X_FOG_LOG") != nullptr; log && v.q > 0.0f && !m_window && g_ps2xInFlight.load(std::memory_order_relaxed))
            {
                static uint64_t n = 0;
                if (n++ % 97u == 0)
                    std::fprintf(stderr, "[fog] %d %.0f %d %d %d %d\n", m_mission, 1.0f / v.q, static_cast<int>(v.fog), static_cast<int>(batch.state.fogR), static_cast<int>(batch.state.fogG), static_cast<int>(batch.state.fogB));
            }
            if (m_points.size() >= 400u || m_heights.empty() || !(v.q > 0.0f) || (m_points.size() >= 60u && m_pointSkip++ % 7u != 0u))
                return;
            const auto &ctx = batch.state.context;
            GroundPoint g;
            g.x = m_srvGround[0] + v.s / v.q;
            g.y = m_srvGround[1] + v.t / v.q;
            const float cx = std::round(g.x * 8.0f), cy = std::round(g.y * 8.0f);
            g.sx = v.x - 2048.0f; // from the middle of the view
            // Every other picture the game moves everything by half a line, which is not drawn (see ofyRaw in Draw). Counted here it hid
            // which camera is the right one when only far ground is in sight (low and straight): the rocks jumped by a step of 8 m.
            const uint32_t ofy = m_scaleY > m_scale ? (ctx.xyoffset.ofy & ~15u) : ctx.xyoffset.ofy;
            g.sy = v.y - 2048.0f - (ctx.frame.fbw == 10u ? 112.0f - (2048.0f - ofy / 16.0f) : 0.0f);
            m_pointHalf = ctx.frame.fbw == 10u ? (ctx.xyoffset.ofy - ofy) / 16.0f : 0.0f;
            if (std::fabs(g.x * 8.0f - cx) > 0.05f || std::fabs(g.y * 8.0f - cy) > 0.05f || cx < 0.0f || cy < 0.0f || cx > 320.0f || cy > 320.0f ||
                std::fabs(g.sx) > 330.0f || std::fabs(g.sy) > 120.0f)
            {
                // Cut at the edge of the view: not a corner of the land's grid. While there are few corners these count too, and the corners
                // beside the view: a cut edge of the grid is a straight line between two heights.
                const float ux = g.x * 8.0f, uy = g.y * 8.0f, fx = std::floor(ux), fy = std::floor(uy);
                const bool onX = std::fabs(ux - cx) < 0.004f, onY = std::fabs(uy - cy) < 0.004f;
                if (m_points.size() >= 25u || m_pointsMore.size() >= 60u || !(onX || onY) || fx < 0.0f || fy < 0.0f || fx >= 320.0f || fy >= 320.0f)
                    return;
                const auto high = [&](float x, float y) { return m_heights[static_cast<size_t>(y) * 321u + static_cast<size_t>(x)]; };
                g.up = onX && onY ? high(cx, cy) : onX ? high(cx, fy) + (high(cx, fy + 1.0f) - high(cx, fy)) * (uy - fy) : high(fx, cy) + (high(fx + 1.0f, cy) - high(fx, cy)) * (ux - fx);
                g.q = v.q;
                g.z = static_cast<double>(v.z);
                m_pointsMore.push_back(g);
                return;
            }
            g.up = m_heights[static_cast<size_t>(cy) * 321u + static_cast<size_t>(cx)];
            g.q = v.q;
            g.z = static_cast<double>(v.z);
            m_points.push_back(g);
        }

        void Capture(uint32_t fbp, uint32_t width, uint32_t height) override
        {
            m_same.valid = false;
            if (m_rocks && m_rockCount && missionOn())
                ps2xRocksShown();
            const int64_t tickOfCapture = nextTick();
            takeCamera();
            {
                static const bool hitchLog = std::getenv("PS2X_HITCH_LOG") != nullptr;
                if (hitchLog)
                {
                    const uint64_t draws = m_drawsTo[fbp];
                    const auto shown = m_drawsToAtShow.find(fbp);
                    if (shown != m_drawsToAtShow.end() && shown->second == draws)
                        std::fprintf(stderr, "[hitch] t=%.3f screen showed the same picture again (nothing new drawn to buffer fbp=%u)\n",
                                     std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), fbp);
                    m_drawsToAtShow[fbp] = draws;
                }
            }
            ++m_shows;
            if (static const bool paceLog = std::getenv("PS2X_PACE_LOG") != nullptr; paceLog)
            {
                const Ps2xCamera c = m_camera; // the camera the picture was drawn with: does it move evenly?
                std::fprintf(stderr, "[pace] cap %.2f step %llu eye %.2f %.2f %.2f nose %.5f %.5f %.5f\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(),
                             (unsigned long long)c.step, c.place[0], c.place[1], c.place[2], c.axes[2][0], c.axes[2][1], c.axes[2][2]);
            }
            g_ps2xPuffs.store(missionOn() && detailReady() && puffsReady(), std::memory_order_relaxed);
            g_ps2xWater.store(static_cast<int>(m_look.water[0]), std::memory_order_relaxed);
            static const long long primLog = std::getenv("PS2X_PRIM_LOG") ? std::atoll(std::getenv("PS2X_PRIM_LOG")) : 0;
            if (primLog > 0)
            {
                static const auto t0 = std::chrono::steady_clock::now();
                static long long next = 0;
                const long long t = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                m_primLog = t >= next;
                if (m_primLog)
                {
                    std::fprintf(stderr, "[prim] === %lld shown f%u %ux%u\n", t, fbp, width, height);
                    next = t + primLog;
                }
            }
            flush();
            ColorTarget *ct = nullptr;
            for (auto &kv : m_color)
                if (kv.second.fbp == fbp && kv.second.fbw * 64u >= width && (!ct || kv.second.w > ct->w))
                    ct = &kv.second;
            if (!ct || width == 0u || height == 0u)
                return;
            uint32_t w = std::min<uint32_t>(static_cast<uint32_t>(std::lround(width * m_sx)), ct->w);
            uint32_t h = std::min<uint32_t>(height * m_scaleY, ct->h);
            if (ct->scene && !ct->finished) // no HUD in this picture (outside views, the replay): the same look, laid on last
                finishPicture(*ct, "no HUD");
            resolve(*ct);
            ID3D11Texture2D *source = ct->single();
            {
                const uint32_t ow = m_outW.load(std::memory_order_relaxed), oh = m_outH.load(std::memory_order_relaxed);
                const uint32_t dw = ow ? std::min(w, ow) : w, dh = oh ? std::min(h, oh) : h;
                if ((dw < w || dh < h) && downscale(*ct, w, h, dw, dh))
                {
                    source = m_down;
                    w = dw;
                    h = dh;
                }
            }

            // The graphics card too far behind: wait, but not for ever. Otherwise every picture is written over before it is finished, and the
            // screen stands still (two games at once on one card did that). The one after the next must be finished: it is the one to be shown.
            for (int tries = 0; tries < 500; ++tries)
            {
                {
                    std::lock_guard<std::mutex> lock(m_readMutex);
                    const ReadSlot &after = m_slots[(m_nextSlot + 1u) % kReadbackSlots];
                    if (!after.tex || after.serial == 0u || m_ctx->GetData(after.done, nullptr, 0, 0) != S_FALSE)
                        break;
                }
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
            std::lock_guard<std::mutex> lock(m_readMutex);
            ReadSlot &slot = m_slots[m_nextSlot];
            m_nextSlot = (m_nextSlot + 1u) % kReadbackSlots;
            if (!slot.tex || slot.w != w || slot.h != h)
            {
                hwRelease(slot.tex);
                D3D11_TEXTURE2D_DESC td{};
                td.Width = w;
                td.Height = h;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_STAGING;
                td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &slot.tex)))
                {
                    slot.serial = 0;
                    return;
                }
                if (!slot.done)
                {
                    D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
                    if (FAILED(m_dev->CreateQuery(&qd, &slot.done)))
                        return;
                }
                slot.w = w;
                slot.h = h;
            }
            D3D11_BOX box{0, 0, 0, w, h, 1};
            m_ctx->CopySubresourceRegion(slot.tex, 0, 0, 0, 0, source, 0, &box);
            m_ctx->End(slot.done);
            m_ctx->Flush();
            slot.serial = ++m_serial;
            slot.finished = ct->finished;
            slot.due = tickOfCapture;
            ++m_stats.captures;
            static const bool hitchLog = std::getenv("PS2X_HITCH_LOG") != nullptr;
            if (hitchLog && m_stats.frameTexNs > 4000000u)
                std::fprintf(stderr, "[hitch] t=%.3f textures %.1f ms (%llu new) in one frame; slowest %.1f ms: %ux%u psm=0x%x tbp0=0x%x at %u,%u of a %u-wide texture\n",
                             std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(),
                             m_stats.frameTexNs / 1e6, (unsigned long long)m_stats.frameMiss, m_stats.frameSlowNs / 1e6,
                             m_stats.frameSlowW, m_stats.frameSlowH, m_stats.frameSlowPsm, m_stats.frameSlowTbp,
                             m_stats.frameSlowX, m_stats.frameSlowY, m_stats.frameSlowFullW);
            if (m_stats.frameTexNs > m_stats.worstFrameTexNs)
            {
                m_stats.worstFrameTexNs = m_stats.frameTexNs;
                m_stats.worstFrameMiss = m_stats.frameMiss;
            }
            m_stats.frameTexNs = m_stats.frameMiss = m_stats.frameSlowNs = 0;
            ++m_frame;
        }

        void SetOutputSize(uint32_t w, uint32_t h) override
        {
            static const bool off = std::getenv("PS2X_HW_NO_DOWNSCALE") != nullptr;
            m_outW.store(off ? 0u : w, std::memory_order_relaxed);
            m_outH.store(off ? 0u : h, std::memory_order_relaxed);
        }

        uint64_t LastCapture() override
        {
            std::lock_guard<std::mutex> lock(m_readMutex);
            return m_serial;
        }

        bool FetchLatest(std::vector<uint8_t> &rgba, uint32_t &w, uint32_t &h, uint64_t &serial) override
        {
            std::lock_guard<std::mutex> lock(m_readMutex);
            ReadSlot *best = nullptr;
            for (ReadSlot &slot : m_slots)
            {
                if (!slot.tex || slot.serial <= serial || (best && slot.serial < best->serial))
                    continue;
                if (m_ctx->GetData(slot.done, nullptr, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK)
                    continue;
                best = &slot;
            }
            if (!best)
                return false;
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(best->tex, 0, D3D11_MAP_READ, 0, &m)))
                return false;
            rgba.resize(static_cast<size_t>(best->w) * best->h * 4u);
            const size_t row = static_cast<size_t>(best->w) * 4u;
            for (uint32_t y = 0; y < best->h; ++y)
            {
                uint8_t *dst = rgba.data() + y * row;
                std::memcpy(dst, static_cast<const uint8_t *>(m.pData) + static_cast<size_t>(y) * m.RowPitch, row);
                for (size_t x = 3; x < row; x += 4)
                    dst[x] = 255u;
            }
            m_ctx->Unmap(best->tex, 0);
            w = best->w;
            h = best->h;
            serial = best->serial;
            m_fetchedFinished = best->finished;
            m_fetchedDue = best->due;
            return true;
        }
        bool FetchedFinished() const override { return m_fetchedFinished; }
        int64_t FetchedDue() const override { return m_fetchedDue; }

        // When the vblank of the picture being captured was due. There is one capture for each, in order, but this thread can be one or two behind.
        int64_t nextTick()
        {
            const uint64_t now = g_ps2xTicks.load(std::memory_order_acquire);
            ++m_tickShown;
            if (m_tickShown > now || now - m_tickShown > 6u)
                m_tickShown = now;
            m_tickBehind = std::min(m_tickBehind, now - m_tickShown);
            if (++m_tickCount >= 30u) // always behind for half a second: a vblank had no capture
                m_tickShown += m_tickBehind, m_tickBehind = 16u, m_tickCount = 0u;
            return g_ps2xTickAt[m_tickShown % 16u].load(std::memory_order_relaxed);
        }

        // A host-to-local image transfer (movie frame, loading screen) into a screen buffer the PC renderer
        // draws: copied into the PC target, scaled up with point sampling.
        bool WantsUpload(uint32_t dbp, uint32_t dbw, uint32_t psm) const override
        {
            static const bool s_gapLog = std::getenv("PS2X_HW_LOG") != nullptr;
            if (s_gapLog)
                return true; // Upload logs transfers that overlap a target some other way
            if (psm != GS_PSM_CT32 && psm != GS_PSM_CT24 && psm != GS_PSM_CT16 && psm != GS_PSM_CT16S)
                return false;
            for (const auto &kv : m_color)
                if (kv.second.fbp * 32u == dbp && kv.second.fbw == dbw)
                    return true;
            return false;
        }

        void NoteWritten(uint32_t page, uint32_t count) override
        {
            m_same.valid = false;
            for (ScreenCopy &c : m_copies)
                if (c.tex && (((c.page - page) & 511u) < count || ((page - c.page) & 511u) < c.pages))
                {
                    c.valid = false;
                    ++c.writes;
                }
        }

        void CopyScreen(uint32_t sbp, uint32_t sbw, uint32_t sx, uint32_t sy, uint32_t dbp, uint32_t dbw, uint32_t dx, uint32_t w, uint32_t h) override
        {
            m_same.valid = false;
            ColorTarget *ct = nullptr;
            for (auto &kv : m_color)
                if (kv.second.fbp * 32u == sbp && kv.second.fbw == sbw)
                    ct = &kv.second;
            if (!ct || w == 0u || h == 0u || (sy + h) * m_scaleY > ct->h)
                return;
            flush();
            resolve(*ct);
            ScreenCopy *c = nullptr;
            for (ScreenCopy &one : m_copies)
                if (one.tbp == dbp && one.tex)
                    c = &one;
            if (dx != 0u && (!c || c->w != dx || c->sx + dx != sx || c->sy != sy || c->h != h || c->writes != 1u || c->texW != ct->w || c->texH != ct->h))
                return; // not the next piece of the last copy
            if (!c)
                c = &m_copies[m_nextCopy++ % std::size(m_copies)];
            if (!c->tex || c->texW != ct->w || c->texH != ct->h)
            {
                m_key = BatchKey{};
                hwRelease(c->srv);
                hwRelease(c->tex);
                *c = ScreenCopy{};
                D3D11_TEXTURE2D_DESC td{};
                td.Width = ct->w;
                td.Height = ct->h;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &c->tex)) || FAILED(m_dev->CreateShaderResourceView(c->tex, nullptr, &c->srv)))
                {
                    hwRelease(c->srv);
                    hwRelease(c->tex);
                    return;
                }
                c->texW = ct->w;
                c->texH = ct->h;
            }
            float s = m_sx, off = 0.0f;
            const bool menu = m_menu && ct->fbw == 10u;
            if (menu)
                menuMap(s, off);
            c->tbp = dbp;
            c->page = dbp / 32u;
            c->pages = dbw * ((h + 31u) / 32u);
            const float from = dx != 0u ? c->x1 : menu && sx == 0u ? 0.0f : std::round(sx * s + off);
            if (dx == 0u)
            {
                c->sx = sx;
                c->x0 = from;
            }
            c->sy = sy;
            c->w = dx + w;
            c->h = h;
            c->writes = 0;
            c->x1 = menu && sx + w >= 640u ? static_cast<float>(ct->w) : std::min(std::round((sx + w) * s + off), static_cast<float>(ct->w));
            const D3D11_BOX box{static_cast<UINT>(from), sy * m_scaleY, 0u, static_cast<UINT>(c->x1), (sy + h) * m_scaleY, 1u};
            m_ctx->CopySubresourceRegion(c->tex, 0, static_cast<UINT>(from - c->x0), 0, 0, ct->single(), 0, &box);
            c->valid = true;
        }

        void Upload(uint32_t dbp, uint32_t dbw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    const uint32_t *rgba) override
        {
            m_same.valid = false;
            if (w == 0u || h == 0u || !rgba)
                return;
            ColorTarget *ct = nullptr;
            for (auto &kv : m_color)
                if (kv.second.fbp * 32u == dbp && kv.second.fbw == dbw && (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S))
                    ct = &kv.second;
            if (!ct)
            {
                // Overlaps a target some other way: logged once, the VRAM path (F3) still shows it correctly.
                for (auto &kv : m_color)
                {
                    const ColorTarget &t = kv.second;
                    const uint32_t tFirst = t.fbp * 32u, tLast = tFirst + t.fbw * ((t.h / m_scaleY + 31u) / 32u) * 32u;
                    static const bool s_gapLog = std::getenv("PS2X_HW_LOG") != nullptr;
                    if (s_gapLog && dbp >= tFirst && dbp < tLast && m_unmapped.insert((static_cast<uint64_t>(dbp) << 16) | (dbw << 8) | psm).second)
                        std::fprintf(stderr, "[hw] upload not mapped: dbp=0x%x dbw=%u psm=0x%x rect=%u,%u %ux%u (target fbp=%u)\n",
                                     dbp, dbw, psm, x, y, w, h, t.fbp);
                }
                return;
            }
            ct = colorTarget(ct->fbp, ct->fbw, ct->psm, y + h);
            if (!ct)
                return;
            flush();
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_IMMUTABLE;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{rgba, w * 4u, 0};
            ID3D11Texture2D *tex = nullptr;
            ID3D11ShaderResourceView *srv = nullptr;
            if (FAILED(m_dev->CreateTexture2D(&td, &init, &tex)) || FAILED(m_dev->CreateShaderResourceView(tex, nullptr, &srv)))
            {
                hwRelease(srv);
                hwRelease(tex);
                return;
            }
            m_key = BatchKey{};
            m_key.ct = ct;
            m_key.ds = 2u;
            float s = m_sx, off = 0.0f;
            if (m_menu && ct->fbw == 10u)
                menuMap(s, off); // a film
            if (m_primLog)
                std::fprintf(stderr, "[prim] upload f%u %u,%u %ux%u\n", ct->fbp, x, y, w, h);
            m_key.sc = s == m_sx ? scaledRect(x, y, x + w, y + h, *ct) : scaledRect(0, y, 640, y + h, *ct);
            m_key.blend = kBlendNone | (D3D11_COLOR_WRITE_ENABLE_ALL << 8);
            m_key.srv = srv;
            m_key.ps.tme = 1;
            m_key.ps.tfx = 1; // DECAL
            m_key.ps.tcc = 1;
            const float x0 = x * s + off, y0 = static_cast<float>(y * m_scaleY), x1 = (x + w) * s + off, y1 = static_cast<float>((y + h) * m_scaleY);
            const HwVertex p00{x0, y0, 0, 0xFFFFFFFFu, 0, 0, 1, 255}, p10{x1, y0, 0, 0xFFFFFFFFu, 1, 0, 1, 255},
                p01{x0, y1, 0, 0xFFFFFFFFu, 0, 1, 1, 255}, p11{x1, y1, 0, 0xFFFFFFFFu, 1, 1, 1, 255};
            m_pending.insert(m_pending.end(), {p00, p10, p01, p10, p11, p01});
            flush();
            m_key = BatchKey{}; // the SRV is released now; never let a later key match its address
            hwRelease(srv);
            hwRelease(tex);
            ++m_stats.uploads;
        }

        void PrintStatsIfDue() override
        {
            static const bool enabled = std::getenv("PS2X_HW_LOG") != nullptr;
            if (!enabled)
                return;
            const auto now = std::chrono::steady_clock::now();
            if (now - m_stats.last < std::chrono::seconds(5))
                return;
            m_stats.last = now;
            std::fprintf(stderr, "[hw] prims=%llu draws=%llu clears=%llu depthClears=%llu captures=%llu (scaled down %llu to %ux%u) targets=%zu scale=%ux%u\n",
                         (unsigned long long)m_stats.prims, (unsigned long long)m_stats.draws,
                         (unsigned long long)m_stats.clears, (unsigned long long)m_stats.depthClears,
                         (unsigned long long)m_stats.captures, (unsigned long long)m_stats.downscales,
                         m_outW.load(), m_outH.load(), m_color.size(), m_scale, m_scaleY);
            std::fprintf(stderr, "[hw] targets:");
            for (const auto &kv : m_color)
                std::fprintf(stderr, " fbp=%u(%ux%u)", kv.second.fbp, kv.second.w, kv.second.h);
            std::fprintf(stderr, "\n");
            std::fprintf(stderr, "[hw] textures: cached=%zu misses=%llu rtSamples=%llu uploads=%llu msaa=%u texFilter=%u sx=%.3f vuDraws=%llu vuPrims=%llu same=%llu\n",
                         m_textures.size(), (unsigned long long)m_stats.texMiss, (unsigned long long)m_stats.rtTex,
                         (unsigned long long)m_stats.uploads, m_msaa, m_texFilter, m_sx,
                         (unsigned long long)m_vuDraws, (unsigned long long)m_vuPrims, (unsigned long long)m_samePrims);
            std::fprintf(stderr, "[hw] texture creation: %.1f ms per 5 s (decode %.1f, %.1f ns/texel), worst frame %.1f ms (%llu new), full cache drops=%llu, same content as earlier=%llu\n",
                         m_stats.texNs / 1e6, m_stats.decodeNs / 1e6,
                         m_stats.decodeTexels ? static_cast<double>(m_stats.decodeNs) / m_stats.decodeTexels : 0.0, m_stats.worstFrameTexNs / 1e6, (unsigned long long)m_stats.worstFrameMiss,
                         (unsigned long long)m_stats.drops, (unsigned long long)m_stats.sameContent);
            m_stats.texNs = m_stats.worstFrameTexNs = m_stats.worstFrameMiss = m_stats.drops = 0;
            m_stats.decodeNs = m_stats.sameContent = m_stats.decodeTexels = 0;
            m_vuDraws = m_vuPrims = m_samePrims = 0;
            m_stats.prims = m_stats.draws = m_stats.clears = m_stats.captures = m_stats.downscales = m_stats.depthClears = 0;
            m_stats.texMiss = m_stats.rtTex = m_stats.uploads = 0;
        }

    private:
        struct ColorTarget
        {
            uint32_t fbp = 0, fbw = 0, psm = 0;
            uint32_t w = 0, h = 0; // scaled
            ID3D11Texture2D *tex = nullptr;       // multisampled when MSAA is on
            ID3D11RenderTargetView *rtv = nullptr;
            ID3D11Texture2D *resolved = nullptr;  // single-sample copy (MSAA only)
            ID3D11ShaderResourceView *srv = nullptr; // of the single-sample texture
            bool dirty = false;                   // drawn since the last resolve
            bool scene = false, finished = false; // since it was wiped: the flight was drawn into it; finishPicture() is done
            uint32_t late = 0;                    // PS2X_HUD_LOG: things of the 3D view that came after it
            ID3D11Texture2D *single() const { return resolved ? resolved : tex; }
        };
        // A part of a picture that the game copied, to put it back over what it draws next (the glow of "TAKE OFF", in strips).
        struct ScreenCopy
        {
            uint32_t tbp = 0, page = 0, pages = 0;
            uint32_t sx = 0, sy = 0, w = 0, h = 0;  // where it was, in the PS2's pixels
            float x0 = 0.0f, x1 = 0.0f;             // its columns on the target; the first and the last strip go on to the sides
            uint32_t texW = 0, texH = 0;
            ID3D11Texture2D *tex = nullptr;
            ID3D11ShaderResourceView *srv = nullptr;
            uint32_t writes = 0; // to its memory since it was made
            bool valid = false;
        };
        struct DepthTarget
        {
            uint32_t zbp = 0;
            uint32_t w = 0, h = 0;
            ID3D11Texture2D *tex = nullptr;
            ID3D11DepthStencilView *dsv = nullptr;
            ID3D11ShaderResourceView *srv = nullptr;
        };
        struct ReadSlot
        {
            ID3D11Texture2D *tex = nullptr;
            ID3D11Query *done = nullptr;
            uint32_t w = 0, h = 0;
            uint64_t serial = 0;
            bool finished = false;
            int64_t due = 0;
        };
        uint64_t m_tickShown = 0, m_tickBehind = 16; // nextTick()
        uint32_t m_tickCount = 0;
        int64_t m_fetchedDue = 0;
        struct BatchKey
        {
            ColorTarget *ct = nullptr;
            DepthTarget *dt = nullptr;
            uint32_t ds = 0;
            D3D11_RECT sc{};
            uint32_t blend = 0; // mode | writeMask << 8
            bool soft = false;  // smoke: see gs_hw_smoke.inl
            float fix = 1.0f;
            ID3D11ShaderResourceView *srv = nullptr, *surface = nullptr;
            uint32_t sampler = 0; // bit 0 linear, bit 1 wrap U, bit 2 wrap V
            PixelState ps;
        };

        struct CachedTexture
        {
            ID3D11Texture2D *tex = nullptr;
            ID3D11ShaderResourceView *srv = nullptr;
            uint64_t lastUse = 0;
            uint64_t bytes = 0;
            bool remaster = false;
            bool waiting = false; // the original, until its remastered picture is read
            bool signs = false;   // shows the sign of a button
            int groundMap = 0;    // a tile of this map's ground, at ground[] (gs_texture_pack::groundPlace)
            float ground[2] = {0, 0};
            int surface = -1;     // m_surfaces
            float part[4] = {0, 0, 1, 1}; // of the surface's picture, for the giants: the game loads their skins in halves
        };

        void noteGround(const CachedTexture &t)
        {
            m_srvGiantSurface = t.surface >= 0 && m_surfaces[static_cast<size_t>(t.surface)].giant ? t.surface : -1;
            m_srvGiant = t.surface == kGiant || m_srvGiantSurface >= 0;
            m_srvSurface = m_srvGiant ? -1 : t.surface; // the giants keep the game's own light, shaped by their maps (giantLight): in the planes' their white pistons shone out of the dark
            std::copy_n(t.part, 4, m_srvPart);
            m_srvGroundMap = t.groundMap;
            m_srvGround[0] = t.ground[0];
            m_srvGround[1] = t.ground[1];
        }

        // What a plane's skin is made of (textures/f14_skin.py): textures/remaster/surface/<name of the plane's picture>.png. Read when that plane is first seen (all at once would hold 600 MB).
        struct Surface
        {
            std::string name;
            std::future<gs_texture_pack::Pixels> read;
            ID3D11ShaderResourceView *srv = nullptr;
            bool asked = false, giant = false;
        };
        static bool isGiant(const std::string &name)
        {
            for (const char *const giant : {"aircv", "gndcv", "hugehel", "megafort", "walktank"})
                if (name.compare(0, std::strlen(giant), giant) == 0)
                    return true;
            return false;
        }
        void readSurfaces()
        {
            std::error_code ec;
            for (const auto &f : std::filesystem::directory_iterator(ps2x_places::made("surface"), ec))
                if (f.path().extension() == ".png")
                    m_surfaces.push_back({f.path().stem().string(), {}, nullptr, false, isGiant(f.path().stem().string())});
        }
        static constexpr int kEvenPaint = -2, kGiant = -3; // planes and missiles without maps, the giant enemies: planeShape's third and fourth number say how dull they are, 0 = they keep the earlier light
        int surfaceOf(std::string name) // "world/plane_f14d_h_pbr.png": all pictures of the same plane share it
        {
            name = std::filesystem::path(name).stem().string();
            for (const char *const tag : {"_yours", "_pbr", "_gray"})
                if (const size_t at = name.rfind(tag); at != std::string::npos)
                    name.resize(at);
            for (size_t k = 0; k < m_surfaces.size(); ++k)
                if (m_surfaces[k].name == name)
                {
                    if (Surface &s = m_surfaces[k]; !std::exchange(s.asked, true))
                        s.read = std::async(std::launch::async, gs_texture_pack::readPixels, ps2x_places::made("surface/") + name + ".png");
                    return static_cast<int>(k);
                }
            if (isGiant(name))
                return kGiant;
            return name.compare(0, 6, "plane_") == 0 || name == "weapon" ? kEvenPaint : -1;
        }
        ID3D11ShaderResourceView *surfaceView(int k)
        {
            if (k < 0)
                return nullptr;
            Surface &s = m_surfaces[static_cast<size_t>(k)];
            if (!s.srv && s.read.valid() && s.read.wait_for(std::chrono::seconds(0)) == std::future_status::ready) // until then the game's own light
            {
                const gs_texture_pack::Pixels image = s.read.get();
                D3D11_TEXTURE2D_DESC td{};
                td.Width = image.w;
                td.Height = image.h;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
                ID3D11Texture2D *tex = nullptr;
                if (!image.texels.empty() && SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &tex)) && SUCCEEDED(m_dev->CreateShaderResourceView(tex, nullptr, &s.srv)))
                {
                    m_ctx->UpdateSubresource(tex, 0, nullptr, image.texels.data(), td.Width * 4u, 0);
                    m_ctx->GenerateMips(s.srv);
                }
                std::fprintf(stderr, "[surface] %s%s\n", s.name.c_str(), s.srv ? "" : ": could not be read");
                hwRelease(tex);
            }
            return s.srv;
        }

        // The SRV for a primitive's texture: a PC colour target for render-to-texture, else the cache (decoding
        // on a miss). uvScale maps the texture's [0,1] onto the part of the target it covers.
        ID3D11ShaderResourceView *textureView(const GSHwTexture &texture, const ColorTarget *drawing, float uvScale[2], bool smooth)
        {
            uvScale[0] = uvScale[1] = 1.0f;
            m_srvIsTarget = false;
            m_srvRemaster = false;
            m_srvGroundMap = 0;
            m_srvSurface = -1;
            m_srvGiant = false;
            m_srvGiantSurface = -1;
            m_srvCopy = nullptr;
            if (texture.psm == GS_PSM_CT32 && (texture.tbp0 & 31u) == 0u)
            {
                for (auto &kv : m_color)
                {
                    ColorTarget &rt = kv.second;
                    if (rt.fbp != texture.tbp0 / 32u || &rt == drawing || !rt.srv)
                        continue;
                    if (rt.resolved && rt.dirty)
                    {
                        if (m_key.ct == &rt)
                            flush();
                        resolve(rt);
                    }
                    // Coordinates are normalised to the full texture size, also when a sub-rectangle was asked for
                    // (the target holds all of it, so the sub-rectangle is not used).
                    const uint32_t fullW = texture.fullWidth ? texture.fullWidth : texture.width;
                    const uint32_t fullH = texture.fullWidth ? texture.fullHeight : texture.height;
                    uvScale[0] = static_cast<float>(fullW) / static_cast<float>(rt.fbw * 64u);
                    uvScale[1] = static_cast<float>(fullH) / (static_cast<float>(rt.h) / static_cast<float>(m_scaleY));
                    ++m_stats.rtTex;
                    m_srvIsTarget = true;
                    return rt.srv;
                }
            }
            if (texture.psm == GS_PSM_CT32 || texture.psm == GS_PSM_CT24)
                for (const ScreenCopy &c : m_copies)
                    if (c.valid && c.tbp == texture.tbp0)
                    {
                        uvScale[0] = static_cast<float>(texture.fullWidth ? texture.fullWidth : texture.width) / static_cast<float>(c.w) * (c.x1 - c.x0) / static_cast<float>(c.texW);
                        uvScale[1] = static_cast<float>(texture.fullWidth ? texture.fullHeight : texture.height) * m_scaleY / static_cast<float>(c.texH);
                        m_srvIsTarget = true;
                        m_srvCopy = &c;
                        return c.srv;
                    }
            static const bool s_gapLog = std::getenv("PS2X_HW_LOG") != nullptr;
            for (const auto &kv : m_color)
            {
                if (!s_gapLog)
                    break;
                const ColorTarget &t = kv.second;
                const uint32_t tFirst = t.fbp * 32u, tLast = tFirst + t.fbw * ((t.h / m_scaleY + 31u) / 32u) * 32u;
                if (texture.tbp0 > tFirst && texture.tbp0 < tLast &&
                    m_unmappedTex.insert((static_cast<uint64_t>(texture.tbp0) << 8) | texture.psm).second)
                    std::fprintf(stderr, "[hw] texture inside target not mapped: tbp0=0x%x psm=0x%x %ux%u (target fbp=%u)\n",
                                 texture.tbp0, texture.psm, texture.width, texture.height, t.fbp);
            }
            // Mostly the same one as for the triangle before.
            if (!m_lastTexture || m_lastTextureKey != texture.key)
            {
                auto it = m_textures.find(texture.key);
                m_lastTexture = it != m_textures.end() ? &it->second : nullptr;
                m_lastTextureKey = texture.key;
            }
            if (CachedTexture *const known = m_lastTexture)
            {
                known->lastUse = m_frame;
                m_srvRemaster = known->remaster;
                noteGround(*known);
                return known->srv;
            }
            if (!texture.decode || texture.width == 0u || texture.height == 0u)
                return nullptr;
            if (m_textures.size() >= kTextureCacheMax || m_byContent.size() >= kTextureCacheMax)
            {
                // Full: let go of the least recently used third rather than everything, which made the next
                // seconds rebuild hundreds of textures at once.
                flush();
                m_key.srv = nullptr;
                evictOldest(m_textures);
                evictOldest(m_byContent);
                ++m_stats.drops;
            }
            trimCache();
            const auto texStart = std::chrono::steady_clock::now();
            m_decode.resize(static_cast<size_t>(texture.width) * texture.height);
            texture.decode(m_decode.data());
            m_stats.decodeTexels += m_decode.size();
            {
                static const bool sizeLog = std::getenv("PS2X_TEX_SIZE_LOG") != nullptr;
                static uint32_t logged = 0;
                if (sizeLog && logged < 400u)
                {
                    ++logged;
                    std::fprintf(stderr, "[texsize] %ux%u psm=0x%x tbp0=0x%x\n", texture.width, texture.height, texture.psm, texture.tbp0);
                }
            }
            m_stats.decodeNs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - texStart).count());
            // The key covers whole 8 KB VRAM pages, so a rewrite of a neighbour in the same page, or the same image
            // loaded at another address, makes a new key for texels already on the GPU (20-50% of the new keys in
            // flight). Those share the existing texture, skipping its creation and mipmaps.
            uint64_t content = 0x9E3779B97F4A7C15ull ^ (static_cast<uint64_t>(texture.width) << 32 | texture.height);
            for (uint32_t texel : m_decode)
            {
                content = (content ^ texel) * 0x100000001B3ull;
                content ^= content >> 29;
            }
            dumpTexture(texture, content);
            content = content * 2u + (m_texFilter > 0u ? 1u : 0u); // with or without mipmaps
            if (auto same = m_byContent.find(content); same != m_byContent.end())
            {
                CachedTexture shared = same->second;
                shared.tex->AddRef();
                shared.srv->AddRef();
                shared.lastUse = same->second.lastUse = m_frame;
                m_textures.emplace(texture.key, shared);
                ++m_stats.sameContent;
                const uint64_t ns = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - texStart).count());
                m_stats.texNs += ns;
                m_stats.frameTexNs += ns;
                noteSlowTexture(texture, ns);
                m_srvRemaster = shared.remaster;
                noteGround(shared);
                return shared.srv;
            }
            CachedTexture ct;
            if (!gs_texture_pack::groundPlace(m_decode.data(), texture.width, texture.height, ct.ground[0], ct.ground[1], ct.groundMap))
                ct.groundMap = 0;
            noteGround(ct);
            const uint32_t *texels = m_decode.data();
            uint32_t texW = texture.width, texH = texture.height;
            gs_texture_pack::Result pack;
            // The HUD's signs first (they lie among other pictures), then whole pictures, then the ground and the planes.
            const std::string *known = nullptr; // a plane whose HD picture is not there (applyPicture begins pack anew)
            auto areas = [&](bool hud, bool world) {
                const bool done = !pack.waiting && gs_texture_pack::apply(hud, world, m_decode.data(), texture.width, texture.height, texture.x0, texture.y0, smooth, m_large, pack);
                known = !done && pack.name ? pack.name : known;
                return done;
            };
            const bool remastered = (m_remasterHud && areas(true, m_remasterWorld)) ||
                                    (m_remasterWorld && !pack.waiting && gs_texture_pack::applyPicture(texture, m_decode.data(), smooth, m_large, pack)) ||
                                    (m_remasterWorld && !m_remasterHud && areas(false, true));
            if (remastered)
            {
                ct.remaster = m_srvRemaster = true;
                texels = pack.texels;
                texW = pack.w;
                texH = pack.h;
                ct.surface = pack.name ? surfaceOf(*pack.name) : -1;
                std::copy_n(pack.part, 4, ct.part);
                noteGround(ct);
                if (pack.name && texture.tbp0 == 0x21a0u && *pack.name == "objects/common.png")
                    ct.surface = m_srvSurface = kEvenPaint; // the pilot; the same file also holds the inside of the engine (20a0), which glows by itself
            }
            else if (const std::string *const name = pack.name ? pack.name : known; name && !pack.waiting)
            {
                // Without its HD picture a plane was not known as one, and stayed nearly black in the game's own light. The giants keep that light.
                const bool pilot = texture.tbp0 == 0x21a0u && *name == "objects/common.png";
                ct.surface = pilot ? kEvenPaint : isGiant(std::filesystem::path(*name).stem().string()) ? -1 : surfaceOf(*name);
                noteGround(ct);
            }
            ct.waiting = pack.waiting;
            ct.signs = remastered && pack.signs;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = texW;
            td.Height = texH;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_IMMUTABLE;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            const bool mips = (m_texFilter > 0u || ct.remaster) && (texture.width > 1u || texture.height > 1u);
            if (mips)
            {
                // Full mip chain for trilinear / anisotropic filtering of 3D surfaces.
                td.MipLevels = 0;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
                if (SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &ct.tex)) &&
                    SUCCEEDED(m_dev->CreateShaderResourceView(ct.tex, nullptr, &ct.srv)))
                {
                    m_ctx->UpdateSubresource(ct.tex, 0, nullptr, texels, texW * 4u, 0);
                    m_ctx->GenerateMips(ct.srv);
                }
            }
            else
            {
                D3D11_SUBRESOURCE_DATA init{texels, texW * 4u, 0};
                if (SUCCEEDED(m_dev->CreateTexture2D(&td, &init, &ct.tex)))
                    m_dev->CreateShaderResourceView(ct.tex, nullptr, &ct.srv);
            }
            if (!ct.srv)
            {
                hwRelease(ct.srv);
                hwRelease(ct.tex);
                return nullptr;
            }
            ++m_stats.texMiss;
            ++m_stats.frameMiss;
            {
                const uint64_t ns = static_cast<uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - texStart).count());
                m_stats.texNs += ns;
                m_stats.frameTexNs += ns;
                noteSlowTexture(texture, ns);
            }
            ct.lastUse = m_frame;
            ct.bytes = static_cast<uint64_t>(texW) * texH * (mips ? 16u : 12u) / 3u;
            m_textures.emplace(texture.key, ct);
            ct.tex->AddRef();
            ct.srv->AddRef();
            m_byContent.emplace(content, ct);
            return ct.srv;
        }

        // PS2X_TEX_DUMP=<folder>: every different texture as TGA (alpha as the GS has it, 0x80 = opaque), named by VRAM
        // address, place in the full texture, size and content. PS2X_TEX_DUMP_TBP=<hex,...>: only those addresses.
        // areas.txt lists the areas that 2D sprites and the cockpit's text use. Movies are left out.
        static const char *dumpFolder()
        {
            static const char *const dir = std::getenv("PS2X_TEX_DUMP");
            return dir;
        }
        static bool dumpWanted(uint32_t tbp0)
        {
            static const std::set<uint32_t> only = [] {
                std::set<uint32_t> r;
                const char *list = std::getenv("PS2X_TEX_DUMP_TBP");
                for (std::stringstream in(list ? list : ""); in.good();)
                {
                    std::string item;
                    if (std::getline(in, item, ',') && !item.empty())
                        r.insert(static_cast<uint32_t>(std::strtoul(item.c_str(), nullptr, 16)));
                }
                return r;
            }();
            return dumpFolder() && (only.empty() || only.count(tbp0) != 0u);
        }
        void dumpTexture(const GSHwTexture &texture, uint64_t content)
        {
            static std::set<uint64_t> done;
            if (texture.width >= 640u && texture.height >= 470u && texture.height < 500u)
                return; // a movie's picture
            if (!dumpWanted(texture.tbp0) || done.size() >= 5000u || !done.insert(content).second)
                return;
            std::error_code ec;
            std::filesystem::create_directories(dumpFolder(), ec);
            char name[96];
            std::snprintf(name, sizeof(name), "/%04x_%u,%u_%ux%u_%016llx.tga", texture.tbp0, texture.x0, texture.y0, texture.width, texture.height,
                          static_cast<unsigned long long>(content));
            if (FILE *f = std::fopen((dumpFolder() + std::string(name)).c_str(), "wb"))
            {
                const uint8_t head[18] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, static_cast<uint8_t>(texture.width), static_cast<uint8_t>(texture.width >> 8u),
                                          static_cast<uint8_t>(texture.height), static_cast<uint8_t>(texture.height >> 8u), 32, 0x28};
                std::fwrite(head, 1, sizeof(head), f);
                for (uint32_t c : m_decode)
                {
                    const uint32_t bgra = (c & 0xFF00FF00u) | ((c & 0xFFu) << 16u) | ((c >> 16u) & 0xFFu);
                    std::fwrite(&bgra, 1, 4, f);
                }
                std::fclose(f);
            }
        }
        void dumpArea(const GSHwTexture &texture, int prim, float u0, float v0, float u1, float v1, bool linear)
        {
            static std::set<std::string> done;
            if (!dumpWanted(texture.tbp0) || done.size() >= 5000u)
                return;
            char line[128];
            std::snprintf(line, sizeof(line), "%04x prim=%d uv=%.2f,%.2f-%.2f,%.2f linear=%d", texture.tbp0, prim, u0, v0, u1, v1, linear ? 1 : 0);
            if (!done.insert(line).second)
                return;
            if (FILE *f = std::fopen((std::string(dumpFolder()) + "/areas.txt").c_str(), "a"))
            {
                std::fprintf(f, "%s\n", line);
                std::fclose(f);
            }
        }

        void noteSlowTexture(const GSHwTexture &texture, uint64_t ns)
        {
            if (ns <= m_stats.frameSlowNs)
                return;
            m_stats.frameSlowNs = ns;
            m_stats.frameSlowW = texture.width;
            m_stats.frameSlowH = texture.height;
            m_stats.frameSlowPsm = texture.psm;
            m_stats.frameSlowTbp = texture.tbp0;
            m_stats.frameSlowX = texture.x0;
            m_stats.frameSlowY = texture.y0;
            m_stats.frameSlowFullW = texture.fullWidth ? texture.fullWidth : texture.width;
        }

        // A film makes a new texture every frame (100 MB a second). Above the limit, what was not used for 5 seconds goes.
        void trimCache()
        {
            if (m_frame < m_nextTrim)
                return;
            m_nextTrim = m_frame + 120u;
            uint64_t bytes = 0;
            for (const auto &kv : m_byContent)
                bytes += kv.second.bytes;
            if (bytes <= m_textureLimit)
                return;
            flush();
            m_key = BatchKey{};
            m_lastTexture = nullptr;
            for (auto i = m_textures.begin(); i != m_textures.end();)
            {
                if (i->second.lastUse + 300u >= m_frame)
                {
                    ++i;
                    continue;
                }
                hwRelease(i->second.srv);
                hwRelease(i->second.tex);
                i = m_textures.erase(i);
            }
            for (auto i = m_byContent.begin(); i != m_byContent.end();)
            {
                i->second.srv->AddRef();
                if (i->second.srv->Release() > 1u) // still in use
                {
                    ++i;
                    continue;
                }
                hwRelease(i->second.srv);
                hwRelease(i->second.tex);
                i = m_byContent.erase(i);
            }
            uint64_t left = 0;
            for (const auto &kv : m_byContent)
                left += kv.second.bytes;
            std::fprintf(stderr, "[hw] textures: %llu MB, kept %llu MB\n", (unsigned long long)(bytes >> 20u), (unsigned long long)(left >> 20u));
        }

        // Releases the least recently used third of a texture map (each entry holds its own references).
        void evictOldest(std::unordered_map<uint64_t, CachedTexture> &map)
        {
            m_lastTexture = nullptr;
            if (map.size() < kTextureCacheMax)
                return;
            std::vector<uint64_t> uses;
            uses.reserve(map.size());
            for (const auto &kv : map)
                uses.push_back(kv.second.lastUse);
            const size_t cut = map.size() / 3u;
            std::nth_element(uses.begin(), uses.begin() + cut, uses.end());
            const uint64_t limit = uses[cut];
            for (auto i = map.begin(); i != map.end();)
            {
                if (i->second.lastUse < limit)
                {
                    hwRelease(i->second.srv);
                    hwRelease(i->second.tex);
                    i = map.erase(i);
                }
                else
                    ++i;
            }
        }

        ID3D11SamplerState *samplerState(uint32_t index)
        {
            index &= 15u;
            if (!m_samplers[index])
            {
                D3D11_SAMPLER_DESC sd{};
                sd.Filter = (index & 1u) ? D3D11_FILTER_MIN_MAG_MIP_LINEAR : D3D11_FILTER_MIN_MAG_MIP_POINT;
                sd.AddressU = (index & 2u) ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
                sd.AddressV = (index & 4u) ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
                sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                sd.MaxLOD = 0.0f; // level 0 only: the game's own filtering
                if (index & 8u)
                {
                    sd.MaxLOD = D3D11_FLOAT32_MAX;
                    if (m_texFilter >= 2u)
                    {
                        sd.Filter = D3D11_FILTER_ANISOTROPIC;
                        sd.MaxAnisotropy = 16;
                    }
                }
                m_dev->CreateSamplerState(&sd, &m_samplers[index]);
            }
            return m_samplers[index];
        }

        void writeParams(const PixelState &ps, uint32_t invert)
        {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return;
            struct
            {
                float invSize[2], uvScale[2], fog[4];
                uint32_t tme, tfx, tcc, fge, ate, atst, aref, invert;
                float rep[4], ground[4], light[4], sun[4], view[4], sky[4], wind[4], air[4], east[4], south[4], boom[4][4], part[4];
            } p{{1.0f / static_cast<float>(m_key.ct->w), 1.0f / static_cast<float>(m_key.ct->h)},
                {ps.uvScale[0], ps.uvScale[1]},
                {ps.fog[0], ps.fog[1], ps.fog[2], static_cast<float>(m_lifeTime)},
                ps.tme, ps.tfx, ps.tcc, ps.fge, ps.ate, ps.atst, ps.aref, invert,
                {ps.rep[0], ps.rep[1], ps.rep[2], ps.rep[3]},
                {ps.ground[0], ps.ground[1], ps.ground[2], ps.ground[3]},
                {ps.light[0], ps.light[1], ps.light[2], ps.light[3]},
                {m_sun[0], m_sun[1], m_sun[2], m_sun[3]},
                {320.0f * m_sx, 112.0f * m_scaleY, m_viewX * m_sx, m_viewY * m_scaleY},
                {ps.sky[0], ps.sky[1], ps.sky[2], ps.sky[3]},
                {m_drift[0], m_drift[1], m_drift[2], m_cloudAmount},
                {m_up[0], m_up[1], m_up[2], m_up[3]},
                {}, {}, {}};
            std::memcpy(p.boom, m_boom, sizeof(p.boom));
            std::copy_n(ps.part, 4, p.part);
            if (m_key.soft)
                for (float &v : p.view)
                    v /= static_cast<float>(m_smokeLess);
            if (ps.window != 0u)
            {
                std::copy_n(m_windowSun, 4, p.sun);
                std::copy_n(m_windowUp, 4, p.air);
                p.view[0] = m_windowMid[0] * m_sx;
                p.view[1] = m_windowMid[1] * m_scaleY;
                p.view[2] = m_windowView[0] * m_sx;
                p.view[3] = m_windowView[1] * m_scaleY;
            }
            for (int k = 0; k < 3; ++k)
            {
                p.east[k] = m_mapAxes[ps.window != 0u][0][k];
                p.south[k] = m_mapAxes[ps.window != 0u][1][k];
            }
            if (ps.light[3] == 1.25f || ps.light[3] == 1.4f)
                std::copy_n(m_cut[0], 4, p.air), std::copy_n(m_cut[1], 3, p.east), std::copy_n(m_cut[2], 3, p.south);
            p.east[3] = ps.copy[0], p.south[3] = ps.copy[1];
            static_assert(sizeof(p) == 304, "constant buffer layout");
            std::memcpy(m.pData, &p, sizeof(p));
            m_ctx->Unmap(m_cb, 0);
        }

        enum : uint32_t
        {
            kBlendNone,
            kBlendLerp,     // (Cs - Cd) * As + Cd
            kBlendLerpFix,  // (Cs - Cd) * FIX + Cd
            kBlendAdd,      // Cs * As + Cd
            kBlendAddFix,   // Cs * FIX + Cd
            kBlendSub,      // Cd - Cs * As
            kBlendSubFix,   // Cd - Cs * FIX
            kBlendScale,    // Cs * As
            kBlendScaleFix, // Cs * FIX
            kBlendPre,      // Cs + Cd * (1 - As): colour already times cover
        };

        ID3D11BlendState *blendState(uint32_t key)
        {
            auto it = m_blendStates.find(key);
            if (it != m_blendStates.end())
                return it->second;
            const uint32_t mode = key & 0xFFu;
            D3D11_BLEND_DESC bd{};
            D3D11_RENDER_TARGET_BLEND_DESC &rt = bd.RenderTarget[0];
            rt.RenderTargetWriteMask = static_cast<UINT8>(key >> 8);
            rt.BlendEnable = mode != kBlendNone;
            rt.BlendOp = D3D11_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D11_BLEND_ONE; // frame alpha = source alpha (GS blends colour only)
            rt.DestBlendAlpha = (key >> 16) & 1u ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_ZERO; // bit 16: into the smoke's own picture, alpha = how much it covers
            rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            const bool fix = mode == kBlendLerpFix || mode == kBlendAddFix || mode == kBlendSubFix || mode == kBlendScaleFix;
            const D3D11_BLEND src = fix ? D3D11_BLEND_BLEND_FACTOR : D3D11_BLEND_SRC_ALPHA;
            switch (mode)
            {
            case kBlendLerp:
            case kBlendLerpFix:
                rt.SrcBlend = src;
                rt.DestBlend = fix ? D3D11_BLEND_INV_BLEND_FACTOR : D3D11_BLEND_INV_SRC_ALPHA;
                break;
            case kBlendAdd:
            case kBlendAddFix:
                rt.SrcBlend = src;
                rt.DestBlend = D3D11_BLEND_ONE;
                break;
            case kBlendSub:
            case kBlendSubFix:
                rt.SrcBlend = src;
                rt.DestBlend = D3D11_BLEND_ONE;
                rt.BlendOp = D3D11_BLEND_OP_REV_SUBTRACT;
                break;
            case kBlendPre:
                rt.SrcBlend = D3D11_BLEND_ONE;
                rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
                break;
            case kBlendScale:
            case kBlendScaleFix:
                rt.SrcBlend = src;
                rt.DestBlend = D3D11_BLEND_ZERO;
                break;
            default:
                rt.SrcBlend = D3D11_BLEND_ONE;
                rt.DestBlend = D3D11_BLEND_ZERO;
                break;
            }
            ID3D11BlendState *bs = nullptr;
            m_dev->CreateBlendState(&bd, &bs);
            m_blendStates.emplace(key, bs);
            return bs;
        }

        static uint32_t roundUp32(uint32_t v) { return (v + 31u) & ~31u; }

        // ---- The picture before the HUD (gs_hw_finish.inl) ----
        bool pictureOn() const { return m_look.picture[0] > 0.0f && !m_finishFailed && sceneryOn(); }

        // Called for all that is drawn into the big picture in flight. The game draws the whole 3D view first, the cockpit too, then the HUD, at the
        // nearest depth. The one other thing there is a plain sheet over the whole view (it fades the picture in and out), before the cockpit and the HUD.
        void beforeHud(const GSPrimitiveBatch &batch, ColorTarget *ct, bool wholeView)
        {
            const auto &prim = batch.state.prim;
            ct->scene = true;
            const bool near_ = static_cast<uint32_t>(batch.vertices[0].z) >= 0xFFFFF0u && !(prim.tme && !prim.fst && prim.fge);
            static const bool log = std::getenv("PS2X_HUD_LOG") != nullptr;
            if (ct->finished)
            {
                // PS2X_HUD_LOG=1: solid things or things in the fog after the split would be drawn over a finished picture.
                if (log && !near_ && (prim.fge || !prim.abe) && prim.type != GS_PRIM_SPRITE && prim.type != GS_PRIM_LINE && prim.type != GS_PRIM_LINESTRIP && batch.vertices[0].z != 0u && ct->late++ == 0u)
                    std::fprintf(stderr, "[hud] picture %llu: 3D after the split: type %d z %x texture %x fog %d see-through %d\n", (unsigned long long)m_frame, static_cast<int>(prim.type),
                                 static_cast<uint32_t>(batch.vertices[0].z), prim.tme ? static_cast<uint32_t>(batch.state.context.tex0.tbp0) : 0xFFFFFu, prim.fge ? 1 : 0, prim.abe ? 1 : 0);
                return;
            }
            if (!near_)
                return;
            if (!prim.tme && wholeView)
            {
                float lo = 1e30f, hi = -1e30f;
                for (uint32_t k = 0; k < batch.vertexCount; ++k)
                    lo = std::min(lo, batch.vertices[k].x), hi = std::max(hi, batch.vertices[k].x);
                if (hi - lo > 600.0f && prim.type != GS_PRIM_LINE && prim.type != GS_PRIM_LINESTRIP)
                    return; // the sheet
            }
            char what[60] = "HUD";
            if (log)
                std::snprintf(what, sizeof(what), "HUD: type %d texture %x", static_cast<int>(prim.type), prim.tme ? static_cast<uint32_t>(batch.state.context.tex0.tbp0) : 0xFFFFFu);
            drawGiantLamps(ct, batch.state.context.zbuf.zbp);
            finishPicture(*ct, what);
        }

        bool finishReady()
        {
            if (m_finishFailed || m_finishPs[1])
                return !m_finishFailed;
            auto compile = [&](const char *entry, const char *target) {
                ID3DBlob *code = nullptr, *err = nullptr;
                if (FAILED(cachedD3DCompile(kFinishShader, sizeof(kFinishShader) - 1, "gs_hw_finish.hlsl", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err)))
                    std::fprintf(stderr, "[hw] finish shader compile failed: %s\n", err ? static_cast<const char *>(err->GetBufferPointer()) : "?");
                hwRelease(err);
                return code;
            };
            ID3DBlob *vs = compile("vsMain", "vs_5_0"), *glow = compile("psGlow", "ps_5_0"), *all = compile("psMain", "ps_5_0");
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = 64;
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            const bool ok = vs && glow && all && SUCCEEDED(m_dev->CreateBuffer(&bd, nullptr, &m_finishCb)) &&
                            SUCCEEDED(m_dev->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_finishVs)) &&
                            SUCCEEDED(m_dev->CreatePixelShader(glow->GetBufferPointer(), glow->GetBufferSize(), nullptr, &m_finishPs[0])) &&
                            SUCCEEDED(m_dev->CreatePixelShader(all->GetBufferPointer(), all->GetBufferSize(), nullptr, &m_finishPs[1]));
            hwRelease(vs), hwRelease(glow), hwRelease(all);
            m_finishFailed = !ok; // then ps2_present.inl does it, over everything, as before
            return ok;
        }

        // The small target picture belongs to the same look, without the glow.
        void finishPicture(ColorTarget &ct, const char *why)
        {
            flush();
            m_key = BatchKey{};
            if (!finishReady())
                return;
            const float glow = m_look.picture[1] * g_ps2xHwBloom.load(std::memory_order_relaxed) / 0.15f;
            if (!finishOne(ct, std::min(static_cast<uint32_t>(std::lround(640.0f * m_sx)), ct.w), std::min(224u * m_scaleY, ct.h), glow))
                return;
            ct.finished = true;
            if (m_windowShown[0] != 0u)
                if (ColorTarget *small_ = colorTarget(m_windowShown[0], 2u, m_windowShown[1], kWindowH))
                    finishOne(*small_, std::min(static_cast<uint32_t>(std::lround(kWindowW * m_sx)), small_->w), std::min(kWindowH * m_scaleY, small_->h), 0.0f);
            m_windowShown[0] = 0u;
            static const bool log = std::getenv("PS2X_HUD_LOG") != nullptr;
            static std::string last;
            if (log && last != why)
                std::fprintf(stderr, "[hud] picture %llu: finished before %s\n", (unsigned long long)m_frame, why), last = why;
        }

        bool finishOne(ColorTarget &ct, uint32_t w, uint32_t h, float glow)
        {
            // Without MSAA the picture is its own source: a copy is read instead.
            ID3D11ShaderResourceView *from = ct.srv;
            ID3D11Texture2D *copy = nullptr;
            ID3D11ShaderResourceView *copySrv = nullptr;
            ct.dirty = true;
            resolve(ct);
            if (!ct.resolved)
            {
                D3D11_TEXTURE2D_DESC td{};
                ct.tex->GetDesc(&td);
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &copy)) || FAILED(m_dev->CreateShaderResourceView(copy, nullptr, &copySrv)))
                {
                    hwRelease(copy);
                    return false;
                }
                m_ctx->CopyResource(copy, ct.tex);
                from = copySrv;
            }
            const uint32_t gw = (w + 3u) / 4u, gh = (h + 3u) / 4u;
            if (glow > 0.0f && (gw != m_glowW || gh != m_glowH))
            {
                hwRelease(m_glowSrv), hwRelease(m_glowRtv), hwRelease(m_glowTex);
                D3D11_TEXTURE2D_DESC td{};
                td.Width = gw, td.Height = gh, td.MipLevels = 1, td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
                td.SampleDesc.Count = 1;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
                const bool ok = SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &m_glowTex)) && SUCCEEDED(m_dev->CreateRenderTargetView(m_glowTex, nullptr, &m_glowRtv)) &&
                                SUCCEEDED(m_dev->CreateShaderResourceView(m_glowTex, nullptr, &m_glowSrv));
                m_glowW = ok ? gw : 0u, m_glowH = ok ? gh : 0u;
            }
            if (!m_glowSrv)
                glow = 0.0f;
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_finishCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
            {
                hwRelease(copySrv), hwRelease(copy);
                return false;
            }
            const float *const t = m_look.pictureTone;
            const float p[16] = {static_cast<float>(w), static_cast<float>(h), 1.0f / ct.w, 1.0f / ct.h, glow, m_look.picture[2], 1.0f / std::max(m_glowW, 1u), 1.0f / std::max(m_glowH, 1u),
                                 std::clamp(t[0], 0.0f, 1.0f), std::max(t[1], 0.01f), std::max(t[2], 0.1f), std::clamp(t[3], 0.0f, 0.5f), g_ps2xHwContrast.load(std::memory_order_relaxed), 1.5f * h / 1344.0f, 0.0f, 0.0f};
            std::memcpy(m.pData, p, sizeof(p));
            m_ctx->Unmap(m_finishCb, 0);
            ID3D11SamplerState *smooth = samplerState(1u);
            m_ctx->IASetInputLayout(nullptr);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_finishVs, nullptr, 0);
            m_ctx->PSSetConstantBuffers(0, 1, &m_finishCb);
            m_ctx->PSSetSamplers(0, 1, &smooth);
            m_ctx->RSSetState(m_rs);
            m_ctx->OMSetDepthStencilState(m_ds[2], 0);
            const float none[4] = {};
            ID3D11ShaderResourceView *in[2] = {};
            for (int pass = glow > 0.0f ? 0 : 1; pass < 2; ++pass)
            {
                const uint32_t pw = pass ? w : gw, ph = pass ? h : gh;
                const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(pw), static_cast<float>(ph), 0.0f, 1.0f};
                const D3D11_RECT all{0, 0, static_cast<LONG>(pw), static_cast<LONG>(ph)};
                in[0] = in[1] = nullptr;
                m_ctx->PSSetShaderResources(0, 2, in);
                m_ctx->RSSetViewports(1, &vp);
                m_ctx->RSSetScissorRects(1, &all);
                m_ctx->OMSetBlendState(blendState(kBlendNone | ((D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE) << 8)), none, 0xFFFFFFFFu);
                m_ctx->OMSetRenderTargets(1, pass ? &ct.rtv : &m_glowRtv, nullptr);
                in[0] = from, in[1] = pass && glow > 0.0f ? m_glowSrv : nullptr;
                m_ctx->PSSetShaderResources(0, 2, in);
                m_ctx->PSSetShader(m_finishPs[pass], nullptr, 0);
                m_ctx->Draw(3, 0);
            }
            in[0] = in[1] = nullptr;
            m_ctx->PSSetShaderResources(0, 2, in);
            hwRelease(copySrv), hwRelease(copy);
            m_detailOn = false;
            ct.dirty = true;
            m_vuBound = false;
            m_vuLastCt = nullptr;
            m_vuLastDt = nullptr;
            return true;
        }

        // The top-left sw x sh of ct, box-filtered (4x4 bilinear taps over each output pixel's footprint) into
        // m_down's top-left dw x dh. Every flush rebinds the whole pipeline, so the state set here needs no restore.
        bool downscale(ColorTarget &ct, uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh)
        {
            if (m_downFailed)
                return false;
            if (!m_downPs)
            {
                static const char kSrc[] = R"(
Texture2D src : register(t0);
SamplerState smp : register(s0);
cbuffer P : register(b0) { float2 regionSize; float2 outSize; float2 texSize; float2 pad; };
float4 vsMain(uint id : SV_VertexID) : SV_Position
{
    float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}
float4 psMain(float4 pos : SV_Position) : SV_Target
{
    float2 scale = regionSize / outSize;            // source pixels per output pixel
    float2 base = (pos.xy - 0.5) * scale;           // footprint's top-left, in source pixels
    float3 acc = 0.0;
    [unroll] for (int y = 0; y < 4; ++y)
        [unroll] for (int x = 0; x < 4; ++x)
        {
            float2 sp = clamp(base + (float2(x, y) + 0.5) * scale * 0.25, 0.5, regionSize - 0.5);
            acc += src.SampleLevel(smp, sp / texSize, 0.0).rgb;
        }
    return float4(acc / 16.0, 1.0);
}
)";
                ID3DBlob *vsb = nullptr, *psb = nullptr, *err = nullptr;
                bool ok = SUCCEEDED(cachedD3DCompile(kSrc, sizeof(kSrc) - 1, "gs_hw_downscale.hlsl", nullptr, nullptr, "vsMain", "vs_5_0",
                                               D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsb, &err));
                hwRelease(err);
                ok = ok && SUCCEEDED(cachedD3DCompile(kSrc, sizeof(kSrc) - 1, "gs_hw_downscale.hlsl", nullptr, nullptr, "psMain", "ps_5_0",
                                                D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psb, &err));
                hwRelease(err);
                ok = ok && SUCCEEDED(m_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &m_downVs));
                ok = ok && SUCCEEDED(m_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &m_downPs));
                hwRelease(vsb);
                hwRelease(psb);
                D3D11_BUFFER_DESC bd{};
                bd.ByteWidth = 32;
                bd.Usage = D3D11_USAGE_DYNAMIC;
                bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
                bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                ok = ok && SUCCEEDED(m_dev->CreateBuffer(&bd, nullptr, &m_downCb));
                D3D11_SAMPLER_DESC sd{};
                sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
                sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
                sd.MaxLOD = D3D11_FLOAT32_MAX;
                ok = ok && SUCCEEDED(m_dev->CreateSamplerState(&sd, &m_downSmp));
                D3D11_RASTERIZER_DESC rd{};
                rd.FillMode = D3D11_FILL_SOLID;
                rd.CullMode = D3D11_CULL_NONE;
                rd.DepthClipEnable = TRUE;
                ok = ok && SUCCEEDED(m_dev->CreateRasterizerState(&rd, &m_downRs));
                if (!ok)
                {
                    std::fprintf(stderr, "[hw] downscale pass unavailable: captures are read back at full size\n");
                    m_downFailed = true;
                    return false;
                }
            }
            if (!m_down || m_downW < dw || m_downH < dh)
            {
                hwRelease(m_downRtv);
                hwRelease(m_down);
                D3D11_TEXTURE2D_DESC td{};
                td.Width = std::max(dw, m_downW);
                td.Height = std::max(dh, m_downH);
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_RENDER_TARGET;
                if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &m_down)) ||
                    FAILED(m_dev->CreateRenderTargetView(m_down, nullptr, &m_downRtv)))
                {
                    hwRelease(m_downRtv);
                    hwRelease(m_down);
                    m_downW = m_downH = 0;
                    return false;
                }
                m_downW = td.Width;
                m_downH = td.Height;
            }
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_downCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)))
                return false;
            const float params[8] = {static_cast<float>(sw), static_cast<float>(sh), static_cast<float>(dw), static_cast<float>(dh),
                                     static_cast<float>(ct.w), static_cast<float>(ct.h), 0.0f, 0.0f};
            std::memcpy(m.pData, params, sizeof(params));
            m_ctx->Unmap(m_downCb, 0);

            m_ctx->OMSetRenderTargets(1, &m_downRtv, nullptr);
            m_ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
            m_ctx->OMSetDepthStencilState(nullptr, 0);
            m_ctx->IASetInputLayout(nullptr);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_downVs, nullptr, 0);
            m_ctx->PSSetShader(m_downPs, nullptr, 0);
            m_ctx->PSSetConstantBuffers(0, 1, &m_downCb);
            m_ctx->PSSetSamplers(0, 1, &m_downSmp);
            m_ctx->PSSetShaderResources(0, 1, &ct.srv);
            m_ctx->RSSetState(m_downRs);
            const D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(dw), static_cast<float>(dh), 0.0f, 1.0f};
            m_ctx->RSSetViewports(1, &vp);
            m_ctx->Draw(3, 0);
            ID3D11ShaderResourceView *none = nullptr;
            m_ctx->PSSetShaderResources(0, 1, &none);
            m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
            m_vuBound = false;
            ++m_stats.downscales;
            return true;
        }

        void resolve(ColorTarget &ct)
        {
            if (!ct.resolved || !ct.dirty)
                return;
            m_ctx->ResolveSubresource(ct.resolved, 0, ct.tex, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
            ct.dirty = false;
        }

        // A native rectangle [x0, x1) x [y0, y1) in target pixels, clipped to the target.
        D3D11_RECT scaledRect(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, const ColorTarget &ct) const
        {
            D3D11_RECT r{};
            r.left = static_cast<LONG>(std::lround(x0 * m_sx));
            r.top = static_cast<LONG>(y0 * m_scaleY);
            r.right = static_cast<LONG>(std::min<long>(std::lround(x1 * m_sx), static_cast<long>(ct.w)));
            r.bottom = static_cast<LONG>(std::min<uint32_t>(y1 * m_scaleY, ct.h));
            return r;
        }

        void dropWaiting()
        {
            bool flushed = false;
            m_lastTexture = nullptr;
            for (auto *map : {&m_textures, &m_byContent})
                for (auto it = map->begin(); it != map->end();)
                {
                    if (!it->second.waiting)
                    {
                        ++it;
                        continue;
                    }
                    if (!flushed)
                    {
                        flush();
                        m_key = BatchKey{};
                        flushed = true;
                    }
                    hwRelease(it->second.srv);
                    hwRelease(it->second.tex);
                    it = map->erase(it);
                }
        }

        void dropTextures()
        {
            m_lastTexture = nullptr;
            for (auto *map : {&m_textures, &m_byContent})
            {
                for (auto &kv : *map)
                {
                    hwRelease(kv.second.srv);
                    hwRelease(kv.second.tex);
                }
                map->clear();
            }
        }

        // The target asked for last, for the next triangle: nothing is taken out of m_color and m_depth but in dropTargets.
        struct LastTarget { uint32_t fbp, fbw, psm, height, scale, scaleY; float sx; ColorTarget *target = nullptr; } m_lastColor{};
        struct LastDepth { uint32_t zbp, w, h; DepthTarget *target = nullptr; } m_lastDepth{};
        ColorTarget *colorTarget(uint32_t fbp, uint32_t fbw, uint32_t psm, uint32_t neededHeight)
        {
            LastTarget &l = m_lastColor;
            if (!l.target || l.fbp != fbp || l.fbw != fbw || l.psm != psm || l.height != neededHeight || l.scale != m_scale || l.scaleY != m_scaleY || l.sx != m_sx)
                l = LastTarget{fbp, fbw, psm, neededHeight, m_scale, m_scaleY, m_sx, findColorTarget(fbp, fbw, psm, neededHeight)};
            return l.target;
        }
        ColorTarget *findColorTarget(uint32_t fbp, uint32_t fbw, uint32_t psm, uint32_t neededHeight)
        {
            const uint64_t key = static_cast<uint64_t>(fbp) | (static_cast<uint64_t>(fbw) << 16) | (static_cast<uint64_t>(psm) << 24);
            // Full-size buffers hold 448 lines, or 224 when the game draws line-doubled fields.
            const uint32_t minLines = fbw >= 10u ? 448u * m_scale / m_scaleY : 1u;
            uint32_t nativeH = std::max<uint32_t>(neededHeight, minLines);
            nativeH = roundUp32(std::min<uint32_t>(nativeH, 2048u));
            const uint32_t w = static_cast<uint32_t>(std::ceil(fbw * 64u * m_sx));
            const uint32_t h = nativeH * m_scaleY;
            auto it = m_color.find(key);
            if (it != m_color.end() && it->second.h >= h)
                return &it->second;

            ColorTarget fresh;
            fresh.fbp = fbp;
            fresh.fbw = fbw;
            fresh.psm = psm;
            fresh.w = w;
            fresh.h = h;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = m_msaa;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_RENDER_TARGET | (m_msaa > 1u ? 0u : D3D11_BIND_SHADER_RESOURCE);
            bool ok = SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &fresh.tex)) &&
                      SUCCEEDED(m_dev->CreateRenderTargetView(fresh.tex, nullptr, &fresh.rtv));
            if (ok && m_msaa > 1u)
            {
                td.SampleDesc.Count = 1;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                ok = SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &fresh.resolved));
            }
            if (ok)
                ok = SUCCEEDED(m_dev->CreateShaderResourceView(fresh.single(), nullptr, &fresh.srv));
            if (!ok)
            {
                hwRelease(fresh.srv);
                hwRelease(fresh.resolved);
                hwRelease(fresh.rtv);
                hwRelease(fresh.tex);
                return nullptr;
            }
            const float black[4] = {0, 0, 0, 0};
            m_ctx->ClearRenderTargetView(fresh.rtv, black);
            if (it != m_color.end())
            {
                // Grow: keep what was drawn so far.
                flush();
                D3D11_BOX box{0, 0, 0, it->second.w, it->second.h, 1};
                m_ctx->CopySubresourceRegion(fresh.tex, 0, 0, 0, 0, it->second.tex, 0, &box);
                fresh.dirty = true;
                if (m_key.ct == &it->second)
                    m_key.ct = nullptr;
                if (m_key.srv == it->second.srv)
                    m_key.srv = nullptr;
                hwRelease(it->second.srv);
                hwRelease(it->second.resolved);
                hwRelease(it->second.rtv);
                hwRelease(it->second.tex);
                it->second = fresh;
                return &it->second;
            }
            return &m_color.emplace(key, fresh).first->second;
        }

        DepthTarget *depthTarget(uint32_t zbp, uint32_t w, uint32_t h)
        {
            LastDepth &l = m_lastDepth;
            if (!l.target || l.zbp != zbp || l.w != w || l.h != h)
                l = LastDepth{zbp, w, h, findDepthTarget(zbp, w, h)};
            return l.target;
        }
        DepthTarget *findDepthTarget(uint32_t zbp, uint32_t w, uint32_t h)
        {
            const uint64_t key = static_cast<uint64_t>(zbp) | (static_cast<uint64_t>(w) << 16) | (static_cast<uint64_t>(h) << 40);
            auto it = m_depth.find(key);
            if (it != m_depth.end())
                return &it->second;
            DepthTarget fresh;
            fresh.zbp = zbp;
            fresh.w = w;
            fresh.h = h;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w;
            td.Height = h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R32_TYPELESS; // read by the clouds
            td.SampleDesc.Count = m_msaa;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
            D3D11_DEPTH_STENCIL_VIEW_DESC vd{};
            vd.Format = DXGI_FORMAT_D32_FLOAT;
            vd.ViewDimension = m_msaa > 1u ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
            D3D11_SHADER_RESOURCE_VIEW_DESC rd{};
            rd.Format = DXGI_FORMAT_R32_FLOAT;
            rd.ViewDimension = m_msaa > 1u ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
            rd.Texture2D.MipLevels = 1;
            if (m_msaa > 1u)
                rd.Texture2DMS = {};
            if (FAILED(m_dev->CreateTexture2D(&td, nullptr, &fresh.tex)) ||
                FAILED(m_dev->CreateDepthStencilView(fresh.tex, &vd, &fresh.dsv)) ||
                FAILED(m_dev->CreateShaderResourceView(fresh.tex, &rd, &fresh.srv)))
            {
                hwRelease(fresh.srv);
                hwRelease(fresh.dsv);
                hwRelease(fresh.tex);
                return nullptr;
            }
            m_ctx->ClearDepthStencilView(fresh.dsv, D3D11_CLEAR_DEPTH, 0.0f, 0);
            m_zbps.insert(zbp);
            return &m_depth.emplace(key, fresh).first->second;
        }

        // The console gives corners in sixteenths of its big pixels, so the direction of a small face, worked out from them, jumps by some degrees from picture
        // to picture (every tenth by more than ten): from close by its reflections flickered. On the player's plane each face is known again (its place in the
        // skin's picture, and where it is on the plane), and its direction, as the plane has it, is the mean of the last pictures; big ones count more.
        struct SkinFace { float at[3], n[3], weight; uint64_t frame; float round[3][3] = {}; uint64_t rounded[3] = {}; bool again = false; };
        std::unordered_multimap<uint64_t, SkinFace> m_skinFaces;
        uint64_t m_skinSwept = 0;
        std::vector<std::pair<SkinFace *, std::array<uint8_t, 3>>> m_skinNow; // of this batch's faces: what is remembered, and which of its corners each is
        float m_skinTurn[3][3] = {}; // from the camera's axes to the plane's
        template <typename Face>
        void steadySkin(Face *faces, uint32_t count, float mx, float my, float wx, float wy)
        {
            m_skinNow.assign(count, {});
            static const bool off = std::getenv("PS2X_SKIN_STEADY") != nullptr && std::getenv("PS2X_SKIN_STEADY")[0] == '0';
            const Ps2xCamera &c = m_camera;
            if (off || !c.known || c.planeAxes[2][0] * c.planeAxes[2][0] + c.planeAxes[2][1] * c.planeAxes[2][1] + c.planeAxes[2][2] * c.planeAxes[2][2] < 0.5f)
                return;
            auto &turn = m_skinTurn;
            float from[3];
            for (int k = 0; k < 3; ++k)
            {
                from[k] = 0.0f;
                for (int j = 0; j < 3; ++j)
                {
                    turn[k][j] = c.planeAxes[k][0] * c.axes[j][0] + c.planeAxes[k][1] * c.axes[j][1] + c.planeAxes[k][2] * c.axes[j][2];
                    from[k] += c.planeAxes[k][j] * (c.place[j] - c.planeAt[j]);
                }
            }
            if (m_frame - m_skinSwept > 600u || m_frame < m_skinSwept)
            {
                m_skinSwept = m_frame;
                std::erase_if(m_skinFaces, [&](const auto &e) { return e.second.frame + 300u < m_frame; });
            }
            for (uint32_t t = 0; t < count; ++t)
            {
                Face &f = faces[t];
                if (!(f.size > 0.0f))
                    continue;
                const HwVertex *v = &m_pending[t * 3u];
                float at[3] = {}, longest = 0.0f;
                uint64_t id[3];
                std::array<uint8_t, 3> corner{0, 1, 2};
                for (int k = 0; k < 3; ++k)
                {
                    const float away = 1.0f / v[k].q, p[3] = {(v[k].x - mx) / wx * away, (v[k].y - my) / wy * away, away};
                    for (int j = 0; j < 3; ++j)
                        at[j] += (turn[j][0] * p[0] + turn[j][1] * p[1] + turn[j][2] * p[2] + from[j]) / 3.0f;
                    const HwVertex &o = v[(k + 1) % 3];
                    longest = std::max(longest, (o.x - v[k].x) * (o.x - v[k].x) + (o.y - v[k].y) * (o.y - v[k].y));
                }
                longest = std::sqrt(longest);
                if (!c.parked && at[0] * at[0] + at[1] * at[1] + at[2] * at[2] > 25.0f * 25.0f)
                    continue; // another plane
                for (int k = 0; k < 3; ++k)
                    id[k] = static_cast<uint64_t>(_mm_cvtss_si32(_mm_set_ss(v[k].s / v[k].q * 2048.0f)) & 0xFFFFFF) << 24u | static_cast<uint64_t>(_mm_cvtss_si32(_mm_set_ss(v[k].t / v[k].q * 2048.0f)) & 0xFFFFFF);
                for (int k = 0; k < 3; ++k)
                    corner[k] = static_cast<uint8_t>((id[(k + 1) % 3] < id[k]) + (id[(k + 2) % 3] < id[k]));
                std::sort(id, id + 3);
                uint64_t key = 0xCBF29CE484222325ull;
                for (uint64_t i : id)
                    key = (key ^ i) * 0x100000001B3ull, key ^= key >> 29u;
                float n[3];
                for (int j = 0; j < 3; ++j)
                    n[j] = turn[j][0] * f.n[0] + turn[j][1] * f.n[1] + turn[j][2] * f.n[2];
                const float high = f.size / std::max(longest, 1e-3f) / m_scaleY; // of the triangle, in the game's lines: a direction is as good as this is big
                const float weight = std::min(high * high, 400.0f) + 1e-4f;
                SkinFace *best = nullptr;
                // Metres. Places are good to a centimetre; flaps and wings move by a few each picture. The parts of an engine's ring have the same piece of
                // picture 15 cm apart and 22 degrees round: with a wider limit they took each other's light in turns.
                float nearest = 0.08f * 0.08f;
                // Where the plane is not exactly where we think (replay, opening film), no face is known again and each picture remembered all of them anew: the lists
                // grew to hundreds and took half the drawing thread's time. One that was seen only once, two pictures ago or more, is used for the new one.
                SkinFace *spare = nullptr;
                const auto range = m_skinFaces.equal_range(key);
                for (auto i = range.first; i != range.second; ++i)
                    if (SkinFace &old = i->second; old.frame + (old.again ? 300u : 2u) < m_frame)
                        spare = &old;
                for (auto i = range.first; i != range.second; ++i)
                    if (const float dx = i->second.at[0] - at[0], dy = i->second.at[1] - at[1], dz = i->second.at[2] - at[2], d = dx * dx + dy * dy + dz * dz; d < nearest)
                        nearest = d, best = &i->second;
                if (!best && spare)
                {
                    *spare = SkinFace{{at[0], at[1], at[2]}, {n[0], n[1], n[2]}, weight, m_frame};
                    m_skinNow[t] = {spare, corner};
                    continue;
                }
                if (!best)
                {
                    m_skinNow[t] = {&m_skinFaces.emplace(key, SkinFace{{at[0], at[1], at[2]}, {n[0], n[1], n[2]}, weight, m_frame})->second, corner};
                    continue;
                }
                m_skinNow[t] = {best, corner};
                const float side = n[0] * best->n[0] + n[1] * best->n[1] + n[2] * best->n[2] < 0.0f ? -1.0f : 1.0f; // turned toward the eye: not always the same way
                if (best->frame != m_frame) // drawn again in another pass: only once a picture
                {
                    best->weight = std::min(best->weight, weight * 12.0f);
                    const float part = weight / (best->weight + weight);
                    float len = 0.0f;
                    for (int j = 0; j < 3; ++j)
                    {
                        best->n[j] += (n[j] * side - best->n[j]) * part;
                        best->at[j] += (at[j] - best->at[j]) * 0.6f;
                        len += best->n[j] * best->n[j];
                    }
                    len = std::sqrt(std::max(len, 1e-12f));
                    for (float &x : best->n)
                        x /= len;
                    best->weight += weight;
                    best->frame = m_frame;
                    best->again = true;
                }
                for (int j = 0; j < 3; ++j)
                    f.n[j] = (turn[0][j] * best->n[0] + turn[1][j] * best->n[1] + turn[2][j] * best->n[2]) * side; // the side that is seen now
            }
        }

        // The same for a rounded corner: its faces count by their size in the picture, and that of the small ones jumps too.
        void steadyCorner(uint32_t which)
        {
            auto &[face, corner] = m_skinNow[which / 3u];
            if (!face)
                return;
            const int c = corner[which % 3u];
            float *const kept = face->round[c], *const n = m_pending[which].n, now[3] = {
                m_skinTurn[0][0] * n[0] + m_skinTurn[0][1] * n[1] + m_skinTurn[0][2] * n[2],
                m_skinTurn[1][0] * n[0] + m_skinTurn[1][1] * n[1] + m_skinTurn[1][2] * n[2],
                m_skinTurn[2][0] * n[0] + m_skinTurn[2][1] * n[1] + m_skinTurn[2][2] * n[2]};
            const bool fresh = face->rounded[c] + 30u < m_frame || kept[0] * now[0] + kept[1] * now[1] + kept[2] * now[2] < 0.3f; // not seen for a while, or the other side
            if (fresh || face->rounded[c] != m_frame)
            {
                float len = 0.0f;
                for (int j = 0; j < 3; ++j)
                    kept[j] += (now[j] - kept[j]) * (fresh ? 1.0f : 0.12f), len += kept[j] * kept[j];
                len = std::sqrt(std::max(len, 1e-12f));
                for (int j = 0; j < 3; ++j)
                    kept[j] /= len;
                face->rounded[c] = m_frame;
            }
            for (int j = 0; j < 3; ++j)
                n[j] = m_skinTurn[0][j] * kept[0] + m_skinTurn[1][j] * kept[1] + m_skinTurn[2][j] * kept[2];
        }

        // For skinSheen: the mean direction of the faces that meet in a corner, so that a nose of twelve flat sides mirrors like a round one.
        // Faces more than about 50 degrees apart stay an edge. Each counts by its size in the picture: one that turns away fades out, no jump.
        void roundCorners(bool window)
        {
            const float mx = (window ? m_windowMid[0] : 320.0f) * m_sx, my = (window ? m_windowMid[1] : 112.0f) * m_scaleY;
            const float wx = (window ? m_windowView[0] : m_viewX) * m_sx, wy = (window ? m_windowView[1] : m_viewY) * m_scaleY;
            const uint32_t count = static_cast<uint32_t>(m_pending.size() / 3u * 3u);
            if (!(wx != 0.0f && wy != 0.0f) || count < 3u)
                return;
            struct Face { float n[3], size; };
            static std::vector<Face> faces;
            static std::vector<uint32_t> order;
            faces.assign(count / 3u, Face{});
            order.clear();
            for (uint32_t t = 0; t < count; t += 3u)
            {
                double p[3][3];
                bool good = true;
                for (uint32_t k = 0; k < 3u; ++k)
                {
                    const HwVertex &v = m_pending[t + k];
                    good = good && v.q > 1.0f / 900.0f && v.q < 10.0f;
                    const double away = 1.0 / std::max(v.q, 1e-6f);
                    p[k][0] = (v.x - mx) / wx * away, p[k][1] = (v.y - my) / wy * away, p[k][2] = away;
                }
                const HwVertex *v = &m_pending[t];
                const float size = std::fabs((v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y));
                if (!good || !(size >= 1e-3f))
                    continue;
                double a[3], b[3];
                for (int k = 0; k < 3; ++k)
                    a[k] = p[1][k] - p[0][k], b[k] = p[2][k] - p[0][k];
                double n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
                double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (!(len > 1e-9))
                    continue;
                if (n[0] * p[0][0] + n[1] * p[0][1] + n[2] * p[0][2] > 0.0)
                    len = -len;
                faces[t / 3u] = Face{{static_cast<float>(n[0] / len), static_cast<float>(n[1] / len), static_cast<float>(n[2] / len)}, size};
                order.insert(order.end(), {t, t + 1u, t + 2u});
            }
            m_skinNow.clear();
            if (!window && m_key.ps.light[1] > 1.5f && m_key.ps.light[1] < 4.5f)
                steadySkin(faces.data(), count / 3u, mx, my, wx, wy);
            // Corners at the same place are brought together: a table of places, each with the list of its corners (sorting took three times as long).
            struct Place { float x, y, q; uint32_t first, last; };
            static std::vector<Place> places;
            static std::vector<uint32_t> table, next, together;
            places.clear();
            const uint32_t slots = std::bit_ceil(static_cast<uint32_t>(order.size()) * 2u + 16u);
            table.assign(slots, 0u);
            next.assign(count, ~0u);
            for (const uint32_t k : order)
            {
                const HwVertex &v = m_pending[k];
                const float at[3] = {v.x + 0.0f, v.y + 0.0f, v.q}; // -0 and 0 are the same place
                uint32_t bits[3];
                std::memcpy(bits, at, sizeof(bits));
                uint64_t h = (bits[0] * 0x9E3779B97F4A7C15ull) ^ (bits[1] * 0xC2B2AE3D27D4EB4Full) ^ (bits[2] * 0x165667B19E3779F9ull);
                h ^= h >> 32;
                uint32_t slot = static_cast<uint32_t>(h) & (slots - 1u);
                for (; table[slot] != 0u; slot = (slot + 1u) & (slots - 1u))
                    if (const Place &p = places[table[slot] - 1u]; p.x == at[0] && p.y == at[1] && p.q == at[2])
                        break;
                if (table[slot] == 0u)
                {
                    places.push_back({at[0], at[1], at[2], k, k});
                    table[slot] = static_cast<uint32_t>(places.size());
                }
                else
                {
                    Place &p = places[table[slot] - 1u];
                    next[p.last] = k;
                    p.last = k;
                }
            }
            together.clear();
            for (const Place &p : places)
                for (uint32_t k = p.first; k != ~0u; k = next[k])
                    together.push_back(k);
            order.swap(together);
            const auto samePlace = [&](uint32_t a, uint32_t b) { const HwVertex &v = m_pending[a], &w = m_pending[b]; return v.x == w.x && v.y == w.y && v.q == w.q; };
            for (size_t i = 0, j; i < order.size(); i = j)
            {
                for (j = i + 1u; j < order.size() && samePlace(order[j], order[i]);)
                    ++j;
                for (size_t a = i; a < j; ++a)
                {
                    const Face &mine = faces[order[a] / 3u];
                    float sum[3] = {};
                    for (size_t b = i; b < j; ++b)
                    {
                        const Face &f = faces[order[b] / 3u];
                        const float same = std::clamp((mine.n[0] * f.n[0] + mine.n[1] * f.n[1] + mine.n[2] * f.n[2] - 0.55f) / 0.2f, 0.0f, 1.0f);
                        for (int k = 0; k < 3; ++k)
                            sum[k] += f.n[k] * f.size * same;
                    }
                    const float len = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
                    for (int k = 0; k < 3 && len > 0.0f; ++k)
                        m_pending[order[a]].n[k] = sum[k] / len;
                    if (len > 0.0f && !m_skinNow.empty())
                        steadyCorner(order[a]);
                }
            }
            // PS2X_SKIN_LOG=<file>: every corner of the planes' skins with its direction, for tests/skin.py, jumps.py
            static FILE *const skinLog = std::getenv("PS2X_SKIN_LOG") ? std::fopen(std::getenv("PS2X_SKIN_LOG"), "wb") : nullptr;
            if (skinLog && !window && m_key.ps.light[1] > 1.5f)
                for (uint32_t t = 0; t < count; t += 3u)
                    if (faces[t / 3u].size > 0.0f)
                        for (uint32_t k = 0; k < 3u; ++k)
                        {
                            const HwVertex &v = m_pending[t + k];
                            const float row[14] = {static_cast<float>(m_frame), static_cast<float>(t), v.s / v.q, v.t / v.q, v.x, v.y, v.q, v.n[0], v.n[1], v.n[2], faces[t / 3u].n[0], faces[t / 3u].n[1], faces[t / 3u].n[2], faces[t / 3u].size};
                            std::fwrite(row, 4, 14, skinLog);
                        }
        }

        void flush()
        {
            flushPending();
            if (!std::exchange(m_smokeNext, false) && m_smokeCt)
                laySmoke();
        }
#include "gs_hw_smoke.inl"
        void flushPending()
        {
            if (m_pending.empty() || !m_key.ct)
            {
                m_pending.clear();
                return;
            }
            const uint32_t count = static_cast<uint32_t>(m_pending.size());
            // Integer depth (see psMain): every primitive is a list of triangles; each carries its first vertex's
            // integer Z and the per-vertex difference from it. z holds Z / 2^32, exact for the game's Z24 values.
            // The corners are first put in a fixed order (by y, then x): the GPU's interpolation depends on corner
            // order, so a surface drawn again in another pass with its corners rotated got depths a hair apart, and
            // where the true Z sat on a whole number the passes rounded differently: fine moving hatching on
            // runways. Culling is off for this path, so the winding change is harmless.
            auto before = [](const HwVertex &a, const HwVertex &b) { return a.y < b.y || (a.y == b.y && a.x < b.x); };
            for (uint32_t t = 0; t + 3u <= count; t += 3u)
            {
                HwVertex *tri = &m_pending[t];
                if (before(tri[1], tri[0])) std::swap(tri[0], tri[1]);
                if (before(tri[2], tri[1])) std::swap(tri[1], tri[2]);
                if (before(tri[1], tri[0])) std::swap(tri[0], tri[1]);
                const double base = std::floor(static_cast<double>(m_pending[t].z) * 4294967296.0);
                for (uint32_t k = 0; k < 3u; ++k)
                {
                    HwVertex &v = m_pending[t + k];
                    v.zb = static_cast<float>(base);
                    v.zd = static_cast<float>(static_cast<double>(v.z) * 4294967296.0 - base);
                }
            }
            if (m_key.ps.sky[3] > 0.0f && m_look.toSun[3] > 0.0f && !m_oldGrain)
                roundCorners(m_key.ps.window != 0u);
            if (m_key.ps.sky[3] > 0.0f && m_key.ps.light[1] > 1.5f && m_key.ps.light[1] < 4.5f)
                for (uint32_t t = 0; t + 3u <= count; t += 3u)
                {
                    HwVertex *v = &m_pending[t];
                    const float two = std::fabs((v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y)), wide = m_scaleY / 16.0f + 0.5f;
                    for (uint32_t k = 0; k < 3u; ++k)
                    {
                        const HwVertex &a = v[(k + 1u) % 3u], &b = v[(k + 2u) % 3u];
                        v[k].rim[0] = v[k].rim[1] = v[k].rim[2] = 0.0f;
                        v[k].rim[k] = two / std::max(std::hypot(a.x - b.x, a.y - b.y), 1e-3f) / wide; // from this corner to the edge across
                    }
                }
            if (m_key.soft && !beginSmoke(m_key.ct, m_key.dt))
                m_key.soft = false;
            D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
            if (m_vbPos + count > kVbVertices)
            {
                mapType = D3D11_MAP_WRITE_DISCARD;
                m_vbPos = 0;
            }
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(m_ctx->Map(m_vb, 0, mapType, 0, &m)))
            {
                m_pending.clear();
                return;
            }
            std::memcpy(static_cast<HwVertex *>(m.pData) + m_vbPos, m_pending.data(), count * sizeof(HwVertex));
            m_ctx->Unmap(m_vb, 0);

            writeParams(m_key.ps, 0u);
            if (m_key.ps.ground[2] > 0.0f || m_key.ps.light[0] > 0.0f || m_key.ps.sky[0] != 0.0f || needsDetail(m_key.ps))
                bindDetail();
            const UINT stride = sizeof(HwVertex), offset = 0;
            m_ctx->IASetVertexBuffers(0, 1, &m_vb, &stride, &offset);
            m_ctx->IASetInputLayout(m_layout);
            m_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            m_ctx->VSSetShader(m_vs, nullptr, 0);
            m_ctx->VSSetConstantBuffers(0, 1, &m_cb);
            m_ctx->PSSetShader(m_ps, nullptr, 0);
            m_ctx->PSSetConstantBuffers(0, 1, &m_cb);
            ID3D11SamplerState *smp = samplerState(m_key.sampler);
            m_ctx->PSSetSamplers(0, 1, &smp);
            m_ctx->RSSetState(m_rs);
            D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(m_key.ct->w), static_cast<float>(m_key.ct->h), 0.0f, 1.0f};
            m_ctx->RSSetViewports(1, &vp);
            m_ctx->RSSetScissorRects(1, &m_key.sc);
            const float f = std::min(m_key.fix, 1.0f);
            const float blendFactor[4] = {f, f, f, f};
            ID3D11BlendState *bs = blendState(m_key.blend);
            m_ctx->OMSetBlendState(bs ? bs : m_bs, blendFactor, 0xFFFFFFFFu);
            m_ctx->OMSetDepthStencilState(m_ds[m_key.ds], 0);
            if (m_key.soft)
            {
                const float less = static_cast<float>(m_smokeLess);
                vp.Width /= less, vp.Height /= less;
                m_ctx->RSSetViewports(1, &vp);
                float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
                for (const HwVertex &v : m_pending)
                    x0 = std::min(x0, v.x), y0 = std::min(y0, v.y), x1 = std::max(x1, v.x), y1 = std::max(y1, v.y);
                const LONG l = static_cast<LONG>(m_smokeLess);
                const D3D11_RECT &sc = m_key.sc;
                const D3D11_RECT lessRect{sc.left / l, sc.top / l, (sc.right + l - 1) / l, (sc.bottom + l - 1) / l};
                m_ctx->RSSetScissorRects(1, &lessRect);
                m_smokePart.left = std::min(m_smokePart.left, std::max(sc.left, static_cast<LONG>(std::clamp(x0, -1e6f, 1e6f)) - 2 * l));
                m_smokePart.top = std::min(m_smokePart.top, std::max(sc.top, static_cast<LONG>(std::clamp(y0, -1e6f, 1e6f)) - 2 * l));
                m_smokePart.right = std::max(m_smokePart.right, std::min(sc.right, static_cast<LONG>(std::clamp(x1, -1e6f, 1e6f)) + 2 * l));
                m_smokePart.bottom = std::max(m_smokePart.bottom, std::min(sc.bottom, static_cast<LONG>(std::clamp(y1, -1e6f, 1e6f)) + 2 * l));
                ID3D11BlendState *over = blendState((m_key.blend & 0xFFu) | (D3D11_COLOR_WRITE_ENABLE_ALL << 8) | (1u << 16));
                m_ctx->OMSetBlendState(over, blendFactor, 0xFFFFFFFFu);
                m_ctx->OMSetRenderTargets(1, &m_smokeRtv, m_smokeDsv);
            }
            else
                m_ctx->OMSetRenderTargets(1, &m_key.ct->rtv, m_key.dt ? m_key.dt->dsv : nullptr);
            // After the render target is bound: a target sampled as a texture must not be bound for output.
            ID3D11ShaderResourceView *srv = m_key.ps.tme ? m_key.srv : nullptr;
            m_ctx->PSSetShaderResources(0, 1, &srv);
            if (m_key.surface)
                m_ctx->PSSetShaderResources(12, 1, &m_key.surface);
            countedDraw(count, 0u);
            m_vuBound = false;
            // AFAIL other than KEEP: pixels that fail the alpha test still write what AFAIL allows. Second pass
            // with the test inverted: FB_ONLY = colour+alpha, RGB_ONLY = colour, ZB_ONLY = depth only; only
            // ZB_ONLY writes depth.
            static const bool testOnePass = std::getenv("PS2X_TEST_ONE_PASS") != nullptr; // only to measure what the second pass costs
            if (m_key.ps.ate && m_key.ps.afail != 0u && !(testOnePass && m_key.ps.light[0] > 0.0f))
            {
                const uint32_t afail = m_key.ps.afail;
                uint32_t mask = D3D11_COLOR_WRITE_ENABLE_ALL;
                if (afail == 2u)
                    mask = 0u;
                else if (afail == 3u)
                    mask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
                mask &= (m_key.blend >> 8);
                const uint32_t ds = afail == 2u ? m_key.ds : (m_key.ds & ~1u);
                ID3D11BlendState *bs2 = blendState((m_key.blend & 0xFFu) | (mask << 8));
                m_ctx->OMSetBlendState(bs2 ? bs2 : m_bs, blendFactor, 0xFFFFFFFFu);
                m_ctx->OMSetDepthStencilState(m_ds[ds], 0);
                writeParams(m_key.ps, 1u);
                countedDraw(count, 1u);
            m_vuBound = false;
                ++m_stats.draws;
            }
            m_vbPos += count;
            m_pending.clear();
            m_key.ct->dirty = true;
            ++m_stats.draws;
        }

        void dropTargets()
        {
            m_pending.clear();
            m_key = BatchKey{};
            dropSmoke();
            if (m_ctx)
                m_ctx->OMSetRenderTargets(0, nullptr, nullptr);
            for (ScreenCopy &c : m_copies)
            {
                hwRelease(c.srv);
                hwRelease(c.tex);
                c = ScreenCopy{};
            }
            for (auto &kv : m_color)
            {
                hwRelease(kv.second.srv);
                hwRelease(kv.second.resolved);
                hwRelease(kv.second.rtv);
                hwRelease(kv.second.tex);
            }
            for (auto &kv : m_depth)
            {
                hwRelease(kv.second.srv);
                hwRelease(kv.second.dsv);
                hwRelease(kv.second.tex);
            }
            m_lastColor.target = nullptr;
            m_lastDepth.target = nullptr;
            m_color.clear();
            m_depth.clear();
            m_zbps.clear();
        }

        void dropReadback()
        {
            std::lock_guard<std::mutex> lock(m_readMutex);
            for (ReadSlot &slot : m_slots)
            {
                hwRelease(slot.tex);
                hwRelease(slot.done);
                slot = ReadSlot{};
            }
        }

        ID3D11Device *m_dev = nullptr;
        ID3D11DeviceContext *m_ctx = nullptr;
        ID3D11DeviceContext1 *m_ctx1 = nullptr;
        ID3D11VertexShader *m_vs = nullptr;
        ID3D11PixelShader *m_ps = nullptr;
        ID3D11InputLayout *m_layout = nullptr;
        static constexpr uint32_t kVuVbVerts = 65536;
        static constexpr uint32_t kVuIbIndices = 196608;
        ID3D11VertexShader *m_vu746cVS = nullptr;
        ID3D11InputLayout *m_vuLayout = nullptr;
        ID3D11Buffer *m_vuVb = nullptr;
        ID3D11Buffer *m_vuIb = nullptr;
        ID3D11Buffer *m_vuCb = nullptr;
        uint32_t m_vuVbPos = 0;
        uint32_t m_vuIbPos = 0;
        uint64_t m_vuDraws = 0;
        uint64_t m_vuPrims = 0;
        bool m_vuBound = false;
        ColorTarget *m_vuLastCt = nullptr;
        DepthTarget *m_vuLastDt = nullptr;
        uint32_t m_vuLastDs = 0xFFFFFFFFu;
        uint32_t m_vuLastBlend = 0xFFFFFFFFu;
        float m_vuLastFix = -1.0f;
        ID3D11ShaderResourceView *m_vuLastSrv = nullptr;
        uint32_t m_vuLastSampler = 0xFFFFFFFFu;
        D3D11_RECT m_vuLastSc{-1, -1, -1, -1};
        ID3D11Buffer *m_vb = nullptr;
        ID3D11Buffer *m_cb = nullptr;
        ID3D11RasterizerState *m_rs = nullptr;
        ID3D11RasterizerState *m_rsCullBack = nullptr;
        ID3D11RasterizerState *m_rsCullFront = nullptr;
        ID3D11BlendState *m_bs = nullptr;
        ID3D11DepthStencilState *m_ds[8] = {};

        uint32_t m_scale = 1;
        uint32_t m_scaleY = 1;
        std::map<uint64_t, ColorTarget> m_color;
        std::map<uint32_t, ID3D11BlendState *> m_blendStates;
        uint64_t m_nextTrim = 0, m_textureLimit = 1024ull << 20u; // see trimCache
        ScreenCopy m_copies[4];
        uint32_t m_nextCopy = 0;
        const ScreenCopy *m_srvCopy = nullptr; // the copy textureView returned
        std::unordered_map<uint64_t, CachedTexture> m_textures;
        CachedTexture *m_lastTexture = nullptr; // in m_textures: forgotten wherever something is taken out of it
        uint64_t m_lastTextureKey = 0;
        std::unordered_map<uint64_t, CachedTexture> m_byContent; // decoded texels -> texture, for keys that differ
        static constexpr size_t kTextureCacheMax = 3000u;
        uint64_t m_frame = 0; // captures so far, for least-recently-used eviction
        std::vector<uint32_t> m_decode;
        ID3D11SamplerState *m_samplers[16] = {};
        std::set<uint64_t> m_unmapped, m_unmappedTex;
        bool m_srvIsTarget = false;
        // Scenery: ground detail and haze (see scenery())
        static constexpr float kHazePerUnit = 1.0f / 13500.0f;
        float m_groundDetail = 0.0f, m_haze = 0.0f, m_light = 0.0f, m_clouds = 0.0f, m_sky = 0.0f;
        float m_sunWorld[3] = {0, 0, 0}, m_sun[4] = {0, 0, 0, 0}, m_viewX = 500.0f, m_viewY = 250.0f; // see takeCamera
        float m_boom[4][4] = {};
        std::vector<float> m_heights; // Ps2xLand's
        // See placeCamera and drawClouds.
        struct GroundPoint
        {
            float x, y, up, sx, sy, q;
            double z;
        };
        std::vector<GroundPoint> m_points, m_pointsMore, m_pointsFew; // corners of the land; other places on its grid; both, while there are few
        uint32_t m_pointSkip = 0;
        std::vector<std::array<float, 3>> m_corners; // landCorner
        uint64_t m_cornerFrame = ~0ull, m_cornerStep = 0;
        bool m_cornerFit = false;
        ID3D11ShaderResourceView *m_puffs = nullptr;
        bool m_puffsTried = false, m_puffsGoing = false;
        std::vector<GSPrimitiveBatch> m_puffQueue;
        std::vector<float> m_puffSizes[2];  // of each string, evened out over time; the whole view, the small window
        uint64_t m_puffPicture[2] = {};
        GSHwTexture m_puffTexture;
        bool m_vapourTried = false;
        std::vector<std::pair<GSPrimitiveBatch, GSHwTexture>> m_paneQueue; // see drawPanes
        bool m_cloudsDrawn = false, m_cloudsFresh = false, m_cloudsTried = false, m_cloudsByOwn = false;
        int m_glows[2] = {}, m_pointsUsed = 0; // for the [seen] log
        bool m_fitted = false, m_modelsFitted = false, m_blind = false;
        uint64_t m_modelsStep = 0;
        int m_modelsPoints = 0;
        float m_fits[6] = {}, m_modelsFits[4] = {};
        int m_cameraSteps = 0;
        float m_pointHalf = 0.0f; // only for the test log
        float m_cameraOff = 0.0f;
        unsigned long long m_stepShown = 0, m_stepBefore = 0; // the game's step this picture and the one before belong to
        uint64_t m_placedFrame = ~0ull;
        std::vector<float> m_apart;
        float m_cloudAmount = 0.0f, m_cloudWind = 1.0f, m_drift[3] = {0, 0, 0};
        double m_driftExact[3] = {0, 0, 0};
        float m_cloudEye[3] = {0, 0, 0};
        ColorTarget *m_windowCt = nullptr; // this picture's window, until its clouds are in
        bool m_windowDone = false;         // they are
        uint32_t m_windowZbp = 0;
        float m_windowMid[2] = {52, 24}, m_windowSun[4] = {0, 0, 0, 0}, m_windowUp[4] = {0, 1, 0, 0}, m_windowView[2] = {384, 239};
        uint32_t m_skyLogged = 0, m_skyKind = 0;
        float m_tileFar = 0.0f; // PS2X_TILE_LOG
        Ps2xCamera m_tileCamera{}; // tileCopy
        int m_skyPrim[5] = {}, m_skyWrong = 0;
        bool m_skyNext[2] = {false, false}; // whole view, window: the game's sky is being drawn
        bool m_window = false; // the members named in exchangeViews are the window's
        struct
        {
            int steps = 0;
            float off = 0.0f;
            Ps2xCamera camera;
            double zBase = -658.0, zScale = 1.618e7;
            ID3D11Texture2D *tex[3] = {};
            ID3D11RenderTargetView *rtv[3] = {};
            ID3D11ShaderResourceView *srv[3] = {};
            uint32_t w = 0, h = 0;
            std::vector<GroundPoint> points, pointsMore;
        } m_other;
        Ps2xCamera m_camera;
        bool m_rocks = false, m_rocksDrawn = false, m_rocksTried = false;
        std::future<RocksMade> m_rocksMade;
        std::future<RunwayMade> m_runwayMade;
        struct FloorSheets // see floorSink; the whole view, the small window
        {
            uint64_t frame = ~0ull;
            int sheet = 0; // 1 the grass, 2 taxiways and apron, 3 past them
            uint32_t tbp = 0;
            float sink = 0.0f;
        } m_sheets[2];
        uint32_t m_sheetTbp = 0;
        int m_runwayFile = 0;
        uint32_t m_runwayCount = 0;
        bool m_runwaySeen = false; // the game had its lamps in the small window
        ID3D11Buffer *m_runwayVb = nullptr;
        ID3D11InputLayout *m_runwayLayout = nullptr;
        ID3D11VertexShader *m_runwayVs = nullptr;
        ID3D11PixelShader *m_runwayPs = nullptr;
        std::future<ModelsMade> m_modelsMade;
        ID3D11Buffer *m_things = nullptr;
        ID3D11ShaderResourceView *m_yardShade = nullptr;
        std::future<ID3D11ShaderResourceView *> m_skinsMade;
        std::future<FloorMade> m_floorMade;
        ID3D11ShaderResourceView *m_skins = nullptr;
        std::future<MaterialsMade> m_photosMade;
        MaterialsMade m_photos;
        bool m_photosTried = false;
        std::vector<GoneBox> m_gone;
        std::vector<uint8_t> m_goneWorn = std::vector<uint8_t>(0x4000u, 0u); // textures that any of those boxes names: leftOut asks this first
        struct GoneView
        {
            uint64_t frame = ~0ull;
            bool known = false;
            CloudParams at{};
        } m_goneView[2]; // the whole view, the target's window
        bool m_skinsTried = false, m_floorKnown = false;
        FloorMade m_floor;
        decltype(m_frame) m_floorPlaced = ~decltype(m_frame){};
        ID3D11Buffer *m_floorCb = nullptr;
        int m_floorFile = 0;
        uint64_t m_floorFrame = ~0ull;
        float m_rockAreaIs[4] = {};
        std::map<int, std::array<float, 4>> m_dishes; // of this flight, by the game's object
        uint64_t m_thingsFrame = ~0ull;
        bool m_modelsTried = false;
        ModelsMade m_model;
        size_t m_modelsPut = 0; // pieces in this picture
        static constexpr uint32_t kModelMost = 2048u; // pieces in one picture
        std::vector<RockPart> m_modelParts;
        ID3D11Buffer *m_modelVb = nullptr, *m_modelIb = nullptr, *m_modelAt = nullptr, *m_modelDish = nullptr;
        ID3D11VertexShader *m_modelVs = nullptr;
        ID3D11PixelShader *m_modelPs = nullptr;
        ID3D11InputLayout *m_modelLayout = nullptr;
        RocksMade m_rock; // what stays of it: sizes and places
        std::vector<RockPart> m_rockParts;
        std::vector<RockPlace> m_rockPlaces;
        std::vector<RockSeen> m_rockOrder;
        uint32_t m_rockCount = 0;
        ID3D11Buffer *m_rockVb = nullptr, *m_rockIb = nullptr, *m_rockAt = nullptr, *m_rockArea = nullptr;
        ID3D11InputLayout *m_rockLayout = nullptr;
        ID3D11VertexShader *m_rockVs = nullptr;
        ID3D11PixelShader *m_rockPs = nullptr;
        ID3D11ShaderResourceView *m_rockShade = nullptr;
        double m_zBase = -658.0, m_zScale = 1.618e7; // the game's depth = base + scale / distance; see placeCamera
        int m_zMission = -1;
        float m_skyIn = 0.0f, m_up[4] = {0, 1, 0, 0}; // how far our sky has come in 0..1; see takeCamera
        std::future<CloudsMade> m_cloudsMade;
        CloudCode m_cloudCode;
        ID3D11Buffer *m_vapourCb = nullptr;
        ID3D11Texture2D *m_vapourTex = nullptr;
        ID3D11ShaderResourceView *m_vapourSrv = nullptr;
        ID3D11ShaderResourceView *m_cloudBody = nullptr, *m_cloudNoise = nullptr, *m_cloudFolds = nullptr;
        ID3D11VertexShader *m_cloudVs = nullptr;
        ID3D11PixelShader *m_cloudPs[6] = {}; // psMarch, psBlend, psPut, psPutNear, psSky, psVapour
        ID3D11Buffer *m_cloudCb = nullptr;
        ID3D11BlendState *m_cloudBlend = nullptr;
        ID3D11Texture2D *m_cloudTex[3] = {};
        ID3D11RenderTargetView *m_cloudRtv[3] = {};
        ID3D11ShaderResourceView *m_cloudSrv[3] = {};
        uint32_t m_cloudW = 0, m_cloudH = 0, m_cloudMsaa = 0;
        bool m_cloudsFailed = false;
        float m_life = 0.0f;
        bool m_detailOn = false; // bindDetail() still holds
        const bool m_oldGrain = std::getenv("PS2X_OLD_GRAIN") != nullptr; // for comparing: the sudden darkness on the air base is back
        double m_lifeTime = 0.0; // seconds flown
        uint64_t m_sunFrame = 0; // the last picture with a sun, + 1
        std::future<std::vector<uint32_t>> m_landMade;
        bool m_firstPicture = false; // the next picture of a flight is its first
        ID3D11ShaderResourceView *m_landSrv = nullptr;
        ID3D11SamplerState *m_landSmp = nullptr;
        int m_srvGiantSurface = -1;               // m_surfaces, when it is a giant with maps
        float m_srvPart[4] = {0, 0, 1, 1};        // and which part of them
        bool m_srvGiant = false; // the last textureView() result is the skin of a giant enemy
        int m_srvSurface = -1;  // the last textureView() result has this surface
        std::vector<Surface> m_surfaces;
        std::filesystem::file_time_type m_planeLightSaved{};
        int m_srvGroundMap = 0; // the last textureView() result is ground of this map, at m_srvGround
        float m_srvGround[2] = {0, 0};
        int m_mission = 0; // of the last land taken
        Look m_look;           // of that mission, gs_hw_look.inl
        bool m_hasLook = false; // it has one
        ID3D11Buffer *m_lookCb = nullptr;
        ID3D11ShaderResourceView *m_waves = nullptr;
        std::future<std::vector<float>> m_wavesMade;
        std::future<std::vector<uint8_t>> m_bodyMade; // clouds of another kind
        int m_bodyKind = 0, m_bodyNext = 0; // the clouds there are, those being made
        int m_rockFile = 0;    // the mission whose rocks are loaded
        float m_mapAxes[2][2][3] = {}; // whole view, window: the map's x and z as the camera sees them
        uint8_t m_viewStep = 0; // see GSDrawState
        uint64_t m_marked = ~0ull; // the picture whose mark was read, see placeCamera
        int m_apartFor = 0;        // pictures in a row that count and mark did not agree
        uint8_t m_viewMark = 0; // see noteView
        std::future<std::vector<uint32_t>> m_detailMade;
        ID3D11ShaderResourceView *m_detailSrv = nullptr;
        ID3D11SamplerState *m_detailSmp = nullptr;
        bool m_detailFailed = false;
        bool m_menu = false;   // widescreen, and what is drawn is a menu: see menuPlace
        float m_sx = 1.0f;     // horizontal scale (scale, or scale * 4/3 in widescreen)
        uint32_t m_msaa = 1;   // samples per pixel
        bool m_remasterHud = false;  // pictures from textures/remaster: hud.txt, world.txt
        bool m_remasterWorld = false;
        int m_signs = -1;            // ps2xButtonSigns() at the last look
        uint32_t m_packLoaded = 0;   // gs_texture_pack::loadedCount() at the last look
        bool m_srvRemaster = false;  // the last textureView() result is one
        float m_hudLine = 0.0f;      // HUD line thickness in PS2 pixels with smooth edges, 0 = the game's lines
        std::vector<uint32_t> m_large; // an enlarged texture on its way to the graphics card
        uint32_t m_texFilter = 0; // 0 game, 1 trilinear, 2 anisotropic
        std::set<uint64_t> m_unknownAlpha;
        std::set<uint32_t> m_zbps; // addresses of depth buffers (draws there as colour are depth clears)
        std::map<uint64_t, DepthTarget> m_depth;
        std::vector<HwVertex> m_pending;
        uint32_t m_vbPos = 0;
        BatchKey m_key;

        std::mutex m_readMutex;
        ReadSlot m_slots[kReadbackSlots];
        std::atomic<uint32_t> m_outW{0}, m_outH{0};
        ID3D11Texture2D *m_down = nullptr;
        ID3D11RenderTargetView *m_downRtv = nullptr;
        uint32_t m_downW = 0, m_downH = 0;
        ID3D11VertexShader *m_downVs = nullptr;
        ID3D11PixelShader *m_downPs = nullptr;
        ID3D11Buffer *m_downCb = nullptr;
        ID3D11SamplerState *m_downSmp = nullptr;
        ID3D11RasterizerState *m_downRs = nullptr;
        bool m_downFailed = false;
        // finishPicture
        ID3D11VertexShader *m_finishVs = nullptr;
        ID3D11PixelShader *m_finishPs[2] = {}; // the small picture of the glow; the whole
        ID3D11Buffer *m_finishCb = nullptr;
        ID3D11Texture2D *m_glowTex = nullptr;
        ID3D11RenderTargetView *m_glowRtv = nullptr;
        ID3D11ShaderResourceView *m_glowSrv = nullptr;
        uint32_t m_glowW = 0, m_glowH = 0, m_windowShown[2] = {};
        bool m_finishFailed = false, m_fetchedFinished = false;
        uint32_t m_nextSlot = 0;
        uint64_t m_serial = 0;

        struct
        {
            uint64_t prims = 0, draws = 0, clears = 0, captures = 0, downscales = 0, depthClears = 0, texMiss = 0, rtTex = 0, uploads = 0;
            uint64_t texNs = 0, frameTexNs = 0, worstFrameTexNs = 0, worstFrameMiss = 0, frameMiss = 0, drops = 0;
            // The slowest texture of the current frame, named in the PS2X_HITCH_LOG stall line.
            uint64_t frameSlowNs = 0;
            uint32_t frameSlowW = 0, frameSlowH = 0, frameSlowPsm = 0, frameSlowTbp = 0, frameSlowX = 0, frameSlowY = 0, frameSlowFullW = 0;
            uint64_t decodeNs = 0, sameContent = 0, decodeTexels = 0;
            std::chrono::steady_clock::time_point last;
        } m_stats;
    };
}

// Tests (PS2X_REMOTE): where a crash happened, with the names of the functions.
static LONG WINAPI tellCrash(EXCEPTION_POINTERS *e)
{
    static std::atomic<bool> told{false};
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || told.exchange(true))
        return EXCEPTION_CONTINUE_SEARCH;
    const HANDLE me = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(me, nullptr, TRUE);
    CONTEXT at = *e->ContextRecord;
    STACKFRAME64 f{};
    f.AddrPC.Offset = at.Rip, f.AddrFrame.Offset = at.Rbp, f.AddrStack.Offset = at.Rsp;
    f.AddrPC.Mode = f.AddrFrame.Mode = f.AddrStack.Mode = AddrModeFlat;
    std::fprintf(stderr, "\n[crash] address %llx\n", static_cast<unsigned long long>(e->ExceptionRecord->ExceptionInformation[1]));
    for (int k = 0; k < 14 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, me, GetCurrentThread(), &f, &at, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset; ++k)
    {
        alignas(SYMBOL_INFO) char room[sizeof(SYMBOL_INFO) + 256] = {};
        SYMBOL_INFO *const name = reinterpret_cast<SYMBOL_INFO *>(room);
        name->SizeOfStruct = sizeof(SYMBOL_INFO), name->MaxNameLen = 255;
        DWORD64 off = 0;
        DWORD col = 0;
        IMAGEHLP_LINE64 line{sizeof(line)};
        const bool known = SymFromAddr(me, f.AddrPC.Offset, &off, name), where = SymGetLineFromAddr64(me, f.AddrPC.Offset, &col, &line);
        std::fprintf(stderr, "[crash]   %s %s:%lu\n", known ? name->Name : "?", where ? line.FileName : "", where ? line.LineNumber : 0ul);
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}

std::unique_ptr<GSHwRenderer> GSHwRenderer::Create(std::string &error)
{
    if (std::getenv("PS2X_REMOTE"))
        AddVectoredExceptionHandler(0, tellCrash);
    auto renderer = std::make_unique<D3D11HwRenderer>();
    if (!renderer->Init(error))
        return nullptr;
    return renderer;
}

// PS2X_REMOTE: a line of the mission's look, or "reload".
void ps2xLookSet(const std::string &line)
{
    const std::lock_guard<std::mutex> lock(s_lookMutex);
    s_lookLines.push_back(line);
}

GSHwRenderer *gsHwRendererInstance()
{
    return g_hwInstance.load();
}

#endif
