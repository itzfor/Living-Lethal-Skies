// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Living Skies: solid things made in Blender that the game does not have, so far the rocks of mission 2. They are solid
// while they are drawn: rockHeights() goes to the game's own look-up of the ground (ps2_arcade_flight.inl). Shapes, places and shadows come from textures/remaster/models/mission2.bin, made by
// living_skies/models (make_rocks.py, place_rocks.py). Included by gs_hw_renderer.inl after gs_hw_clouds.inl; axes as there.

const char kRockShader[] = R"HLSL(
cbuffer Clouds : register(b0) // CloudParams, as in kCloudShader
{
    float4 gRight, gDown, gAhead;
    float4 gEye;
    float4 gToSun;
    float4 gMiddle;
    float4 gZ;
    float4 gHaze;
    float4 gSmall;  // here: size of the picture; strength of sunlight; of cloud shadows
    float4 gWind;
};
Texture2D gDetail : register(t0);    // makeDetail(): r rock
Texture3D gCloudBody : register(t1);
Texture3D gNoise : register(t2);
Texture2D gLand : register(t3);      // bakeLand(): g = in the sun, b = open to the sky
Texture2DArray gSkins : register(t4); // loadSkins(): the paint of the game's own planes
Texture2DArray gPhoto : register(t5); // loadMaterials(): photographs of concrete, metal, brick ...; the mean of each is 0.5
Texture2DArray gSlopes : register(t6); // their slopes
SamplerState gWrap : register(s0);
SamplerState gClamp : register(s1);
// CLOUD SHAPE
struct In
{
    float3 p : POSITION;
    float4 n : NORMAL;    // w: how open the corner is
    float4 c : COLOR1;    // colour; what it is made of (madeOf)
    float4 at : PLACE;    // foot x, y, z; size
    float2 turn : TURN;   // angle, height
    float fade : FADE;    // 1; below 1: that part of the picture's samples; below 0: the samples the other shape leaves
    float4 tint : COLOR;
};
struct V
{
    float4 pos : SV_Position;
    float3 p : TEXCOORD0; // metres over the map
    // centroid: where a triangle only touches a pixel, the pixel's middle lies outside it, and n and w would run far off: black dots
    // along the edges, others in every picture.
    centroid float4 n : TEXCOORD1;
    centroid float4 tint : TEXCOORD2; // a: metres above its foot
    nointerpolation float fade : TEXCOORD3;
    nointerpolation float made : TEXCOORD4;
    centroid float2 skin : TEXCOORD5; // place on it, for the planes
    centroid float3 own : TEXCOORD6; // metres in the thing's own axes, so that a photograph lies straight on a turned wall
    nointerpolation float3 turned : TEXCOORD7; // sin, cos of its angle; 1: how much sun reaches it is baked (the buildings in place of the game's)
    centroid float sunlit : TEXCOORD8;
};
V vsMain(In i)
{
    V o;
    float sn, cs;
    sincos(i.turn.x, sn, cs);
    float size = i.at.w * (1.0 - smoothstep(6800.0, 7800.0, distance(i.at.xyz, gEye.xyz))); // no sudden end in the distance
    float3 p = i.p * float3(1.0, i.turn.y, 1.0) * size, n = i.n.xyz / float3(1.0, i.turn.y, 1.0);
    o.p = i.at.xyz + float3(p.x * cs + p.z * sn, p.y, p.z * cs - p.x * sn);
    o.n = float4(n.x * cs + n.z * sn, n.y, n.z * cs - n.x * sn, i.n.w);
    o.tint = float4(i.tint.rgb * i.c.rgb, p.y);
    o.made = i.c.a * 255.0;
    o.skin = 0.0;
    if (o.made > 15.5 && o.made < 31.5) // one of the game's planes: its colour says where on the skin (living_skies/models/planes.py)
    {
        float3 b = round(i.c.rgb * 255.0);
        o.skin = float2(b.r * 16.0 + floor(b.g / 16.0), fmod(b.g, 16.0) * 256.0 + b.b) / 4095.0;
        o.tint.rgb = i.tint.rgb;
    }
    if (o.made > 96.0 && o.made < 224.0)
        o.p += o.n.xyz * distance(o.p, gEye.xyz) * 0.0007; // lamps: never smaller than a point of the picture, or they would flicker
    else if (o.made > 63.5 && o.made < 64.5) // poles and lattice, 7 to 11 cm thick: never thinner than most of a pixel, or masts fall into dots
        o.p += o.n.xyz * clamp(distance(o.p, gEye.xyz) * 0.00022 - 0.08, 0.0, 0.30);
    o.fade = i.fade;
    o.own = i.p * float3(1.0, i.turn.y, 1.0) * i.at.w;
    o.turned = float3(sn, cs, abs(i.tint.a * 255.0 - 254.0) < 0.5 ? 1.0 : 0.0);
    o.sunlit = 1.0;
    if (o.turned.z > 0.5) // pack_world.py: openness and sun in one number, 11 steps each
    {
        float both = round(i.n.w * 127.0), a = floor((both + 0.5) / 11.0);
        o.n.w = a / 10.0;
        o.sunlit = (both - a * 11.0) / 10.0;
    }
    float3 e = o.p - gEye.xyz, c = float3(dot(e, gRight.xyz), dot(e, gDown.xyz), dot(e, gAhead.xyz));
    o.pos.x = (2.0 * gMiddle.x / gSmall.x - 1.0) * c.z + 2.0 * c.x / (gRight.w * gSmall.x);
    o.pos.y = (1.0 - 2.0 * gMiddle.y / gSmall.y) * c.z - 2.0 * c.y / (gDown.w * gSmall.y);
    o.pos.z = (gZ.x * c.z + gZ.y) * (i.tint.a > 0.5 ? gMiddle.w : 1.0) / 4294967296.0; // the game's own depth; tint.a: it stands on a floor of the game's, not on the land
    o.pos.w = c.z;
    return o;
}
// The same pattern from three sides.
float relief(float3 p, float3 w, float size)
{
    return gDetail.Sample(gWrap, p.zy / size).r * w.x + gDetail.Sample(gWrap, p.xz / size + 0.31).r * w.y + gDetail.Sample(gWrap, p.xy / size + 0.67).r * w.z - 0.5;
}
// Two shapes of a rock share the samples of each pixel while one takes over from the other: no sudden change.
uint samplesOf(float2 at, float fade)
{
    if (fade >= 1.0)
        return 0xFFFFFFFF;
    float first = frac(52.9829189 * frac(dot(floor(at), float2(0.06711056, 0.00583715))));
    uint mask = 0;
    [unroll] for (uint s = 0; s < 8; ++s)
    {
        float t = frac(first + s * 0.61803399);
        mask |= (fade > 0.0 ? t < fade : t >= -fade) ? 1u << s : 0u;
    }
    return mask;
}
// The air between, as over the ground.
float4 throughAir(float3 rgb, float3 p)
{
    float3 ray = p - gEye.xyz;
    float away = length(ray);
    ray /= away;
    float thick = lerp(gHaze.w * away, dustAlong(gEye.y, ray.y, away, gHaze.w), gZ.w);
    return float4(lerp(skyColour(ray.y, dot(ray, gToSun.xyz), gEye.y, gHaze.w, 1.0), rgb, exp(-thick) * gameFog(dot(p - gEye.xyz, gAhead.xyz), gZ.w)), 0.0); // alpha 0: see m_cloudBlend
}
// Made of a photographed material: its colour times the model's own, worn and dusty; n gets its relief. Seen from the side it faces most.
static const float kPhotoWide[15] = {4.0, 6.0, 3.0, 2.4, 2.5, 3.0, 2.5, 1.2, 2.5, 2.6, 4.0, 3.0, 3.5, 3.0, 16.0}; // metres one picture covers (living_skies/models/pack_materials.py)
float3 photographed(V i, float which, inout float3 n)
{
    float sn = i.turned.x, cs = i.turned.y;
    float3 m = float3(n.x * cs - n.z * sn, n.y, n.x * sn + n.z * cs), a = abs(m), t, b; // t, b: which way the picture's x and y run
    if (a.y > max(a.x, a.z)) // a roof: ribs run down its slope
        t = a.x > a.z ? float3(0, 0, 1) : float3(1, 0, 0), b = a.x > a.z ? float3(-1, 0, 0) : float3(0, 0, -1);
    else
        t = a.x > a.z ? float3(0, 0, 1) : float3(1, 0, 0), b = float3(0, -1, 0);
    float2 uv = float2(dot(i.own, t), dot(i.own, b)) / kPhotoWide[(int)which];
    float3 rgb = gPhoto.Sample(gWrap, float3(uv, which)).rgb * 2.0;
    float wide = gPhoto.Sample(gWrap, float3(uv * 0.137 + 0.37, which)).g * 2.0; // the same, large: no two metres alike
    float2 s = gSlopes.Sample(gWrap, float3(uv, which)).rg * 2.0 - 1.0;
    m = normalize(m + (t * s.x + b * s.y) * 0.8);
    n = float3(m.x * cs + m.z * sn, m.y, m.z * cs - m.x * sn);
    return i.tint.rgb * rgb * lerp(1.0, wide, 0.35);
}
// Made of (tint's a in the file): 32.. solid, 80.. thin, of photographed material 0..14 (14: the stone of mission 12's canyon); 48 window glass; 255 stone; 0 built, solid; 16.. a plane, solid, the number of its skin; 64 built, thin: not solid; 128 a lamp; 192 a lamp that blinks.
float4 psMain(V i, out uint cover : SV_Coverage) : SV_Target
{
    cover = samplesOf(i.pos.xy, i.fade);
    if (i.made > 96.0 && i.made < 224.0)
    {
        float on = i.made < 160.0 ? 1.0 : smoothstep(0.35, 0.5, sin(gHaze.x * 4.2 + dot(floor(i.p.xz / 60.0), float2(1.7, 2.9))));
        return throughAir(i.tint.rgb * lerp(0.35, 1.5, on), i.p);
    }
    const bool plane = i.made > 15.5 && i.made < 31.5;
    float4 paint = gSkins.Sample(gWrap, float3(i.skin, plane ? round(i.made) - 16.0 : 0.0));
    float3 n = normalize(i.n.xyz), w = pow(abs(n), 4.0);
    w /= w.x + w.y + w.z;
    float crevice = max(i.n.w, 0.22); // thin edges can be baked all black
    float open = crevice * crevice * 0.5 + crevice * 0.5;
    // Stone: coarse and fine relief, thin beds, stains down the faces; sand lies on flat places and at the foot.
    float coarse = relief(i.p, w, 71.0), fine = relief(i.p, w, 17.0);
    float wavy = gNoise.Sample(gWrap, i.p / 160.0).r;
    float beds = gNoise.Sample(gWrap, float3(0.3, i.p.y / 9.0 + wavy * 0.9, i.p.x / 900.0)).r - 0.5;
    float3 stone = i.tint.rgb * (1.0 + coarse * 1.5 + fine * 1.0 + beds * 0.55 * (1.0 - w.y));
    stone *= lerp(float3(0.93, 0.98, 1.06), float3(1.08, 1.0, 0.90), saturate(wavy * 1.6 - 0.3));
    float3 sand = lStone.rgb * (1.0 + fine * 0.5);
    float lies = smoothstep(0.80, 0.97, n.y + coarse * 0.25) * 0.55 + (1.0 - smoothstep(0.2, 2.2, i.tint.a + coarse * 3.0)) * 0.6;
    float3 rgb = lerp(max(stone, 0.0), sand, saturate(lies * lStone.w));
    bool built = i.made < 96.0;
    const bool glass = i.made > 47.5 && i.made < 48.5, photo = (i.made > 31.5 && i.made < 47.5) || i.made > 79.5 && i.made < 95.5;
    const float which = i.made > 79.5 ? round(i.made) - 80.0 : round(i.made) - 32.0;
    if (photo)
    {
        rgb = photographed(i, which, n);
        // Rain and rust run down the walls, dust gathers at their foot and on what lies flat.
        float streak = gDetail.Sample(gWrap, float2((i.p.x + i.p.z) / 9.0, i.p.y / 140.0)).r - 0.5;
        rgb *= 1.0 + (streak * 0.55 + coarse * (lEarth.w > 0.0 ? 0.12 : 0.35)) * (1.0 - w.y);
        // They take on the tone of what lies on the land here; where that is pale and cold (snow) it covers the tops.
        float3 tone = lStone.rgb / max(dot(lStone.rgb, float3(0.3, 0.59, 0.11)), 0.01);
        float snow = lGround.x > 2.5 && lGround.x < 3.5 ? smoothstep(0.95, 1.08, tone.b) : 0.0;
        rgb = lerp(rgb, dot(rgb, float3(0.3, 0.59, 0.11)) * tone, 0.25 + 0.45 * snow);
        float dust = 0.45 * (1.0 - smoothstep(0.3, 3.0, i.tint.a + coarse * 4.0)) + 0.35 * smoothstep(0.55, 0.95, n.y + coarse * 0.5) + snow * 0.75 * smoothstep(0.45, 0.85, n.y + coarse * 0.9);
        if (lEarth.w > 0.0) // the dust of the land on the walls: thick at the foot, thinner and thinner up; dirt sits in the corners where parts meet
        {
            float h = max(i.tint.a, 0.0), film = 0.30 * exp(-h / 0.8) + 0.26 * exp(-h / 4.5) * (1.0 + streak * 1.2) + 0.16 * smoothstep(0.55, 0.95, n.y);
            float3 hue = lEarth.rgb / max(dot(lEarth.rgb, float3(0.3, 0.59, 0.11)), 0.01);
            float pattern = dot(rgb, float3(0.3, 0.59, 0.11)) / max(dot(i.tint.rgb, float3(0.3, 0.59, 0.11)), 0.02); // the wall's own relief shows through what lies on it
            rgb *= lerp(1.0, float3(0.80, 0.75, 0.69), saturate((0.75 - i.n.w) * 1.5)); // grime
            rgb = lerp(rgb, dot(rgb, float3(0.3, 0.59, 0.11)) * hue, 0.20 * (1.0 - snow));
            film = max(film, snow * 0.70 * smoothstep(0.45, 0.95, i.n.y));
            rgb = lerp(rgb, lEarth.rgb * lerp(1.0, clamp(pattern, 0.4, 1.6), 0.45), saturate(film) * lEarth.w);
        }
        else
            rgb = lerp(rgb, sand * 0.8, saturate(dust) * saturate(lStone.w + 0.2));
    }
    else if (glass)
        rgb = i.tint.rgb;
    else if (built)
    {
        // Concrete, brick and metal: worn, stained by the rain, green where the tide reaches; snow or ash lies on top.
        float streak = gDetail.Sample(gWrap, float2((i.p.x + i.p.z) / 6.0, i.p.y / 130.0)).r - 0.5;
        rgb = i.tint.rgb * (1.0 + coarse * 0.45 + fine * 0.35 + streak * 0.7 * (1.0 - w.y));
        if (lSea.w > 0.0)
        {
            float tide = 1.0 - smoothstep(1.2, 5.0, i.p.y + coarse * 5.0);
            rgb = lerp(rgb, float3(0.085, 0.105, 0.055) * (1.0 + fine), tide * 0.85);
        }
        if (lGround.x >= 3.0)
            rgb = lerp(rgb, sand, smoothstep(0.75, 0.95, n.y + coarse * 0.2) * saturate(lStone.w));
    }
    // Light as on the ground (groundLight), but by the stone's own faces.
    if (plane)
        rgb = i.tint.rgb * paint.rgb * 1.12;
    else if (!photo && !glass)
    n = normalize(n + (gDetail.Sample(gWrap, i.p.xy / 23.0).rgr - gDetail.Sample(gWrap, i.p.zy / 23.0 + 0.013).grg) * (built ? 0.10 : 0.55));
    float4 land = gLand.SampleLevel(gClamp, i.p.xz / 20480.0, 0);
    if (i.turned.z > 0.5) // the map's shadow is its own
        land.g = i.sunlit;
    float cloud = 0.0;
    if (gSmall.w > 0.0)
    {
        [unroll] for (int s = 0; s < 3; ++s)
            cloud += saturate((-cloudSkin(gCloudBody, gWrap, i.p + gToSun.xyz * ((2200.0 + 700.0 * s - i.p.y) / gToSun.y), gWind) - 40.0) / 260.0);
        cloud = (1.0 - exp(-cloud * 2.2)) * gSmall.w;
    }
    float sun = saturate(dot(n, gToSun.xyz)) / 0.72 * land.g * lerp(0.35, 1.0, smoothstep(0.10, 0.55, i.n.w));
    float3 light = lObjSun.rgb * sun * (1.0 - 0.70 * cloud);
    light += lObjShade.rgb * open * (0.72 + 0.28 * n.y) * land.b;
    light += lObjBelow.rgb * saturate(0.4 - n.y) * open * (1.0 - 0.5 * cloud); // from the bright sand below
    if (photo || glass) // walls in the shade: the wide bright sky and the lit ground before them
        light += (lObjShade.rgb * 0.55 + lObjSun.rgb * 0.22 * saturate(0.9 - n.y)) * (0.25 + 0.75 * open);
    if (photo && lEarth.w > 0.0) // the lit ground shines back at what stands close over it
        light += lEarth.rgb * (lObjSun.rgb * 0.5 * (1.0 - 0.6 * cloud) + lObjShade.rgb * 0.35) * saturate(0.6 - 0.6 * n.y) * exp(-max(i.tint.a, 0.0) / 15.0) * open * lEarth.w;
    rgb *= lerp(1.0, light, gSmall.z);
    if (plane) // smooth paint and glass
        rgb += lObjSun.rgb * 0.22 * pow(saturate(dot(n, normalize(gToSun.xyz - normalize(i.p - gEye.xyz)))), 30.0) * land.g * (1.0 - cloud) * gSmall.z;
    if (glass || (photo && which > 2.5 && which < 8.5)) // window panes and metal: the sky in them, and a soft gleam
    {
        float3 look = normalize(i.p - gEye.xyz), back = reflect(look, n);
        float edge = pow(1.0 - saturate(-dot(look, n)), 4.0);
        float3 sky = skyMirror(gCloudBody, gWrap, gWind, i.p, back, gHaze.w, glass ? 0.0 : 0.7) * (glass ? 0.55 + 0.45 * open : open);
        rgb = lerp(rgb, sky, (glass ? 0.42 + 0.45 * edge : 0.05 + 0.18 * edge) * gSmall.z);
        rgb += lObjSun.rgb * (glass ? 0.5 : 0.12) * pow(saturate(dot(back, gToSun.xyz)), glass ? 60.0 : 14.0) * land.g * (1.0 - cloud) * open * gSmall.z;
    }
    return throughAir(rgb, i.p);
}
)HLSL";

constexpr size_t kRockVertex = 20u; // place, normal and openness, colour and what it is made of
struct RockPart
{
    uint32_t firstIndex, indices, firstVertex, unused;
};
struct RockPlace
{
    float at[4]; // foot x, y, z; size
    float turn[2];
    uint32_t kind, tint; // for the shader kind is replaced by the fade
};
struct RockSeen
{
    uint32_t shape, place;
    float fade;
};
struct RocksMade
{
    std::vector<uint8_t> file;
    uint32_t kinds = 0, levels = 0, vertices = 0, indices = 0, places = 0, shade = 0;
    float area[3] = {}; // first corner x, z; side
    size_t partsAt = 0, verticesAt = 0, indicesAt = 0, placesAt = 0;
    ID3D11ShaderResourceView *shadeSrv = nullptr;
    ID3DBlob *code[2] = {};
    std::shared_ptr<const Ps2xRockHeights> heights;
};
static_assert(sizeof(RockPart) == 16 && sizeof(RockPlace) == 32);

// The tops of the rocks on a grid of 2 m, from the middle shapes (small boulders: the simplest).
inline std::shared_ptr<const Ps2xRockHeights> rockHeights(const RocksMade &r)
{
    auto h = std::make_shared<Ps2xRockHeights>();
    h->x = r.area[0], h->z = r.area[1];
    h->side = static_cast<uint32_t>(r.area[2] / (h->cell * h->kSquare));
    h->squares.assign(size_t(h->side) * h->side, 0u);
    h->tops.assign(1u, Ps2xRockHeights::kEmpty); // so that 0 stays free
    const uint8_t *d = r.file.data();
    const auto *parts = reinterpret_cast<const RockPart *>(d + r.partsAt);
    const auto *places = reinterpret_cast<const RockPlace *>(d + r.placesAt);
    const auto *indices = reinterpret_cast<const uint16_t *>(d + r.indicesAt);
    std::vector<std::array<float, 3>> at;
    std::vector<uint8_t> made;
    for (uint32_t k = 0; k < r.places; ++k)
    {
        const RockPlace &p = places[k];
        if (p.kind >= r.kinds)
            continue;
        const RockPart &part = parts[p.kind * r.levels + std::min(p.at[3] < 8.0f ? 2u : 1u, r.levels - 1u)];
        if (size_t(part.firstIndex) + part.indices > r.indices)
            continue;
        const float cs = std::cos(p.turn[0]), sn = std::sin(p.turn[0]);
        at.clear(), made.clear();
        for (uint32_t i = 0; i < part.indices; ++i)
        {
            const size_t n = size_t(part.firstVertex) + indices[part.firstIndex + i];
            float v[3] = {};
            if (n < r.vertices)
                std::memcpy(v, d + r.verticesAt + n * kRockVertex, sizeof(v));
            made.push_back(n < r.vertices ? d[r.verticesAt + n * kRockVertex + 19u] : 255u);
            for (float &c : v)
                c *= p.at[3];
            // In cells, as vsMain turns it.
            at.push_back({(p.at[0] + v[0] * cs + v[2] * sn - h->x) / h->cell, p.at[1] + v[1] * p.turn[1], (p.at[2] + v[2] * cs - v[0] * sn - h->z) / h->cell});
        }
        for (size_t i = 0; i + 2u < at.size(); i += 3u)
        {
            const auto &a = at[i], &b = at[i + 1u], &c = at[i + 2u];
            const bool plane = made[i] >= 16u && made[i] < 32u;
            if (made[i] != 0u && !plane && made[i] != 255u && !(made[i] >= 32u && made[i] <= 48u)) // thin things and lamps
                continue;
            const bool built = made[i] != 255u;
            for (const auto *v : {&a, &b, &c})
                h->raise(static_cast<int>(std::floor((*v)[0])), static_cast<int>(std::floor((*v)[2])), (*v)[1], built);
            const float area = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
            if (std::fabs(area) < 1e-4f)
                continue;
            for (int z = static_cast<int>(std::floor(std::min({a[2], b[2], c[2]}))); z <= static_cast<int>(std::max({a[2], b[2], c[2]})); ++z)
                for (int x = static_cast<int>(std::floor(std::min({a[0], b[0], c[0]}))); x <= static_cast<int>(std::max({a[0], b[0], c[0]})); ++x)
                {
                    const float px = x + 0.5f - a[0], pz = z + 0.5f - a[2];
                    const float u = (px * (c[2] - a[2]) - (c[0] - a[0]) * pz) / area, v = ((b[0] - a[0]) * pz - px * (b[2] - a[2])) / area;
                    if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f)
                        h->raise(x, z, a[1] + (b[1] - a[1]) * u + (c[1] - a[1]) * v, built);
                }
        }
    }
    return h;
}

// The shadows of the rocks on the ground: every size of the picture as BC5 blocks, for each a bit per block (0 = empty, left out) and
// then the others. Null when the file ends too soon.
inline ID3D11ShaderResourceView *rockShade(ID3D11Device *dev, const RocksMade &r, size_t at)
{
    std::vector<std::vector<uint8_t>> sizes;
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    for (uint32_t side = r.shade; side >= 4u && side % 4u == 0u; side /= 2u)
    {
        const size_t blocks = size_t(side / 4u) * (side / 4u), bits = (blocks + 7u) / 8u;
        if (at + bits > r.file.size())
            break;
        const uint8_t *full = r.file.data() + at;
        at += bits;
        std::vector<uint8_t> all(blocks * 16u, 0u);
        for (size_t k = 0; k < blocks; ++k)
            if (full[k / 8u] >> (k % 8u) & 1u)
            {
                if (at + 16u > r.file.size())
                    return nullptr;
                std::memcpy(all.data() + k * 16u, r.file.data() + at, 16u);
                at += 16u;
            }
        sizes.push_back(std::move(all));
        data.push_back({sizes.back().data(), side / 4u * 16u, 0u});
    }
    if (at != r.file.size() || sizes.empty())
        return nullptr;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = r.shade;
    td.MipLevels = static_cast<UINT>(sizes.size());
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_BC5_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ID3D11Texture2D *tex = nullptr;
    ID3D11ShaderResourceView *srv = nullptr;
    if (SUCCEEDED(dev->CreateTexture2D(&td, data.data(), &tex)))
        dev->CreateShaderResourceView(tex, nullptr, &srv);
    hwRelease(tex); // the view keeps it
    return srv;
}

// The paint of the game's own planes that stand parked: textures/remaster/models/skins.bin (living_skies/models/pack_skins.py), BC7, a layer a plane.
// Null without the file. In the background.
// materials.bin (living_skies/models/pack_materials.py): the colours of all, then their slopes.
struct MaterialsMade
{
    ID3D11ShaderResourceView *srv[2] = {};
};
inline MaterialsMade loadMaterials(ID3D11Device *dev)
{
    MaterialsMade made;
    FILE *f = std::fopen(ps2x_places::art("models/materials.bin").c_str(), "rb");
    if (!f)
        return made;
    char name[4];
    uint32_t head[3] = {}; // how many, side, sizes
    bool ok = std::fread(name, 1, 4, f) == 4 && std::memcmp(name, "LSM1", 4) == 0 && std::fread(head, 4, 3, f) == 3 && head[0] - 1u < 64u && head[1] - 4u < 4096u && head[2] - 1u < 12u;
    for (uint32_t which = 0; ok && which < 2u; ++which)
    {
        std::vector<std::vector<uint8_t>> all;
        std::vector<D3D11_SUBRESOURCE_DATA> data;
        const uint32_t block = which ? 16u : 8u;
        for (uint32_t k = 0; ok && k < head[0] * head[2]; ++k)
        {
            const uint32_t w = std::max(head[1] >> (k % head[2]), 4u) / 4u;
            all.emplace_back(size_t(w) * w * block);
            ok = std::fread(all.back().data(), 1, all.back().size(), f) == all.back().size();
            data.push_back({all.back().data(), w * block, 0u});
        }
        ID3D11Texture2D *tex = nullptr;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = head[1], td.MipLevels = head[2], td.ArraySize = head[0];
        td.Format = which ? DXGI_FORMAT_BC5_UNORM : DXGI_FORMAT_BC1_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (ok && SUCCEEDED(dev->CreateTexture2D(&td, data.data(), &tex)))
            dev->CreateShaderResourceView(tex, nullptr, &made.srv[which]);
        hwRelease(tex);
    }
    std::fclose(f);
    std::fprintf(stderr, "[materials] %u photographs%s\n", head[0], made.srv[0] && made.srv[1] ? "" : ": could not be made");
    return made;
}
// Where the game's own buildings are left out because ours stand there (pack_world.py): x, z and height, from and to; then the textures (places in
// video memory) that building wears: planes, missiles and smoke pass through the same place and must stay.
struct GoneBox
{
    float at[6] = {};
    std::vector<uint32_t> textures;
};
inline std::vector<GoneBox> loadGone(int number)
{
    std::vector<GoneBox> out;
    char name[80];
    std::snprintf(name, sizeof(name), "models/gone%d.txt", number);
    std::ifstream in(ps2x_places::art(name));
    for (std::string line; std::getline(in, line);)
    {
        std::istringstream words(line);
        GoneBox b;
        if (!(words >> b.at[0] >> b.at[1] >> b.at[2] >> b.at[3] >> b.at[4] >> b.at[5]))
            continue;
        for (uint32_t t; words >> t;)
            b.textures.push_back(t);
        out.push_back(std::move(b));
    }
    return out;
}
inline ID3D11ShaderResourceView *loadSkins(ID3D11Device *dev)
{
    FILE *f = std::fopen(ps2x_places::art("models/skins.bin").c_str(), "rb");
    if (!f) // a player without HD pictures: plain grey paint, or the planes are black
    {
        const uint32_t grey = 0xFF9C9892u;
        const D3D11_SUBRESOURCE_DATA one{&grey, 4u, 0u};
        D3D11_TEXTURE2D_DESC dot{1u, 1u, 1u, 1u, DXGI_FORMAT_R8G8B8A8_UNORM, {1u, 0u}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0u, 0u};
        const CD3D11_SHADER_RESOURCE_VIEW_DESC asArray(D3D11_SRV_DIMENSION_TEXTURE2DARRAY, dot.Format, 0u, 1u, 0u, 1u);
        ID3D11Texture2D *plain = nullptr;
        ID3D11ShaderResourceView *view = nullptr;
        if (SUCCEEDED(dev->CreateTexture2D(&dot, &one, &plain)))
            dev->CreateShaderResourceView(plain, &asArray, &view);
        hwRelease(plain);
        return view;
    }
    char name[4];
    uint32_t head[4] = {}; // width, height, layers, sizes
    std::vector<std::vector<uint8_t>> all;
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    bool ok = std::fread(name, 1, 4, f) == 4 && std::memcmp(name, "LSK1", 4) == 0 && std::fread(head, 4, 4, f) == 4 && head[0] <= 8192u && head[1] <= 8192u && head[2] - 1u < 16u && head[3] - 1u < 14u;
    for (uint32_t k = 0; ok && k < head[2] * head[3]; ++k)
    {
        const uint32_t w = std::max(head[0] >> (k % head[3]), 4u) / 4u, h = std::max(head[1] >> (k % head[3]), 4u) / 4u;
        all.emplace_back(size_t(w) * h * 16u);
        ok = std::fread(all.back().data(), 1, all.back().size(), f) == all.back().size();
        data.push_back({all.back().data(), w * 16u, 0u});
    }
    std::fclose(f);
    ID3D11ShaderResourceView *srv = nullptr;
    ID3D11Texture2D *tex = nullptr;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = head[0], td.Height = head[1], td.MipLevels = head[3], td.ArraySize = head[2];
    td.Format = DXGI_FORMAT_BC7_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (ok && SUCCEEDED(dev->CreateTexture2D(&td, data.data(), &tex)))
        dev->CreateShaderResourceView(tex, nullptr, &srv);
    hwRelease(tex);
    std::fprintf(stderr, "[planes] paint of %u parked planes%s\n", head[2], srv ? "" : ": could not be made");
    return srv;
}

// Shadows on a floor of the game's own (an air base's apron, a carrier's deck): textures/remaster/models/floor<mission>.bin (living_skies/models/floors.py).
struct FloorMade
{
    ID3D11ShaderResourceView *srv = nullptr;
    float at[4] = {}; // first corner on the map, metres; 1 / width, 1 / height
    float height = 0.0f;
};
inline FloorMade loadFloor(ID3D11Device *dev, int mission)
{
    FloorMade r;
    char name[80];
    std::snprintf(name, sizeof(name), "models/floor%d.bin", mission);
    FILE *f = std::fopen(ps2x_places::art(name).c_str(), "rb");
    if (!f)
        return r;
    char what[4];
    uint32_t side[2] = {}, each = 2u; // numbers of a point: LSF3 two, LSF4 four
    float at[4] = {}; // corner x, z; metres of a point; height
    std::vector<std::vector<uint8_t>> sizes(1);
    bool ok = std::fread(what, 1, 4, f) == 4 && (std::memcmp(what, "LSF3", 4) == 0 || std::memcmp(what, "LSF4", 4) == 0) && std::fread(side, 4, 2, f) == 2 && std::fread(at, 4, 4, f) == 4 && side[0] - 64u < 16384u && side[1] - 64u < 16384u;
    if (ok)
    {
        each = what[3] == '4' ? 4u : 2u;
        sizes[0].resize(size_t(side[0]) * side[1] * each);
        ok = std::fread(sizes[0].data(), 1, sizes[0].size(), f) == sizes[0].size();
    }
    std::fclose(f);
    if (!ok)
        return r;
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    for (uint32_t w = side[0], h = side[1]; w % 2u == 0u && h % 2u == 0u && sizes.size() < 7u;)
    {
        std::vector<uint8_t> next(size_t(w / 2u) * (h / 2u) * each);
        const std::vector<uint8_t> &from = sizes.back();
        for (uint32_t y = 0; y < h / 2u; ++y)
            for (uint32_t x = 0; x < w / 2u * each; ++x)
            {
                const size_t a = (size_t(y) * 2u * w + x / each * 2u) * each + x % each, b = a + size_t(w) * each;
                next[size_t(y) * (w / 2u) * each + x] = static_cast<uint8_t>((from[a] + from[a + each] + from[b] + from[b + each] + 2u) / 4u);
            }
        sizes.push_back(std::move(next));
        w /= 2u, h /= 2u;
    }
    for (size_t k = 0; k < sizes.size(); ++k)
        data.push_back({sizes[k].data(), (side[0] >> k) * each, 0u});
    D3D11_TEXTURE2D_DESC td{};
    td.Width = side[0], td.Height = side[1], td.MipLevels = static_cast<UINT>(sizes.size()), td.ArraySize = 1;
    td.Format = each == 4u ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R8G8_UNORM; // two: b reads 0, a 1, neither dust nor concrete
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    ID3D11Texture2D *tex = nullptr;
    if (SUCCEEDED(dev->CreateTexture2D(&td, data.data(), &tex)))
        dev->CreateShaderResourceView(tex, nullptr, &r.srv);
    hwRelease(tex);
    r.at[0] = at[0], r.at[1] = at[1], r.at[2] = 1.0f / (side[0] * at[2]), r.at[3] = 1.0f / (side[1] * at[2]);
    r.height = at[3];
    std::fprintf(stderr, "[planes] shadows on the floor of mission %d%s\n", mission, r.srv ? "" : ": could not be made");
    return r;
}

// Takes a while: done in the background. No places = no file, or one that does not add up.
inline RocksMade loadRocks(ID3D11Device *dev, int mission)
{
    RocksMade r;
    const auto start = std::chrono::steady_clock::now();
    char name[80];
    std::snprintf(name, sizeof(name), "models/mission%d.bin", mission);
    FILE *f = std::fopen(ps2x_places::art(name).c_str(), "rb");
    if (!f)
        return r;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    r.file.resize(size > 0 ? static_cast<size_t>(size) : 0u);
    const bool read = std::fread(r.file.data(), 1, r.file.size(), f) == r.file.size();
    std::fclose(f);
    uint32_t head[7];
    if (!read || r.file.size() < 48u || std::memcmp(r.file.data(), "LSR1", 4) != 0)
        return r;
    std::memcpy(head, r.file.data() + 4, sizeof(head));
    std::memcpy(r.area, r.file.data() + 32, sizeof(r.area));
    r.kinds = head[1], r.levels = head[2], r.vertices = head[3], r.indices = head[4], r.shade = head[6];
    r.partsAt = 48u;
    r.verticesAt = r.partsAt + size_t(r.kinds) * r.levels * sizeof(RockPart);
    if (head[0] == 3u && r.verticesAt + size_t(r.vertices) * 16u <= r.file.size())
    {
        // Rocks alone, without colours: all of it stone.
        const std::vector<uint8_t> old = std::move(r.file);
        const size_t end = r.verticesAt + size_t(r.vertices) * 16u;
        r.file.assign(old.begin(), old.begin() + static_cast<ptrdiff_t>(r.verticesAt));
        r.file.reserve(old.size() + size_t(r.vertices) * 4u);
        r.file.resize(r.verticesAt + size_t(r.vertices) * kRockVertex, 255u);
        for (size_t k = 0; k < r.vertices; ++k)
            std::memcpy(r.file.data() + r.verticesAt + k * kRockVertex, old.data() + r.verticesAt + k * 16u, 16u);
        r.file.insert(r.file.end(), old.begin() + static_cast<ptrdiff_t>(end), old.end());
        head[0] = 4u;
    }
    r.indicesAt = r.verticesAt + size_t(r.vertices) * kRockVertex;
    r.placesAt = r.indicesAt + size_t(r.indices) * 2u;
    const size_t shadeAt = r.placesAt + size_t(head[5]) * sizeof(RockPlace);
    if (head[0] != 4u || r.kinds * r.levels == 0u || r.kinds * r.levels > 4096u || r.shade == 0u || r.shade > 16384u ||
        shadeAt >= r.file.size() || (r.shadeSrv = rockShade(dev, r, shadeAt)) == nullptr)
    {
        std::fprintf(stderr, "[rocks] mission%d.bin does not add up: left out\n", mission);
        return r;
    }
    const std::string whole = withCloudShape(kRockShader);
    for (int k = 0; k < 2; ++k)
    {
        ID3DBlob *errors = nullptr;
        if (FAILED(cachedD3DCompile(whole.c_str(), whole.size(), "gs_hw_rocks.hlsl", nullptr, nullptr, k == 0 ? "vsMain" : "psMain", k == 0 ? "vs_5_0" : "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                              &r.code[k], &errors)))
        {
            std::fprintf(stderr, "[rocks] shader compile failed: %s\n", errors ? static_cast<const char *>(errors->GetBufferPointer()) : "");
            hwRelease(errors);
            return r;
        }
        hwRelease(errors);
    }
    r.places = head[5];
    r.heights = rockHeights(r);
    std::fprintf(stderr, "[rocks] made ready in %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
    return r;
}
