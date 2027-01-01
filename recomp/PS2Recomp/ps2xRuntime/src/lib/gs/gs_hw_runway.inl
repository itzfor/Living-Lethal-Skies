// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// The lights of an air base (missions 5 and 19), in place of the game's own 530 lamps: textures/remaster/models/lights<mission>.bin, made by
// living_skies/models/runway_lights.py. Included by gs_hw_renderer.inl after gs_hw_rocks.inl.
// Each lamp is a soft round spot turned to the eye, one look from the south and one from the north. It never gets smaller than a point of the
// picture; from there on it only gets weaker, so nothing blinks. The haze and the game's fog take it as they take the land.
constexpr const char *kRunwayShader = R"HLSL(
cbuffer Clouds : register(b0) // CloudParams, as in kRockShader
{
    float4 gRight, gDown, gAhead;
    float4 gEye;
    float4 gToSun;
    float4 gMiddle;
    float4 gZ;
    float4 gHaze;   // here z: the least size of a lamp, as a slope
    float4 gSmall;  // size of the picture
    float4 gWind;
};
// CLOUD SHAPE
struct In
{
    float4 at : PLACE;    // on the map; w: angle of a PAPI lamp, or 0
    float size : SIZE;
    float4 south : COLOR0; // rgb; a: how much is seen from the side and from above
    float4 north : COLOR1;
    uint corner : SV_VertexID;
};
struct V
{
    float4 pos : SV_Position;
    float2 at : TEXCOORD0;
    nointerpolation float3 light : TEXCOORD1;
    nointerpolation float3 air : TEXCOORD2; // metres to it, how steep the way up to it is, metres ahead
};
V vsMain(In i)
{
    V o;
    float2 corner = float2(i.corner == 1 || i.corner == 2 || i.corner == 4 ? 1.0 : -1.0, i.corner == 2 || i.corner == 4 || i.corner == 5 ? 1.0 : -1.0);
    float3 back = gEye.xyz - i.at.xyz;
    float away = max(length(back), 1.0);
    back /= away;
    float3 light;
    if (i.at.w > 0.0) // PAPI: white from above its angle, red from below
    {
        light = lerp(float3(1.0, 0.10, 0.06), float3(1.0, 0.92, 0.80), smoothstep(-0.0009, 0.0009, asin(clamp(back.y, -1.0, 1.0)) - i.at.w));
        light *= smoothstep(0.75, 0.95, dot(i.south.rgb, 1.0) > 0.0 ? back.z : -back.z);
    }
    else
        light = i.south.rgb * max(i.south.a, smoothstep(0.35, 0.85, back.z)) * smoothstep(-0.12, 0.12, back.z) +
                i.north.rgb * max(i.north.a, smoothstep(0.35, 0.85, -back.z)) * smoothstep(-0.12, 0.12, -back.z);
    // Its size: metres near by, never under gHaze.z (a slope: about a point of the picture) far off.
    float wide = i.size * 2.2 / away, shown = max(wide, gHaze.z);
    light *= 1.9 * lerp(1.0, saturate(wide / shown), 0.35);
    o.light = light;
    o.air = float3(away, -back.y, dot(i.at.xyz - gEye.xyz, gAhead.xyz));
    o.at = corner;
    float3 e = i.at.xyz - gEye.xyz, c = float3(dot(e, gRight.xyz), dot(e, gDown.xyz), dot(e, gAhead.xyz));
    float nearer = c.z - min(max(away * 0.01, 0.8), c.z * 0.5); // a little before its place, or the floor cuts it in half
    o.pos.x = (2.0 * gMiddle.x / gSmall.x - 1.0) * c.z + 2.0 * (c.x + corner.x * shown * c.z) / (gRight.w * gSmall.x);
    o.pos.y = (1.0 - 2.0 * gMiddle.y / gSmall.y) * c.z - 2.0 * (c.y + corner.y * shown * c.z) / (gDown.w * gSmall.y);
    o.pos.z = (gZ.x + gZ.y / nearer) * gMiddle.w / 4294967296.0 * c.z;
    o.pos.w = c.z;
    if (c.z < 2.0 || max(light.r, max(light.g, light.b)) < 0.004)
        o.pos = float4(0.0, 0.0, -1.0, 1.0); // out of sight
    return o;
}
float4 psMain(V i) : SV_Target
{
    float r = dot(i.at, i.at);
    if (r >= 1.0)
        discard;
    // Here and not in vsMain: only the pixel shaders are given the look's numbers (gs_hw_look.inl).
    float thick = lerp(gHaze.w * i.air.x, dustAlong(gEye.y, i.air.y, i.air.x, gHaze.w), gZ.w);
    float3 light = i.light * exp(-thick) * gameFog(i.air.z, gZ.w);
    float glow = exp(-r * 5.0) * (1.0 - r), core = exp(-r * 16.0);
    float strong = min(max(light.r, max(light.g, light.b)), 1.0);
    float3 rgb = light * glow + lerp(light, strong, 0.55) * core * 0.6;
    return float4(rgb, 1.0 - 0.7 * strong * saturate(glow + core * 0.4)); // alpha: what stays of the picture behind, see m_cloudBlend
}
)HLSL";

struct RunwayMade
{
    std::vector<uint8_t> lamps; // 28 bytes each
    ID3DBlob *code[2] = {};
};
constexpr size_t kLamp = 28u;
inline RunwayMade loadRunway(int mission)
{
    RunwayMade r;
    char name[80];
    std::snprintf(name, sizeof(name), "models/lights%d.bin", mission);
    FILE *f = std::fopen(ps2x_places::art(name).c_str(), "rb");
    if (!f)
        return r;
    char what[4];
    uint32_t count = 0;
    if (std::fread(what, 1, 4, f) == 4 && std::memcmp(what, "LSL1", 4) == 0 && std::fread(&count, 4, 1, f) == 1 && count - 1u < 65536u)
    {
        r.lamps.resize(count * kLamp);
        if (std::fread(r.lamps.data(), 1, r.lamps.size(), f) != r.lamps.size())
            r.lamps.clear();
    }
    std::fclose(f);
    const std::string whole = withCloudShape(kRunwayShader);
    for (int k = 0; k < 2 && !r.lamps.empty(); ++k)
    {
        ID3DBlob *errors = nullptr;
        if (FAILED(cachedD3DCompile(whole.c_str(), whole.size(), "gs_hw_runway.hlsl", nullptr, nullptr, k == 0 ? "vsMain" : "psMain", k == 0 ? "vs_5_0" : "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &r.code[k], &errors)))
        {
            std::fprintf(stderr, "[runway] shader compile failed: %s\n", errors ? static_cast<const char *>(errors->GetBufferPointer()) : "");
            r.lamps.clear();
        }
        hwRelease(errors);
    }
    return r;
}
