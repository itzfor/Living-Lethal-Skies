// Living Lethal Skies, Copyright (C) 2026 itzfor
// SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
// The finished 3D view, before the HUD goes over it: glow of bright places, black level, contrast and a gentle film curve (ACES). Numbers:
// textures/remaster/looks/picture.txt. Used by finishPicture() in gs_hw_renderer.inl; ps2_present.inl leaves these steps out for such a picture.
const char kFinishShader[] = R"HLSL(
Texture2D gView : register(t0);
Texture2D gGlow : register(t1);
SamplerState gSmooth : register(s0);
cbuffer Finish : register(b0)
{
    float4 fSize;  // the view in pixels; 1 / size of its picture
    float4 fGlow;  // strength; from this brightness on; 1 / size of the small picture
    float4 fTone;  // how much of the curve; exposure; what becomes white; what becomes black
    float4 fMore;  // contrast; how far the glow's dots lie apart, in dots of the small picture
};
float4 vsMain(uint id : SV_VertexID) : SV_Position
{
    float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}
// What is brighter than the threshold, a quarter of the size: small lamps are spread evenly, so they do not twinkle.
float4 psGlow(float4 pos : SV_Position) : SV_Target
{
    float3 sum = 0.0;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        float2 at = min(pos.xy * 4.0 + float2(k % 2, k / 2) * 2.0 - 1.0, fSize.xy - 0.5);
        sum += max(gView.SampleLevel(gSmooth, at * fSize.zw, 0.0).rgb - fGlow.y, 0.0);
    }
    return float4(sum * 0.25, 1.0);
}
float3 film(float3 x) { return x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14); } // Narkowicz' fit of the ACES curve
float4 psMain(float4 pos : SV_Position) : SV_Target
{
    float3 c = gView.Load(int3(pos.xy, 0)).rgb;
    if (fGlow.x > 0.0)
    {
        float2 most = fSize.xy * 0.25 - 0.5;
        float3 sum = 0.0;
        float all = 0.0;
        [unroll] for (int y = -2; y <= 2; ++y)
            [unroll] for (int x = -2; x <= 2; ++x)
            {
                float w = 1.0 / (1.0 + x * x + y * y);
                sum += gGlow.SampleLevel(gSmooth, clamp(pos.xy * 0.25 + float2(x, y) * fMore.y, 0.5, most) * fGlow.zw, 0.0).rgb * w;
                all += w;
            }
        c += sum / all * fGlow.x * 4.0;
    }
    c = max(c - fTone.w, 0.0) / (1.0 - fTone.w);
    c = max((c - 0.5) * fMore.x + 0.5, 0.0);
    // 0.546: with exposure 1 and white 1.15 the middle greys stay as bright as they were.
    float3 bent = pow(saturate(film(pow(c, 2.2) * 0.546 * fTone.y) / film(pow(fTone.z, 2.2) * 0.546 * fTone.y)), 1.0 / 2.2);
    c = lerp(c, bent, fTone.x);
    c += (frac(52.9829189 * frac(dot(floor(pos.xy), float2(0.06711056, 0.00583715)))) - 0.5) / 255.0; // no steps in the sky; the same in every picture
    return float4(saturate(c), 1.0);
}
)HLSL";
