// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// Living Skies: detailed shapes for things the game has, so far the radar dishes of mission 2's bases (its objects 64-70: 64-66 big, 67-70 small). The game
// decides all: where each piece stands and turns, when it breaks off and flies away. hookObjectPut (ps2_arcade_flight.inl) leaves the
// game's own pieces out and keeps their places (ps2xSetModel). The file textures/remaster/models/dish_b.bin is made by
// living_skies/models (make_dish.py, make_big.py, make_yard.py, pack_model.py). Included by gs_hw_renderer.inl after gs_hw_rocks.inl; constants as there.

const char kModelShader[] = R"HLSL(
cbuffer Clouds : register(b0) // CloudParams, as in kCloudShader
{
    float4 gRight, gDown, gAhead;
    float4 gEye;
    float4 gToSun;
    float4 gMiddle;
    float4 gZ;
    float4 gHaze;
    float4 gSmall;  // size of the picture; strength of sunlight; of cloud shadows
    float4 gWind;
};
cbuffer Model : register(b1)
{
    float4 gDishes[6]; // small and big dish, in the object's own axes: middle of the rim, its radius; outward, how deep it is; to the side
    float4 gYardAt[7]; // first corner of each base's picture of shadows, metres over the map; 1 / side; 1 = there
};
Texture2D gDetail : register(t0);
Texture3D gCloudBody : register(t1);
Texture3D gNoise : register(t2);
Texture2D gLand : register(t3);
Texture2DArray gYardShade : register(t4);
Texture2DArray gSkins : register(t5); // the paint of the game's own planes
SamplerState gWrap : register(s0);
SamplerState gClamp : register(s1);
// CLOUD SHAPE
struct In
{
    float3 p : POSITION;
    float4 n : NORMAL;   // w: how open the corner is
    float4 c : COLOR;    // a: what it is made of (0 painted panel, 0.5 paved, 1 concrete, 2 steel, 3 dark), in thirds
    float4 row0 : ROW0, row1 : ROW1, row2 : ROW2; // from the object's axes to metres over the map
    float4 look : LOOK;  // fade as for the rocks; brightness; what stands round a base: 100 + height of the land over the dish's foot, -1 = big dish; 1, 2 = the small, big bowl above it is whole, -1 = a tank
};
struct V
{
    float4 pos : SV_Position;
    float3 p : TEXCOORD0;
    centroid float4 n : TEXCOORD1;
    centroid float4 c : TEXCOORD2;
    centroid float3 q : TEXCOORD3;  // in the object's own axes
    centroid float3 qn : TEXCOORD4;
    nointerpolation float4 look : TEXCOORD5;
    centroid float2 skin : TEXCOORD6; // place on gSkins, for parked planes
};
V vsMain(In i)
{
    V o;
    float4 q = float4(i.p, 1.0);
    o.p = float3(dot(i.row0, q), dot(i.row1, q), dot(i.row2, q));
    o.n = float4(dot(i.row0.xyz, i.n.xyz), dot(i.row1.xyz, i.n.xyz), dot(i.row2.xyz, i.n.xyz), i.n.w);
    o.c = i.c;
    o.q = i.p;
    o.qn = i.n.xyz;
    o.look = i.look;
    float3 b = round(i.c.rgb * 255.0);
    o.skin = float2(b.r * 16.0 + floor(b.g / 16.0), fmod(b.g, 16.0) * 256.0 + b.b) / 4095.0; // see planes.py
    float3 e = o.p - gEye.xyz, c = float3(dot(e, gRight.xyz), dot(e, gDown.xyz), dot(e, gAhead.xyz));
    o.pos.x = (2.0 * gMiddle.x / gSmall.x - 1.0) * c.z + 2.0 * c.x / (gRight.w * gSmall.x);
    o.pos.y = (1.0 - 2.0 * gMiddle.y / gSmall.y) * c.z - 2.0 * c.y / (gDown.w * gSmall.y);
    // A road lies hardly over the ground: from far it counts as much nearer, as if it lay half a metre higher.
    float lift = abs(i.c.a * 3.0 - 0.5) < 0.2 ? min(0.5 / max(gEye.y - o.p.y, 5.0), 0.02) : 0.0;
    o.pos.z = (gZ.x * c.z + gZ.y * (1.0 + lift)) * gMiddle.w / 4294967296.0;
    o.pos.w = c.z;
    return o;
}
float relief(float3 p, float3 w, float size)
{
    return gDetail.Sample(gWrap, p.zy / size).r * w.x + gDetail.Sample(gWrap, p.xz / size + 0.31).r * w.y + gDetail.Sample(gWrap, p.xy / size + 0.67).r * w.z - 0.5;
}
uint samplesOf(float2 at, float fade) // as for the rocks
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
// A joint every so many metres; thinner than a pixel it fades instead of flickering.
float joint(float x, float every, float wide, float pixel)
{
    float d = abs(frac(x / every + 0.5) - 0.5) * every;
    return (1.0 - smoothstep(wide * 0.5, wide * 0.5 + pixel, d)) * saturate(wide / max(pixel, 1e-4)) * saturate(1.5 - 3.0 * pixel / every);
}
float4 psMain(V i, out uint cover : SV_Coverage) : SV_Target
{
    cover = samplesOf(i.pos.xy, i.look.x);
    float3 n = normalize(i.n.xyz), qn = normalize(i.qn), w = pow(abs(qn), 4.0);
    bool cloth = abs(i.c.a * 3.0 - 1.5) < 0.2, mesh = abs(i.c.a * 3.0 - 2.5) < 0.2, fit = i.look.w < -1.5, tank = i.look.w < -0.5 && !fit, paved = abs(i.c.a * 3.0 - 0.5) < 0.2;
    const bool big = i.look.z < 0.0 || i.look.w > 1.5;
    const float4 gDishMid = gDishes[big ? 3 : 0], gDishAxis = gDishes[big ? 4 : 1], gDishSide = gDishes[big ? 5 : 2];
    if (mesh)
    {
        // Wire: seen close by its strands, farther off an even veil, which cannot flicker.
        float2 at = float2(dot(i.q, normalize(float3(-qn.z, 0.0, qn.x))), i.q.y);
        float fine_ = max(length(ddx(at)), length(ddy(at))), far_ = 1.0 - saturate(1.5 - 3.0 * fine_ / 0.28);
        float strands = max(joint(at.x + at.y, 0.28, 0.036, fine_), joint(at.x - at.y, 0.28, 0.036, fine_));
        cover &= samplesOf(i.pos.xy + 17.0, clamp(strands + 0.26 * far_, 0.004, 0.996));
        n = float3(0.0, 1.0, 0.0);
        qn = n;
        w = float3(0.0, 1.0, 0.0);
    }
    w /= w.x + w.y + w.z;
    int made = cloth ? 4 : paved ? 5 : (int)round(i.c.a * 3.0);
    float open = 0.34 + 0.66 * i.n.w, pixel = max(length(ddx(i.q)), length(ddy(i.q)));
    float coarse = relief(i.q, w, 23.0), fine = relief(i.q, w, 6.1);
    float patches = gNoise.Sample(gWrap, i.q / 41.0).r, runs = gNoise.Sample(gWrap, float3(i.q.x / 5.0, i.q.y / 60.0, i.q.z / 5.0)).r;
    float3 rgb = i.c.rgb;
    const float skin = round(i.c.a * 255.0) - 16.0; // 0.. = a plane, the number of its skin
    const bool plane = fit && skin > -0.5 && skin < 7.5;
    float3 paint = gSkins.Sample(gWrap, float3(i.skin, max(skin, 0.0))).rgb;
    float shine = 0.0, lines = 0.0;
    float3 r = i.q - gDishMid.xyz;
    float up = dot(r, gDishAxis.xyz);
    float3 flat_ = r - gDishAxis.xyz * up;
    float out_ = length(flat_);
    if (made == 0 && tank)
    {
        // Army paint: dark green, with brown and near black in big patches; scuffed, a dull shine.
        float a = gNoise.Sample(gWrap, i.q / 19.0 + 0.13).r, b = gNoise.Sample(gWrap, i.q.zyx / 17.0 + 0.57).r;
        float soft = 0.02 + 0.08 * saturate(pixel);
        rgb *= float3(1.02, 1.12, 1.08);
        rgb = lerp(rgb, float3(0.235, 0.175, 0.120), smoothstep(0.60 - soft, 0.60 + soft, a) * 0.85);
        rgb = lerp(rgb, float3(0.095, 0.108, 0.088), smoothstep(0.58 - soft, 0.58 + soft, b) * 0.85);
        if (abs(lGround.x - 3.0) < 0.5) // snow: washed over with white, worn off in places
            rgb = lerp(rgb, float3(0.50, 0.515, 0.53), 0.82 * smoothstep(0.30 - soft, 0.42 + soft, gNoise.Sample(gWrap, i.q / 11.0 + 0.31).r + fine * 0.2));
        rgb *= 1.0 + coarse * 0.25 + fine * 0.35;
        shine = 0.07;
    }
    else if (made == 0)
    {
        // The dish: rings of panels; else plates.
        if (!fit && out_ < gDishMid.w + 0.2 && abs(up + gDishAxis.w * (1.0 - out_ * out_ / (gDishMid.w * gDishMid.w))) < 0.6 && out_ > (big ? 6.0 : 4.6))
        {
            float angle = atan2(dot(flat_, cross(gDishAxis.xyz, gDishSide.xyz)), dot(flat_, gDishSide.xyz)) / 6.2831853;
            float many = big ? (out_ < 21.0 ? 32.0 : 64.0) : out_ < 13.7 ? 24.0 : 48.0, first = big ? 6.0 : 4.6, step_ = big ? 3.667 : 3.04;
            lines = max(joint(out_ - first, step_, 0.09, pixel), joint(angle * 6.2831853 * out_, 6.2831853 * out_ / many, 0.09, pixel));
            float2 plate = floor(float2((out_ - first) / step_, angle * many + 0.5));
            rgb *= 1.0 + 0.07 * (frac(sin(dot(plate, float2(12.9898, 78.233))) * 43758.5453) - 0.5);
            // rain and dust gather toward the lower rim
            rgb = lerp(rgb, float3(0.50, 0.40, 0.31), saturate(0.10 + 0.32 * smoothstep(0.35, 0.75, patches) * out_ / gDishMid.w));
        }
        else
            lines = fit ? 0.0 : 0.7 * max(joint(i.q.y, 4.6, 0.07, pixel), 0.0);
        rgb *= 1.0 + coarse * 0.10 + fine * 0.10;
        shine = 0.10;
    }
    else if (made == 1)
    {
        lines = max(joint(i.q.y - 1.6, 4.75, 0.10, pixel), 0.6 * joint((abs(qn.x) > abs(qn.z) ? i.q.z : i.q.x) + 4.0, 8.0, 0.08, pixel) * step(abs(qn.y), 0.7));
        rgb = float3(0.50, 0.475, 0.435) * (big && i.look.z < 0.0 ? i.c.rgb / float3(0.42, 0.39, 0.35) : 1.0) * (1.0 + (gNoise.Sample(gWrap, i.q / 23.0).r - 0.5) * 0.22 + fine * 0.07);
        rgb *= lerp(0.93, 1.02, smoothstep(0.30, 0.60, runs)); // faint streaks down the walls
    }
    else if (made == 2)
    {
        rgb *= 1.0 + coarse * 0.25 + fine * 0.25;
        rgb = lerp(rgb, float3(0.30, 0.15, 0.08), smoothstep(0.58, 0.80, patches) * 0.55); // rust
        shine = 0.16;
    }
    else if (cloth)
        rgb *= 1.0 + coarse * 0.20 + fine * 0.35;
    else if (paved)
    {
        rgb *= 1.0 + (gNoise.Sample(gWrap, i.q / 31.0).r - 0.5) * 0.30 + coarse * 0.10 + fine * 0.14;
        if (i.look.z < 0.0)
            lines = 0.7 * max(joint(i.q.x, 6.0, 0.10, pixel), joint(i.q.z, 6.0, 0.10, pixel));
    }
    else if (made == 3 && (fit || i.look.z < 0.0))
        shine = 0.5; // window panes
    if (mesh)
        rgb = i.c.rgb, shine = 0.0;
    if (plane)
        rgb = paint * 1.12, shine = 0.14, lines = 0.0;
    rgb *= 1.0 - 0.45 * saturate(lines);
    // Sand: blown against the foot, dust on what faces up.
    float low = 1.0 - smoothstep(0.0, 7.0, i.q.y + coarse * 6.0);
    if (i.look.z < 0.0)
        low = paved ? 0.45 * smoothstep(0.40, 0.85, patches) : 0.6 - 0.6 * smoothstep(0.2, 2.4, i.q.y + coarse * 2.0);
    if (i.look.z > 0.0)
        low = paved ? 0.5 * smoothstep(0.45, 0.75, patches) : 1.0 - smoothstep(0.1, tank ? 2.6 : 1.5, i.q.y - (i.look.z - 100.0) + coarse * 1.2);
    if (mesh || fit)
        low = 0.0;
    if (!fit) // what is fastened to the game's own targets stands at sea, in snow ...: no sand there
    rgb = lerp(rgb, lStone.rgb * (1.0 + fine * 0.4), mesh ? 0.0 : lStone.w * saturate(low * 0.55 + smoothstep(0.6, 0.95, n.y) * (made == 0 ? (tank ? 0.16 : 0.12) : paved ? 0.22 : 0.38)));
    // Light as on the rocks.
    float4 land = gLand.SampleLevel(gClamp, i.p.xz / 20480.0, 0);
    float cloud = 0.0;
    if (gSmall.w > 0.0)
    {
        [unroll] for (int s = 0; s < 3; ++s)
            cloud += saturate((-cloudSkin(gCloudBody, gWrap, i.p + gToSun.xyz * ((2200.0 + 700.0 * s - i.p.y) / gToSun.y), gWind) - 40.0) / 260.0);
        cloud = (1.0 - exp(-cloud * 2.2)) * gSmall.w;
    }
    float3 ray = i.p - gEye.xyz;
    float away = length(ray);
    ray /= away;
    float free = smoothstep(0.08, 0.50, i.n.w), sun = saturate(dot(n, gToSun.xyz)) / 0.72 * land.g * lerp(0.30, 1.0, free) * (1.0 - 0.70 * cloud);
    if (i.look.w > 0.0) // under the bowl: a round plate between here and the sun
    {
        float to = -dot(r, gDishAxis.xyz) / dot(gToSun.xyz, gDishAxis.xyz);
        if (to > 0.0)
            sun *= 1.0 - 0.92 * (1.0 - smoothstep(gDishMid.w - 1.36, gDishMid.w + 1.24, length(r + gToSun.xyz * to)));
    }
    if (paved) // what stands on it throws its shadow there: the ground's own picture (groundLight)
    {
        float2 stepX = ddx(i.p.xz), stepY = ddy(i.p.xz);
        [loop] for (int y = 0; y < 7; ++y)
        {
            float2 at = (i.p.xz - gYardAt[y].xy) * gYardAt[y].z;
            if (gYardAt[y].w > 0.0 && all(at > 0.0) && all(at < 1.0))
                sun *= 1.0 - 0.92 * gYardShade.SampleGrad(gClamp, float3(at, y), stepX * gYardAt[y].z, stepY * gYardAt[y].z).r;
        }
    }
    float3 light = lObjSun.rgb * sun;
    light += lObjShade.rgb * open * (0.72 + 0.28 * n.y) * land.b;
    light += (lObjBelow.rgb + float3(0.08, 0.09, 0.09)) * saturate(0.5 - n.y) * open * (1.0 - 0.5 * cloud); // from the bright ground below
    rgb *= lerp(1.0, light, gSmall.z);
    rgb += shine * pow(saturate(dot(n, normalize(gToSun.xyz - ray))), 24.0) * sun * gSmall.z * float3(1.0, 0.93, 0.82);
    rgb *= i.look.y;
    float thick = lerp(gHaze.w * away, dustAlong(gEye.y, ray.y, away, gHaze.w), gZ.w);
    rgb = lerp(skyColour(ray.y, dot(ray, gToSun.xyz), gEye.y, gHaze.w, 1.0), rgb, exp(-thick) * gameFog(dot(i.p - gEye.xyz, gAhead.xyz), gZ.w));
    return float4(rgb, 0.0);
}
)HLSL";

struct ModelAt // one piece to draw
{
    float rows[3][4];
    float look[4];
};
struct ModelsMade
{
    std::vector<uint8_t> file;
    uint32_t pieces = 0, levels = 0, vertices = 0, indices = 0;
    float dish[24] = {}; // the small one, the big one
    size_t partsAt = 0, verticesAt = 0, indicesAt = 0;
    ID3DBlob *code[2] = {};
    // What stands round the bases (pieces 38...: objects 64-70): place on the map, land over the dish's foot, shadows' first corner x, z and side.
    uint32_t yards = 0;
    float yard[7][7] = {};
    uint32_t yardShade = 0;
    size_t yardShadeAt = 0;
    std::shared_ptr<const Ps2xRockHeights> yardTops;
    // targets.bin: what is fastened to the game's own targets; its parts follow the pieces above.
    std::vector<uint8_t> fitFile;
    uint32_t fits = 0, fitVertices = 0, fitIndices = 0;
    size_t fitPartsAt = 0, fitVerticesAt = 0, fitIndicesAt = 0;
    std::vector<std::array<float, 4>> fitRound; // of each part: middle and radius
    std::vector<Ps2xFitting> fitTo;
};
// 'LSF1', version 1, parts, corners, indices, entries; per part middle and radius; per entry mission, first model, pieces, piece, part; then as in dish_b.bin.
inline void loadFittings(ModelsMade &r)
{
    FILE *f = std::fopen(ps2x_places::art("models/targets.bin").c_str(), "rb");
    if (!f)
        return;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    r.fitFile.resize(size > 0 ? static_cast<size_t>(size) : 0u);
    const bool read = std::fread(r.fitFile.data(), 1, r.fitFile.size(), f) == r.fitFile.size();
    std::fclose(f);
    uint32_t head[5] = {};
    const uint8_t *const d = r.fitFile.data();
    if (read && r.fitFile.size() >= 24u && std::memcmp(d, "LSF1", 4) == 0)
        std::memcpy(head, d + 4, sizeof(head));
    const size_t roundAt = 24u, toAt = roundAt + size_t(head[1]) * 16u;
    r.fitPartsAt = toAt + size_t(head[4]) * sizeof(Ps2xFitting);
    r.fitVerticesAt = r.fitPartsAt + size_t(head[1]) * 3u * sizeof(RockPart);
    r.fitIndicesAt = r.fitVerticesAt + size_t(head[2]) * 20u;
    if (head[0] != 1u || head[1] == 0u || head[1] > 4096u || head[4] > 65536u || r.fitIndicesAt + size_t(head[3]) * 4u != r.fitFile.size())
    {
        std::fprintf(stderr, "[models] targets.bin does not add up: left out\n");
        return;
    }
    r.fitRound.resize(head[1]);
    r.fitTo.resize(head[4]);
    std::memcpy(r.fitRound.data(), d + roundAt, r.fitRound.size() * 16u);
    std::memcpy(r.fitTo.data(), d + toAt, r.fitTo.size() * sizeof(Ps2xFitting));
    for (const Ps2xFitting &t : r.fitTo)
        if (t.part != ~0u && (t.part >= head[1] || (t.piece & 0xFFFFu) >= t.pieces || t.piece >> 16 > t.pieces || t.pieces > 1024u)) // ~0: see modelShift
            return;
    r.fits = head[1], r.fitVertices = head[2], r.fitIndices = head[3];
}
constexpr uint32_t kYardPiece = kPs2xBigPiece + 20u;
static_assert(kPs2xTankPiece == kYardPiece + 7u);
constexpr uint32_t kTankPieces = 9u;
constexpr int kYardObject = 64; // the dish of the first of them

// The tops of what stands round the bases, on a grid of 2 m as for the rocks. For planes only: see hookGround.
inline std::shared_ptr<const Ps2xRockHeights> yardHeights(const ModelsMade &r)
{
    auto h = std::make_shared<Ps2xRockHeights>();
    h->side = static_cast<uint32_t>(20480.0f / (h->cell * h->kSquare)); // the whole map; empty squares take no room
    h->squares.assign(size_t(h->side) * h->side, 0u);
    h->tops.assign(1u, Ps2xRockHeights::kEmpty);
    const uint8_t *d = r.file.data();
    for (uint32_t yard = 0; yard < r.yards; ++yard)
    {
    const float *const at = r.yard[yard];
    RockPart part;
    std::memcpy(&part, d + r.partsAt + (size_t(kYardPiece + yard) * r.levels + 1u) * sizeof(RockPart), sizeof(part));
    if (size_t(part.firstIndex) + part.indices > r.indices)
        return nullptr;
    for (uint32_t i = 0; i + 2u < part.indices; i += 3u)
    {
        float v[3][3];
        for (uint32_t k = 0; k < 3u; ++k)
        {
            uint32_t n;
            std::memcpy(&n, d + r.indicesAt + (size_t(part.firstIndex) + i + k) * 4u, 4u);
            if (size_t(part.firstVertex) + n >= r.vertices)
                return nullptr;
            std::memcpy(v[k], d + r.verticesAt + (size_t(part.firstVertex) + n) * 20u, 12u);
        }
        float longest = 0.0f;
        for (int k = 0; k < 3; ++k)
            longest = std::max(longest, std::hypot(v[k][0] - v[(k + 1) % 3][0], v[k][2] - v[(k + 1) % 3][2]));
        const int cuts = std::clamp(static_cast<int>(longest) + 1, 1, 64); // a point at least every metre: walls stand upright
        for (int a = 0; a <= cuts; ++a)
            for (int b = 0; a + b <= cuts; ++b)
            {
                const float s = float(a) / cuts, t = float(b) / cuts, u = 1.0f - s - t;
                const float x = v[0][0] * u + v[1][0] * s + v[2][0] * t, y = v[0][1] * u + v[1][1] * s + v[2][1] * t, z = v[0][2] * u + v[1][2] * s + v[2][2] * t;
                h->raise(static_cast<int>(std::floor((at[0] + x - h->x) / h->cell)), static_cast<int>(std::floor((at[2] + z - h->z) / h->cell)), at[1] + y);
            }
    }
    }
    return h;
}

// In the background; pieces 0 = no file, or one that does not add up.
inline ModelsMade loadModels()
{
    ModelsMade r;
    FILE *f = std::fopen(ps2x_places::art("models/dish_b.bin").c_str(), "rb");
    if (!f)
        return r;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    r.file.resize(size > 0 ? static_cast<size_t>(size) : 0u);
    const bool read = std::fread(r.file.data(), 1, r.file.size(), f) == r.file.size();
    std::fclose(f);
    uint32_t head[5];
    if (!read || r.file.size() < 120u || std::memcmp(r.file.data(), "LSM1", 4) != 0)
        return r;
    std::memcpy(head, r.file.data() + 4, sizeof(head));
    std::memcpy(r.dish, r.file.data() + 24, sizeof(r.dish));
    r.levels = head[2], r.vertices = head[3], r.indices = head[4];
    r.partsAt = 24u + sizeof(r.dish);
    r.verticesAt = r.partsAt + size_t(head[1]) * r.levels * sizeof(RockPart);
    r.indicesAt = r.verticesAt + size_t(r.vertices) * 20u;
    size_t end = r.indicesAt + size_t(r.indices) * 4u;
    if (head[0] == 5u && end + 8u <= r.file.size())
    {
        std::memcpy(&r.yards, r.file.data() + end, 4u);
        std::memcpy(&r.yardShade, r.file.data() + end + 4u, 4u);
        end += 8u;
        if (r.yards <= 7u && head[1] == kYardPiece + r.yards + kTankPieces && end + r.yards * sizeof(r.yard[0]) <= r.file.size())
            std::memcpy(r.yard, r.file.data() + end, r.yards * sizeof(r.yard[0]));
        else
            r.yards = 99u;
        r.yardShadeAt = end + size_t(r.yards) * sizeof(r.yard[0]);
        end = r.yardShadeAt + size_t(r.yards) * r.yardShade * r.yardShade * 2u;
    }
    if (head[0] != 5u || r.yards > 7u || head[1] == 0u || head[1] > 64u || r.levels != 3u || r.yardShade > 2048u || end != r.file.size())
    {
        std::fprintf(stderr, "[models] dish_b.bin does not add up: left out\n");
        return r;
    }
    const std::string whole = withCloudShape(kModelShader);
    for (int k = 0; k < 2; ++k)
    {
        ID3DBlob *errors = nullptr;
        if (FAILED(cachedD3DCompile(whole.c_str(), whole.size(), "gs_hw_models.hlsl", nullptr, nullptr, k == 0 ? "vsMain" : "psMain", k == 0 ? "vs_5_0" : "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                              &r.code[k], &errors)))
        {
            std::fprintf(stderr, "[models] shader compile failed: %s\n", errors ? static_cast<const char *>(errors->GetBufferPointer()) : "");
            hwRelease(errors);
            return r;
        }
        hwRelease(errors);
    }
    if (r.yards)
        r.yardTops = yardHeights(r);
    r.pieces = head[1];
    if (r.pieces == kPs2xFitPiece && r.levels == 3u)
        loadFittings(r);
    return r;
}
