// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// The white vapour on the player's plane in the high-G turn (L1 + R1), and on others that turn hard: sheets over the wings, streaks beside the nose. (The lines from the wing tips are the game's own.)
// A real volume round the plane, marched with the clouds (psMarch), so the plane itself hides and cuts it. What shape and how much: ps2_vapour.inl.
// Included by gs_hw_renderer.inl. Axes as for the clouds; q is the place seen from the plane: x to the side, y up, z toward the nose, metres.
const char kVapourShader[] = R"HLSL(
struct OneVapour
{
    float4 side, up, nose;  // the plane's axes; w: how much over the wings, beside the nose, seconds
    float4 at;              // where it is; w: stored distance to metres (1, or 1 / 0.9)
    float4 map;             // the plan's half width, its front, its back
    float4 body;            // the nose's tip z, where its streaks end; the body's half width; how high its axis lies
};
cbuffer Vapour : register(b7)
{
    OneVapour vAll[5]; // the player's plane and others that turn hard, the nearest first
};
static float4 vSide, vUp, vNose, vAt, vMap, vBody; // the one at hand
static float vLayer;
Texture2DArray vPlans : register(t20); // r: height of the plane's top there, g: how much vapour, b: how deep, a: metres behind the wing
float vapourAt(float3 q, out float up)
{
    float2 uv = float2(abs(q.x) / vMap.x, (vMap.y - q.z) / (vMap.y - vMap.z));
    float4 plan = vPlans.SampleLevel(gWrap, float3(clamp(uv, float2(0.5 / 32.0, 0.5 / 64.0), 1.0 - float2(0.5 / 32.0, 0.5 / 64.0)), vLayer), 0);
    float run = q.z + vNose.w * 11.0; // it streams backwards
    float big = gNoise.SampleLevel(gWrap, float3(q.x / 21.0, q.y / 17.0 + 0.3, run / 62.0), 0).r;
    float little = gNoise.SampleLevel(gWrap, float3(q.x / 6.3 + 0.4, q.y / 6.0, run / 24.0), 0).r;
    float fine_ = gNoise.SampleLevel(gWrap, float3(q.x / 2.5 + 0.7, q.y / 3.0, run / 12.4), 0).r;
    float torn = big * 0.34 + little * 0.40 + fine_ * 0.26;
    float h = q.y - plan.r - (big - 0.5) * 0.25 * plan.b;
    up = saturate(h / max(plan.b, 0.1));
    float edge = saturate(1.0 - uv.x) * 12.0;
    float wing = plan.g * smoothstep(-0.30, 0.04, h) * exp(-h * h / (plan.b * plan.b)) * saturate(edge);
    wing *= saturate(0.40 + (torn - 0.50) * (3.4 + plan.a * 1.4) - plan.a * 0.14);
    // Beside the nose: it hugs the body, thin at the tip, gone behind the cockpit.
    float along = vBody.x - q.z, wide = min(vBody.z, along * 0.21);
    float2 off = float2(q.x, (q.y - vBody.w) * 0.85);
    float out_ = length(off) - wide;
    float streaks = gNoise.SampleLevel(gWrap, float3(atan2(off.y, abs(off.x)) * 0.23 + 0.5, 0.2 + sign(q.x) * 0.1, run / 40.0), 0).r;
    float beside = smoothstep(3.0, 6.5, along) * (1.0 - smoothstep(vBody.y * 0.55, vBody.y, along)) * smoothstep(-0.5, 0.0, out_) * exp(-max(out_, 0.0) * max(out_, 0.0) / (0.012 + 0.022 * along));
    beside *= smoothstep(0.42, 0.85, streaks * 0.7 + little * 0.3) * exp(-(off.y - 0.12) * (off.y - 0.12) * 5.0);
    return wing * vSide.w + beside * vUp.w;
}
// At night the plane is lit more than the clouds are: vapour as dark as those would be brown smoke on it. Never darker than this, and then in the colour of the
// light that falls on the plane; in plain white it shone like a lamp, most of all under the red sky of mission 15.
float3 whiteEnough(float3 lit, float least, float3 there, float day)
{
    least *= lerp(0.74, 1.0, day);
    float l = dot(lit, float3(0.30, 0.59, 0.11));
    float3 colour = lerp(float3(0.93, 0.98, 1.08), there / max(dot(there, float3(0.30, 0.59, 0.11)), 0.01), 0.7 * (1.0 - day));
    return l >= least ? lit : lerp(colour * least, lit, l / least * 0.5);
}
void oneVapour(float3 dir, float end, float jitter, float toSun, inout float3 light, inout float seen)
{
    [branch] if (vSide.w + vUp.w <= 0.0)
        return;
    float sunUp = saturate(dot(vUp.xyz, gToSun.xyz) * 0.5 + 0.5);
    float phase = min(0.80 + 0.16 * hg(toSun, 0.5), 1.25);
    float3 sky = lerp(lCloudLow.rgb, lCloudHigh.rgb, saturate(gEye.y / 6000.0)) + lCloudBelow.rgb * 0.5;
    end *= vAt.w;
    float3 there = lObjShade.rgb * 0.95 + lObjSun.rgb * 0.6; // about 0.75 by day, 0.36 in mission 8, 0.28 in 20
    float day = saturate((dot(there, float3(0.30, 0.59, 0.11)) - 0.27) / 0.33), dense = 2.5 * lerp(0.42, 1.0, day); // little light, little to see of it
    {
        float3 from = gEye.xyz - vAt.xyz;
        float3 o = float3(dot(from, vSide.xyz), dot(from, vUp.xyz), dot(from, vNose.xyz)), d = float3(dot(dir, vSide.xyz), dot(dir, vUp.xyz), dot(dir, vNose.xyz));
        d = abs(d) < 1e-5 ? 1e-5 : d;
        float3 a = (float3(-vMap.x, -1.8, vMap.z) - o) / d, b = (float3(vMap.x, 3.6, vMap.y) - o) / d;
        float3 lo = min(a, b), hi = max(a, b);
        float t0 = max(max(lo.x, max(lo.y, lo.z)), 0.8), t1 = min(min(hi.x, min(hi.y, hi.z)), end);
        if (t1 > t0)
        {
            float pace = max((t1 - t0) / 44.0, 0.12), t = t0 + pace * jitter;
            [loop] for (int i = 0; i < 44 && t < t1 && seen > 0.02; ++i, t += pace)
            {
                float up;
                float here = vapourAt(o + d * t, up) * smoothstep(1.0, 5.0, t);
                if (here < 0.004)
                    continue;
                float3 lit = lCloudSun.rgb * lerp(0.34, 0.62, up) * lerp(0.55, 1.0, sunUp) * phase * gEye.w + sky * lerp(0.80, 1.05, up);
                lit = whiteEnough(lCloudSun.w * (1.0 - exp(-lit * 1.45)), lerp(0.36, 0.46, up), there, day);
                float through = exp(-here * dense * pace);
                light += seen * (1.0 - through) * lit;
                seen *= through;
            }
        }
    }
}
void vapour(float3 dir, float end, float jitter, float toSun, inout float3 light, inout float seen)
{
    [loop] for (int k = 0; k < 5; ++k)
    {
        vSide = vAll[k].side, vUp = vAll[k].up, vNose = vAll[k].nose, vAt = vAll[k].at, vMap = vAll[k].map, vBody = vAll[k].body, vLayer = k;
        oneVapour(dir, end, jitter, toSun, light, seen);
    }
}
)HLSL";
struct VapourParams
{
    float side[4], up[4], nose[4], at[4], map[4], body[4];
};
